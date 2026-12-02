# Controller, display, CAN, and touch notes

> Development notes from bringing up the display board (display speed, touch,
> CAN pins, LED). For the finished build, see [Build notes](build.md).

## Current direction

The first embedded implementation candidate is an ESP32 display board. The existing ESP32-3248S035C with ESP32-D0WDQ6, ST7796 480x320 LCD, GT911 capacitive touch, micro-SD, CH340C, 8002A audio amplifier, Wi-Fi, and Bluetooth is retained as a development fixture. A newer USB-C board is preferred for the installed dashboard; its exact MCU, schematic, exposed pins, display bus, touch interrupt, and power behavior must be verified before freezing the carrier design.

The ESP32 has a native TWAI controller, so an MCP2515 is unnecessary on this target. The tested board exposes the following useful pins:

| Function | GPIO | Status |
| --- | ---: | --- |
| TWAI TX | 22 | Output-capable and exposed |
| TWAI RX | 21 | Input/output, exposed, and connected to the module; free because touch is polled |
| Spare input | 35 | Input-only, on P3 only |
| Speaker (8002A input, DAC channel 1) | 26 | Verified audible; see the bring-up README |

Connector CN1 carries GND, GPIO22, GPIO21, and 3V3, and connector P3 carries GND, GPIO35, GPIO22, and GPIO21. The allocation on this board is GPIO21 for TWAI TX and GPIO22 for TWAI RX (matching the case wiring: GPIO21 to the transceiver's CTX/D input, GPIO22 to its CRX/R output), so a 3.3 V transceiver module such as an SN65HVD230 (VP230) takes power, ground, TX, and RX from CN1 alone.

The board's PCB error is on the touch controller side: the GT911 INT pin is tied to ground instead of being routed to GPIO21. GPIO21 itself is a normal pin, checked on the fixture (2026-11-06) to connect to the WROOM-32 module and not to ground. Because the touch driver polls and never uses an interrupt pin, GPIO21 is free for CAN. A corrected or new board that routes GT911 INT to GPIO21 would need CAN TX moved: GPIO22 could take TX and the input-only GPIO35 RX.

For an always-powered prototype, a TCAN3404-Q1 is a good 3.3 V single-supply transceiver. A permanently installed, hard-power-gated design benefits more from a transceiver with a battery-domain supply, remote wake, and an inhibit output; see [OBD power and shutdown](obd-power-and-shutdown.md). Neither arrangement adds a 120-ohm terminator at the OBD tap.

## On-board RGB LED

The six-pin front LED on the existing fixture was traced and visually verified
as a three-channel, active-low RGB LED:

| Color | GPIO | On level |
| --- | ---: | --- |
| Red | 4 | Low |
| Green | 16 | Low |
| Blue | 17 | Low |

The display bring-up firmware provides a conventional RGB intensity interface
and performs the active-low inversion internally. It reserves LEDC PWM
channels 13-15 at 5 kHz with 8-bit intensity, initializes every channel off,
and adds no startup identification animation or delay. Useful eventual roles
include a dim fault/connection indicator or an installation diagnostic, but
the screen should remain the primary status interface.

This LED consumes three output-capable GPIOs for one nonessential function.
GPIO16 and GPIO17 are also common UART2 choices, so this matters more than the
LED itself. If the installed design needs those pins, isolate the LED channels
by removing the LED package or its three channel resistors after tracing the
specific PCB revision. Then verify that the freed pads are open-circuit before
reassigning the GPIOs. Do not assume that the planned USB-C board uses the same
LED or routing.

## GT911 polling on the existing fixture

The current capacitive board routes GT911 INT to ground. It can be used without PCB modification by placing the driver explicitly in polling mode and not attaching GPIO21 as an interrupt.

Polling must be a delayed task, never a tight loop. A useful adaptive schedule is:

- idle: 20-25 Hz, or one poll every 40-50 ms;
- contact active: 60-100 Hz, or one poll every 10-16 ms;
- release tail: remain at the active rate for about 150 ms, then return to idle.

An idle interval of 40 ms gives approximately 20 ms average and 40 ms worst-case initial detection latency. That is acceptable for occasional dashboard controls. Faster polling after the first contact keeps dragging and repeated input smooth.

Each polling iteration should:

1. Read the GT911 coordinate/status register at `0x814E`.
2. If the data-ready bit is set, read the reported touch points.
3. Clear the ready flag after consuming the coordinates.
4. Notify the UI task and block until the next scheduled interval.

Use `vTaskDelayUntil()` or an equivalent blocking timer. Do not redraw the screen from the polling loop; submit input events and invalidate only affected UI regions. I2C at 400 kbit/s is adequate.

The GT911 documentation requires the INT pin to participate in reset-time I2C-address selection and then become a floating input. Because this board holds it low, it normally selects the `0x5D` address. A driver used in polling mode should not later wait for INT to change.

### Fixture validation

The development fixture now has a working polling implementation in the
display bring-up firmware. Its verified wiring is I2C1 SDA GPIO33, SCL GPIO32,
reset GPIO25, with no interrupt pin in the software configuration (the GT911
INT pin is grounded). The controller responds at `0x5D` and reported product `911`,
firmware `0x1060`, and a configured 320x480 sensor area. After the LCD's
landscape rotation, the graphics driver returned coordinates in the logical
480x320 screen range.

The implementation measured 126 idle polls in five seconds and switched to
roughly 83 Hz during contact. Clean release records were captured, and the
full five-point multitouch visualization passed. Storage and drawing are sized
for all five GT911 contacts. This establishes that polling retains the
controller's complete multitouch capability on this board. The driver must
keep its interrupt pin unset: GPIO21 is used for CAN TX, and the GT911 INT pin
itself is grounded.

### ESP-IDF migration

The fixture firmware now defaults to native ESP-IDF 5.5 while retaining
Arduino parity profiles temporarily. LovyanGFX 1.2.26 is pinned as an ESP-IDF
component, and the application uses native `app_main`, FreeRTOS timing,
`esp_timer`, GPIO, and LEDC interfaces. The ST7796/GT911 implementation remains
single-source across frameworks through a small runtime adapter.

The native build passed on the physical fixture with the same 80 MHz display
DMA, GT911 identity, logical coordinates, idle/active polling behavior,
release events, and multitouch behavior. The verified board's BOYA flash driver
is enabled explicitly in `sdkconfig.defaults`. Arduino profiles remain only as
known-good rollback/comparison points until further native soak testing; new
dashboard work should target the ESP-IDF environment.

## Display baseline established on the development fixture

The ST7796 fixture is stable at an 80 MHz SPI write clock with asynchronous
DMA LovyanGFX transfers. Clean synchronous 24 and 40 MHz tests were established
first. Solid fills showed no fixed-pixel or signal-integrity defects. A
moving-bar stress test established that each changed area should be composed in
RAM and transmitted as one bounded LCD window; sending erase and redraw as
separate windows creates a much more visible intermediate state.

Some tearing is still possible because LCD scanout and SPI writes are
asynchronous. The board does not expose the ST7796 TE signal, and repeated
`Get Scanline` reads returned only zero, so neither hardware nor readback-based
vertical synchronization is currently available. The practical policy is to
keep static screen structure in place, update only changed values or geometry,
avoid large continuously moving regions, and use 80 MHz on this verified
fixture to shorten each write. The 40 MHz DMA and synchronous configurations
remain fallbacks.

Asynchronous DMA is functional when the source buffer remains allocated and
unchanged through transfer completion. In the stress test it reduced CPU
submission time to a 23 us mean (223 us maximum) across 1,246 frames at
62.3 fps. The actual 40 MHz wire transfer still takes about 2.3 ms for the
34x170-pixel region, so DMA improves task concurrency rather than eliminating
tearing. The implementation must wait before buffer reuse and release the
display transaction promptly after `dmaBusy()` clears. Retain a synchronous
build configuration as the diagnostic reference.

At RGB565 and 40 MHz, raw payload time is approximately 0.4 us per transmitted
pixel, plus address-window and driver overhead. A geometry comparison at
62.2-62.3 fps measured mean windows of 5,777 pixels for a tall moving block,
518 pixels for a fast edge-updated bar graph, and 1,949 pixels for a changed
pie-gauge sector. Their theoretical payload times are about 2.31 ms, 0.21 ms,
and 0.78 ms respectively.

Dashboard widgets should therefore be designed around compact dirty windows:

- update only the leading-edge strip of a bar rather than repainting its full
  filled area;
- keep numeric fields fixed-size and repaint only their value cell;
- avoid large moving objects over detailed backgrounds;
- split distant changes into separate compact windows when the unused area in
  one combined bounding rectangle would cost more than the extra window
  commands;
- merge nearby changes when many tiny windows would make command overhead
  dominant.

A small number of logically changed pixels is not automatically cheap. SPI LCD
controllers accept rectangular windows, so sparse changes spread across a
large rectangle can still require transmitting every pixel in that rectangle.

### SPI clock margin

ESP32 SPI2 can generate 80 MHz on this board because the LCD is routed through
the dedicated IO_MUX pins: GPIO15 CS, GPIO14 SCLK, GPIO12 MISO, and GPIO13
MOSI. However, the ST7796S V1.0 specification gives a 66 ns minimum 4-wire
serial write cycle, equivalent to approximately 15.15 MHz. Thus 40 MHz is
already an empirically validated controller overclock, and 80 MHz is an
explicit stress-test mode rather than a production rating.

One 64-second 80 MHz DMA cycle ran without reset or logged transfer failure and
halved the calculated pixel payload times relative to 40 MHz. Visual inspection
also found all solid fills and animation phases clean. Use 80 MHz as the
working default for this development fixture, while retaining 40 MHz as the
diagnostic fallback. Revalidate 80 MHz on the intended USB-C board and across
vehicle supply and temperature conditions; success on one fixture does not
create specification or manufacturing margin.

The original vendor demo left persistent trails, while the custom renderer is
clean at the more demanding 80 MHz clock. That evidence points away from panel
damage or basic SPI signal integrity and toward the demo's rendering/flush
path. Its exact defect cannot be proven without source; likely candidates are
dirty-region bounds, LVGL flush completion signaled too early, or reuse of a
DMA draw buffer before the transfer actually finishes.

## Task and refresh priorities

The preliminary scheduling order is:

| Work | Relative priority | Initial policy |
| --- | --- | --- |
| CAN/ISO-TP acquisition | High | Fixed, bounded diagnostic schedule |
| Decode and sample publication | Medium-high | Never blocked by rendering or logging |
| Touch | Medium | 20-25 Hz idle, 60-100 Hz during contact |
| Display | Medium | 20-30 Hz maximum, dirty regions rather than full-screen redraw |
| SD logging | Low | Buffered and bounded; flush deliberately before power-off |
| Wi-Fi/BLE | Low | Disabled until a feature requires it |

The ESP32 chip's sleep-current specification is not the sleep current of the complete display board. The regulator, USB-UART bridge, power LED, LCD, backlight circuit, touch controller, SD pull-ups, and audio circuit must all be included in a measured board-level budget.

## References

- [Sunton ESP32-3248S035R/C pin map and GT911 board error](https://esp3d.io/esp3d-tft/version_1x/hardware/esp32/sunton-35-3248/)
- [GT911 programming guide](https://www.orientdisplay.com/wp-content/uploads/2020/10/GT911-1.pdf)
- [ESP32 series data sheet](https://documentation.espressif.com/esp32_datasheet_en.html)
- [TCAN3404-Q1 product page and data sheet](https://www.ti.com/product/TCAN3404-Q1)
