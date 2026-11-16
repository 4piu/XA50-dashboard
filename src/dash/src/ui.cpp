#include "ui.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_timer.h"

namespace ui {
namespace {

constexpr uint16_t rgb(uint32_t hex) {
  return static_cast<uint16_t>(((hex >> 8) & 0xF800) | ((hex >> 5) & 0x07E0) | ((hex >> 3) & 0x001F));
}

constexpr uint16_t kBackground = rgb(0x0A0C0F);
constexpr uint16_t kTrack = rgb(0x1C2026);
constexpr uint16_t kWhite = rgb(0xE8EAED);
constexpr uint16_t kGrey = rgb(0x8A9099);
constexpr uint16_t kDim = rgb(0x6B717A);
// Darker than the white friction and text so the fills read apart (user).
constexpr uint16_t kGreen = rgb(0x1E9E55);
constexpr uint16_t kBlue = rgb(0x1F7FC4);
// Palette: green = energy recovered, blue = battery power used, orange =
// force at the wheels (friction braking, driving force); white is for
// readings (text, RPM, steering).
constexpr uint16_t kOrange = rgb(0xFF8A1F);
constexpr uint16_t kMagenta = rgb(0xFF3DD8);
constexpr uint16_t kRed = rgb(0xE5484D);
constexpr uint16_t kRedZone = rgb(0x622E34);  // red at 35 % over the track
constexpr uint16_t kWheelOff = rgb(0x22272E);
constexpr uint16_t kAbs = rgb(0xE5232B);
constexpr uint16_t kVsc = rgb(0xFFD60A);  // clear yellow, apart from orange
constexpr uint16_t kLabelOff = rgb(0x16191E);
constexpr uint16_t kLabelOffText = rgb(0x3A4049);

lgfx::LGFX_Device* display = nullptr;
bool sprites_ok = true;
uint32_t frames = 0;
uint32_t busy_us = 0;

bool makeSprite(lgfx::LGFX_Sprite* sprite, int w, int h) {
  sprite->setColorDepth(16);
  if (sprite->createSprite(w, h) == nullptr) {
    printf("ui: no memory for a %dx%d sprite\n", w, h);
    sprites_ok = false;
    return false;
  }
  return true;
}

// Text in a fixed box, drawn through a sprite.
class TextBox {
 public:
  void begin(int x, int y, int w, int h, const lgfx::IFont* font, textdatum_t datum) {
    x_ = x;
    y_ = y;
    font_ = font;
    datum_ = datum;
    makeSprite(&sprite_, w, h);
  }

  void show(const char* text, uint16_t color, const lgfx::IFont* font = nullptr) {
    if (!font) font = font_;
    if (color == color_ && font == shown_font_ && std::strcmp(text, text_) == 0) return;
    std::snprintf(text_, sizeof(text_), "%s", text);
    color_ = color;
    shown_font_ = font;
    sprite_.fillScreen(kBackground);
    sprite_.setFont(font);
    sprite_.setTextDatum(textdatum_t::middle_left);
    sprite_.setTextColor(color);
    // Tabular digits: every digit gets the widest digit's cell, so numbers
    // keep their place as they change (the font's digits differ slightly).
    int digit_w = 0;
    char one[2] = {0, 0};
    for (char c = '0'; c <= '9'; ++c) {
      one[0] = c;
      const int cw = sprite_.textWidth(one);
      if (cw > digit_w) digit_w = cw;
    }
    int total = 0;
    for (const char* p = text; *p; ++p) {
      one[0] = *p;
      total += (*p >= '0' && *p <= '9') ? digit_w : sprite_.textWidth(one);
    }
    const int w = sprite_.width(), h = sprite_.height();
    int x = (w - total) / 2;
    if (datum_ == textdatum_t::middle_left) x = 0;
    if (datum_ == textdatum_t::middle_right) x = w - total;
    for (const char* p = text; *p; ++p) {
      one[0] = *p;
      const int cw = sprite_.textWidth(one);
      if (*p >= '0' && *p <= '9') {
        sprite_.drawString(one, x + (digit_w - cw) / 2, h / 2);
        x += digit_w;
      } else {
        sprite_.drawString(one, x, h / 2);
        x += cw;
      }
    }
    sprite_.pushSprite(display, x_, y_);
    ++drawn_;
  }

