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
- The profile is a C++ header, `src/dash/src/profile.generated.hpp`, generated
  by `tools/gen-profile.py` from `profile/selection.csv` (which signals, their
  read group, and freshness deadline) and one commit of the list. The
  generator refuses uncommitted list changes, unknown rows, and non-linear
  formulas, so a malformed profile fails the build.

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
- Per module, open the session its file in `signals/` gives (`3E 00`, then
  `10 01` and `10 03` where listed, some refusals allowed), waiting for each
  reply; reopen it on `7F 22` with `22`, `7E`, or `7F`.
- Read with `22 <DID>`, or `21 <LL>` on older modules; answer a first frame
  with flow control `30 00 00`. Treat `7F xx 78` as "still working" and keep
  waiting. Modules behind the gateway (0x750/0x758) carry their address byte
  at the start of every frame.
- Signals that share a read come from one request.
- One request in flight at a time and no fixed gap (user decision, tested on
  the car at about 130 reads/s without busy replies). A busy reply
  (`7F xx 21`) or a timeout backs off the module that gave it.
- The transmit allowlist is exactly these frames for the modules in the
  profile. Nothing else is ever sent.

## Failure behavior

- Unknown response, malformed transport, timeout, cancellation, or controller error ends the active transaction and marks affected values stale/error.
- No request is retried in a burst; rate control waits for completion and backs off.
- Last values are never presented as current after their configured freshness deadline.
- Application shutdown cancels acquisition, closes the adapter deterministically, and does not leave a diagnostic keep-alive running.
- The loss of a single diagnostic response is not treated as proof of IG-OFF; transport failure and vehicle state remain distinct.
- Once shutdown is committed, the application stops all diagnostic requests before flushing storage and releasing the hardware power hold.

## Components

- `profile`: the generated header and `profile_types.hpp` in
  [`src/dash`](../src/dash/README.md).
- `transport`: [`components/xa50_diag`](../components/xa50_diag/README.md) on the ESP32 TWAI: session setup, DID and local ID reads, and ISO-TP. Its API can only send the frames above.
- `acquisition`: `src/dash/src/acquisition.cpp`, the task that owns the bus. It runs the fast reads every cycle and one slow read in turn, reopens sessions, backs off, and decodes with `bits()` and the formulas.
- `store`: `src/dash/src/store.cpp`, the latest sample per signal and health counters (no history yet).
- `view`: `src/dash/src/view.cpp` turns the store into a view model (display values, bar fractions, validity, link state).
- `ui`: `src/dash/src/ui.cpp` draws the view model only; it never reads the store or the bus.
- `fixtures/tests`: `src/dash/src/demo.cpp` plays the preview's scenarios into the store (bench). Not written yet: sanitized payloads for conversion, invalid/stale, and transport failures.
