# OBD power, wake, and controlled shutdown

## Requirements

The dashboard should use a single custom OBD-II cable if practical. At the diagnostic connector, the relevant standard pins are:

| Pin | Use |
| ---: | --- |
| 16 | Unswitched vehicle battery supply |
| 4 | Chassis/power ground |
| 6 | CAN-H |
| 14 | CAN-L |

The XA50 proof hardware has already exchanged diagnostic traffic on pins 6 and 14 at 500 kbit/s. The dashboard is a bus stub and must not add 120-ohm termination.

Pin 16 remains energized after the vehicle is switched off, so low-power behavior is a battery-protection requirement rather than a convenience. The design must:

- make no diagnostic requests once the vehicle is considered inactive;
- turn off the LCD backlight, display board, USB bridge, radio, SD card, and main regulators;
- retain only a purpose-designed wake circuit;
- tolerate normal automotive voltage transients and reverse connection faults;
- flush bounded state and close logging before intentionally removing main power;
- fail off or enter a bounded low-current state after software failure.

## Why ESP32 deep sleep alone is insufficient

The ESP32-D0WDQ6 silicon can reach microamp-class deep sleep, but that number excludes every other component on the display board. The actual current must be measured at the OBD-side input after the full board has entered its final state.

Parasitic current accumulates quickly:

```text
monthly consumption in Ah = current in mA * 24 * 30 / 1000
```

Thus 1 mA is approximately 0.72 Ah/month, 10 mA is 7.2 Ah/month, and 30 mA is 21.6 Ah/month. The installed target should be below 0.5 mA at the OBD input, with less than 0.1 mA preferred. This is a design target, not a claim about the current board.

## Preferred architecture: CAN-wake power gating

An automotive CAN transceiver with a direct battery-domain supply, sleep-mode bus monitor, and inhibit output can leave almost the entire dashboard physically unpowered:

```text
OBD pin 16
   |
   +-- fuse -- reverse/transient protection --+-- TCAN1043 VSUP
                                               |
TCAN1043 INH -- conditioned enable ------------+-- automotive 5 V buck -- display/ESP32

OBD 6/14 ------------------------------ TCAN1043 CANH/CANL
ESP32 22/35 --------------------------- TCAN1043 TXD/RXD through VIO=3.3 V
```

The TCAN1043-Q1 is an example of this architecture. In sleep, VSUP and the low-power bus monitor remain alive while VCC, VIO, the regulator, and processor may be off. A qualified CAN wake-up pattern makes INH active and enables the main supply. Firmware later requests the transceiver's go-to-sleep transition; after the transition, INH becomes high impedance and the main regulator turns off.

The data sheet specifies 15 uA typical and 30 uA maximum VSUP current in this sleep arrangement. Regulator shutdown current, protection-divider current, leakage through the enable conditioner, and every other always-on component must be added to that figure.

INH is a battery-domain output and must not be connected blindly to an enable input. Select a regulator with a suitably rated enable input or condition INH with the divider/transistor circuit recommended by the selected regulator and transceiver reference designs. The final schematic also needs pull states that remain safe while the MCU is unpowered.

### Important XA50 limitation

CAN wake is not yet proven at the DLC3 connector. PCAN listen-only observation previously showed an idle diagnostic segment even while the vehicle was active; traffic appeared after the tester transmitted. If the gateway emits no frames onto pins 6/14 during unlock or power-on, a sleeping CAN transceiver will have nothing from which to wake. This must be tested before CAN wake is made the only start source.

The wake experiment is read-only:

1. Connect a logger capable of timestamped bus-state or transceiver-wake observation without transmitting.
2. Let the vehicle and DLC3 segment fully sleep.
3. Record whether unlock, door-open, ACC/IG-ON, and READY cause a valid wake indication on pins 6/14.
4. Repeat enough times to distinguish a reliable transition from unrelated bus activity.

## Best no-fuse-box fallback: voltage wake plus a power latch

For a hybrid dashboard intended to run in READY, auxiliary-battery voltage is a useful independent wake source: the DC/DC converter normally raises the 12 V rail when READY. A nanopower comparator with hysteresis can wake/latch the main regulator when the protected OBD input rises above a calibrated threshold. `13.2 V` is only a starting hypothesis; establish thresholds from cold and warm vehicle measurements before choosing divider values.

Limitations are explicit:

