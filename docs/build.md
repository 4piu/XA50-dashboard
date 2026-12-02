# Build notes

How the prototype is put together, and what was learned building it. This is
a record of one build, not instructions: parts, wiring, and settings are
described at a high level, and anyone building something similar will need
to work out the details for their own car and parts.

## Overview

```text
                        OBD-II port
          12 V + ground  |        | CAN-H / CAN-L
   +---------------------v--------|--------------+
   | power box                    |              |
   |  low-voltage cutoff (relay)  |              |
   |  12 V -> 5 V converter ------|--------------+---> dashcam (5 V)
   +--------|-------^-------|-----|--------------+
       12 V |  12 V |   5 V |     | CAN       (one cable)
   +--------v-------|-------v-----v--------------+
   | dash   toggle switch                        |
   |        ESP32 display board <- CAN transceiver
   |        microSD card, speaker, status LED    |
   +---------------------------------------------+
```

Two 3D-printed boxes: a power box that plugs into the OBD-II port under the
dash, and the dash itself on top of the instrument panel, joined by one cable.

## Parts

| Part | Role | Notes |
|---|---|---|
| ESP32-3248S035C ("3.5 inch ESP32" display board) | Computer and screen | 480x320 ST7796 LCD, capacitive touch, ESP32-WROOM-32, microSD slot, RGB LED, speaker amplifier. Touch is not used yet. |
| SN65HVD230 ("VP230") CAN transceiver module | Connects the ESP32's CAN controller to the car's CAN bus | 3.3 V part. Its 120 ohm termination resistor is removed: the car's bus is already terminated. |
| 12 V to 5 V buck converter, 5 A, potted | Power for the dash and the dashcam | Far more than needed: the dash and a two-channel dashcam need only a few watts. |
| Low-voltage protection board with relay and display | Disconnects the load when the 12 V supply falls too low | Adjustable cut-off and reconnect voltages; see [Power](#power). |
| Toggle switch | Turns the supply on and off | On the side of the dash case, with its own 2-pin connector. It switches the 12 V from the OBD-II port to the protection board. |
| 2 W 8 ohm speaker, 28 mm | Sound | Fitted but not used by the dashboard software yet. |
| 2x8 cm prototyping board, XH2.54 connectors | Wiring inside the cases | Plug-in connections so the boxes can be taken apart. |
| OBD-II plug with cable | Power and CAN from the car | |
| microSD card, FAT32 | Drive logs | A high-endurance (dashcam) card copes best with power cuts. |

## Cases

Both cases are in [`3d models`](../3d%20models) as Fusion 360 files and STEP
exports:

- **Dash casing:** holds the display board, the transceiver, the speaker, and
  the switch, with a window for the status LED. The lid screws into brass
  heat-set inserts.
- **PSU casing:** holds the protection board (its display stays visible) and
  the potted converter, and mounts at the OBD-II port under the dash.

![Dash case, open](../images/Dash%20assembly.jpg)

![Power box, open](../images/PSU%20assembly.jpg)

![Power box mounted at the OBD-II port](../images/PSU%20mount.jpg)

## Connections

- **Power:** the OBD-II port's always-on 12 V supply runs to the toggle
  switch on the dash case and back to the protection board in the power box,
  which passes it on to the 5 V converter. The converter feeds both the dash
  and the dashcam.
- **Ground:** one common ground runs from the OBD-II port through the
  converter to the display board and the transceiver. The converter is
  non-isolated, so its input and output grounds are the same.
- **CAN:** the OBD-II port's CAN-H and CAN-L go to the transceiver in the
  dash, and the transceiver's TX and RX to two GPIOs of the display board
  (set in [`xa50_board.hpp`](../components/xa50_board/include/xa50_board.hpp)).
  Getting the transceiver's TX and RX the right way round matters: swapped,
  every transmission fails and the controller goes bus-off.
- **SD card and LED:** on the display board itself.

The software only ever sends the diagnostic requests listed in
[`xa50_diag`](../components/xa50_diag/README.md): session setup, reads, and
the flow-control frames that multi-frame replies need. Nothing it sends can
change anything in the car.

## Power

The power side took the most iterations, mostly because a hybrid's 12 V
system behaves differently from a conventional car's.

- **The 12 V battery is never charged by an alternator.** While the car is in
  READY, a DC-DC converter from the hybrid battery holds the 12 V system at
  about 13-14.5 V. Once the 12 V battery is charged, the voltage can sit
  around 13.0-13.4 V for long stretches.
- **A voltage threshold is a poor "car is on" signal.** The first setting
  (cut off below 13.0 V, reconnect above 13.5 V) switched the dash and dashcam
  off mid-drive when the voltage dipped below 13.0 V, and they stayed off for
  the rest of the drive, most likely because the voltage never rose back
  above 13.5 V. Cycling the switch did not help, which fits: the board
  measures the voltage again at power-up. The board is now set to 12.2 V off and 12.7 V on, as protection
  for the 12 V battery only.
- **After switch-off the voltage drops fast.** It falls to about 12 V within
  a minute (surface charge disappearing while the car's modules are still
  awake), then recovers slowly over hours. That is ordinary lead-acid
  behaviour: the 12 V battery in this model is a conventional lead-acid
  (AGM) battery.
- **So the dash is switched off by hand.** The software notices when the car
  leaves READY, stops asking the car's modules for data (so they can sleep),
  and closes the SD log. It then checks once in a while whether the car is
  back on. Power stays on until the switch is turned off.
- **Parking recording is not supported.** A dashcam's parking mode would need
  its own supply; a 12 V cut-off low enough to allow it would drain the car's
  battery too far.
- **USB back-feed:** while the display board is on USB for flashing, its 5 V
  feeds back into the converter's output and powers the dashcam. Flash with
  the car on or the power box unplugged, or add a diode in the display
  board's 5 V supply.

## Software

The application in [`src/dash`](../src/dash/README.md) reads about 50 signals
from 7 modules and redraws only the parts of the screen that change. Its
README covers the read groups and pacing, the screen, the SD card logs, the
demo mode, and how the signal profile is generated from
[toyota-telemetry-XA50](https://github.com/4piu/toyota-telemetry-XA50).

## Open ends

- Several bar scales are placeholders until measured on a drive: regenerative
  braking, driving force, MG1 torque, and motor RPM.
- The split between regenerative and friction braking in the brake bar is
  approximate; the logs record the data to work it out.
- VSC and ABS indications are not yet confirmed on the car; the rear tire
  positions are inferred from the front ones.
- Touch and the speaker are not used.

Ideas for a next version: switch the supply from an ACC (accessory) signal
instead of the voltage, let the software hold the power until its log is
closed, give the dashcam its own battery pack for parking mode, and isolate
the USB 5 V.