  static uint32_t drawn_;

 private:
  lgfx::LGFX_Sprite sprite_;
  int x_ = 0, y_ = 0;
  const lgfx::IFont* font_ = nullptr;
  const lgfx::IFont* shown_font_ = nullptr;
  textdatum_t datum_ = textdatum_t::middle_center;
  char text_[24] = "\x01";  // never matches, so the first show draws
  uint16_t color_ = 0;
};
uint32_t TextBox::drawn_ = 0;

int px(const view::Number& n, int length) {
  return n.valid ? static_cast<int>(std::lround(n.value * length)) : 0;
}

// A pedal bar at a screen edge: fill = what the car does, magenta tick and
// triangle = the driver's pedal. The sprite holds the bar and the triangle,
// plus room above the bar so a full pedal's triangle is not cut; at the
// bottom the triangle runs off the screen with its line.
class PedalBar {
 public:
  static constexpr int kBarW = 14, kTriW = 9, kW = kBarW + 1 + kTriW, kH = 236;
  static constexpr int kHalfTri = 6, kTop = kHalfTri;

  void begin(bool left, int y) {
    left_ = left;
    makeSprite(&sprite_, kW, kTop + kH);
    x_ = left ? 0 : 480 - kW;
    y_ = y - kTop;
  }

  // lower/upper: stacked fills from the bottom; tick: -1 hides it.
  void show(int lower, uint16_t lower_color, int upper, uint16_t upper_color, int tick) {
    if (lower == lower_ && upper == upper_ && tick == tick_ && lower_color == lower_color_) return;
    lower_ = lower;
    upper_ = upper;
    tick_ = tick;
    lower_color_ = lower_color;
    const int bar_x = left_ ? 0 : kW - kBarW;
    const int bottom = kTop + kH;  // the bar's bottom edge in the sprite
    sprite_.fillScreen(kBackground);
    sprite_.fillRect(bar_x, kTop, kBarW, kH, kTrack);
    if (lower > 0) sprite_.fillRect(bar_x, bottom - lower, kBarW, lower, lower_color);
    if (upper > 0) sprite_.fillRect(bar_x, bottom - lower - upper, kBarW, upper, upper_color);
    if (tick > 0) {
      // The line covers rows ty-1 and ty; the triangle's apex sits on it.
      const int ty = bottom - tick;
      sprite_.fillRect(bar_x, ty - 1, kBarW, 2, kMagenta);
      if (left_) {
        sprite_.fillTriangle(kBarW + 1, ty, kW - 1, ty - kHalfTri, kW - 1, ty + kHalfTri, kMagenta);
      } else {
        sprite_.fillTriangle(kTriW - 1, ty, 0, ty - kHalfTri, 0, ty + kHalfTri, kMagenta);
      }
    }
    sprite_.pushSprite(display, x_, y_);
  }

 private:
  lgfx::LGFX_Sprite sprite_;
  bool left_ = true;
  int x_ = 0, y_ = 0;
  int lower_ = -2, upper_ = -2, tick_ = -2;
  uint16_t lower_color_ = 0;
};

// A horizontal centre-zero bar: positive fills right, negative left.
class CenterBar {
 public:
  void begin(int x, int y, int w, int h, int track_y, int track_h) {
    makeSprite(&sprite_, w, h);
    x_ = x;
    y_ = y;
    track_y_ = track_y;
    track_h_ = track_h;
  }

  void show(int fill, uint16_t positive, uint16_t negative) {
    if (fill == fill_) return;
    fill_ = fill;
    const int w = sprite_.width(), half = w / 2;
    sprite_.fillScreen(kBackground);
    sprite_.fillRect(0, track_y_, w, track_h_, kTrack);
    if (fill > 0) sprite_.fillRect(half, track_y_, fill, track_h_, positive);
    if (fill < 0) sprite_.fillRect(half + fill, track_y_, -fill, track_h_, negative);
    sprite_.fillRect(half - 1, 0, 2, sprite_.height(), kDim);
    sprite_.pushSprite(display, x_, y_);
  }

