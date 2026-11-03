# XA50 dashboard

This repository reserves the application boundary for a future read-only secondary dash. Application development is intentionally deferred while the telemetry catalog and hardware transport are validated.

The dashboard will consume a versioned, curated signal/profile export from the [`70Y074-telemetry-XA50` exported results](https://github.com/4piu/70Y074-telemetry-XA50/tree/main/result), never the unreviewed bulk candidate atlas. Reusable discovery and verification methods are documented in [`70Y074-telemetry-tools`](https://github.com/4piu/70Y074-telemetry-tools/tree/main/docs/method).

## Initial boundaries

- Acquisition, decoding, sample storage, and rendering are separate modules.
- Every sample carries a monotonic timestamp, source, quality/validity, and evidence/profile version.
- A renderer displays stale/invalid/disconnected state rather than freezing the last plausible value.
- Transmit operations are byte-exact allowlisted and limited to the validated diagnostic read conversation.
- There is no vehicle control, coding, clearing, security, memory, or programming feature.
- The current embedded candidate is an ESP32 display board using native TWAI and an external automotive CAN transceiver. The existing ESP32-3248S035C is a test fixture; a USB-C replacement remains to be selected and its pin allocation must be verified from the exact revision.
- PCAN on Windows remains the reference validation backend. Linux/SocketCAN and MCP2515 remain useful alternate backends rather than assumptions baked into the application.

See [the acquisition contract](docs/acquisition-contract.md), [controller and touch notes](docs/controller-and-touch.md), and [OBD power and shutdown design](docs/obd-power-and-shutdown.md). No runtime/toolkit is selected yet.
