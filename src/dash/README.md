# Dashboard application

The XA50 secondary dash on the ESP32-3248S035C (ESP-IDF 5.5, LovyanGFX). It
reads the signals in [`profile/selection.csv`](../../profile/selection.csv)
over diagnostic requests and shows them.

Status: step 1 of the build. Acquisition, the store, and the generated profile
are in place; the screen is a plain table of every signal with its state, used
to measure the refresh rate on the car. The designed interface (the preview's
layout and font) comes next.

## Build and flash

```powershell
git submodule update --init --recursive

platformio run --project-dir .\src\dash
platformio run --project-dir .\src\dash --target upload --upload-port COM10
```

A cold build compiles ESP-IDF and LovyanGFX and takes several minutes. After
moving or renaming components, delete `src/dash/.pio/build` first; a stale
CMake cache keeps the old ones.

## Structure

| File | Role |
|---|---|
| `src/profile.generated.hpp` | The signals: modules, reads, bits, formulas. Generated; do not edit. |
| `src/profile_types.hpp` | Types of the generated profile. |
| `src/acquisition.cpp` | The task that owns the bus: sessions, reads, decoding, back-off. |
| `src/store.cpp` | Latest sample per signal (value, time, quality) and health counters. |
| `src/main.cpp` | Display, backlight, and the screen. |

Shared components live in the repository root `components/`: `xa50_diag`
(sessions and reads), `xa50_board` (pins, panel, touch), and `lgfx` (LovyanGFX
from the pinned submodule, ESP32 sources only).

## Profile

`profile/selection.csv` lists the signals the dash uses: request ID, gateway
address, read, and bits (which identify one row of the published
`signals.csv`), the read group, and the freshness deadline. Regenerate the
header after changing it or after the published list changes:

```powershell
python tools/gen-profile.py ..\toyota-telemetry-XA50
```

The generator takes formulas, units, value names, and the verified flag from
`signals.csv` and each module's session steps from `signals/<module>.md`, and
records the list's commit. It refuses a list with uncommitted changes and
formulas that are not linear in `raw`.

The TPMS reads (`21 30`, `21 16`, `21 36`) are raw in the published list; the
dash's pressure formula and wheel positions are still being worked out.

## Acquisition

- One task on core 1 owns TWAI (TX GPIO21, RX GPIO22). Each cycle reads every
  fast read, then one slow read in turn. One request is in flight at a time
  and there is no fixed gap.
- Busy replies (`7F xx 21`) hold that module back for 50 ms. A timeout, or a
  failed session, marks the module's signals as transport errors and backs it
  off for 1, 2, 4, then 8 s. A lost session (`7F 22 22/7E/7F`) is reopened
  before the next read. Replies time out after 250 ms.
- Bus errors are recovered by `xa50_diag`, which reinstalls the TWAI driver;
  if they last 10 s, the ESP32 restarts.
- Measured on the car (2026-11-15): about 129 reads/s, a fast cycle of about
  100 ms (every fast signal about 10 times a second), no timeouts or busy
  replies over 4000 reads.

## Screen and console

Each signal shows its value in a colour for its state: white valid, grey stale
(older than its deadline), red transport error, yellow malformed reply, cyan
refused, dark grey never read. The top lines show reads per second, the cycle
time, timeouts, busy replies, and driver restarts. The backlight follows the
meter rheostat.

The console (115200 baud) prints a health line every 5 s:

```text
S,<ms>,reads_s=129,cycle_ms=100,ok=..,failed=..,timeouts=..,busy=..,restarts=..,bus=ok
```

Press `l` to toggle a CSV log of every cycle: an `H,ms,cycle_ms,<signal ids>`
header, then `D,<ms>,<cycle ms>,<values>` with empty fields for values that are
not currently valid. Logging costs about 3% of the read rate.
