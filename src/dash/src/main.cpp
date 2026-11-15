// XA50 dashboard: acquisition (its own task) fills the store; this loop
// builds the view model from the store and draws it.

#include <cstdio>

#include "acquisition.hpp"
#include "demo.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "lights.hpp"
#include "logger.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "profile.generated.hpp"
#include "store.hpp"
#include "ui.hpp"
#include "view.hpp"
#include "xa50_board.hpp"

namespace {

constexpr uint32_t kSpiWriteHz = 80000000;
constexpr uint32_t kFrameMs = 33;

xa50_board::Display display(kSpiWriteHz, true, false);

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

bool demo_on = false;
size_t demo_index = 0;

void handleKey(int key) {
  switch (key) {
    case 'l':
      acquisition::setLogging(!acquisition::logging());
      break;
    case 'd':
      demo_on = !demo_on;
      acquisition::setPaused(demo_on);
      store::clear();
      std::printf("dash: demo %s\n", demo_on ? demo::name(demo_index) : "off");
      break;
    case 'f':
      logger::requestListing();
      break;
    case 'n':
      if (!demo_on) break;
      demo_index = (demo_index + 1) % demo::count();
      std::printf("dash: demo %s\n", demo::name(demo_index));
      break;
  }
}

}  // namespace

extern "C" void app_main() {
  lights::begin();
  display.init();
  display.setRotation(xa50_board::kRotation);
  display.setColorDepth(16);
  if (!ui::begin(&display)) std::printf("dash: some widgets have no sprite\n");
  std::printf("dash: free heap %u bytes after the UI\n",
              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_8BIT)));

  logger::start();
  acquisition::start({xa50_board::kCanTx, xa50_board::kCanRx, false});
  std::printf("dash: console keys: l = CSV log, d = demo on/off, n = next demo, f = SD files\n");

  uint32_t next_stats_ms = nowMs() + 5000;
  while (true) {
    const uint32_t now = nowMs();
    if (demo_on) demo::apply(demo_index, now);
    const view::Model model = view::build(now);
    ui::render(model);
    lights::update(now, model.rheostat, model.link, demo_on);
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
