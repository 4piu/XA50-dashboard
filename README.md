# XA50 dashboard

A secondary dashboard for the Toyota RAV4 Hybrid (XA50): a 3.5" ESP32 display
on the dash that reads live data from the car through the OBD-II port.

![The dashboard on the car](images/dash%20photo.jpg)

> **This is a personal prototype, not a build guide.** It runs on one car and
> was built step by step with whatever parts were at hand. The docs describe
> what was built and what was learned along the way, not how to reproduce it.
> Expect to adapt the hardware, the wiring, and the code to your own car and
> parts. You connect anything to your car at your own risk.

## What it shows

![A stop and pull-away, replayed from a drive log](images/dash-demo.gif)

*A stop and pull-away replayed from a real drive log: coasting with the
engine off, regenerative braking (green) handing over to friction braking
(orange) just before the stop, then pulling away on electric power (blue)
until the engine starts. Drawn by [`tools/mock-gif.py`](tools/mock-gif.py),
an approximate re-creation of the screen, not a recording of it.*

![Labelled guide to the screen](images/screen-guide.png)

- **Engine:** RPM (bar across the top and number), oil pressure, and
  injection mode (port, direct, or off).
- **Motor-generators:** MG1, MG2, and the rear motor (MGR), each with RPM,
  torque, and a bar that is green while the motor generates and blue while it
  draws battery power.
- **Pedals:** bars at both edges show what the car does (regenerative braking
  in green, friction braking and driving force in orange); a magenta tick
  marks how far the pedal is pressed.
- **Wheels:** braking at each wheel, VSC and ABS activity, and tire pressures
  in psi.
- **Steering** angle along the bottom.

Values that are not current show `--` instead of freezing, and the screen
says `NO DATA` when the car does not answer. The backlight and the status LED
dim with the car's instrument-panel dimmer.

## How it works

The display board's ESP32 talks to the car's diagnostic CAN bus through a
small CAN transceiver. It only reads: it opens diagnostic sessions and asks
the car's modules for values (about 130 reads a second), the same kind of
requests a scan tool makes. It never sends commands, clears codes, or changes
any setting.

The signals and their formulas come from
[toyota-telemetry-XA50](https://github.com/4piu/toyota-telemetry-XA50), a
published list of what this car's modules report. A microSD card in the
display board logs every drive for later analysis.

Power comes from the OBD-II port through a small box with a low-voltage
cutoff and a 5 V converter, which also powers a dashcam.

![Inside the dash case](images/Dash%20assembly.jpg)

The [build notes](docs/build.md) cover the parts, the cases, the connections,
and the lessons learned, especially about powering a device from a hybrid's
12 V system.

## Try the software

The firmware is an ESP-IDF 5.5 project built with
[PlatformIO](https://platformio.org/):

```powershell
git clone --recursive https://github.com/4piu/XA50-dashboard
cd XA50-dashboard
platformio run --project-dir src/dash --target upload --upload-port COM3
```

Without a car, the screen shows `NO DATA`. On the serial console (115200
baud), press `d` for a demo that plays made-up scenarios, `n` for the next
one. The [application README](src/dash/README.md) describes the console,
the SD card logs, and how the code is organised.

## Repository

| Path | Contents |
|---|---|
| [`src/dash`](src/dash/README.md) | The dashboard application |
| [`components/xa50_diag`](components/xa50_diag/README.md) | Diagnostic sessions and reads over the ESP32's CAN controller |
| `components/xa50_board` | Pins and display setup for the ESP32-3248S035C |
| [`profile/selection.csv`](profile/selection.csv) | The signals the dash reads |
| [`tools`](tools) | Profile generator, SD log checker, and the README's GIF and screen guide |
| [`3d models`](3d%20models) | Dash and power box cases (Fusion 360 and STEP) |
| [`docs`](docs) | Build notes and development notes |
| [`src/display-bringup`](src/display-bringup/README.md) | Early hardware test program |

## License

Code: [MIT](LICENSE). 3D models and photos:
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). LovyanGFX, included
as a submodule, has its own license.
