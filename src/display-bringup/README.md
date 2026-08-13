# ESP32-3248S035C display bring-up

This firmware is a minimal diagnostic for the existing Sunton-style
ESP32-3248S035C development fixture. It intentionally excludes LVGL, touch,
CAN, SD, Wi-Fi, and Bluetooth.

The staged diagnostic currently uses:

- ST7796 at 480x320 landscape;
- 80 MHz SPI on the accepted development fixture, after clean 24 and 40 MHz
  baselines;
- selectable synchronous or asynchronous DMA LovyanGFX writes;
- full-screen solid fills followed by a moving-bar test whose old/new union is
  composed in RAM and sent as one LCD pixel window.

The fixture's front RGB LED is also initialized as active-low PWM on GPIO
4/16/17 for red/green/blue. The public driver accepts conventional intensities
(`0` off, `255` maximum) and starts dark; it does not delay the display test.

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

platformio run `
  --project-dir .\src\display-bringup `
  --environment esp32-3248s035c-dma

platformio run `
  --project-dir .\src\display-bringup `
  --environment esp32-3248s035c-dma `
  --target upload --upload-port COM6

platformio device monitor `
  --port COM6 --baud 115200
```

PlatformIO installs uploader dependencies with `pip`; a disposable `uvx`
environment may not provide it. The persistent `uv tool` installation above
does. If `platformio.exe` is already on `PATH`, use `platformio` instead of
the expanded executable path. On a non-Windows host, use the executable path
reported by `uv tool dir`.

Three environments are intentionally retained:

- `esp32-3248s035c` is the 40 MHz synchronous reference;
- `esp32-3248s035c-dma` is the accepted 80 MHz DMA default for this fixture;
- `esp32-3248s035c-dma-40mhz` is the 40 MHz DMA fallback.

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
