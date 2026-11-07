"""Bench stand-in for the XA50 Hybrid Control ECU (0x7D2 -> 0x7DA).

Drives a CANable with slcan firmware so the dashboard's xa50_diag library can
be tested without the vehicle. It answers the requests in PROTOCOL.md of
toyota-telemetry-XA50 with invented values:

- 3E 00, 10 01, 10 03; the extended session expires after 5 s without a
  request, so reads then get 7F 22 7F and the client must reopen it;
- 22 <DID> for a few DIDs, including multi-frame replies (waits for flow
  control) and one DID that first answers 7F 22 78 (still working);
- 7F 22 31 for any other DID.

Bench only: never connect this to the vehicle.

Usage: python fake-ecu.py [--port COM8] [--seconds 0] [--drop-every 0]
"""

import argparse
import math
import time

import serial

REQUEST_ID = 0x7D2
RESPONSE_ID = REQUEST_ID + 8
SESSION_TIMEOUT_S = 5.0
PENDING_DID = 0x1F9A
PENDING_DELAY_S = 0.3


def did_data(did, t):
    """Invented reply data for a DID, varying slowly with time t."""
    wave = math.sin(t / 5)
    step = int(t / 3)  # changes every 3 s, like a driver's input
    if did == 0x1043:  # bit 15 stop light switch
        return bytes([0x00, step & 1])
    if did == 0x1060:  # accelerator, raw * 0.5 %
        return bytes([int(max(0.0, 60 * wave))])
    if did == 0x1061:  # shift position 0 P, 2 R, 4 N, 6 D, 8 B; meter byte
        position = [0, 2, 4, 6, 8][step % 5]
        return bytes([position, {0: 1, 2: 2, 4: 4, 6: 8, 8: 16}[position]])
    if did == 0x1090:  # steering, raw * 0.1 - 3276.8 deg
        return int((90 * wave + 3276.8) / 0.1).to_bytes(2, "big")
    if did == 0x106E:  # A/C power, raw * 0.05 kW
        return bytes([40 if step % 2 else 0])
    if did == 0x15EE:  # 12 V battery, raw * 0.001220703125 V
        return int(14.2 / 0.001220703125).to_bytes(2, "big")
    if did == 0x1F5B:  # SOC, raw * 20 / 51 %
        return bytes([int(150 + 10 * wave)])
    if did == 0x1F0D:  # vehicle speed, km/h
        return bytes([int(40 + 30 * wave)])
    if did == 0x1F9A:  # bits 16..31 voltage * 0.015625, 32..47 signed current * 0.1
        volts = int((230 + 10 * wave) / 0.015625)
        amps = int(-123 + 200 * wave) & 0xFFFF
        return bytes([0x00, 0x00]) + volts.to_bytes(2, "big") + amps.to_bytes(2, "big")
    if did == 0x1817:  # bits 0..15 raw * 0.01 - 327.68 A
        raw = int((5 + 20 * wave + 327.68) / 0.01)
        return raw.to_bytes(2, "big") + bytes(5)
    return None


class Slcan:
    def __init__(self, port):
        self.port = serial.Serial(port, 115200, timeout=0.01)
        self.buffer = b""
        for command in ("C", "S6", "O"):
            self.port.write(command.encode() + b"\r")
            time.sleep(0.05)
        self.port.reset_input_buffer()

    def close(self):
        self.port.write(b"C\r")
        self.port.close()

    def send(self, can_id, data):
        frame = bytes(data) + bytes(8 - len(data))
        self.port.write(f"t{can_id:03X}8{frame.hex().upper()}\r".encode())

    def receive(self, timeout):
        """Next standard data frame (id, bytes) or None."""
        deadline = time.monotonic() + timeout
        while True:
            if b"\r" in self.buffer:
                line, self.buffer = self.buffer.split(b"\r", 1)
                if line.startswith(b"t") and len(line) >= 5:
                    can_id = int(line[1:4], 16)
                    size = int(line[4:5], 16)
                    return can_id, bytes.fromhex(line[5 : 5 + 2 * size].decode())
                continue
            if time.monotonic() >= deadline:
                return None
            self.buffer += self.port.read(64)


def send_message(bus, payload):
    """ISO-TP send to RESPONSE_ID; waits for flow control on multi-frame."""
    if len(payload) <= 7:
        bus.send(RESPONSE_ID, [len(payload)] + list(payload))
        return True
    bus.send(RESPONSE_ID, [0x10 | (len(payload) >> 8), len(payload) & 0xFF] + list(payload[:6]))
    deadline = time.monotonic() + 1.0
    while True:
        frame = bus.receive(max(0.0, deadline - time.monotonic()))
        if frame is None:
            print("  no flow control; reply abandoned")
            return False
        can_id, data = frame
        if can_id == REQUEST_ID and data and data[0] >> 4 == 3:
            break
    sequence = 1
    for offset in range(6, len(payload), 7):
        bus.send(RESPONSE_ID, [0x20 | sequence] + list(payload[offset : offset + 7]))
        sequence = (sequence + 1) & 0x0F
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", default="COM8")
    parser.add_argument("--seconds", type=float, default=0, help="0 runs until Ctrl+C")
    parser.add_argument("--drop-every", type=float, default=0,
                        help="end the extended session every N seconds (0: never)")
    args = parser.parse_args()

    bus = Slcan(args.port)
    started = time.monotonic()
    extended_until = 0.0
    next_drop = args.drop_every or float("inf")
    print(f"fake Hybrid Control on {args.port}: 0x{REQUEST_ID:03X} -> 0x{RESPONSE_ID:03X}")
    try:
        while not args.seconds or time.monotonic() - started < args.seconds:
            frame = bus.receive(0.1)
            if frame is None:
                continue
            can_id, data = frame
            if can_id != REQUEST_ID or not data or data[0] >> 4 != 0:
                continue
            request = data[1 : 1 + (data[0] & 0x0F)]
            now = time.monotonic()
            if now - started >= next_drop:
                next_drop += args.drop_every
                extended_until = 0.0
                print(f"{now - started:7.2f}s session dropped (--drop-every)")
            in_session = now < extended_until
            reply = None
            if request == b"\x3e\x00":
                reply = b"\x7e\x00"
            elif request == b"\x10\x01":
                reply, extended_until = b"\x50\x01\x00\x32\x01\xf4", 0.0
            elif request == b"\x10\x03":
                reply, extended_until = b"\x50\x03\x00\x32\x01\xf4", now + SESSION_TIMEOUT_S
            elif len(request) == 3 and request[0] == 0x22:
                did = int.from_bytes(request[1:3], "big")
                values = did_data(did, now - started)
                if not in_session:
                    reply = b"\x7f\x22\x7f"
                elif values is None:
                    reply = b"\x7f\x22\x31"
                else:
                    if did == PENDING_DID:
                        send_message(bus, b"\x7f\x22\x78")
                        time.sleep(PENDING_DELAY_S)
                    reply = b"\x62" + request[1:3] + values
                    extended_until = now + SESSION_TIMEOUT_S
            if reply is None:
                print(f"  ignored request {request.hex(' ')}")
                continue
            sent = send_message(bus, reply)
            print(f"{now - started:7.2f}s {request.hex(' '):10} -> {reply.hex(' ')}"
                  + ("" if sent else " (abandoned)"))
    except KeyboardInterrupt:
        pass
    finally:
        bus.close()


if __name__ == "__main__":
    main()