 private:
  lgfx::LGFX_Sprite sprite_;
  int x_ = 0, y_ = 0, track_y_ = 0, track_h_ = 0;
  int fill_ = 1 << 20;
};

// A motor row's bar: RPM grows left from the centre (towards the RPM
// number), torque grows right (towards the torque number), both as absolute
// values; the colour is the power direction, for both halves.
class SplitBar {
 public:
  void begin(int x, int y, int w, int h, int track_y, int track_h) {
    makeSprite(&sprite_, w, h);
    x_ = x;
    y_ = y;
    track_y_ = track_y;
    track_h_ = track_h;
  }

  void show(int left, int right, uint16_t color) {
    if (left == left_ && right == right_ && color == color_) return;
    left_ = left;
    right_ = right;
    color_ = color;
    const int w = sprite_.width(), half = w / 2;
    sprite_.fillScreen(kBackground);
    sprite_.fillRect(0, track_y_, w, track_h_, kTrack);
    if (left > 0) sprite_.fillRect(half - 1 - left, track_y_, left, track_h_, color);
    if (right > 0) sprite_.fillRect(half + 1, track_y_, right, track_h_, color);
    sprite_.fillRect(half - 1, 0, 2, sprite_.height(), kDim);
    sprite_.pushSprite(display, x_, y_);
  }

  int halfLength() const { return sprite_.width() / 2 - 1; }

 private:
  lgfx::LGFX_Sprite sprite_;
  int x_ = 0, y_ = 0, track_y_ = 0, track_h_ = 0;
  int left_ = -1, right_ = -1;
  uint16_t color_ = 0;
};

class RpmBar {
 public:
  void begin() {
    makeSprite(&sprite_, 480, 18);
  }

  void show(int fill, bool red) {
    if (fill == fill_ && red == red_) return;
    fill_ = fill;
    red_ = red;
    const int red_x = static_cast<int>(480 * view::kRedZoneRpm / view::kRpmFull);
    sprite_.fillScreen(kTrack);
    sprite_.fillRect(red_x, 0, 480 - red_x, 18, kRedZone);
    if (fill > 0) sprite_.fillRect(0, 0, fill, 18, red ? kRed : kWhite);
    for (int k = 1; k < 6; ++k) sprite_.fillRect(480 * k / 6 - 1, 0, 2, 18, kBackground);
    sprite_.pushSprite(display, 0, 0);
  }

