// XA50 dashboard: acquisition (its own task) fills the store; this loop
// builds the view model from the store and draws it.

#include <cstdio>

#include "acquisition.hpp"
#include "demo.hpp"
#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "profile.generated.hpp"
#include "store.hpp"
#include "ui.hpp"
#include "view.hpp"
#include "xa50_board.hpp"

namespace {

constexpr uint32_t kSpiWriteHz = 80000000;
constexpr ledc_timer_t kBacklightTimer = LEDC_TIMER_2;
constexpr ledc_channel_t kBacklightChannel = LEDC_CHANNEL_4;
// Above hearing: at 5 kHz the 8002A amplifier picked the PWM up as a whine.
constexpr uint32_t kBacklightPwmHz = 25000;
constexpr uint32_t kFrameMs = 33;

xa50_board::Display display(kSpiWriteHz, true, false);

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void initBacklight() {
  ledc_timer_config_t timer = {};
  timer.speed_mode = LEDC_HIGH_SPEED_MODE;
  timer.duty_resolution = LEDC_TIMER_8_BIT;
  timer.timer_num = kBacklightTimer;
  timer.freq_hz = kBacklightPwmHz;
  timer.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&timer));
  ledc_channel_config_t channel = {};
  channel.gpio_num = xa50_board::kLcdBacklight;
  channel.speed_mode = LEDC_HIGH_SPEED_MODE;
  channel.channel = kBacklightChannel;
  channel.timer_sel = kBacklightTimer;
  channel.duty = 255;
  ESP_ERROR_CHECK(ledc_channel_config(&channel));
}

// The backlight follows the meter rheostat (user, 2026-11-08) with a gamma
// curve and a floor, so the lowest knob setting is dim but readable. Without
// a fresh rheostat value the last brightness stays.
void updateBacklight(uint32_t now) {
  static uint32_t last_duty = 255;
  const store::Sample sample = store::get(profile::kRheostatPct);
  if (store::shown(sample, profile::kRheostatPct, now) != store::Shown::kValid) return;
  float level = sample.value / 100.0f;
  level = level < 0 ? 0 : (level > 1 ? 1 : level);
  const uint32_t duty = 12 + static_cast<uint32_t>(243 * level * level);
  if (duty != last_duty) {
    ledc_set_duty(LEDC_HIGH_SPEED_MODE, kBacklightChannel, duty);
    ledc_update_duty(LEDC_HIGH_SPEED_MODE, kBacklightChannel);
    last_duty = duty;
  }
}

bool demo_on = false;
size_t demo_index = 0;

void showDemoStatus() {
  char text[40];
  std::snprintf(text, sizeof(text), "DEMO  %s", demo::name(demo_index));
  ui::setStatus(demo_on ? text : "", 0);
}

void handleKey(int key) {
  switch (key) {
    case 'l':
      acquisition::setLogging(!acquisition::logging());
      break;
    case 'd':
      demo_on = !demo_on;
      acquisition::setPaused(demo_on);
      store::clear();
      showDemoStatus();
      std::printf("dash: demo %s\n", demo_on ? demo::name(demo_index) : "off");
      break;
    case 'n':
      if (!demo_on) break;
      demo_index = (demo_index + 1) % demo::count();
      showDemoStatus();
      std::printf("dash: demo %s\n", demo::name(demo_index));
      break;
  }
}

}  // namespace

extern "C" void app_main() {
  initBacklight();
  display.init();
  display.setRotation(xa50_board::kRotation);
  display.setColorDepth(16);
  if (!ui::begin(&display)) std::printf("dash: some widgets have no sprite\n");
  std::printf("dash: free heap %u bytes after the UI\n",
              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)));

  acquisition::start({xa50_board::kCanTx, xa50_board::kCanRx, false});
  std::printf("dash: console keys: l = CSV log, d = demo on/off, n = next demo\n");

  uint32_t next_stats_ms = nowMs() + 5000;
  while (true) {
    const uint32_t now = nowMs();
    if (demo_on) demo::apply(demo_index, now);
    ui::render(view::build(now));
    updateBacklight(now);
    handleKey(std::getchar());

    if (static_cast<int32_t>(now - next_stats_ms) >= 0) {
      uint32_t frames = 0, busy_us = 0;
      ui::takeStats(&frames, &busy_us);
      std::printf("U,%lu,frames=%lu,draw_ms_avg=%lu.%lu,draw_ms_total=%lu\n",
                  static_cast<unsigned long>(now), static_cast<unsigned long>(frames),
                  static_cast<unsigned long>(frames ? busy_us / frames / 1000 : 0),
                  static_cast<unsigned long>(frames ? busy_us / frames / 100 % 10 : 0),
                  static_cast<unsigned long>(busy_us / 1000));
      next_stats_ms = now + 5000;
    }
    const uint32_t spent = nowMs() - now;
    vTaskDelay(pdMS_TO_TICKS(spent < kFrameMs ? kFrameMs - spent : 1));
  }
}
