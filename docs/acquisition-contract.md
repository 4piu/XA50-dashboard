# Acquisition contract

## Signal source

Signals come from the published list in
[`toyota-telemetry-XA50`](https://github.com/4piu/toyota-telemetry-XA50):
`signals.csv` for the definitions and `PROTOCOL.md` for how to read them. Each
row gives the ECU, its request and response IDs, the DID, the bit range, the
formula, the unit or value names, and whether the signal was verified (**Y**:
seen to change in recordings) or only seen constant (**N**).

The dashboard does not load `signals.csv` directly. It uses a profile, a
selected subset generated from one commit of the list:

- The profile records a schema version and the source commit of the list.
  Loading an unknown schema or a malformed profile fails closed.
- Each signal has a stable ID that survives regeneration. ECU request ID, DID,
  and bit range identify a row uniquely in the list and are the natural key.
- Signals marked **N** may be selected deliberately (for example, the Hybrid
  Control `Ready Signal`, only ever recorded in READY). They are confirmed in
  live tests before anything depends on them.
- The profile file format is not chosen yet.

## Backend output

Each accepted sample contains:

```text
signal_id
physical_value or enumerated/raw value
unit
monotonic_timestamp
source ECU and acquisition group (one DID read)
quality: valid | invalid | stale | transport-error | unsupported
profile schema version and source commit
optional raw payload reference for diagnostics
```

Acquisition schedules transactions, validates ISO-TP/UDS and the response endpoint, decodes against the loaded profile, and publishes samples. It must not call UI code. Rendering consumes samples and must not send diagnostic traffic.

## Diagnostic conversation

Follow `PROTOCOL.md` in the XA50 repository. In short:

- Classical CAN at 500 kbit/s, 11-bit IDs, 8-byte frames padded with `00`;
  the response ID is the request ID plus 8.
- Per ECU, open a session with `3E 00`, `10 01`, `10 03`, waiting for each
  reply; reopen it after a long pause or on `7F 22` with `22`, `7E`, or `7F`.
- Read with `22 <DID>`; answer a first frame with flow control
  `30 00 00`. Treat `7F 22 78` as "still working" and keep waiting.
- Signals that share a DID come from one read.
- One outstanding request per ECU, at least 100 ms between request starts to
  the same ECU. Different ECUs may be read in turn.
- The transmit allowlist is exactly these frames for the ECUs in the profile.
  Nothing else is ever sent.

## Failure behavior

- Unknown response, malformed transport, timeout, cancellation, or controller error ends the active transaction and marks affected values stale/error.
- No request is retried in a burst; rate control waits for completion and backs off.
- Last values are never presented as current after their configured freshness deadline.
- Application shutdown cancels acquisition, closes the adapter deterministically, and does not leave a diagnostic keep-alive running.
- The loss of a single diagnostic response is not treated as proof of IG-OFF; transport failure and vehicle state remain distinct.
- Once shutdown is committed, the application stops all diagnostic requests before flushing storage and releasing the hardware power hold.

## Candidate components

- `profile`: validates and loads the generated signal profile.
- `transport`: [`components/xa50_diag`](../components/xa50_diag/README.md) on the ESP32 TWAI: session setup, DID reads, and ISO-TP. Its API can only send the frames above.
- `acquisition`: the app's scheduler. It picks the DIDs, paces them per ECU, reopens sessions, and decodes with `bits()` and the formulas.
- `store`: latest sample plus bounded history and health counters.
- `ui`: dashboard views independent of bus libraries.
- `fixtures/tests`: sanitized payloads that exercise layout, conversion, invalid/stale, and transport failures.
