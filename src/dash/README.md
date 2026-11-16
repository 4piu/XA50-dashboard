# Dashboard application

The XA50 secondary dash on the ESP32-3248S035C (ESP-IDF 5.5, LovyanGFX). It
reads the signals in [`profile/selection.csv`](../../profile/selection.csv)
over diagnostic requests and shows them.

Status: step 2 of the build. Acquisition, the store, and the generated profile
run on the car; the screen draws the designed layout (the 480x320 preview) with
placeholder scales where the drive has not given them yet. A demo mode plays
the preview's scenarios for bench checks.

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
| `src/view.cpp` | Store to view model: display values, bar fractions, validity, link state. Holds the scales. |
| `src/ui.cpp` | Draws the view model; knows nothing of signals or the bus. |
| `src/demo.cpp` | Made-up samples for the bench (the preview's scenarios and a sweep). |
| `src/logger.cpp` | Drive logs on the microSD card. |
| `src/lights.cpp` | Backlight and the RGB status LED, dimmed with the rheostat. |
| `src/main.cpp` | Display, the frame loop, and console keys. |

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
dash applies its own pressure formula and position mapping (see Screen).

## Acquisition

- One task on core 1 owns TWAI (TX GPIO21, RX GPIO22). Each cycle reads every
  fast read, then one slow read in turn. One request is in flight at a time
  and there is no fixed gap.
- Busy replies (`7F xx 21`) hold that module back for 50 ms. A timeout, or a
  failed session, marks the module's signals as transport errors and backs it
  off for 1, 2, 4, then 8 s. A lost session (`7F 22 22/7E/7F`) is reopened
  before the next read. Replies time out after 250 ms.
- The car counts as on while Hybrid Control (0x7D2) answers and its READY
  flag (`22 10 76` bit 15, unverified) is not 0; without a readable flag,
  answering alone counts. Otherwise (console `acq: car off`) only the READY
  flag is read, every 2 s for the first minute and then every 30 s, and
  every other module is left alone: with the cutoff now a 12.2 V failsafe,
  the dash stays powered after car-off until the switch is turned off, and
  the parked car's network should be left to sleep. A start is noticed
  within 30 s at worst. In the
  power-off test (2026-11-15) the brake module kept answering for minutes
  while it was polled, and Hybrid Control for about 6 s after READY off.
- Bus errors are recovered by `xa50_diag`, which reinstalls the TWAI driver;
  if they last 10 s, the ESP32 restarts.
- Also read for the regen/friction split (drive analysis, not drawn yet):
  the brake module's regen request and operation (`22 10 54`/`55`, Nm,
  probably at the wheels), regenerative cooperation (`22 10 2D` bit 78),
  vehicle speed (`22 10 23`), vehicle acceleration (`22 15 EC`), and master
  cylinder control torque (`22 10 67`, possibly the total braking demand).
  With these, 17 fast reads: about 138 reads/s, a cycle of about 130 ms.
- Measured on the car (2026-11-15): about 129 reads/s, a fast cycle of about
  100 ms (every fast signal about 10 times a second), no timeouts or busy
  replies over 4000 reads. With the VSC/ABS read (13 fast reads): about 124
  reads/s, a cycle of about 105 ms.

## Screen

The preview's layout: RPM bar along the top; oil pressure, engine RPM, and
injection mode; MG1, MG2, and MGR (rear motor) rows (RPM, a split bar,
torque); pedal bars at the edges (fill = what the car does: regen green and
friction orange for the brake, driving force orange for the accelerator;
magenta tick = the driver's pedal); wheels like the brake bar (the axle's
regen green from the bottom, friction pressure orange above) with VSC/ABS;
tire pressures; steering along the bottom.

Palette: green = energy recovered, blue = battery power used, orange = force
at the wheels (friction braking, driving force), white = readings (text, RPM,
steering), magenta = the driver's input, yellow/red = VSC/ABS.

- Motor bars: the left half is |RPM| and grows left from the centre towards
  the RPM number, the right half is |torque| and grows right towards the
  torque number; the numbers carry the signs. Both halves take the colour of
  the power direction (torque x speed): green generating (regen braking for
  MG2/MGR, engine-driven charging for MG1), blue consuming battery power,
  grey under 0.5 kW. RPM full scale is a placeholder (15,000) until the drive.
- A value that is not current (never read, stale, or an error) shows `--` and
  its bar empties; the last value is never shown as current. With no current
  fast signal the RPM shows `NO DATA`; while the controller cannot send it
  shows `BUS ERROR`.
