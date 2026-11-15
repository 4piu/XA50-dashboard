// XA50 dashboard. Step 1: profile, acquisition, store, and a plain table of
// every signal with its state, to measure the real refresh rate on the car
// before the designed interface is drawn.

#include <cmath>
#include <cstdio>
#include <cstring>

#include "acquisition.hpp"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "profile.generated.hpp"
#include "store.hpp"
#include "xa50_board.hpp"

namespace {

constexpr uint32_t kSpiWriteHz = 80000000;
constexpr ledc_timer_t kBacklightTimer = LEDC_TIMER_2;
constexpr ledc_channel_t kBacklightChannel = LEDC_CHANNEL_4;
// Above hearing: at 5 kHz the 8002A amplifier picked the PWM up as a whine.
constexpr uint32_t kBacklightPwmHz = 25000;

constexpr int kRowHeight = 16;
constexpr int kTableTop = 32;
constexpr int kRows = (320 - kTableTop) / kRowHeight;  // per column
constexpr int kColumnWidth = 240;

constexpr uint16_t kBackground = 0x0000;
constexpr uint16_t kValidColor = 0xFFFF;
constexpr uint16_t kStaleColor = 0x7BEF;
constexpr uint16_t kErrorColor = 0xF800;
constexpr uint16_t kInvalidColor = 0xFFE0;
constexpr uint16_t kUnsupportedColor = 0x07FF;
constexpr uint16_t kNoneColor = 0x4208;

xa50_board::Display display(kSpiWriteHz, true, false);

struct Cell {
  char text[40];
  uint16_t color;
};
Cell cells[profile::kSignalCount];
char status_text[2][64];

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

void setBacklight(uint32_t duty) {
  ledc_set_duty(LEDC_HIGH_SPEED_MODE, kBacklightChannel, duty);
  ledc_update_duty(LEDC_HIGH_SPEED_MODE, kBacklightChannel);
}

// The backlight follows the meter rheostat (user, 2026-11-08) with a gamma
// curve and a floor, so the lowest knob setting is dim but readable. Without
// a fresh rheostat value the last brightness stays.
void updateBacklight(uint32_t now) {
  static uint32_t last_duty = 0;
  const store::Sample sample = store::get(profile::kRheostatPct);
  if (store::shown(sample, profile::kRheostatPct, now) != store::Shown::kValid) return;
  float level = sample.value / 100.0f;
  level = level < 0 ? 0 : (level > 1 ? 1 : level);
  const uint32_t duty = 12 + static_cast<uint32_t>(243 * level * level);
  if (duty != last_duty) {
    setBacklight(duty);
    last_duty = duty;
  }
}

const char* unitText(const char* unit) {
  return std::strcmp(unit, "\xC2\xB0") == 0 ? "deg" : unit;
}

void formatCell(size_t s, uint32_t now, Cell* cell) {
  const auto id = static_cast<profile::SignalId>(s);
  const profile::Signal& signal = profile::kSignals[s];
  const store::Sample sample = store::get(id);
  const store::Shown shown = store::shown(sample, id, now);
  char value[12];
  switch (shown) {
    case store::Shown::kNone:
      std::snprintf(value, sizeof(value), "-");
      cell->color = kNoneColor;
      break;
    case store::Shown::kError:
      std::snprintf(value, sizeof(value), "ERR");
      cell->color = kErrorColor;
      break;
    case store::Shown::kInvalid:
      std::snprintf(value, sizeof(value), "BAD");
      cell->color = kInvalidColor;
      break;
    case store::Shown::kUnsupported:
      std::snprintf(value, sizeof(value), "N/A");
      cell->color = kUnsupportedColor;
      break;
    case store::Shown::kValid:
    case store::Shown::kStale:
      if (std::fabs(sample.value) >= 1000 || std::fabs(sample.value - std::round(sample.value)) < 1e-6f) {
        std::snprintf(value, sizeof(value), "%.0f", sample.value);
      } else {
        std::snprintf(value, sizeof(value), "%.2f", sample.value);
      }
      cell->color = shown == store::Shown::kValid ? kValidColor : kStaleColor;
      break;
  }
  std::snprintf(cell->text, sizeof(cell->text), "%-17.17s%8s %-4.4s", signal.id, value,
                unitText(signal.unit));
}

void drawCell(size_t s) {
  const int x = static_cast<int>(s / kRows) * kColumnWidth;
  const int y = kTableTop + static_cast<int>(s % kRows) * kRowHeight;
  display.setTextColor(cells[s].color, kBackground);
  display.drawString(cells[s].text, x, y);
}

void renderTable(uint32_t now) {
  for (size_t s = 0; s < profile::kSignalCount; ++s) {
    Cell cell;
    formatCell(s, now, &cell);
    if (cell.color != cells[s].color || std::strcmp(cell.text, cells[s].text) != 0) {
      cells[s] = cell;
      drawCell(s);
    }
  }
}

void renderStatus() {
  const store::Health health = store::health();
  char lines[2][64];
  std::snprintf(lines[0], sizeof(lines[0]), "XA50 dash  list %.7s  log %s", profile::kSourceCommit,
                acquisition::logging() ? "on " : "off");
  const uint32_t hz10 = health.fast_cycle_ms ? 10000 / health.fast_cycle_ms : 0;
  std::snprintf(lines[1], sizeof(lines[1]),
                "%3lu reads/s  cycle %3lu ms %2lu.%lu Hz  to %lu busy %lu R%lu%s",
                static_cast<unsigned long>(health.reads_per_second),
                static_cast<unsigned long>(health.fast_cycle_ms),
                static_cast<unsigned long>(hz10 / 10), static_cast<unsigned long>(hz10 % 10),
                static_cast<unsigned long>(health.timeouts),
                static_cast<unsigned long>(health.busy_replies),
                static_cast<unsigned long>(health.driver_restarts), health.bus_ok ? "" : " BUS");
  for (int i = 0; i < 2; ++i) {
    if (std::strcmp(lines[i], status_text[i]) == 0) continue;
    std::strcpy(status_text[i], lines[i]);
    display.setTextColor(i == 1 && !health.bus_ok ? kErrorColor : kValidColor, kBackground);
    display.drawString(lines[i], 0, i * kRowHeight);
  }
}

}  // namespace

extern "C" void app_main() {
  initBacklight();
  display.init();
  display.setRotation(xa50_board::kRotation);
  display.setColorDepth(16);
  display.fillScreen(kBackground);
  display.setFont(&fonts::AsciiFont8x16);
  // Pad every string to its full width so shorter text erases longer text.
  display.setTextPadding(kColumnWidth);

  acquisition::start({xa50_board::kCanTx, xa50_board::kCanRx, false});
  std::printf("dash: console keys: l = toggle the per-cycle CSV log\n");

  uint32_t next_status_ms = 0;
  while (true) {
    const uint32_t now = nowMs();
    renderTable(now);
    if (static_cast<int32_t>(now - next_status_ms) >= 0) {
      display.setTextPadding(480);
      renderStatus();
      display.setTextPadding(kColumnWidth);
      next_status_ms = now + 500;
    }
    updateBacklight(now);
    if (std::getchar() == 'l') acquisition::setLogging(!acquisition::logging());
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}
