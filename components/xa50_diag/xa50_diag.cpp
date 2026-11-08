#include "xa50_diag.hpp"

#include <cstring>

#include "driver/twai.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace xa50_diag {
namespace {

constexpr size_t kMaxMessage = 4095;  // ISO-TP 12-bit length

constexpr const char* kTag = "xa50_diag";

Config config_;
bool configured_ = false;  // begin() called, end() not
bool started_ = false;     // driver installed and started
bool in_trouble_ = false;  // consecutive bus errors since trouble_since_
TickType_t trouble_since_ = 0;
uint32_t driver_restarts_ = 0;
uint8_t message_[kMaxMessage];

TickType_t ticks(uint32_t ms) { return pdMS_TO_TICKS(ms); }

esp_err_t installAndStart() {
  twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
      static_cast<gpio_num_t>(config_.tx_gpio),
      static_cast<gpio_num_t>(config_.rx_gpio), TWAI_MODE_NORMAL);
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
  }
  return result;
}

// Last resort short of a reboot: uninstall and reinstall the driver, which
// resets the controller, its error counters, and both queues. Allowed when
// running, stopped, or bus-off.
void restartDriver() {
  twai_status_info_t status = {};
  twai_get_status_info(&status);
  ESP_LOGW(kTag,
           "restarting TWAI: state %d TEC %lu REC %lu queued %lu "
           "bus errors %lu",
           static_cast<int>(status.state),
           static_cast<unsigned long>(status.tx_error_counter),
           static_cast<unsigned long>(status.rx_error_counter),
           static_cast<unsigned long>(status.msgs_to_tx),
           static_cast<unsigned long>(status.bus_error_count));
  if (status.state == TWAI_STATE_RUNNING) {
    twai_stop();
  }
  if (started_ && twai_driver_uninstall() != ESP_OK) {
    ESP_LOGE(kTag, "cannot uninstall TWAI in state %d",
             static_cast<int>(status.state));
    return;
  }
  started_ = installAndStart() == ESP_OK;
  ++driver_restarts_;
  ESP_LOGW(kTag, "TWAI restart %s", started_ ? "ok" : "failed");
}

// Tracks consecutive bus errors; restarts the driver once they have lasted
// restart_after_ms, and again every restart_after_ms while they continue.
void noteBusError() {
  const TickType_t now = xTaskGetTickCount();
  if (!in_trouble_) {
    in_trouble_ = true;
    trouble_since_ = now;
    return;
  }
  if (now - trouble_since_ >= ticks(config_.restart_after_ms)) {
    restartDriver();
    trouble_since_ = xTaskGetTickCount();
  }
}

// Returns true when the controller can transmit. Bus-off is left to
// noteBusError(), which reinstalls the driver after restart_after_ms. The
// driver's own bus-off recovery is not used: it waits for both error
// counters to reach 0, and a receive error during recovery (REC 8 after a
// CAN wire was unplugged and replugged, 2026-11-08) leaves it in RECOVERING
// for good, a state the driver cannot be uninstalled from. Reinstalling
// resets the controller, counters included.
bool ensureRunning() {
  twai_status_info_t status = {};
  if (twai_get_status_info(&status) != ESP_OK) {
    return false;
  }
  switch (status.state) {
    case TWAI_STATE_RUNNING:
      return true;
    case TWAI_STATE_STOPPED:
      return twai_start() == ESP_OK;
    default:  // bus-off (or recovering, which this library never starts)
      return false;
  }
}

// Bytes before the ISO-TP control byte: the address behind the gateway.
size_t offset(Ecu ecu) { return ecu.behind_gateway ? 1 : 0; }

// Sends one frame on the request ID: the address (if any), then bytes, then
// 00 padding to 8 bytes.
bool sendFrame(Ecu ecu, const uint8_t* bytes, size_t count) {
  twai_message_t frame = {};
  frame.identifier = ecu.request_id;
  frame.data_length_code = 8;
  const size_t start = offset(ecu);
  frame.data[0] = ecu.address;  // overwritten by bytes without an address
  memcpy(&frame.data[start], bytes, count);
  return twai_transmit(&frame, ticks(config_.reply_timeout_ms)) == ESP_OK;
}

// Waits for the next frame from the ECU; other IDs, and frames for other
// addresses behind the gateway, are ignored.
bool receiveFrame(Ecu ecu, uint32_t timeout_ms, twai_message_t* frame) {
  const TickType_t deadline = xTaskGetTickCount() + ticks(timeout_ms);
  while (true) {
    const TickType_t now = xTaskGetTickCount();
    if (static_cast<int32_t>(deadline - now) <= 0) {
      return false;
    }
    if (twai_receive(frame, deadline - now) != ESP_OK) {
      return false;
    }
    if (frame->identifier != ecu.response_id || frame->extd || frame->rtr ||
        frame->data_length_code < offset(ecu) + 1) {
      continue;
    }
    if (ecu.behind_gateway && frame->data[0] != ecu.address) {
      continue;
    }
    return true;
  }
}

