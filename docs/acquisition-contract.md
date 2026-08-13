# Acquisition contract

The application consumes only reviewed profiles with a schema version and stable signal IDs. Loading an unknown schema/profile fails closed.

## Backend output

Each accepted sample contains:

```text
signal_id
physical_value or enumerated/raw value
unit
monotonic_timestamp
source ECU and acquisition group
quality: valid | invalid | stale | transport-error | unsupported
profile/schema revision
optional raw payload reference for diagnostics
```

Acquisition schedules transactions, validates ISO-TP/UDS and the response endpoint, decodes against the loaded profile, and publishes samples. It must not call UI code. Rendering consumes samples and must not send diagnostic traffic.

## Failure behavior

- Unknown response, malformed transport, timeout, cancellation, or controller error ends the active transaction and marks affected values stale/error.
- No request is retried in a burst; rate control waits for completion and backs off.
- Last values are never presented as current after their configured freshness deadline.
- Application shutdown cancels acquisition, closes the adapter deterministically, and does not leave a diagnostic keep-alive running.
- The loss of a single diagnostic response is not treated as proof of IG-OFF; transport failure and vehicle state remain distinct.
- Once shutdown is committed, the application stops all diagnostic requests before flushing storage and releasing the hardware power hold.

## Candidate components

- `profile`: validates and loads the curated XA50 JSON contract.
- `transport`: ESP32 TWAI, PCAN, SocketCAN/ISO-TP, or MCU bridge backend.
- `acquisition`: strict Hybrid Control session and `F301`/`F302` polling state machines.
- `store`: latest sample plus bounded history and health counters.
- `ui`: dashboard views independent of bus libraries.
- `fixtures/tests`: sanitized payloads that exercise layout, conversion, invalid/stale, and transport failures.
