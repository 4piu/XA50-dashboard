# XA50 dashboard

This repository holds a read-only secondary dash for the XA50. The application, in [`src/dash`](src/dash/README.md), is being built step by step: acquisition, the store, and the generated profile run on the car; the designed interface is next. [`src/display-bringup`](src/display-bringup/README.md) is the hardware test fixture (display, touch, speaker, CAN). Shared code is in `components/`: [`xa50_diag`](components/xa50_diag/README.md) opens sessions and reads signals, `xa50_board` defines the board, and `lgfx` builds the pinned LovyanGFX.

The dashboard will consume a versioned profile generated from the published signal list in [`toyota-telemetry-XA50`](https://github.com/4piu/toyota-telemetry-XA50) (`signals.csv` and `PROTOCOL.md`); see [the acquisition contract](docs/acquisition-contract.md). How signals are found and verified is described in [`toyota-telemetry-tools`](https://github.com/4piu/toyota-telemetry-tools/blob/main/docs/how-it-works.md).

## Initial boundaries

- Acquisition, decoding, sample storage, and rendering are separate modules.
- Every sample carries a monotonic timestamp, source, quality/validity, and evidence/profile version.
- A renderer displays stale/invalid/disconnected state rather than freezing the last plausible value.
- Transmit operations are byte-exact allowlisted and limited to the validated diagnostic read conversation.
- There is no vehicle control, coding, clearing, security, memory, or programming feature.
- The current embedded candidate is an ESP32 display board using native TWAI and an external automotive CAN transceiver. The existing ESP32-3248S035C is a test fixture; a USB-C replacement remains to be selected and its pin allocation must be verified from the exact revision.
- PCAN on Windows remains the reference validation backend. Linux/SocketCAN and MCP2515 remain useful alternate backends rather than assumptions baked into the application.

See [the acquisition contract](docs/acquisition-contract.md), [controller and touch notes](docs/controller-and-touch.md), and [OBD power and shutdown design](docs/obd-power-and-shutdown.md). The runtime is ESP-IDF 5.5 with LovyanGFX on the ESP32 board.