 private:
  lgfx::LGFX_Sprite sprite_;
  int fill_ = -1;
  bool red_ = false;
};

struct WheelState {
  uint16_t color = 0;
  int regen = -1;     // px from the bottom, green
  int friction = -1;  // px above the regen, orange
};

// Number with thousands separators and an ASCII minus.
void formatInt(float value, char* out, size_t size) {
  long v = std::lround(value);
  const bool negative = v < 0;
  if (negative) v = -v;
  char digits[16];
  const int n = std::snprintf(digits, sizeof(digits), "%ld", v);
  char buffer[24];
  int o = 0;
  if (negative) buffer[o++] = '-';
  for (int i = 0; i < n; ++i) {
    if (i > 0 && (n - i) % 3 == 0) buffer[o++] = ',';
    buffer[o++] = digits[i];
  }
  buffer[o] = 0;
  std::snprintf(out, size, "%s", buffer);
}

// Icons from the preview's SVG paths, scaled from their viewBox.
struct Pen {
  float x, y, scale;
  uint16_t color;
  float r;
  void line(float x0, float y0, float x1, float y1) const {
    display->drawWideLine(x + x0 * scale, y + y0 * scale, x + x1 * scale, y + y1 * scale, r, color);
  }
  void poly(const float* points, int count, bool closed) const {
    for (int i = 0; i + 1 < count; ++i) {
      line(points[2 * i], points[2 * i + 1], points[2 * i + 2], points[2 * i + 3]);
    }
    if (closed) line(points[2 * count - 2], points[2 * count - 1], points[0], points[1]);
  }
};

void drawOilIcon() {
  const Pen pen{4, 37, 34.0f / 32, kGrey, 0.95f};
  pen.line(3, 9, 8, 11);
  const float body[] = {8, 9, 12, 9, 14, 7, 18, 7, 20, 9, 23, 9, 29, 6, 23, 14, 8, 14};
  pen.poly(body, 9, true);
  const float cap[] = {13, 7, 13, 5, 16, 5};
  pen.poly(cap, 3, false);
  pen.line(29, 14, 29, 16.5f);
  display->fillCircle(4 + 29 * pen.scale, 37 + 17.3f * pen.scale, 1.3f * pen.scale, kGrey);
}

void drawInjectorIcon() {
  const Pen pen{350, 36, 26.0f / 24, kGrey, 0.95f};
  const float cap[] = {8, 2, 16, 2, 16, 7, 8, 7};
  pen.poly(cap, 4, true);
  const float body[] = {9, 7, 15, 7, 15, 14, 13, 17, 11, 17, 9, 14};
  pen.poly(body, 6, true);
  pen.line(12, 17, 12, 18.5f);
  pen.line(12, 21, 12, 22);
  pen.line(9, 20, 7.5f, 22);
  pen.line(15, 20, 16.5f, 22);
}

void drawAccelIcon() {
  const Pen pen{426, 282, 34.0f / 24, kDim, 1.4f};
  const float pedal[] = {8, 3, 16, 3, 15, 18, 9, 18};
  pen.poly(pedal, 4, true);
  pen.line(10, 7, 14, 7);
  pen.line(10, 10.5f, 14, 10.5f);
  pen.line(10, 14, 14, 14);
  pen.line(12, 18, 12, 21);
}

void drawBrakeIcon(uint16_t color) {
  const float s = 34.0f / 24, cx = 20 + 12 * s, cy = 282 + 12 * s;
  display->fillRect(20, 282, 34, 34, kBackground);
  display->fillArc(cx, cy, 6 * s - 1.4f, 6 * s + 1.4f, 0, 360, color);
  display->fillArc(cx, cy, 9.5f * s - 1.4f, 9.5f * s + 1.4f, 137, 223, color);
  display->fillArc(cx, cy, 9.5f * s - 1.4f, 9.5f * s + 1.4f, 317, 360, color);
  display->fillArc(cx, cy, 9.5f * s - 1.4f, 9.5f * s + 1.4f, 0, 43, color);
}

void drawLabel(int y, const char* text, bool on, uint16_t on_bg, uint16_t on_fg) {
  display->fillRoundRect(214, y, 52, 26, 4, on ? on_bg : kLabelOff);
  display->setFont(&fonts::FreeSansBold9pt7b);
  display->setTextDatum(textdatum_t::middle_center);
  display->setTextColor(on ? on_fg : kLabelOffText);
  display->drawString(text, 240, y + 13);
}

// Widgets.
RpmBar rpm_bar;
TextBox rpm_text, oil_text, inj_text;
TextBox motor_rpm[3], motor_nm[3];
SplitBar motor_bar[3];
CenterBar steering_bar;
PedalBar brake_bar, accel_bar;
TextBox tire_text[view::kWheelCount];
WheelState wheels[view::kWheelCount];
int8_t label_state[2] = {-1, -1};  // VSC, ABS
uint16_t brake_icon_color = 0;

constexpr int kMotorTop = 92, kMotorPitch = 36;
// About 16 px clear of the brake triangle (ends at x 24), as the torque
// numbers are of the accelerator's.
constexpr int kMotorLabelX = 40;
constexpr int kWheelX[] = {186, 280, 186, 280};
constexpr int kWheelY[] = {222, 222, 264, 264};

void drawStatic() {
  display->fillScreen(kBackground);
  drawOilIcon();
  drawInjectorIcon();
  drawAccelIcon();
  display->setFont(&fonts::Font2);
  display->setTextColor(kGrey);
  display->setTextDatum(textdatum_t::bottom_left);
  display->drawString("kPa", 108, 60);
  display->setFont(&fonts::Font2);
  display->setTextColor(kDim);
  display->setTextDatum(textdatum_t::top_right);
  display->drawString("RPM", 176, 74);
  display->setTextDatum(textdatum_t::top_left);
  display->drawString("Nm", 400, 74);
  static const char* const kMotorLabels[] = {"MG1", "MG2", "MGR"};
  display->setFont(&fonts::FreeSansBold9pt7b);
  display->setTextColor(kGrey);
  display->setTextDatum(textdatum_t::middle_left);
  for (int i = 0; i < 3; ++i) {
    display->drawString(kMotorLabels[i], kMotorLabelX, kMotorTop + i * kMotorPitch + 17);
  }
}

}  // namespace

bool begin(lgfx::LGFX_Device* device) {
  display = device;
  display->startWrite();
  drawStatic();
  rpm_bar.begin();
  rpm_text.begin(140, 22, 200, 48, &fonts::FreeSansBold24pt7b, textdatum_t::middle_center);
  oil_text.begin(44, 33, 62, 30, &fonts::FreeSansBold18pt7b, textdatum_t::middle_right);
  inj_text.begin(382, 36, 94, 26, &fonts::FreeSansBold12pt7b, textdatum_t::middle_left);
  for (int i = 0; i < 3; ++i) {
    const int y = kMotorTop + i * kMotorPitch;
    // Starts after the widest label ("MGR", about 42 px).
    motor_rpm[i].begin(kMotorLabelX + 46, y + 2, 176 - (kMotorLabelX + 46), 30,
                       &fonts::FreeSansBold12pt7b, textdatum_t::middle_right);
    motor_bar[i].begin(186, y + 5, 204, 24, 4, 16);
    motor_nm[i].begin(400, y + 2, 54, 30, &fonts::FreeSansBold12pt7b, textdatum_t::middle_left);
  }
  steering_bar.begin(66, 302, 348, 18, 8, 10);
  brake_bar.begin(true, 84);
  accel_bar.begin(false, 84);
  for (int w = 0; w < view::kWheelCount; ++w) {
    const bool right_aligned = w == view::kFl || w == view::kRl;
    tire_text[w].begin(right_aligned ? 106 : 302, kWheelY[w], 72, 30, &fonts::FreeSansBold12pt7b,
                       right_aligned ? textdatum_t::middle_right : textdatum_t::middle_left);
  }
  display->endWrite();
  return sprites_ok;
}

void render(const view::Model& m) {
  const int64_t started = esp_timer_get_time();
  char text[24];
  display->startWrite();

  // Engine.
  const bool engine_on = m.rpm.valid && m.rpm.value >= 1;
  rpm_bar.show(m.rpm.valid ? px(view::Number{true, m.rpm.value / view::kRpmFull}, 480) : 0,
               m.rpm.valid && m.rpm.value >= view::kRedZoneRpm);
  if (m.link == view::Link::kBusError) {
    rpm_text.show("BUS ERROR", kRed, &fonts::FreeSansBold12pt7b);
  } else if (m.link == view::Link::kNoData) {
    rpm_text.show("NO DATA", kGrey, &fonts::FreeSansBold12pt7b);
  } else if (m.rpm.valid) {
    formatInt(m.rpm.value, text, sizeof(text));
    rpm_text.show(text, kWhite);
  } else {
    rpm_text.show("--", kDim);
  }
  if (m.oil_kpa.valid) {
    const float kpa = m.oil_kpa.value > 999 ? 999 : m.oil_kpa.value;
    std::snprintf(text, sizeof(text), "%ld", std::lround(kpa));
    oil_text.show(text, engine_on ? kWhite : kDim);
  } else {
    oil_text.show("--", kDim);
  }
  static const char* const kInjection[] = {"PORT", "DIRECT", "EITHER", "OFF"};
  inj_text.show(m.injection >= 0 ? kInjection[m.injection] : "--",
                m.injection >= 0 && m.injection < 3 ? kWhite : kDim);

  // Motors.
  for (int i = 0; i < 3; ++i) {
    const view::Motor& motor = m.motors[i];
    if (motor.rpm.valid) {
      formatInt(motor.rpm.value, text, sizeof(text));
      motor_rpm[i].show(text, kWhite);
    } else {
      motor_rpm[i].show("--", kDim);
    }
    if (motor.nm.valid) {
      formatInt(motor.nm.value, text, sizeof(text));
      motor_nm[i].show(text, kWhite);
    } else {
      motor_nm[i].show("--", kDim);
    }
    // Halves: |RPM| left, |torque| right; colour: green generating, blue
    // consuming, grey with no power flowing either way.
    const int half = motor_bar[i].halfLength();
    const auto length = [half](const view::Number& n, float full) {
      if (!n.valid) return 0;
      const float f = std::fabs(n.value) / full;
      return static_cast<int>(std::lround((f > 1 ? 1 : f) * half));
    };
    const uint16_t color = motor.flow == view::Flow::kGenerating   ? kGreen
                           : motor.flow == view::Flow::kConsuming ? kBlue
                                                                  : kGrey;
    motor_bar[i].show(length(motor.rpm, motor.full_rpm), length(motor.nm, motor.full_nm), color);
  }

  // Pedal bars and steering.
  const int regen = px(m.brake_regen, PedalBar::kH);
  int friction = px(m.brake_friction, PedalBar::kH);
  if (regen + friction > PedalBar::kH) friction = PedalBar::kH - regen;
  const int brake_tick = m.brake_pedal.valid && m.brake_pedal.value > 0 ? px(m.brake_pedal, PedalBar::kH) : -1;
  brake_bar.show(regen, kGreen, friction, kOrange, brake_tick);
  const int accel_tick = m.accel_pedal.valid && m.accel_pedal.value > 0 ? px(m.accel_pedal, PedalBar::kH) : -1;
  accel_bar.show(px(m.accel_force, PedalBar::kH), kOrange, 0, kOrange, accel_tick);
  steering_bar.show(px(m.steering, 174), kWhite, kWhite);

  const bool friction_on = m.brake_friction.valid && m.brake_friction.value * view::kFrictionFullMpa > view::kFrictionOnMpa;
  const bool regen_on = m.brake_regen.valid && m.brake_regen.value * view::kRegenFullNm > view::kRegenOnNm;
  const uint16_t icon = friction_on ? kOrange : (regen_on ? kGreen : kDim);
  if (icon != brake_icon_color) {
    drawBrakeIcon(icon);
    brake_icon_color = icon;
  }

  // Wheels, like the brake bar: green = the axle's regen from the bottom,
  // orange = friction pressure above it; solid yellow VSC, solid red ABS.
  bool any_vsc = false, any_abs = false;
  for (int w = 0; w < view::kWheelCount; ++w) {
    any_vsc |= m.vsc[w];
    any_abs |= m.abs[w];
    WheelState state;
    state.color = m.abs[w] ? kAbs : (m.vsc[w] ? kVsc : kWheelOff);
    const bool solid = state.color != kWheelOff;
    state.regen = solid ? 0 : px(m.wheel_regen[w], 30);
    state.friction = solid ? 0 : px(m.wheel_friction[w], 30);
    if (state.regen + state.friction > 30) state.friction = 30 - state.regen;
    if (state.color != wheels[w].color || state.regen != wheels[w].regen ||
        state.friction != wheels[w].friction) {
      wheels[w] = state;
      const int x = kWheelX[w], y = kWheelY[w];
      display->fillRect(x, y, 14, 30, kBackground);  // clears the corners
      display->fillRoundRect(x, y, 14, 30, 3, state.color);
      // Fills keep the rounded shape: the same rect, clipped to their part.
      if (state.regen > 0) {
        display->setClipRect(x, y + 30 - state.regen, 14, state.regen);
        display->fillRoundRect(x, y, 14, 30, 3, kGreen);
        display->clearClipRect();
      }
      if (state.friction > 0) {
        display->setClipRect(x, y + 30 - state.regen - state.friction, 14, state.friction);
        display->fillRoundRect(x, y, 14, 30, 3, kOrange);
        display->clearClipRect();
      }
    }
    if (m.tire_psi[w].valid) {
      std::snprintf(text, sizeof(text), "%.1f", m.tire_psi[w].value);
      tire_text[w].show(text, kWhite);
    } else {
      tire_text[w].show("--", kDim);
    }
  }
  if (label_state[0] != any_vsc) {
    drawLabel(224, "VSC", any_vsc, kVsc, 0x0000);
    label_state[0] = any_vsc;
  }
  if (label_state[1] != any_abs) {
    drawLabel(266, "ABS", any_abs, kAbs, 0xFFFF);
    label_state[1] = any_abs;
  }

  display->endWrite();
  ++frames;
  busy_us += static_cast<uint32_t>(esp_timer_get_time() - started);
}

void takeStats(uint32_t* frame_count, uint32_t* busy) {
  *frame_count = frames;
  *busy = busy_us;
  frames = 0;
  busy_us = 0;
}

}  // namespace ui
