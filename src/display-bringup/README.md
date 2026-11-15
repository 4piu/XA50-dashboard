# ESP32-3248S035C display bring-up

This firmware is a minimal diagnostic for the existing Sunton-style
ESP32-3248S035C development fixture. It intentionally excludes LVGL, CAN, SD,
Wi-Fi, and Bluetooth. Separate build profiles exercise either the LCD or its
GT911 capacitive touch controller without adding an application framework.

The active default is native ESP-IDF 5.5. The same fixture source still builds
under Arduino-ESP32 2.0.17 in rollback profiles so framework behavior can be
compared without changing the board configuration or diagnostic logic.

The staged diagnostic currently uses:

- ST7796 at 480x320 landscape (rotation 3: SD slot, CN1, and P1 on the
  bottom edge), colour inversion off;
- 80 MHz SPI on the accepted development fixture, after clean 24 and 40 MHz
  baselines;
- selectable synchronous or asynchronous DMA LovyanGFX writes;
- full-screen solid fills followed by a moving-bar test whose old/new union is
  composed in RAM and sent as one LCD pixel window.

The fixture's front RGB LED is also initialized as active-low PWM on GPIO
4/16/17 for red/green/blue. The public driver accepts conventional intensities
(`0` off, `255` maximum) and starts dark; it does not delay the display test.

## Backlight and light sensor

The backlight on GPIO27 dims smoothly with LEDC PWM (user, 2026-11-07). It
runs at 25 kHz on its own timer: at 5 kHz the 8002A picked it up as a loud
whine. The diagnostic screen has a slider for it.

The front photoresistor R21 is on GPIO34 (ADC1 channel 6), read at 0 dB
attenuation (about 0-1 V). Covered it reads 4095, dim light varies, and
daylight reads near 0, so it suits night dimming but cannot tell bright
light levels apart. The diagnostic screen shows it at the bottom left.

## Speaker

The fixture's 8002A amplifier is fed from GPIO26, which is DAC channel 1.
The native ESP-IDF build drives it with the DAC's hardware cosine generator:
a short two-note chirp at boot and a 60 ms beep on each new touch, both at
-18 dB. The generator has only four volume steps (0, -6, -12, -18 dB). Even
-18 dB is clearly audible with the attached speaker, and 0 dB is very loud.
Finer volume control or sounds with an envelope need DMA sample playback
(DAC continuous mode). GPIO25, DAC channel 0, is the touch reset and is never
used for audio. Between tones the DAC is off and GPIO26 is left
high-impedance. That is the quietest idle (user, by ear, 2026-11-07): a DAC
held at mid-scale gave a high-pitched tone, and GPIO26 driven low gave
popping at about 10 Hz. The 8002A's shutdown pin is tied to GND, so the amp
is always on and some hiss remains. The Arduino rollback builds have no
speaker support.

Verified on the fixture (2026-11-06): sines at all four volume steps and at
500 Hz to 4 kHz were audible, along with an LEDC square wave that is no longer
built.

## Diagnostic library test

The default native build (`DIAG_DIAGNOSTIC=1` in `src/CMakeLists.txt`) runs
the [`xa50_diag`](../../components/xa50_diag/README.md) library against the
dashboard's candidate signals (2026-11-08). Tire position (`21 36`: sensor IDs 1-4 report wheel codes 3 4 1 2, ID 5 empty) was read in an earlier pass and left out to fit the screen. The POLL/STOP button, or `r` on
the serial console, starts or stops polling. Each module's session opens on
its first read and reopens after `7F xx 22/7E/7F`. Requests go one at a time,
20 ms apart; busy replies and timeouts show in the serial log. Each read prints
its raw bytes. The screen shows decoded values where `signals.csv` gives a
formula, and raw numbers for the older modules, whose formulas are still to
establish.

| Module | Read | Signal | Change it by |
| --- | --- | --- | --- |
| Brake/EPB `0x7B0` | `22 1004` | Master Cylinder Sensor 1 (MPa) | brake pedal |
| Hybrid `0x7D2` | `22 1067` | Master Cylinder Control Torque (Nm) | brake pedal |
| Hybrid `0x7D2` | `22 1069` | Front regen request / execution (Nm) | braking while moving |
| Hybrid `0x7D2` | `22 106A` | Rear regen request / execution (Nm) | braking while moving |
| Brake/EPB `0x7B0` | `22 1022` | Target oil pressure FR FL RR RL (MPa) | brake pedal |
| TPMS `0x750` + `0x2A` | `21 30` | Pressure, sensor ID 1-5 (raw) | compare with the cluster |
| Combination Meter `0x7C0` | `22 1024` | Rheostat value (%) | the dimmer knob |
| TPMS `0x750` + `0x2A` | `21 16` | Tire temperature, sensor ID 1-5 (raw) | driving |
| Hybrid `0x7D2` | `22 15EC` | Output Driving Force (kN, bits 32..39) | accelerating, braking |

