"""Render an animated GIF of the dashboard from an SD card drive log.

Usage: python tools/mock-gif.py OUT.gif START_S END_S LOG.CSV [LOG.CSV ...]

START_S and END_S are seconds since boot (the log's ms column / 1000).

A mock for the README: it redraws the screen's layout with Pillow from the
logged values, following src/dash/src/ui.cpp and view.cpp, but it is not the
firmware's rendering (fonts and small details differ). The scales below are
copied from view.hpp; update them together.

Needs Pillow (uv run --with pillow python tools/mock-gif.py ...).
"""

import math
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

# view.hpp
RPM_FULL, RED_ZONE = 6000, 5700
PEDAL_FULL_MM, FRICTION_FULL_MPA, REGEN_FULL_NM = 58, 9, 200
FORCE_FULL_KN, STEER_FULL_DEG, MOTOR_FULL_RPM = 6, 500, 15000
MOTOR_FULL_NM = {"mg1": 100, "mg2": 202, "rear_motor": 121}
FLOW_MIN_KW, FRICTION_ON_MPA, REGEN_ON_NM = 0.5, 0.3, 5


def rgb(h):
    return ((h >> 16) & 255, (h >> 8) & 255, h & 255)


BG, TRACK, WHITE, GREY, DIM = rgb(0x0A0C0F), rgb(0x1C2026), rgb(0xE8EAED), rgb(0x8A9099), rgb(0x6B717A)
GREEN, BLUE, ORANGE, MAGENTA = rgb(0x1E9E55), rgb(0x1F7FC4), rgb(0xFF8A1F), rgb(0xFF3DD8)
RED, RED_ZONE_C, WHEEL_OFF = rgb(0xE5484D), rgb(0x622E34), rgb(0x22272E)
ABS_C, VSC_C, LABEL_OFF, LABEL_OFF_TEXT = rgb(0xE5232B), rgb(0xFFD60A), rgb(0x16191E), rgb(0x3A4049)


def font(size, bold=True):
    names = (["arialbd.ttf", "DejaVuSans-Bold.ttf"] if bold else ["arial.ttf", "DejaVuSans.ttf"])
    for name in names:
        for folder in ("C:/Windows/Fonts", "/usr/share/fonts/truetype/dejavu", "/Library/Fonts"):
            path = Path(folder) / name
            if path.exists():
                return ImageFont.truetype(str(path), size)
    return ImageFont.load_default()


F_RPM, F_OIL, F_NUM, F_LABEL, F_UNIT = font(44), font(30), font(21), font(15), font(13, False)


def load(paths):
    rows = []
    for path in paths:
        header = None
        for line in open(path, encoding="utf-8"):
            if line.startswith("H,"):
                header = line.strip().split(",")[1:]
            elif line.startswith("D,") and header:
                fields = line.strip().split(",")[1:]
                if len(fields) == len(header):
                    rows.append({h: (float(v) if v else None) for h, v in zip(header, fields)})
    return rows


def frac(value, full, signed=False):
    if value is None:
        return None
    return max(-1.0 if signed else 0.0, min(1.0, value / full))


def px(f, length):
    return 0 if f is None else round(f * length)


def thousands(v):
    return f"{round(v):,}"


def line_pen(d, ox, oy, s, pts, color, width, closed=False):
    pts = [(ox + x * s, oy + y * s) for x, y in pts]
    if closed:
        pts.append(pts[0])
    d.line(pts, fill=color, width=width, joint="curve")


