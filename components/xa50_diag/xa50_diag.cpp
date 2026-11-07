#include "xa50_diag.hpp"

#include <cstring>

#include "driver/twai.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace xa50_diag {
namespace {

constexpr size_t kMaxMessage = 4095;  // ISO-TP 12-bit length

Config config_;
bool started_ = false;
uint8_t message_[kMaxMessage];

TickType_t ticks(uint32_t ms) { return pdMS_TO_TICKS(ms); }

// Restarts the controller after bus-off; returns true when it can transmit.
bool ensureRunning() {
  twai_status_info_t status = {};
  if (twai_get_status_info(&status) != ESP_OK) {
    return false;
  }
  switch (status.state) {
    case TWAI_STATE_RUNNING:
      return true;
    case TWAI_STATE_BUS_OFF:
      twai_initiate_recovery();
      return false;
    case TWAI_STATE_STOPPED:  // recovery finished
      return twai_start() == ESP_OK;
    default:
      return false;
  }
}

bool sendFrame(uint16_t id, const uint8_t* bytes, size_t count) {
  twai_message_t frame = {};
  frame.identifier = id;
  frame.data_length_code = 8;
  memcpy(frame.data, bytes, count);  // rest stays 00 padding
  return twai_transmit(&frame, ticks(config_.reply_timeout_ms)) == ESP_OK;
}

// Waits for the next frame from the ECU; other IDs are ignored.
bool receiveFrame(uint16_t id, uint32_t timeout_ms, twai_message_t* frame) {
  const TickType_t deadline = xTaskGetTickCount() + ticks(timeout_ms);
  while (true) {
    const TickType_t now = xTaskGetTickCount();
    if (static_cast<int32_t>(deadline - now) <= 0) {
      return false;
    }
    if (twai_receive(frame, deadline - now) != ESP_OK) {
      return false;
    }
    if (frame->identifier == id && !frame->extd && !frame->rtr &&
        frame->data_length_code >= 1) {
      return true;
    }
  }
}

// Receives one ISO-TP message into message_. Sends flow control after a
// first frame.
Status receiveMessage(Ecu ecu, uint32_t timeout_ms, size_t* length) {
  twai_message_t frame = {};
  if (!receiveFrame(ecu.response_id, timeout_ms, &frame)) {
    return Status::kTimeout;
  }
  const uint8_t type = frame.data[0] >> 4;
  if (type == 0) {  // single frame
    const size_t size = frame.data[0] & 0x0F;
    if (size == 0 || size > 7 || size + 1 > frame.data_length_code) {
      return Status::kBadReply;
    }
    memcpy(message_, &frame.data[1], size);
    *length = size;
    return Status::kOk;
  }
  if (type != 1 || frame.data_length_code < 8) {
    return Status::kBadReply;
  }

  const size_t size = ((frame.data[0] & 0x0F) << 8) | frame.data[1];
  if (size < 8) {
    return Status::kBadReply;
  }
  memcpy(message_, &frame.data[2], 6);
  size_t received = 6;

  static const uint8_t kFlowControl[] = {0x30, 0x00, 0x00};
  if (!sendFrame(ecu.request_id, kFlowControl, sizeof(kFlowControl))) {
    return Status::kBusError;
  }

  uint8_t sequence = 1;
  while (received < size) {
    if (!receiveFrame(ecu.response_id, config_.reply_timeout_ms, &frame)) {
      return Status::kTimeout;
    }
    if (frame.data[0] != (0x20 | sequence)) {
      return Status::kBadReply;
    }
    const size_t chunk = size - received < 7 ? size - received : 7;
    if (chunk + 1 > frame.data_length_code) {
      return Status::kBadReply;
    }
    memcpy(&message_[received], &frame.data[1], chunk);
    received += chunk;
    sequence = (sequence + 1) & 0x0F;
  }
  *length = size;
  return Status::kOk;
}

// Sends a single-frame request and waits for its reply: a positive reply
// echoes the request after the service byte (7E 00, 50 03, 62 <DID>).
// Replies to earlier requests and 7F <service> 78 (still working) are
// skipped.
Result request(Ecu ecu, const uint8_t* bytes, size_t count, size_t* length) {
  if (!started_) {
    return {Status::kBusError, 0};
  }
  if (!ensureRunning()) {
    return {Status::kBusError, 0};
  }
  // Drop requests still queued while the bus was down (nothing
  // acknowledged them), and late replies to earlier requests.
  twai_clear_transmit_queue();
  twai_message_t stale = {};
  while (twai_receive(&stale, 0) == ESP_OK) {
  }

  uint8_t frame[8] = {static_cast<uint8_t>(count)};
  memcpy(&frame[1], bytes, count);
  if (!sendFrame(ecu.request_id, frame, count + 1)) {
    return {Status::kBusError, 0};
  }

  const uint8_t service = bytes[0];
  uint32_t timeout_ms = config_.reply_timeout_ms;
  while (true) {
    const Status status = receiveMessage(ecu, timeout_ms, length);
    if (status != Status::kOk) {
      return {status, 0};
    }
    if (*length >= 3 && message_[0] == 0x7F && message_[1] == service) {
      if (message_[2] == 0x78) {
        timeout_ms = config_.pending_timeout_ms;
        continue;
      }
      return {Status::kNegative, message_[2]};
    }
    if (*length >= count &&
        message_[0] == static_cast<uint8_t>(service + 0x40) &&
        memcmp(&message_[1], &bytes[1], count - 1) == 0) {
      return {Status::kOk, 0};
    }
    // A reply to an earlier request: keep waiting for ours.
  }
}

}  // namespace