Tapping the title row, or `s` on the serial console, switches to the second
set, the rest of the dashboard's signals: Engine `1F0C` speed, `1074` oil
pressure, `101F` injection mode; Motor Generator `120D` MG1 and `120C` MG2
(rpm and torque); Rear Motor Generator `1226`; Hybrid `1060` accelerator;
Brake/EPB `100D` steering angle and `104C` brake pedal stroke. The pedal stroke
rests at 0 mm. It shows the driver's input alone: `1004` and `1022` also rose
with nobody on the pedal, as the car applied the brakes itself around engine
start.

The earlier version of this test (Hybrid Control only, one DID per 125 ms)
was verified on the bench against `tools/fake-ecu.py` on 2026-11-07:
- session, single-frame and multi-frame reads;
- `78` and negative replies;
- session reopen and timeout;
- a vehicle test.

The fake ECU plays only `0x7D2`, so this version's gateway and `21 LL` reads
can only be checked on the car.

## CAN diagnostic (bench only)

Set `CAN_DIAGNOSTIC=1` and `DIAG_DIAGNOSTIC=0` to build the raw link test
instead. That build runs a 500 kbit/s CAN link test on TWAI with TX
GPIO21 and RX GPIO22 (the case wiring: GPIO21 to the transceiver's CTX/D,
GPIO22 to CRX/R), both on connector CN1 next to 3V3 and GND, which power a
3.3 V transceiver such as an SN65HVD230 (VP230). In this build the touch
screen shows the CAN status instead of finger markers, and each tap (or `m`
on the serial console) cycles through three modes:

| Mode | Transmits | Purpose |
| --- | --- | --- |
| Listen-only (boot default) | Never; does not acknowledge | Logs any frames seen |
| Self-test | 5 frames/s, no acknowledgement needed, read back | Checks TX/RX wiring and the transceiver without another node |
| Normal | 5 frames/s, a second node must acknowledge | Two-node test with PCAN; logs frames from the other node |

Test frames are ID `0x321`, data `58 41 35 30` (`XA50`) plus a 32-bit
sequence number, and are sent single-shot, with no automatic retransmission.
They are not part of the vehicle protocol. **Never run self-test or normal
mode on the vehicle.** The serial console reports counters once a second; the
LED is green while the test passes and red while it fails.

For a lone bench test, keep the transceiver module's 120 ohm resistor fitted.
Do not short CANH to CANL, because that holds the bus recessive. Remove the
resistor before connecting to the OBD port.

Verified on the fixture (2026-11-06) with a VP230 module, its 120 ohm
resistor, and nothing else on the bus. Self-test read back 19 of 19 frames
with no bus errors (TEC and REC 0). Normal mode failed every frame with an
acknowledgement error, as expected without a second node.

Two-node test, same day: a CANable (slcan firmware) joined the bench bus with
its own terminator on, giving one 120 ohm resistor at each end, and a common
ground. In normal mode the CANable acknowledged and received 29 of 29 ESP32
frames in sequence. The ESP32 received 3 of 3 CANable frames (ID `0x123`)
with correct data. There were no bus errors, and TEC and REC stayed at 0.

## Touch diagnostic

The default `esp32-3248s035c-idf-touch` environment runs a polled GT911
diagnostic; `esp32-3248s035c-touch` provides the Arduino parity build. The
verified fixture wiring is I2C1 SDA GPIO33, SCL GPIO32, reset GPIO25, address
`0x5D`, at 400 kHz. No interrupt pin is configured, because this PCB revision
ties the GT911 INT pin to ground instead of routing it to GPIO21. This forces
register polling and keeps the driver off GPIO21, which is free and reserved
for CAN TX.

The live controller identified itself as product `911`, firmware `0x1060`,
configured for 320x480. With the LCD rotated to 480x320 landscape, LovyanGFX
returned transformed coordinates in that logical range. Press and release
transitions worked correctly, and the full five-point multitouch test passed.
The diagnostic allocates and displays all five GT911 contacts.

Polling adapts between 40 ms while idle (25 Hz) and 12 ms while a contact is
active or within a 150 ms release tail (about 83 Hz). An idle measurement
produced 126 polls in five seconds. Each contact is shown as a colored
crosshair and rate-limited coordinate records are written to the 115200-baud
serial console. Touch polling runs from the nonblocking main loop; it does not
busy-wait or require an interrupt.

This isolates the panel and basic SPI path from multi-window update artifacts,
dirty-region invalidation, and DMA-buffer lifetime errors.

