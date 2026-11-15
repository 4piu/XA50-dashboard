#include "lights.hpp"

#include <cstdint>

#include "driver/ledc.h"
#include "xa50_board.hpp"

namespace lights {
namespace {

// One timer for the backlight and the LED: 25 kHz is above hearing (at
// 5 kHz the 8002A amplifier picked the backlight PWM up as a whine), and
// 11 bits gives fine steps at the dim end.
constexpr ledc_mode_t kMode = LEDC_HIGH_SPEED_MODE;
constexpr ledc_timer_t kTimer = LEDC_TIMER_2;
constexpr ledc_timer_bit_t kBits = LEDC_TIMER_11_BIT;
constexpr uint32_t kMaxDuty = (1 << 11) - 1;
constexpr uint32_t kPwmHz = 25000;
constexpr ledc_channel_t kBacklight = LEDC_CHANNEL_4;
constexpr ledc_channel_t kRed = LEDC_CHANNEL_5;
constexpr ledc_channel_t kGreen = LEDC_CHANNEL_6;
constexpr ledc_channel_t kBlue = LEDC_CHANNEL_7;

// The dimmest level, as perceived lightness (L* 10 is about 1.1 % light).
// Tune on the car: the lowest knob setting should be dim but readable.
constexpr float kMinLightness = 10;
// The LED is much brighter than the screen; it uses this share of its range.
constexpr float kLedMax = 0.5f;
constexpr uint32_t kFadeMs = 80;  // time constant: ~250 ms to settle
constexpr uint32_t kBootBlinkMs = 1500;

// Until the rheostat answers, the screen starts at its dimmest (no bright
// flash at night) and goes to full after kNoRheostatMs without a value.
constexpr uint32_t kNoRheostatMs = 3000;
float level = -1;         // current backlight output, 0..1 (-1: not set)
float target_lightness = 0;
bool had_rheostat = false;
uint32_t last_ms = 0;
uint32_t last_backlight_duty = UINT32_MAX;
uint32_t last_led[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};

void channel(ledc_channel_t ch, int gpio, uint32_t duty) {
  ledc_channel_config_t config = {};
  config.gpio_num = gpio;
  config.speed_mode = kMode;
  config.channel = ch;
  config.timer_sel = kTimer;
  config.duty = duty;
  ESP_ERROR_CHECK(ledc_channel_config(&config));
}

void write(ledc_channel_t ch, uint32_t duty, uint32_t* last) {
  if (duty == *last) return;
  ledc_set_duty(kMode, ch, duty);
  ledc_update_duty(kMode, ch);
  *last = duty;
}

uint32_t duty(float fraction) {
  if (fraction < 0) fraction = 0;
  if (fraction > 1) fraction = 1;
  return static_cast<uint32_t>(fraction * kMaxDuty + 0.5f);
}

// CIE 1976: relative luminance for lightness L* (0..100).
float luminance(float l) {
  if (l <= 8) return l / 903.3f;
  const float f = (l + 16) / 116;
  return f * f * f;
}

}  // namespace

float output(float lightness) {
  if (lightness < 0) lightness = 0;
  if (lightness > 1) lightness = 1;
  return luminance(kMinLightness + (100 - kMinLightness) * lightness);
}

void begin() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = kMode;
  timer.duty_resolution = kBits;
  timer.timer_num = kTimer;
  timer.freq_hz = kPwmHz;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&timer));
  channel(kBacklight, xa50_board::kLcdBacklight, duty(output(0)));
  // The LED is common-anode: a GPIO high (full duty) is off.
  channel(kRed, xa50_board::kRgbLedRed, kMaxDuty);
  channel(kGreen, xa50_board::kRgbLedGreen, kMaxDuty);
  channel(kBlue, xa50_board::kRgbLedBlue, kMaxDuty);
}

void update(uint32_t now, const view::Number& rheostat, view::Link link, bool demo) {
  if (rheostat.valid) {
    target_lightness = rheostat.value;
    had_rheostat = true;
  } else if (!had_rheostat && now > kNoRheostatMs) {
    target_lightness = 1;
  }
  const float target = output(target_lightness);
  if (level < 0) level = target;
  const uint32_t dt = last_ms ? now - last_ms : 0;
  last_ms = now;
  level += (target - level) * (dt >= kFadeMs * 4 ? 1.0f : static_cast<float>(dt) / (kFadeMs + dt));
  write(kBacklight, duty(level), &last_backlight_duty);

  // Status: off when all is well. Green blink at boot, blue in demo, red
  // while the controller cannot send, amber while no module answers.
  float r = 0, g = 0, b = 0;
  if (now < kBootBlinkMs) {
    g = (now / 250) % 2 ? 1 : 0;
  } else if (demo) {
    b = 1;
  } else if (link == view::Link::kBusError) {
    r = 1;
  } else if (link == view::Link::kNoData) {
    r = 1;
    g = 0.35f;
  }
  const float scale = kLedMax * level;
  write(kRed, kMaxDuty - duty(r * scale), &last_led[0]);
  write(kGreen, kMaxDuty - duty(g * scale), &last_led[1]);
  write(kBlue, kMaxDuty - duty(b * scale), &last_led[2]);
}

}  // namespace lights