// Receives one ISO-TP message into message_. Sends flow control after a
// first frame. Behind the gateway every frame carries one byte less.
Status receiveMessage(Ecu ecu, uint32_t timeout_ms, size_t* length) {
  const size_t at = offset(ecu);  // index of the ISO-TP control byte
  const size_t single_max = 7 - at;
  twai_message_t frame = {};
  if (!receiveFrame(ecu, timeout_ms, &frame)) {
    return Status::kTimeout;
  }
  const uint8_t type = frame.data[at] >> 4;
  if (type == 0) {  // single frame
    const size_t size = frame.data[at] & 0x0F;
    if (size == 0 || size > single_max ||
        at + 1 + size > frame.data_length_code) {
      return Status::kBadReply;
    }
    memcpy(message_, &frame.data[at + 1], size);
    *length = size;
    return Status::kOk;
  }
  if (type != 1 || frame.data_length_code < 8) {
    return Status::kBadReply;
  }

  const size_t size = ((frame.data[at] & 0x0F) << 8) | frame.data[at + 1];
  const size_t first_chunk = 6 - at;
  if (size <= single_max) {
    return Status::kBadReply;
  }
  memcpy(message_, &frame.data[at + 2], first_chunk);
  size_t received = first_chunk;

  static const uint8_t kFlowControl[] = {0x30, 0x00, 0x00};
  if (!sendFrame(ecu, kFlowControl, sizeof(kFlowControl))) {
    return Status::kBusError;
  }

  uint8_t sequence = 1;
  while (received < size) {
    if (!receiveFrame(ecu, config_.reply_timeout_ms, &frame)) {
      return Status::kTimeout;
    }
    if (frame.data[at] != (0x20 | sequence)) {
      return Status::kBadReply;
    }
    const size_t room = single_max;  // bytes after the control byte
    const size_t chunk = size - received < room ? size - received : room;
    if (at + 1 + chunk > frame.data_length_code) {
      return Status::kBadReply;
    }
    memcpy(&message_[received], &frame.data[at + 1], chunk);
    received += chunk;
    sequence = (sequence + 1) & 0x0F;
  }
  *length = size;
  return Status::kOk;
}

// Sends a single-frame request and waits for its reply: a positive reply
// echoes the request after the service byte (7E 00, 50 03, 62 <DID>,
// 61 <local ID>); some older modules answer 10 xx with a bare 50. Replies to
// earlier requests and 7F <service> 78 (still working) are skipped.
Result requestOnce(Ecu ecu, const uint8_t* bytes, size_t count,
                   size_t* length) {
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
  if (!sendFrame(ecu, frame, count + 1)) {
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
    if (message_[0] == static_cast<uint8_t>(service + 0x40)) {
      if (*length >= count && memcmp(&message_[1], &bytes[1], count - 1) == 0) {
        return {Status::kOk, 0};
      }
      if (service == 0x10 && *length == 1) {  // bare 50
        return {Status::kOk, 0};
      }
    }
    // A reply to an earlier request: keep waiting for ours.
  }
}

// requestOnce, plus recovery: a driver that failed to start is installed
// again (after a failed restart), and lasting bus errors restart it.
Result request(Ecu ecu, const uint8_t* bytes, size_t count, size_t* length) {
  if (!configured_) {
    return {Status::kBusError, 0};
  }
  if (!started_) {
    noteBusError();
    if (!started_) {
      return {Status::kBusError, 0};
    }
  }
  const Result result = requestOnce(ecu, bytes, count, length);
  if (result.status == Status::kBusError) {
    noteBusError();
  } else {
    in_trouble_ = false;
  }
  return result;
}

}  // namespace

esp_err_t begin(const Config& config) {
  end();
  config_ = config;
  configured_ = true;
  in_trouble_ = false;
  const esp_err_t result = installAndStart();
  started_ = result == ESP_OK;
  return result;
}

void end() {
  configured_ = false;
  if (!started_) {
    return;
  }
  twai_stop();
  twai_driver_uninstall();
  started_ = false;
}

uint32_t driverRestarts() { return driver_restarts_; }

Result openSession(Ecu ecu, Session session) {
  size_t length = 0;
  static const uint8_t kTesterPresent[] = {0x3E, 0x00};
  Result result = request(ecu, kTesterPresent, sizeof(kTesterPresent), &length);
  if (result.status != Status::kOk && result.status != Status::kNegative) {
    return result;
  }
  if (session == Session::kTesterPresent) {
    return {Status::kOk, 0};
  }
  static const uint8_t kDefaultSession[] = {0x10, 0x01};
  result = request(ecu, kDefaultSession, sizeof(kDefaultSession), &length);
  if (!result.ok()) {
    return result;
  }
  static const uint8_t kExtendedSession[] = {0x10, 0x03};
  result = request(ecu, kExtendedSession, sizeof(kExtendedSession), &length);
  if (session == Session::kExtendedOptional &&
      result.status == Status::kNegative) {
    return {Status::kOk, 0};
  }
  return result;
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

Result readLocalId(Ecu ecu, uint8_t local_id, uint8_t* data, size_t capacity,
                   size_t* length) {
  const uint8_t read[] = {0x21, local_id};
  size_t size = 0;
  const Result result = request(ecu, read, sizeof(read), &size);
  if (!result.ok()) {
    return result;
  }
  if (size - 2 > capacity) {
    return {Status::kBadReply, 0};
  }
  *length = size - 2;
  memcpy(data, &message_[2], *length);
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
