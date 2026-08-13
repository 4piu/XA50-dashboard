# XA50 dashboard

This repository reserves the application boundary for a future read-only secondary dash. Application development is intentionally deferred while the telemetry catalog and hardware transport are validated.

The dashboard will consume a versioned, curated signal/profile export from the [`70Y074-telemetry-XA50` validated data](https://github.com/4piu/70Y074-telemetry-XA50/tree/main/data/validated), never the unreviewed bulk candidate atlas. Reusable discovery and verification methods remain in [`70Y074-telemetry`](https://github.com/4piu/70Y074-telemetry).

## Initial boundaries

- Acquisition, decoding, sample storage, and rendering are separate modules.
- Every sample carries a monotonic timestamp, source, quality/validity, and evidence/profile version.
- A renderer displays stale/invalid/disconnected state rather than freezing the last plausible value.
- Transmit operations are byte-exact allowlisted and limited to the validated diagnostic read conversation.
- There is no vehicle control, coding, clearing, security, memory, or programming feature.
- The first target is a Linux AArch64 SBC; PCAN on Windows remains a validation backend, and MCP2515/SocketCAN or a narrow USB bridge are target candidates.

See [the acquisition contract](docs/acquisition-contract.md). No runtime/toolkit is selected yet.
