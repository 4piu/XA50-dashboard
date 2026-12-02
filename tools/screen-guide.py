"""Draw the README's labelled screen guide (images/screen-guide.png).

Usage: python tools/screen-guide.py OUT.png

One mock frame (tools/mock-gif.py's drawing) with every element showing
something, enlarged 2x, with leader lines to short labels on both sides.
The values are made up to show every colour at once; they are not a state
the car would be in. Needs Pillow.
"""

import importlib.util
import sys
from pathlib import Path

from PIL import Image, ImageDraw

spec = importlib.util.spec_from_file_location("mock", Path(__file__).with_name("mock-gif.py"))
mock = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mock)

ROW = {
    "engine_rpm": 3200, "oil_pressure_kpa": 280, "injection_mode": 1,
    "mg1_rpm": 3500, "mg1_nm": -40,          # generating: green
    "mg2_rpm": 5200, "mg2_nm": 120,          # using battery power: blue
    "rear_motor_rpm": 0, "rear_motor_nm": 2,  # no power either way: grey
    "regen_front_nm": -80, "regen_rear_nm": -20, "master_cylinder_mpa": 2.5,
    "brake_pedal_mm": 30, "accelerator_pct": 45, "driving_force_kn": 2.5,
    "steering_deg": 120,
    "wheel_fl_mpa": 2.5, "wheel_fr_mpa": 2.5, "wheel_rl_mpa": 1.5, "wheel_rr_mpa": 1.5,
    "vsc_rl_active": 1, "abs_rr_active": 1,
}
for slot, (code, psi) in enumerate([(3, 35.5), (4, 37.0), (1, 36.0), (2, 36.5)], start=1):
    ROW[f"tire_{slot}_position"] = code
    ROW[f"tire_{slot}_pressure"] = (psi + 7) * 4

SCALE = 2
SCREEN_X, SCREEN_Y = 400, 70
W, H = SCREEN_X * 2 + 480 * SCALE, 770
INK, MUTED, CANVAS = (31, 35, 40), (87, 96, 106), (255, 255, 255)
T_TITLE, T_TEXT = mock.font(22), mock.font(18, False)

# (screen point, side, label y, title, explanation[, bends]). Labels sit
# roughly level with what they point at, so the leader lines stay short;
# bends (screen points) route a line through the gaps between rows.
CALLOUTS = [
    ((60, 9), "L", 70, "Engine RPM bar", "red zone from 5,700"),
    ((60, 48), "L", 150, "Oil pressure", "kPa; grey while the engine is off"),
    ((55, 109), "L", 245, "Motor-generators",
     "left half |RPM|, right half |torque|;\ngreen generating, blue using battery,\ngrey neither"),
    ((7, 145), "L", 362, "Brake bar", "what the car does: regen (green)\nand friction (orange)"),
    ((17, 198), "L", 450, "Pedal tick (magenta)", "how far the pedal is pressed"),
    ((140, 237), "L", 535, "Tire pressure", "psi, at each wheel's position"),
    ((37, 299), "L", 620, "Brake icon", "orange friction, green regen"),
    ((150, 315), "L", 700, "Steering", "fills toward the turn"),
    ((290, 50), "R", 70, "Engine RPM", ""),
    ((430, 49), "R", 150, "Injection mode", "PORT, DIRECT, EITHER;\nOFF while the engine is off"),
    ((473, 214), "R", 440, "Accelerator bar", "driving force (orange);\ntick = accelerator pedal"),
    ((288, 249), "R", 530, "Wheels", "braking at each wheel:\nregen (green), friction (orange)",
     [(452, 258), (300, 258)]),
    ((240, 292), "R", 640, "VSC / ABS", "light up; the wheel turns solid\nyellow (VSC) or red (ABS)",
     [(452, 298), (240, 298)]),
]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip().splitlines()[2])
    screen = mock.render(ROW).resize((480 * SCALE, 320 * SCALE), Image.NEAREST)
    img = Image.new("RGB", (W, H), CANVAS)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((SCREEN_X - 14, SCREEN_Y - 14, SCREEN_X + 480 * SCALE + 13,
                         SCREEN_Y + 320 * SCALE + 13), 18, fill=(24, 26, 30))
    img.paste(screen, (SCREEN_X, SCREEN_Y))
    d.text((W // 2, 30), "Reading the screen", font=mock.font(28), fill=INK, anchor="mm")
    for (sx, sy), side, ly, title, text, *bends in CALLOUTS:
        px, py = SCREEN_X + sx * SCALE, SCREEN_Y + sy * SCALE
        if side == "L":
            tx, anchor_x, line_x = 24, "la", SCREEN_X - 30
        else:
            tx, anchor_x, line_x = W - 24, "ra", SCREEN_X + 480 * SCALE + 30
        # Leader: from beside the label to the point, outlined so it shows on
        # both the white page and the dark screen.
        via = [(SCREEN_X + bx * SCALE, SCREEN_Y + by * SCALE) for bx, by in (bends[0] if bends else [])]
        pts = [(line_x, ly + 12), *via, (px, py)]
        d.line(pts, fill=(0, 0, 0), width=5, joint="curve")
        d.line(pts, fill=(255, 255, 255), width=2, joint="curve")
        d.ellipse((px - 6, py - 6, px + 6, py + 6), fill=(255, 255, 255), outline=(0, 0, 0), width=2)
        align = "left" if side == "L" else "right"
        d.text((tx, ly), title, font=T_TITLE, fill=INK, anchor=anchor_x)
        if text:
            d.multiline_text((tx, ly + 30), text, font=T_TEXT, fill=MUTED, anchor=anchor_x,
                             align=align, spacing=4)
    img.save(sys.argv[1], optimize=True)
    print(f"wrote {sys.argv[1]} ({W}x{H})")


if __name__ == "__main__":
    main()