- IG-ON without READY may remain near resting battery voltage and not wake the display;
- a battery charger or maintainer may falsely look like READY;
- real DC/DC regulation range and transient behavior must be measured;
- a plain comparator must not abruptly remove power before logs are closed.

Use the wake signal to set a latch or make a local wake request. Once booted, an MCU `POWER_HOLD` signal keeps the main regulator enabled. Firmware releases it only after shutdown is complete. CAN wake and voltage wake can be ORed into the same latch. An optional low-current accelerometer or deliberate screen/push wake can be a third source, but must be treated as a hint: firmware still verifies vehicle state and returns to sleep if inactive.

If a watchdog participates in the power latch, make it fail off after a bounded interval unless healthy firmware refreshes it. Otherwise a crashed MCU can leave the display board powered indefinitely even though the normal shutdown state machine is sound.

A timer that periodically powers the dash and sends a diagnostic request is not preferred. Repeated tester traffic could wake the gateway or prevent vehicle ECUs from sleeping—the opposite of the desired result.

## Vehicle-state decision

CAN-derived status is useful for deciding when to shut down, but it must not be the only hardware protection. The current XA50 data set provides a validated Hybrid Control `Ready Signal` at DID `0x1076`; the static atlas also contains candidates such as IG/ACC state, but those candidates require live validation before use.

The application should combine:

- a positive validated READY/ignition status when available;
- recent successful diagnostic responses;
- observed supply-voltage state when the carrier supports it;
- a monotonic inactivity grace period;
- a hard maximum awake time after a false wake without vehicle confirmation.

A single timeout is not sufficient evidence that the car turned off: wiring and transport faults can look identical. Conversely, continuing tester-present and DID polling after READY becomes false may hold an ECU awake.

Suggested state machine:

```text
OFF
  -> hardware wake asserts main power
BOOT_VERIFY
  -> vehicle active: RUN
  -> no confirmation by bounded deadline: SHUTDOWN
RUN
  -> READY/IG lost: GRACE
  -> transport fault: DEGRADED, then bounded GRACE
GRACE
  -> vehicle active again: RUN
  -> grace expires: SHUTDOWN
SHUTDOWN
  -> stop diagnostic requests and tester-present
  -> flush/close SD records
  -> backlight off, display and TWAI quiescent
  -> command transceiver sleep
  -> release POWER_HOLD / allow INH to disable the main regulator
```

Start with a 15-30 second shutdown grace and a 30-60 second boot-verification deadline. These are tunable policy values, not protocol requirements.

## Input protection and construction

A permanent OBD-powered device should include, in order appropriate to the selected components:

- a local fuse close to the OBD plug, sized for the wire and measured maximum load;
- reverse-polarity/current-backfeed protection;
- an automotive-rated TVS and input filter;
- an automotive wide-input buck converter with low shutdown current and a controlled enable pin;
- CAN-line ESD/transient protection consistent with the transceiver reference design;
- input undervoltage/brownout behavior that cannot chatter the power latch;
- a low-profile plug, strain relief, and enclosure that cannot interfere with pedals or damage the diagnostic connector.

Do not assume an unused-looking J1962 pin is an ACC source. Manufacturer-specific pins can carry unrelated signals; only use one after confirming the exact vehicle wiring documentation and electrical characteristics.

A cheap bare buck module and hobby CAN module are suitable for a supervised bench prototype, not for unattended permanent connection to pin 16.

## Acceptance tests

Before leaving the dashboard connected unattended:

1. Measure current at the OBD-side supply in RUN, GRACE, and final OFF states.
2. Verify shutdown after normal power-off, failed CAN response, unplugged CAN wires, and firmware watchdog reset.
3. Verify wake after cold unlock/start/READY cycles and after the vehicle has slept for several hours.
4. Confirm the dashboard stops transmitting before vehicle sleep and does not cause repeated wake cycles.
5. Test rapid OFF/ON transitions, supply dips, and false wakes without corrupting the SD card.
6. Confirm no 120-ohm termination is fitted and that the unpowered node remains passive on CAN.

## References

- [TCAN1043-Q1 product information](https://www.ti.com/product/TCAN1043-Q1)
- [TCAN1043-Q1 data sheet](https://www.ti.com/lit/ds/symlink/tcan1043-q1.pdf)
- [ESP32 series data sheet](https://documentation.espressif.com/esp32_datasheet_en.html)