esp_err_t begin(const Config& config) {
  end();
  config_ = config;
  twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
      static_cast<gpio_num_t>(config.tx_gpio),
      static_cast<gpio_num_t>(config.rx_gpio), TWAI_MODE_NORMAL);
  general.rx_queue_len = 32;  // a whole multi-frame burst at STmin 0
  const twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
  const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  esp_err_t result = twai_driver_install(&general, &timing, &filter);
  if (result != ESP_OK) {
    return result;
  }
  result = twai_start();
  if (result != ESP_OK) {
    twai_driver_uninstall();
    return result;
  }
  started_ = true;
  return ESP_OK;
}

void end() {
  if (!started_) {
    return;
  }
  twai_stop();
  twai_driver_uninstall();
  started_ = false;
}

Result openSession(Ecu ecu) {
  size_t length = 0;
  static const uint8_t kTesterPresent[] = {0x3E, 0x00};
  Result result = request(ecu, kTesterPresent, sizeof(kTesterPresent), &length);
  if (result.status != Status::kOk && result.status != Status::kNegative) {
    return result;
  }
  static const uint8_t kDefaultSession[] = {0x10, 0x01};
  result = request(ecu, kDefaultSession, sizeof(kDefaultSession), &length);
  if (!result.ok()) {
    return result;
  }
  static const uint8_t kExtendedSession[] = {0x10, 0x03};
  return request(ecu, kExtendedSession, sizeof(kExtendedSession), &length);
}

Result readDid(Ecu ecu, uint16_t did, uint8_t* data, size_t capacity,
               size_t* length) {
  const uint8_t read[] = {0x22, static_cast<uint8_t>(did >> 8),
                          static_cast<uint8_t>(did)};
  size_t size = 0;
  const Result result = request(ecu, read, sizeof(read), &size);
  if (!result.ok()) {
    return result;
  }
  if (size - 3 > capacity) {
    return {Status::kBadReply, 0};
  }
  *length = size - 3;
  memcpy(data, &message_[3], *length);
  return result;
}

uint32_t bits(const uint8_t* data, size_t length, int first, int last) {
  uint32_t value = 0;
  for (int bit = first; bit <= last; ++bit) {
    const size_t byte = static_cast<size_t>(bit) / 8;
    const uint32_t set =
        byte < length ? (data[byte] >> (7 - bit % 8)) & 1U : 0U;
    value = (value << 1) | set;
  }
  return value;
}

int32_t toSigned(uint32_t raw, int width) {
  if (width >= 32) {
    return static_cast<int32_t>(raw);
  }
  const uint32_t sign = 1U << (width - 1);
  return static_cast<int32_t>((raw ^ sign)) - static_cast<int32_t>(sign);
}

const char* statusName(Status status) {
  switch (status) {
    case Status::kOk:
      return "ok";
    case Status::kTimeout:
      return "timeout";
    case Status::kNegative:
      return "negative";
    case Status::kBadReply:
      return "bad reply";
    case Status::kBusError:
      return "bus error";
  }
  return "?";
}

}  // namespace xa50_diag