At startup, the firmware also samples the ST7796 `Get Scanline` command for
500 ms and reports the observed range over serial. This readback probe is
finished before the visual tests begin and therefore does not affect their
timing. If it is reliable, later firmware can synchronize dirty-region writes
without requiring a routed TE pin.

On the current ESP32-3248S035C fixture, all 50 samples returned zero. Treat
scanline readback as unavailable unless a different board revision proves
otherwise; merely having `getScanLine()` in the graphics API does not establish
that the panel's readback path works.

## Observed result

The tested fixture produced clean solid fills at both clock rates. At 24 MHz,
separate erase/draw windows caused conspicuous tearing; composing the old/new
union into one window improved it, but some tearing and apparent lag remained.
Keeping that one-window update and raising SPI to 40 MHz made motion much
smoother, with no residue observed.

The same complete sequence was then visually clean at 80 MHz: all solid fills
and all three animation geometries ran without specks, corrupt lines, color
errors, or persistent residue. This makes 80 MHz DMA the working default for
this development fixture. The 40 MHz configurations remain diagnostic
fallbacks and the result must be revalidated on a different board revision or
the intended USB-C controller.

DMA was then enabled with a static, 4-byte-aligned internal-RAM buffer. An
outer display transaction lets `pushImageDMA()` return before transfer
completion; the transaction is released as soon as `dmaBusy()` clears, and
`waitDMA()` runs before any buffer reuse. A 20-second run completed 1,246
frames at 62.3 fps without reset or logged error. Average CPU submission time
was 23 us (223 us maximum), versus approximately 2.3 ms of physical transfer
time. DMA therefore releases CPU time but does not shorten the LCD's scanout
tear window. Keep bounded one-window updates with either variant.

A second DMA comparison ran three geometries at the same 40 MHz and nominal
62.5 fps:

| Phase | Mean pixels/window | Estimated RGB565 wire time | Observed rate |
| --- | ---: | ---: | ---: |
| Tall moving block | 5,777 | 2,310 us | 62.3 fps |
| Fast bar, changed edge only | 518 | 207 us | 62.2 fps |
| Pie gauge, changed-sector bounds | 1,949 | 779 us | 62.2 fps |

The fast bar travels 12 pixels per frame yet transmits only the newly changed
12x44 strip. This is approximately one-eleventh of the moving block's pixel
traffic. The pie test illustrates that the transmitted bounding rectangle can
contain unchanged pixels: optimize window geometry, not only the conceptual
count of changed pixels.

## Prerequisite factory backup

Before the first upload, make an ignored 4 MiB backup from address zero. The
backup is intentionally not committed because it is proprietary vendor
firmware and contains device-specific data.

```powershell
New-Item -ItemType Directory -Force `
  .\scratch\hardware\esp32-3248s035c\factory-backup | Out-Null

uvx --from esptool esptool --port COM6 --baud 460800 read-flash `
  0x0 0x400000 `
  .\scratch\hardware\esp32-3248s035c\factory-backup\factory-4MiB.bin

Get-FileHash -Algorithm SHA256 `
  .\scratch\hardware\esp32-3248s035c\factory-backup\factory-4MiB.bin
```

Record the hash privately. Do not copy another board's factory image into this
board.

To restore this board's captured image later, return it to loader mode and use:

```powershell
uvx --from esptool esptool --port COM6 --baud 460800 write-flash `
  0x0 `
  .\scratch\hardware\esp32-3248s035c\factory-backup\factory-4MiB.bin
```

## Build and upload

Replace `COM6` if Windows assigned a different port:

```powershell
uv tool install --python 3.13 --with pip platformio

git submodule update --init --recursive

platformio run `
  --project-dir .\src\display-bringup `
  --environment esp32-3248s035c-idf-touch

platformio run `
  --project-dir .\src\display-bringup `
  --environment esp32-3248s035c-idf-touch `
  --target upload --upload-port COM6

platformio device monitor `
  --port COM6 --baud 115200
```

PlatformIO installs uploader dependencies with `pip`; a disposable `uvx`
environment may not provide it. The persistent `uv tool` installation above
does. If `platformio.exe` is already on `PATH`, use `platformio` instead of
the expanded executable path. On a non-Windows host, use the executable path
reported by `uv tool dir`.

Five environments are intentionally retained during migration:

- `esp32-3248s035c-idf-touch` is the native ESP-IDF 5.5 default with 80 MHz
  display DMA and polled touch;
- `esp32-3248s035c` is the Arduino 40 MHz synchronous rollback reference;
- `esp32-3248s035c-dma` is the Arduino 80 MHz DMA display stress profile;
- `esp32-3248s035c-dma-40mhz` is the Arduino 40 MHz DMA fallback;
- `esp32-3248s035c-touch` is the Arduino 80 MHz touch parity profile.

