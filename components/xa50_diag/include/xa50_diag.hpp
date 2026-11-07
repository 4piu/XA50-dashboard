#pragma once

// Diagnostic communication with XA50 ECUs over the ESP32 TWAI controller:
// open a session and read DIDs, as described in PROTOCOL.md of
// toyota-telemetry-XA50. Replies are returned as raw data bytes; decoding a
// signal's formula belongs to the application.
//
// The only frames this library sends are 3E 00, 10 01, 10 03, 22 <DID>, and
// ISO-TP flow control. Calls block; use them from one task that owns the bus.

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

namespace xa50_diag {

struct Ecu {
  uint16_t request_id;
  uint16_t response_id;
};

// The response ID is always the request ID plus 8.
constexpr Ecu ecu(uint16_t request_id) {
  return {request_id, static_cast<uint16_t>(request_id + 8)};
}

enum class Status : uint8_t {
  kOk,
  kTimeout,      // no (complete) reply in time
  kNegative,     // 7F <service> <code>; see Result::code
  kBadReply,     // malformed ISO-TP, wrong service/DID, or too long
  kBusError,     // transmit failed; the controller recovers on later calls
};

struct Result {
  Status status;
  uint8_t code;  // negative response code when status is kNegative
  bool ok() const { return status == Status::kOk; }
};

struct Config {
  int tx_gpio;
  int rx_gpio;
  uint32_t reply_timeout_ms = 1000;     // per reply and per ISO-TP frame
  uint32_t pending_timeout_ms = 10000;  // after 7F xx 78 (still working)
};

// Installs and starts TWAI at 500 kbit/s in normal mode.
esp_err_t begin(const Config& config);
void end();

// 3E 00 (a negative reply is accepted), then 10 01 and 10 03. Repeat after a
// long pause or when reads return code 0x22, 0x7E, or 0x7F.
Result openSession(Ecu ecu);

// 22 <DID>. On success, copies the reply data (everything after 62 <DID>)
// into data and sets *length. Data longer than capacity is kBadReply.
Result readDid(Ecu ecu, uint16_t did, uint8_t* data, size_t capacity,
               size_t* length);

// Bits first..last of data, numbered from 0 at the most significant bit of
// data[0], as one unsigned big-endian number (at most 32 bits). Bits beyond
// the data read as 0.
uint32_t bits(const uint8_t* data, size_t length, int first, int last);

// Two's-complement value of raw over the given bit width.
int32_t toSigned(uint32_t raw, int width);

const char* statusName(Status status);

}  // namespace xa50_diag