def draw_static(d):
    s = 34 / 32  # oil can
    line_pen(d, 4, 37, s, [(3, 9), (8, 11)], GREY, 2)
    line_pen(d, 4, 37, s, [(8, 9), (12, 9), (14, 7), (18, 7), (20, 9), (23, 9), (29, 6), (23, 14), (8, 14)], GREY, 2, True)
    line_pen(d, 4, 37, s, [(13, 7), (13, 5), (16, 5)], GREY, 2)
    line_pen(d, 4, 37, s, [(29, 14), (29, 16.5)], GREY, 2)
    d.ellipse((4 + 29 * s - 1.5, 37 + 17.3 * s - 1.5, 4 + 29 * s + 1.5, 37 + 17.3 * s + 1.5), fill=GREY)
    s = 26 / 24  # injector
    line_pen(d, 350, 36, s, [(8, 2), (16, 2), (16, 7), (8, 7)], GREY, 2, True)
    line_pen(d, 350, 36, s, [(9, 7), (15, 7), (15, 14), (13, 17), (11, 17), (9, 14)], GREY, 2, True)
    for a, b in [((12, 17), (12, 18.5)), ((12, 21), (12, 22)), ((9, 20), (7.5, 22)), ((15, 20), (16.5, 22))]:
        line_pen(d, 350, 36, s, [a, b], GREY, 2)
    s = 34 / 24  # accelerator pedal
    line_pen(d, 426, 282, s, [(8, 3), (16, 3), (15, 18), (9, 18)], DIM, 3, True)
    for y in (7, 10.5, 14):
        line_pen(d, 426, 282, s, [(10, y), (14, y)], DIM, 3)
    line_pen(d, 426, 282, s, [(12, 18), (12, 21)], DIM, 3)
    d.text((108, 60), "kPa", font=F_UNIT, fill=GREY, anchor="ls")
    d.text((176, 74), "RPM", font=F_UNIT, fill=DIM, anchor="rt")
    d.text((400, 74), "Nm", font=F_UNIT, fill=DIM, anchor="lt")
    for i, label in enumerate(("MG1", "MG2", "MGR")):
        d.text((40, 92 + i * 36 + 17), label, font=F_LABEL, fill=GREY, anchor="lm")


def draw_brake_icon(d, color):
    s = 34 / 24
    cx, cy = 20 + 12 * s, 282 + 12 * s
    r = 6 * s
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=color, width=3)
    r = 9.5 * s
    box = (cx - r, cy - r, cx + r, cy + r)
    d.arc(box, 137, 223, fill=color, width=3)
    d.arc(box, 317, 43, fill=color, width=3)


def pedal_bar(d, left, lower, lower_color, upper, upper_color, tick):
    top, h, w = 84, 236, 14
    x = 0 if left else 480 - w
    d.rectangle((x, top, x + w - 1, top + h - 1), fill=TRACK)
    if lower > 0:
        d.rectangle((x, top + h - lower, x + w - 1, top + h - 1), fill=lower_color)
    if upper > 0:
        d.rectangle((x, top + h - lower - upper, x + w - 1, top + h - lower - 1), fill=upper_color)
    if tick > 0:
        ty = top + h - tick
        d.rectangle((x, ty - 1, x + w - 1, ty), fill=MAGENTA)
        if left:
            d.polygon([(15, ty), (23, ty - 6), (23, ty + 6)], fill=MAGENTA)
        else:
            d.polygon([(464, ty), (456, ty - 6), (456, ty + 6)], fill=MAGENTA)


def wheel(d, x, y, color, regen, friction):
    d.rounded_rectangle((x, y, x + 13, y + 29), 3, fill=color)
    mask = Image.new("L", (14, 30), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, 13, 29), 3, fill=255)
    for height, base, fill in ((regen, 0, GREEN), (friction, regen, ORANGE)):
        if height > 0:
            part = Image.new("RGB", (14, 30), fill)
            clip = Image.new("L", (14, 30), 0)
            ImageDraw.Draw(clip).rectangle((0, 30 - base - height, 13, 30 - base - 1), fill=255)
            clip = Image.composite(mask, Image.new("L", (14, 30), 0), clip)
            d._image.paste(part, (x, y), clip)