LovyanGFX 1.2.26 is pinned as a Git submodule in the repository root
`components/LovyanGFX`, shared with the dashboard. Both projects build it
through `components/lgfx`, which compiles only its ESP32 sources: LovyanGFX's
own CMake also compiles every other platform's files, and their repeated file
names collide in PlatformIO's object naming for components outside the project
folder. The board definition (pins, panel, touch) is shared too, in
`components/xa50_board`. A fresh clone must initialize submodules before
building. `sdkconfig.defaults` and `partitions.csv` are tracked; the
generated environment-specific `sdkconfig.*` files are ignored.

The native firmware uses ESP-IDF `app_main`, FreeRTOS delays, `esp_timer`, GPIO,
and LEDC APIs. A thin local runtime adapter keeps the display/touch diagnostic
logic shared with the Arduino rollback builds. The cold native build compiles
ESP-IDF and LovyanGFX and can take several minutes; incremental builds are much
faster.

The directory is also a standard ESP-IDF CMake project. With a standalone
ESP-IDF environment activated, the equivalent native commands are:

```powershell
idf.py set-target esp32
idf.py build
idf.py -p COM6 flash monitor
```

The compile definitions for the native fixture live in `src/CMakeLists.txt`,
not in PlatformIO-only flags, so both front ends build the same firmware.

The ESP-IDF build was flashed to the fixture and verified at runtime: 80 MHz
display DMA, 480x320 landscape geometry, RGB initialized off, GT911 identity
and 25 Hz idle polling all matched the Arduino build. Transformed input,
press/release handling, adaptive active polling, and four simultaneous contacts
were captured under ESP-IDF. The unchanged touch path had already passed the
full five-point test under Arduino. Native static usage was about 13.5 KiB RAM
and 269 KiB flash, versus about 23.5 KiB and 376 KiB for the Arduino touch
fixture.

To run the Arduino touch parity image explicitly:

```powershell
platformio run `
  --project-dir .\src\display-bringup `
  --environment esp32-3248s035c-touch `
  --target upload --upload-port COM6
```

## SPI clock limits

The original ESP32 can clock SPI2 at 80 MHz when its dedicated IO_MUX pins are
used. This board uses that exact set: GPIO15 CS, GPIO14 SCLK, GPIO12 MISO, and
GPIO13 MOSI. Espressif documents 80 MHz for IO_MUX routing and 40 MHz for the
GPIO-matrix path.

The LCD controller is the limiting specification. The ST7796S V1.0 data sheet
lists a 66 ns minimum 4-wire serial write cycle (about 15.15 MHz), including
15 ns minimum high and low clock durations under its stated test conditions.
Both the proven 40 MHz setting and the accepted 80 MHz fixture setting exceed
the controller's guaranteed timing; 80 MHz is not a rated operating point
merely because the ESP32 can generate it.

The 80 MHz variant completed one 64-second observed firmware cycle without a
reset or logged transport error: 936 moving-block frames at 62.4 fps, 936 fast
bar frames at 62.4 fps, and 935 pie-gauge frames at 62.3 fps. Estimated payload
times were 1,155 us, 103 us, and 389 us respectively. Visual inspection found
the solid fills and animations clean. Use 80 MHz on this fixture; retain 40 MHz
as the fallback and repeat the test on the installed hardware, across relevant
temperature and supply conditions, before assuming transferable timing margin.

References:

- [Espressif ESP32 SPI master: GPIO matrix and IO_MUX](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-reference/peripherals/spi_master.html#gpio-matrix-and-io-mux)
- [ST7796S V1.0 controller data sheet](https://www.displayfuture.com/Display/datasheet/controller/ST7796s.pdf)

## Visual interpretation

- The same pixel remains wrong through every solid color: investigate the
  panel or physical connection.
- Solid fills are clean, and the moving bar is clean: the factory artifact was
  in its rendering/transfer implementation.
- A horizontal seam crosses the moving bar but leaves no residue: that is LCD
  tearing (scanout crossing an in-progress update), not a dead pixel.
- Random colors remain inside recently updated rectangles: reduce SPI further
  and investigate signal integrity or byte/transfer corruption.
- Artifacts appear only after later enabling DMA: do not release or reuse a
  draw buffer until its actual transfer-complete callback.
- Artifacts appear only after later enabling partial LVGL rendering: inspect
  invalidation bounds and the LCD address window.

Because the custom firmware remains residue-free even at 80 MHz, the original
demo's persistent trails are attributed to its rendering/flush implementation,
not the LCD panel or raw SPI signal integrity. Without that demo's source this
does not identify one exact defect; likely classes include incorrect dirty
bounds, early LVGL flush completion, or DMA-buffer reuse before completion.

Add further optimizations one at a time after this baseline passes: UI-level
partial rendering and double buffering where memory permits.
