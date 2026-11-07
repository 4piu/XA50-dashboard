# xa50_diag

ESP-IDF component that sets up diagnostic communication with XA50 ECUs and
reads DIDs over the ESP32 TWAI controller, following `PROTOCOL.md` in
[`toyota-telemetry-XA50`](https://github.com/4piu/toyota-telemetry-XA50).
It returns raw reply data. Choosing signals, pacing reads, and applying
formulas belong to the application.

```cpp
#include "xa50_diag.hpp"

xa50_diag::Config config = {};
config.tx_gpio = 22;
config.rx_gpio = 21;
xa50_diag::begin(config);                        // TWAI 500 kbit/s, normal mode

constexpr auto hybrid = xa50_diag::ecu(0x7D2);   // replies on 0x7DA
xa50_diag::openSession(hybrid);                  // 3E 00, 10 01, 10 03

uint8_t data[64];
size_t length = 0;
auto result = xa50_diag::readDid(hybrid, 0x1F9A, data, sizeof(data), &length);
if (result.ok()) {
  // signals.csv: bits 16..31, raw * 0.015625 V
  float volts = xa50_diag::bits(data, length, 16, 31) * 0.015625f;
}
```

## Behavior

- Sends only `3E 00`, `10 01`, `10 03`, `22 <DID>`, and ISO-TP flow control
  `30 00 00`. There is no call for sending any other frame.
- Calls block. Use them from one task that owns the bus, which also gives one
  outstanding request at a time.
- Handles single-frame and multi-frame replies (up to 4095 bytes) and keeps
  waiting after `7F <service> 78`, up to `pending_timeout_ms` (10 s).
- Each reply, and each consecutive frame, must arrive within
  `reply_timeout_ms` (1 s). A positive reply must echo the request (`7E 00`,
  `50 03`, `62 <DID>`); replies to earlier requests are skipped.
- While nothing acknowledges (bus unplugged), the controller keeps resending
  the current request. Each new request first clears unsent ones, so after
  reconnection replies match again within one request and values are fresh.
- Results: `ok`, `timeout`, `negative` (with the code), `bad reply`, or
  `bus error`. After bus-off the controller recovers on later calls.
- `openSession` accepts a negative reply to `3E 00`, as the protocol allows.

## Left to the application

- Pacing: at least 100 ms between the starts of two requests to one ECU.
- Reopening the session after a long pause, or when a read returns code
  `0x22`, `0x7E`, or `0x7F`.
- Decoding: `bits(data, length, a, b)` returns the protocol's bits `a..b` as
  an unsigned number, and `toSigned(raw, width)` converts it for `signed(raw)`
  formulas. Units, value names, and formulas come from `signals.csv`.

## Bench test

`src/display-bringup` builds with `DIAG_DIAGNOSTIC=1` by default. It reads
seven Hybrid Control DIDs that can be changed while parked, one every 125 ms
(a tap, or `r` on the serial console, starts and stops it). On the bench, `tools/fake-ecu.py` plays the ECU through a CANable
with slcan firmware. Its values are invented.