def render(r):
    img = Image.new("RGB", (480, 320), BG)
    d = ImageDraw.Draw(img)
    d._image = img
    draw_static(d)
    g = r.get
    rpm = g("engine_rpm")
    live = any(g(k) is not None for k in ("engine_rpm", "brake_pedal_mm", "accelerator_pct", "mg2_rpm"))

    # RPM bar and number
    red_x = round(480 * RED_ZONE / RPM_FULL)
    d.rectangle((0, 0, 479, 17), fill=TRACK)
    d.rectangle((red_x, 0, 479, 17), fill=RED_ZONE_C)
    fill = px(frac(rpm, RPM_FULL), 480)
    if fill:
        d.rectangle((0, 0, fill - 1, 17), fill=RED if rpm >= RED_ZONE else WHITE)
    for k in range(1, 6):
        d.rectangle((480 * k // 6 - 1, 0, 480 * k // 6, 17), fill=BG)
    if not live:
        d.text((240, 46), "NO DATA", font=F_NUM, fill=GREY, anchor="mm")
    else:
        d.text((240, 46), thousands(rpm) if rpm is not None else "--", font=F_RPM,
               fill=WHITE if rpm is not None else DIM, anchor="mm")
    engine_on = rpm is not None and rpm >= 1
    oil = g("oil_pressure_kpa")
    d.text((105, 48), str(round(min(oil, 999))) if oil is not None else "--", font=F_OIL,
           fill=WHITE if engine_on and oil is not None else DIM, anchor="rm")
    inj = g("injection_mode")
    if rpm is not None and rpm < 1:
        inj_text, inj_color = "OFF", DIM
    elif inj is not None and 0 <= inj <= 2:
        inj_text, inj_color = ("PORT", "DIRECT", "EITHER")[int(inj)], WHITE
    else:
        inj_text, inj_color = "--", DIM
    d.text((382, 49), inj_text, font=F_NUM, fill=inj_color, anchor="lm")

    # Motor rows: |RPM| left, |torque| right, coloured by power direction
    for i, name in enumerate(("mg1", "mg2", "rear_motor")):
        y = 92 + i * 36
        mrpm, mnm = g(f"{name}_rpm"), g(f"{name}_nm")
        d.text((176, y + 17), thousands(mrpm) if mrpm is not None else "--", font=F_NUM,
               fill=WHITE if mrpm is not None else DIM, anchor="rm")
        d.text((400, y + 17), thousands(mnm) if mnm is not None else "--", font=F_NUM,
               fill=WHITE if mnm is not None else DIM, anchor="lm")
        color = GREY
        if mrpm is not None and mnm is not None:
            kw = mnm * mrpm * 2 * math.pi / 60 / 1000
            if abs(kw) >= FLOW_MIN_KW:
                color = BLUE if kw > 0 else GREEN
        bx, by, half = 186, y + 5, 101
        d.rectangle((bx, by + 4, bx + 203, by + 19), fill=TRACK)
        left = px(None if mrpm is None else min(abs(mrpm) / MOTOR_FULL_RPM, 1), half)
        right = px(None if mnm is None else min(abs(mnm) / MOTOR_FULL_NM[name], 1), half)
        if left:
            d.rectangle((bx + 101 - left, by + 4, bx + 100, by + 19), fill=color)
        if right:
            d.rectangle((bx + 103, by + 4, bx + 102 + right, by + 19), fill=color)
        d.rectangle((bx + 101, by, bx + 102, by + 23), fill=DIM)

    # Pedal bars
    rf, rr = g("regen_front_nm"), g("regen_rear_nm")
    regen_nm = abs(rf or 0) + abs(rr or 0) if rf is not None and rr is not None else None
    regen = px(frac(regen_nm, REGEN_FULL_NM), 236)
    mc = g("master_cylinder_mpa")
    friction = min(px(frac(mc, FRICTION_FULL_MPA), 236), 236 - regen)
    pedal = g("brake_pedal_mm")
    brake_tick = px(frac(pedal, PEDAL_FULL_MM), 236) if pedal else -1
    pedal_bar(d, True, regen, GREEN, friction, ORANGE, brake_tick)
    acc = g("accelerator_pct")
    pedal_bar(d, False, px(frac(g("driving_force_kn"), FORCE_FULL_KN), 236), ORANGE, 0, ORANGE,
              px(frac(acc, 100), 236) if acc else -1)
    friction_on = mc is not None and mc > FRICTION_ON_MPA
    regen_on = regen_nm is not None and regen_nm > REGEN_ON_NM
    draw_brake_icon(d, ORANGE if friction_on else (GREEN if regen_on else DIM))

    # Steering, positive to the left on the car; the bar fills toward the turn
    d.rectangle((66, 310, 66 + 347, 319), fill=TRACK)
    steer = g("steering_deg")
    s = px(frac(None if steer is None else -steer, STEER_FULL_DEG, True), 174)
    if s > 0:
        d.rectangle((66 + 174, 310, 66 + 174 + s - 1, 319), fill=WHITE)
    elif s < 0:
        d.rectangle((66 + 174 + s, 310, 66 + 173, 319), fill=WHITE)
    d.rectangle((66 + 173, 302, 66 + 174, 319), fill=DIM)

    # Wheels and tires
    pos = {"fl": (186, 222), "fr": (280, 222), "rl": (186, 264), "rr": (280, 264)}
    any_vsc = any_abs = False
    for w, (x, y) in pos.items():
        vsc, ab = (g(f"vsc_{w}_active") or 0) >= 1, (g(f"abs_{w}_active") or 0) >= 1
        any_vsc |= vsc
        any_abs |= ab
        color = ABS_C if ab else (VSC_C if vsc else WHEEL_OFF)
        axle = rf if w in ("fl", "fr") else rr
        wr = px(frac(None if axle is None else abs(axle), REGEN_FULL_NM), 30) if color == WHEEL_OFF else 0
        wf = px(frac(g(f"wheel_{w}_mpa"), FRICTION_FULL_MPA), 30) if color == WHEEL_OFF else 0
        wheel(d, x, y, color, wr, min(wf, 30 - wr))
    for label, y, on, bg, fg in (("VSC", 224, any_vsc, VSC_C, (0, 0, 0)), ("ABS", 266, any_abs, ABS_C, (255, 255, 255))):
        d.rounded_rectangle((214, y, 265, y + 25), 4, fill=bg if on else LABEL_OFF)
        d.text((240, y + 13), label, font=F_LABEL, fill=fg if on else LABEL_OFF_TEXT, anchor="mm")
    names = {1: "fl", 2: "fr", 3: "rl", 4: "rr"}
    psi = {}
    for slot in range(1, 5):
        code, raw = g(f"tire_{slot}_position"), g(f"tire_{slot}_pressure")
        if code in (1, 2, 3, 4) and raw is not None and 1 <= raw <= 254:
            psi[names[int(code)]] = raw / 4 - 7
    for w, (x, y) in pos.items():
        right_aligned = w in ("fl", "rl")
        text = f"{psi[w]:.1f}" if w in psi else "--"
        color = WHITE if w in psi else DIM
        if right_aligned:
            d.text((177, y + 15), text, font=F_NUM, fill=color, anchor="rm")
        else:
            d.text((302, y + 15), text, font=F_NUM, fill=color, anchor="lm")
    return img


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__.strip().splitlines()[2])
    out, start, end = sys.argv[1], float(sys.argv[2]) * 1000, float(sys.argv[3]) * 1000
    rows = [r for r in load(sys.argv[4:]) if start <= r["ms"] <= end]
    if not rows:
        sys.exit("no rows in that time range")
    frames, durations = [], []
    for i, r in enumerate(rows):
        frames.append(render(r).quantize(colors=48, method=Image.Quantize.MEDIANCUT))
        nxt = rows[i + 1]["ms"] if i + 1 < len(rows) else r["ms"] + 140
        durations.append(int(min(max(nxt - r["ms"], 40), 400)))
    frames[0].save(out, save_all=True, append_images=frames[1:], duration=durations, loop=0,
                   optimize=True, disposal=1)
    print(f"wrote {out}: {len(frames)} frames, {sum(durations) / 1000:.1f} s")


if __name__ == "__main__":
    main()