- Scales are in `view.hpp`. Measured: RPM 6000 (red from 5700), pedal 58 mm,
  friction 9 MPa (pedal floored at a stop), steering +/-500 deg. Placeholders until the drive: regen
  200 Nm, driving force 6 kN, MG1 100 Nm. Tire pressure: `psi = raw / 4 - 7`
  (1.72 kPa per count), which matches the car's cluster at 9 of 10 readings
  and a published formula; position codes 1 FL and 2 FR confirmed by
  topping up each tyre, 3 RL and 4 RR likely; raw 0 (no sensor heard yet
  after startup) and 255 show `--`.
- VSC and ABS come from the brake module's per-wheel control status
  (`22 10 2D`, bits 40-47; TRC control, bit 29, is read too). They are
  unverified: they read 0 so far and are to be confirmed in a safe place.
- The steering angle is positive to the left; the bar fills toward the turn.
- Rendering: every widget that changes has its own sprite (about 150 KB in
  all; 114 KB heap left) and is redrawn only when its pixels or text change.
  Fonts are LovyanGFX's built-in FreeSansBold (1-bit; equal-width digits).
  Measured: under 1 ms of drawing per frame live (parked), 13.5 ms with every value
  moving (demo sweep), at about 30 frames/s; the read rate is unaffected.
- The backlight follows the meter rheostat on a perceptual curve: the knob
  sets perceived lightness, converted to light output with CIE L*, so equal
  knob steps look like equal brightness steps. 0 % is the dimmest readable
  level (`kMinLightness`, L* 10, about 1.1 % light; to tune at night), never
  off. PWM is 11-bit at 25 kHz; changes fade over about 250 ms. At boot the
  screen starts dim and goes to full if no rheostat value comes in 3 s.
- The RGB LED (through the case, later with a light rod) is a status light,
  dimmed with the backlight: a green blink at boot, then off while all is
  well; amber while no module answers, red while the controller cannot
  send, blue in demo mode.

## Console

115200 baud. Keys: `d` demo on/off (acquisition pauses; the store is cleared
both ways), `n` next demo scenario, `l` CSV log, `f` list the SD log files
with their size and last line (a synced car-off ends with `E,<ms>,car off`). Every 5 s it prints the
acquisition and drawing health:

```text
S,<ms>,reads_s=129,cycle_ms=100,ok=..,failed=..,timeouts=..,busy=..,restarts=..,bus=ok,car=on,sd=ok,sd_dropped=0
U,<ms>,frames=157,draw_ms_avg=0.7,draw_ms_total=114
```

## SD card log

With a FAT32 microSD card in the slot (SPI3: CS 5, MOSI 23, MISO 19, SCK 18;
confirmed with a 32 GB card), the dash logs every cycle that has data, for
offline analysis:

- Files `logs/SSSSS-PP.CSV`: one session number per power-on (the next after
  the highest on the card), a new part every 30 min or 32 MB. Each file
  starts with a `#` line (schema, profile commit, session, part) and the `H`
  header, then the same `D` and `S` lines as the console, and `E,<ms>,car
  off` when the car goes off, written just before the car-off sync: a file
  that holds it was synced before the power went. Times are ms since boot;
  there is no clock. `tools/check-logs.py` checks a copied `logs` folder.
- A file opens while the car is on (Hybrid Control answering) and closes 10 s
  after it goes off. It is synced every 2 s, and at once when the car goes
  off (console: `log: data stopped, file synced`), because
  the cutoff (13 V off) removes power seconds after car-off: the file is then
  consistent even though it is still open.
- The card is FAT32 (FatFs), which has no journal. A power cut while
  logging loses at most the last 2 s; space written since the last sync can
  be left as lost clusters (harmless; a PC disk check frees it). A cut
  during the brief metadata write of a sync could damage the filesystem,
  which is unlikely; cheap cards can also corrupt themselves on power loss,
  so use a high-endurance (dashcam) card. A partial last line is skipped by
  readers.
- When free space falls under 10 % of the card, the oldest files go. The
  card is never formatted.
- Lines go through a 16 KB buffer to a low-priority task; a slow card drops
  lines (counted as `sd_dropped` in the `S` line) instead of slowing reads
  or drawing. Without a card it retries every 10 s, so a card can be
  inserted while running.
- About 3 KB/s while driving, roughly 10 MB an hour. Measured parked: no
  dropped lines; about 122-125 reads/s with logging (formatting each line
  costs a few percent, as the console log does).

## Console log

`l` toggles a CSV log of every cycle: an `H,ms,cycle_ms,<signal ids>`
header, then `D,<ms>,<cycle ms>,<values>` with empty fields for values that are
not currently valid. Logging costs about 3% of the read rate.
