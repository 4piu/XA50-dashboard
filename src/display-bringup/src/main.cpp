#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <LovyanGFX.hpp>

#include "runtime.hpp"

#ifndef LCD_USE_DMA
#define LCD_USE_DMA 0
#endif

#ifndef TOUCH_DIAGNOSTIC
#define TOUCH_DIAGNOSTIC 0
#endif

#ifndef SPEAKER_DIAGNOSTIC
#define SPEAKER_DIAGNOSTIC 0
#endif

#if SPEAKER_DIAGNOSTIC && !NATIVE_ESP_IDF
#error "The speaker diagnostic is implemented for native ESP-IDF only"
#endif

#if SPEAKER_DIAGNOSTIC
#include "driver/dac_cosine.h"
#endif

namespace board {
constexpr int kLcdMosi = 13;
constexpr int kLcdMiso = 12;
constexpr int kLcdSclk = 14;
constexpr int kLcdCs = 15;
constexpr int kLcdDc = 2;
constexpr int kLcdBacklight = 27;
constexpr int kRgbLedRed = 4;
constexpr int kRgbLedGreen = 16;
constexpr int kRgbLedBlue = 17;
#if TOUCH_DIAGNOSTIC
constexpr int kTouchSda = 33;
constexpr int kTouchScl = 32;
constexpr int kTouchReset = 25;
constexpr int kTouchI2cPort = 1;
constexpr int kTouchI2cAddress = 0x5D;
constexpr uint32_t kTouchI2cHz = 400000;
#endif
#if NATIVE_ESP_IDF
constexpr int kRgbLedRedPwmChannel = 5;
constexpr int kRgbLedGreenPwmChannel = 6;
constexpr int kRgbLedBluePwmChannel = 7;
#else
constexpr int kRgbLedRedPwmChannel = 13;
constexpr int kRgbLedGreenPwmChannel = 14;
constexpr int kRgbLedBluePwmChannel = 15;
#endif
constexpr uint32_t kRgbLedPwmHz = 5000;
#if SPEAKER_DIAGNOSTIC
// GPIO26 is DAC channel 1 and feeds the 8002A amplifier input. GPIO25 (DAC
// channel 0) is the touch reset and must stay untouched.
constexpr int kSpeaker = 26;
#endif
constexpr uint32_t kSpiWriteHz = LCD_SPI_FREQUENCY;
constexpr uint32_t kSpiReadHz = 16000000;
constexpr bool kUseDma = LCD_USE_DMA != 0;
constexpr int kNativeWidth = 320;
constexpr int kNativeHeight = 480;
}  // namespace board

class BoardDisplay final : public lgfx::LGFX_Device {
 public:
  BoardDisplay() {
    {
      auto config = bus_.config();
      config.spi_host = SPI2_HOST;
      config.spi_mode = 0;
      config.freq_write = board::kSpiWriteHz;
      config.freq_read = board::kSpiReadHz;
      config.spi_3wire = false;
      config.use_lock = true;
      // On current ESP-IDF versions, any nonzero value requests an available
      // SPI DMA channel rather than hard-coding channel ownership.
      config.dma_channel = board::kUseDma ? 1 : 0;
      config.pin_sclk = board::kLcdSclk;
      config.pin_mosi = board::kLcdMosi;
      config.pin_miso = board::kLcdMiso;
      config.pin_dc = board::kLcdDc;
      bus_.config(config);
      panel_.setBus(&bus_);
    }

    {
      auto config = panel_.config();
      config.pin_cs = board::kLcdCs;
      config.pin_rst = -1;
      config.pin_busy = -1;
      config.memory_width = board::kNativeWidth;
      config.memory_height = board::kNativeHeight;
      config.panel_width = board::kNativeWidth;
      config.panel_height = board::kNativeHeight;
      config.offset_x = 0;
      config.offset_y = 0;
      config.offset_rotation = 0;
      config.readable = true;
      config.invert = true;
      config.rgb_order = false;
      config.dlen_16bit = false;
      config.bus_shared = false;
      panel_.config(config);
    }

#if TOUCH_DIAGNOSTIC
    {
      auto config = touch_.config();
      config.x_min = 0;
      config.x_max = board::kNativeWidth - 1;
      config.y_min = 0;
      config.y_max = board::kNativeHeight - 1;
      config.bus_shared = false;
      config.offset_rotation = 0;
      // This fixture's GT911 INT trace is tied to ground. Leaving pin_int
      // disconnected in software forces polling and, critically, prevents
      // the driver from ever attempting to drive the physical line.
      config.pin_int = -1;
      config.pin_rst = board::kTouchReset;
      config.i2c_port = board::kTouchI2cPort;
      config.i2c_addr = board::kTouchI2cAddress;
      config.freq = board::kTouchI2cHz;
      config.pin_sda = board::kTouchSda;
      config.pin_scl = board::kTouchScl;
      touch_.config(config);
      panel_.setTouch(&touch_);
    }
#endif

    setPanel(&panel_);
  }

#if TOUCH_DIAGNOSTIC
  bool initTouchController() { return touch_.init(); }

  int touchAddress() const { return touch_.config().i2c_addr; }

  bool readTouchRegister(uint16_t reg, uint8_t* data, size_t length) const {
    const uint8_t address[] = {static_cast<uint8_t>(reg >> 8),
                               static_cast<uint8_t>(reg)};
    return lgfx::i2c::transactionWriteRead(
               board::kTouchI2cPort, touchAddress(), address,
               sizeof(address), data, length, board::kTouchI2cHz)
        .has_value();
  }
#endif

 private:
  lgfx::Bus_SPI bus_;
  lgfx::Panel_ST7796 panel_;
#if TOUCH_DIAGNOSTIC
  lgfx::Touch_GT911 touch_;
#endif
};

BoardDisplay display;

class ActiveLowRgbLed final {
 public:
  void begin() {
    runtime::configurePwmTimer(board::kRgbLedPwmHz);
    configureChannel(board::kRgbLedRed, board::kRgbLedRedPwmChannel);
    configureChannel(board::kRgbLedGreen, board::kRgbLedGreenPwmChannel);
    configureChannel(board::kRgbLedBlue, board::kRgbLedBluePwmChannel);
    setRgb(0, 0, 0);
  }

  // Inputs are conventional light intensities: 0 is off and 255 is maximum.
  // PWM duty is inverted because each LED cathode is driven by its GPIO.
  void setRgb(uint8_t red, uint8_t green, uint8_t blue) {
    runtime::writePwm(board::kRgbLedRedPwmChannel, invert(red));
    runtime::writePwm(board::kRgbLedGreenPwmChannel, invert(green));
    runtime::writePwm(board::kRgbLedBluePwmChannel, invert(blue));
  }

  void off() { setRgb(0, 0, 0); }

 private:
  static uint8_t invert(uint8_t intensity) { return 255U - intensity; }

  static void configureChannel(int pin, int channel) {
    runtime::configureOutput(pin, true);
    // Establish the inactive duty before connecting PWM to avoid a bright
    // startup flash on this common-anode, active-low LED.
    runtime::attachPwm(pin, channel, board::kRgbLedPwmHz, 255);
  }
};

ActiveLowRgbLed status_led;

#if SPEAKER_DIAGNOSTIC
// Plays a queue of short tones without blocking the main loop. Tones come
// from the DAC's hardware cosine generator: a clean sine with only four
// volume steps (0, -6, -12, -18 dB). Even -18 dB is clearly audible through
// the 8002A; finer volume needs DMA sample playback.
class SpeakerSequencer final {
 public:
  enum class Source : uint8_t { kSilence, kSine };

  struct Tone {
    Source source;
    uint32_t frequency_hz;
    dac_cosine_atten_t attenuation;
    uint32_t duration_ms;
    const char* label;
  };

  void begin() {
    gpio_reset_pin(static_cast<gpio_num_t>(board::kSpeaker));
    gpio_pullup_dis(static_cast<gpio_num_t>(board::kSpeaker));
  }

  void play(const Tone* tones, size_t count) {
    releaseSine();
    queue_ = tones;
    queue_length_ = count;
    next_index_ = 0;
    tone_ends_ms_ = runtime::milliseconds();
    playing_ = true;
  }

  bool playing() const { return playing_; }

  void update(uint32_t now) {
    if (!playing_ || static_cast<int32_t>(now - tone_ends_ms_) < 0) {
      return;
    }
    releaseSine();
    if (next_index_ >= queue_length_) {
      playing_ = false;
      return;
    }
    const Tone& tone = queue_[next_index_++];
    start(tone);
    tone_ends_ms_ = now + tone.duration_ms;
  }

 private:
  void start(const Tone& tone) {
    if (tone.label != nullptr) {
      runtime::logPrintf("speaker: %s\n", tone.label);
    }
    if (tone.source == Source::kSine) {
      dac_cosine_config_t config = {};
      config.chan_id = DAC_CHAN_1;
      config.freq_hz = tone.frequency_hz;
      config.clk_src = DAC_COSINE_CLK_SRC_DEFAULT;
      config.atten = tone.attenuation;
      config.phase = DAC_COSINE_PHASE_0;
      config.offset = 0;
      config.flags.force_set_freq = true;
      if (dac_cosine_new_channel(&config, &sine_) != ESP_OK ||
          dac_cosine_start(sine_) != ESP_OK) {
        runtime::logLine("speaker: DAC cosine start FAILED");
        releaseSine();
      }
    }
  }

  void releaseSine() {
    if (sine_ == nullptr) {
      return;
    }
    dac_cosine_stop(sine_);
    dac_cosine_del_channel(sine_);
    sine_ = nullptr;
  }

  const Tone* queue_ = nullptr;
  size_t queue_length_ = 0;
  size_t next_index_ = 0;
  uint32_t tone_ends_ms_ = 0;
  bool playing_ = false;
  dac_cosine_handle_t sine_ = nullptr;
};

using Tone = SpeakerSequencer::Tone;
using ToneSource = SpeakerSequencer::Source;

const Tone kSpeakerSelfTest[] = {
    {ToneSource::kSine, 1000, DAC_COSINE_ATTEN_DB_18, 80, "boot chirp, -18 dB"},
    {ToneSource::kSine, 2000, DAC_COSINE_ATTEN_DB_18, 80, nullptr},
};

const Tone kSpeakerTapBeep[] = {
    {ToneSource::kSine, 2000, DAC_COSINE_ATTEN_DB_18, 60, nullptr},
};

SpeakerSequencer speaker;
#endif

#if TOUCH_DIAGNOSTIC
enum class TestMode : uint8_t {
  kTouch = 0,
};
#else
enum class TestMode : uint8_t {
  kSolid = 0,
  kMovingBar = 1,
  kFastBarGraph = 2,
  kPieGauge = 3,
};
#endif

#if TOUCH_DIAGNOSTIC
TestMode mode = TestMode::kTouch;
#else
TestMode mode = TestMode::kSolid;
#endif
uint32_t mode_started_ms = 0;
uint32_t last_frame_ms = 0;
uint32_t frames = 0;
uint64_t submit_us_total = 0;
uint32_t submit_us_max = 0;
uint64_t submitted_pixels_total = 0;
bool dma_transaction_open = false;
int previous_bar_x = -1;
int bar_direction = 1;
int previous_fast_fill = 0;
int fast_bar_direction = 1;
int previous_pie_phase = 0;
int pie_direction = 1;

#if TOUCH_DIAGNOSTIC
constexpr uint32_t kTouchIdlePollMs = 40;
constexpr uint32_t kTouchActivePollMs = 12;
constexpr uint32_t kTouchReleaseTailMs = 150;
constexpr size_t kTouchPointCapacity = 5;
constexpr int kTouchMarkerRadius = 12;
constexpr uint16_t kTouchBackground = 0x10A2;
constexpr uint16_t kTouchGrid = 0x528A;
constexpr uint16_t kTouchMarkerColors[kTouchPointCapacity] = {
    TFT_CYAN, TFT_YELLOW, TFT_MAGENTA, TFT_GREEN, TFT_ORANGE};

uint32_t next_touch_poll_ms = 0;
uint32_t last_touch_active_ms = 0;
uint32_t touch_poll_count = 0;
uint32_t touch_event_count = 0;
uint32_t last_touch_report_ms = 0;
uint8_t previous_touch_count = 0;
lgfx::touch_point_t previous_touch_points[kTouchPointCapacity];
#endif

constexpr uint32_t kSolidDurationMs = 1500;
constexpr uint32_t kBarDurationMs = 15000;
constexpr uint32_t kFrameIntervalMs = 16;
constexpr int kBarWidth = 30;
constexpr int kBarHeight = 170;
constexpr int kBarY = 82;
constexpr int kBarStepPx = 4;
constexpr int kDirtyMaxWidth = kBarWidth + kBarStepPx;

constexpr uint32_t kFastBarDurationMs = 15000;
constexpr int kFastBarX = 20;
constexpr int kFastBarY = 126;
constexpr int kFastBarWidth = 440;
constexpr int kFastBarHeight = 48;
constexpr int kFastBarInset = 2;
constexpr int kFastBarInnerWidth = kFastBarWidth - 2 * kFastBarInset;
constexpr int kFastBarInnerHeight = kFastBarHeight - 2 * kFastBarInset;
constexpr int kFastBarStepPx = 12;

constexpr uint32_t kPieDurationMs = 15000;
constexpr int kPieSize = 160;
constexpr int kPieX = 160;
constexpr int kPieY = 82;
constexpr int kPieRadius = 76;
constexpr int kPieInnerRadius = kPieRadius - 3;
constexpr int kPiePhaseStep = 6;
constexpr uint16_t kPieOutside = 0xFFFF;
constexpr uint16_t kPieEdgeMap = 0xFFFE;

constexpr size_t kDirtyBufferPixels = 8192;

constexpr uint16_t kBackground = 0xF79E;
constexpr uint16_t kBarColor = 0x04DF;
constexpr uint16_t kBarEdge = 0xFFFF;
constexpr uint16_t kTrackColor = 0x2945;
constexpr uint16_t kGaugeColor = 0xFD20;
constexpr uint16_t kGaugeEdge = 0xFFFF;

// All dynamic phases share one DMA-capable staging buffer. The largest tested
// dirty window is checked before use rather than allocating a full framebuffer.
alignas(4) uint16_t dirty_pixels[kDirtyBufferPixels];

// Each inner-circle pixel stores its clockwise phase from 12 o'clock (0..255).
// Pixels outside the changing pie interior use kPieOutside.
uint16_t pie_phase_map[kPieSize * kPieSize];

const uint16_t kSolidColors[] = {
    TFT_BLACK,
    TFT_WHITE,
    TFT_RED,
    TFT_GREEN,
    TFT_BLUE,
    0xF81F,
    0xFFE0,
    0x07FF,
};

size_t solid_index = 0;

#if !TOUCH_DIAGNOSTIC
void beginSolidTest();
void beginFastBarGraphTest();
void beginPieGaugeTest();
#endif

void finishDmaTransfer(bool wait) {
  if (!dma_transaction_open) {
    return;
  }
  if (wait) {
    display.waitDMA();
  } else if (display.dmaBusy()) {
    return;
  }
  display.endWrite();
  dma_transaction_open = false;
}

void resetFrameStats() {
  last_frame_ms = 0;
  frames = 0;
  submit_us_total = 0;
  submit_us_max = 0;
  submitted_pixels_total = 0;
}

void submitDirtyWindow(int x, int y, int width, int height) {
  const size_t pixels = static_cast<size_t>(width) * height;
  if (pixels == 0 || pixels > kDirtyBufferPixels) {
    runtime::logPrintf("ERROR dirty window %dx%d exceeds %u-pixel buffer\n", width,
                  height, static_cast<unsigned>(kDirtyBufferPixels));
    return;
  }

  const uint32_t submit_started_us = runtime::microseconds();
  if (board::kUseDma) {
    display.startWrite();
    dma_transaction_open = true;
    display.pushImageDMA(x, y, width, height, dirty_pixels);
  } else {
    display.pushImage(x, y, width, height, dirty_pixels);
  }
  const uint32_t submit_us = runtime::microseconds() - submit_started_us;
  submit_us_total += submit_us;
  submit_us_max = std::max(submit_us_max, submit_us);
  submitted_pixels_total += pixels;
  ++frames;
}

void reportFrameStats(const char* name, uint32_t elapsed_ms) {
  finishDmaTransfer(true);
  const float elapsed_seconds = elapsed_ms / 1000.0F;
  const uint32_t submit_us_mean =
      frames == 0 ? 0 : static_cast<uint32_t>(submit_us_total / frames);
  const uint32_t pixels_mean = frames == 0
                                   ? 0
                                   : static_cast<uint32_t>(
                                         submitted_pixels_total / frames);
  const uint32_t estimated_wire_us = static_cast<uint32_t>(
      (static_cast<uint64_t>(pixels_mean) * 16U * 1000000U) /
      board::kSpiWriteHz);
  runtime::logPrintf(
      "%s complete: %lu frames, %.1f fps, pixels/frame=%lu, estimated wire=%lu us, submit mean=%lu us max=%lu us\n",
      name, static_cast<unsigned long>(frames), frames / elapsed_seconds,
      static_cast<unsigned long>(pixels_mean),
      static_cast<unsigned long>(estimated_wire_us),
      static_cast<unsigned long>(submit_us_mean),
      static_cast<unsigned long>(submit_us_max));
}

#if !TOUCH_DIAGNOSTIC
void beginSolidTest() {
  finishDmaTransfer(true);
  mode = TestMode::kSolid;
  solid_index = 0;
  mode_started_ms = runtime::milliseconds();
  display.fillScreen(kSolidColors[solid_index]);
  runtime::logLine("TEST solid fills: inspect for fixed pixels and color errors");
}

void drawMovingBarBackground() {
  display.fillScreen(kBackground);
  display.setTextColor(TFT_BLACK, kBackground);
  display.setTextDatum(textdatum_t::top_center);
  char label[48];
  snprintf(label, sizeof(label), "ONE WINDOW / %s / %lu MHz",
           board::kUseDma ? "DMA" : "SYNC",
           static_cast<unsigned long>(board::kSpiWriteHz / 1000000U));
  display.drawString(label, display.width() / 2, 12);
  display.drawRect(8, kBarY - 2, display.width() - 16, kBarHeight + 4,
                   TFT_DARKGREY);
}

void beginMovingBarTest() {
  mode = TestMode::kMovingBar;
  mode_started_ms = runtime::milliseconds();
  resetFrameStats();
  previous_bar_x = 10;
  bar_direction = 1;
  drawMovingBarBackground();
  runtime::logPrintf("TEST moving bar: one pixel window via %s\n",
                board::kUseDma ? "DMA" : "synchronous SPI");
}

void updateSolidTest(uint32_t now) {
  if (now - mode_started_ms < kSolidDurationMs) {
    return;
  }

  ++solid_index;
  mode_started_ms = now;
  if (solid_index < (sizeof(kSolidColors) / sizeof(kSolidColors[0]))) {
    display.fillScreen(kSolidColors[solid_index]);
    runtime::logPrintf("solid=%u\n", static_cast<unsigned>(solid_index));
    return;
  }

  beginMovingBarTest();
}

void updateMovingBarTest(uint32_t now) {
  if (now - mode_started_ms >= kBarDurationMs) {
    reportFrameStats("moving-block", now - mode_started_ms);
    beginFastBarGraphTest();
    return;
  }

  if (now - last_frame_ms < kFrameIntervalMs) {
    return;
  }
  last_frame_ms = now;

  // The buffer submitted by the previous frame must remain unchanged until
  // DMA completion. This normally returns immediately after the 16 ms frame
  // interval because a 34x170 transfer is much shorter than one frame.
  finishDmaTransfer(true);

  const int left_limit = 10;
  const int right_limit = display.width() - 10 - kBarWidth;
  int bar_x = previous_bar_x + bar_direction * kBarStepPx;
  if (bar_x >= right_limit) {
    bar_x = right_limit;
    bar_direction = -1;
  } else if (bar_x <= left_limit) {
    bar_x = left_limit;
    bar_direction = 1;
  }

  const int dirty_left = std::min(previous_bar_x, bar_x);
  const int dirty_right = std::max(previous_bar_x, bar_x) + kBarWidth;
  const int dirty_width = dirty_right - dirty_left;
  const int local_bar_x = bar_x - dirty_left;

  for (int y = 0; y < kBarHeight; ++y) {
    uint16_t* row = &dirty_pixels[y * dirty_width];
    for (int x = 0; x < dirty_width; ++x) {
      row[x] = kBackground;
    }
    for (int x = 0; x < kBarWidth; ++x) {
      row[local_bar_x + x] =
          (x == 0 || x == kBarWidth - 1) ? kBarEdge : kBarColor;
    }
  }

  submitDirtyWindow(dirty_left, kBarY, dirty_width, kBarHeight);

  previous_bar_x = bar_x;
}

void drawFastBarGraphBackground() {
  display.fillScreen(kBackground);
  display.setTextColor(TFT_BLACK, kBackground);
  display.setTextDatum(textdatum_t::top_center);
  display.drawString("FAST EDGE-UPDATED BAR / 62.5 FPS", display.width() / 2,
                     20);
  display.fillRect(kFastBarX, kFastBarY, kFastBarWidth, kFastBarHeight,
                   kTrackColor);
  display.drawRect(kFastBarX - 1, kFastBarY - 1, kFastBarWidth + 2,
                   kFastBarHeight + 2, TFT_DARKGREY);
}

void beginFastBarGraphTest() {
  mode = TestMode::kFastBarGraph;
  mode_started_ms = runtime::milliseconds();
  resetFrameStats();
  previous_fast_fill = 0;
  fast_bar_direction = 1;
  drawFastBarGraphBackground();
  runtime::logLine(
      "TEST fast bar graph: only the changing leading-edge strip is sent");
}

void updateFastBarGraphTest(uint32_t now) {
  if (now - mode_started_ms >= kFastBarDurationMs) {
    reportFrameStats("fast-bar-graph", now - mode_started_ms);
    beginPieGaugeTest();
    return;
  }
  if (now - last_frame_ms < kFrameIntervalMs) {
    return;
  }
  last_frame_ms = now;
  finishDmaTransfer(true);

  int fill = previous_fast_fill + fast_bar_direction * kFastBarStepPx;
  if (fill >= kFastBarInnerWidth) {
    fill = kFastBarInnerWidth;
    fast_bar_direction = -1;
  } else if (fill <= 0) {
    fill = 0;
    fast_bar_direction = 1;
  }

  const int changed_left = std::min(previous_fast_fill, fill);
  const int changed_width = std::abs(fill - previous_fast_fill);
  const uint16_t color = fill > previous_fast_fill ? kGaugeColor : kTrackColor;
  for (int i = 0; i < changed_width * kFastBarInnerHeight; ++i) {
    dirty_pixels[i] = color;
  }
  submitDirtyWindow(kFastBarX + kFastBarInset + changed_left,
                    kFastBarY + kFastBarInset, changed_width,
                    kFastBarInnerHeight);
  previous_fast_fill = fill;
}

uint16_t piePixelColor(uint16_t map_value, int fill_phase) {
  if (map_value == kPieOutside) {
    return kBackground;
  }
  if (map_value == kPieEdgeMap) {
    return kGaugeEdge;
  }
  return fill_phase > 0 && map_value <= fill_phase ? kGaugeColor
                                                   : kTrackColor;
}

void initializePiePhaseMap() {
  constexpr float kTwoPi = 6.28318530718F;
  const int center = kPieSize / 2;
  for (int y = 0; y < kPieSize; ++y) {
    for (int x = 0; x < kPieSize; ++x) {
      const int dx = x - center;
      const int dy = y - center;
      const int radius_squared = dx * dx + dy * dy;
      uint16_t value = kPieOutside;
      if (radius_squared <= kPieRadius * kPieRadius) {
        value = kPieEdgeMap;
      }
      if (radius_squared <= kPieInnerRadius * kPieInnerRadius) {
        float angle = atan2f(static_cast<float>(dx), static_cast<float>(-dy));
        if (angle < 0.0F) {
          angle += kTwoPi;
        }
        value = static_cast<uint16_t>(angle * 255.0F / kTwoPi);
      }
      pie_phase_map[y * kPieSize + x] = value;
    }
  }
}

void drawPieGaugeBackground() {
  display.fillScreen(kBackground);
  display.setTextColor(TFT_BLACK, kBackground);
  display.setTextDatum(textdatum_t::top_center);
  display.drawString("PIE GAUGE / CHANGED SECTOR ONLY", display.width() / 2,
                     16);
  display.fillCircle(kPieX + kPieSize / 2, kPieY + kPieSize / 2,
                     kPieRadius, kGaugeEdge);
  display.fillCircle(kPieX + kPieSize / 2, kPieY + kPieSize / 2,
                     kPieInnerRadius, kTrackColor);
}

void beginPieGaugeTest() {
  mode = TestMode::kPieGauge;
  mode_started_ms = runtime::milliseconds();
  resetFrameStats();
  previous_pie_phase = 0;
  pie_direction = 1;
  drawPieGaugeBackground();
  runtime::logLine(
      "TEST pie gauge: compose the changed sector's bounding window");
}

void updatePieGaugeTest(uint32_t now) {
  if (now - mode_started_ms >= kPieDurationMs) {
    reportFrameStats("pie-gauge", now - mode_started_ms);
    beginSolidTest();
    return;
  }
  if (now - last_frame_ms < kFrameIntervalMs) {
    return;
  }
  last_frame_ms = now;
  finishDmaTransfer(true);

  int phase = previous_pie_phase + pie_direction * kPiePhaseStep;
  if (phase >= 255) {
    phase = 255;
    pie_direction = -1;
  } else if (phase <= 0) {
    phase = 0;
    pie_direction = 1;
  }

  int left = kPieSize;
  int top = kPieSize;
  int right = -1;
  int bottom = -1;
  for (int y = 0; y < kPieSize; ++y) {
    for (int x = 0; x < kPieSize; ++x) {
      const uint16_t map_value = pie_phase_map[y * kPieSize + x];
      if (piePixelColor(map_value, phase) !=
          piePixelColor(map_value, previous_pie_phase)) {
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x);
        bottom = std::max(bottom, y);
      }
    }
  }

  if (right >= left && bottom >= top) {
    const int width = right - left + 1;
    const int height = bottom - top + 1;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const uint16_t map_value =
            pie_phase_map[(top + y) * kPieSize + left + x];
        dirty_pixels[y * width + x] = piePixelColor(map_value, phase);
      }
    }
    submitDirtyWindow(kPieX + left, kPieY + top, width, height);
  }
  previous_pie_phase = phase;
}
#endif

#if TOUCH_DIAGNOSTIC
void reportTouchIdentity() {
  uint8_t identity[11] = {};
  if (!display.readTouchRegister(0x8140, identity, sizeof(identity))) {
    runtime::logLine("GT911 identity read failed");
    return;
  }
  char product[5] = {};
  memcpy(product, identity, 4);
  const uint16_t firmware = identity[4] | (identity[5] << 8);
  const uint16_t x_resolution = identity[6] | (identity[7] << 8);
  const uint16_t y_resolution = identity[8] | (identity[9] << 8);
  runtime::logPrintf(
      "GT911 product=%s firmware=0x%04X configured=%ux%u vendor=0x%02X\n",
      product, firmware, x_resolution, y_resolution, identity[10]);
}

void drawTouchBackground() {
  display.fillScreen(kTouchBackground);
  for (int x = 0; x < display.width(); x += 40) {
    display.drawFastVLine(x, 0, display.height(), kTouchGrid);
  }
  for (int y = 0; y < display.height(); y += 40) {
    display.drawFastHLine(0, y, display.width(), kTouchGrid);
  }
  display.setTextColor(TFT_WHITE, kTouchBackground);
  display.setTextDatum(textdatum_t::top_center);
  display.drawString("GT911 POLLING / DRAW WITH UP TO 5 FINGERS",
                     display.width() / 2, 10);
  display.setTextDatum(textdatum_t::bottom_center);
  display.drawString(SPEAKER_DIAGNOSTIC
                         ? "SDA 33 / SCL 32 / RST 25 / SPEAKER 26: TAP TO BEEP"
                         : "SDA 33 / SCL 32 / RST 25 / INT UNUSED",
                     display.width() / 2, display.height() - 8);
}

void eraseTouchMarker(const lgfx::touch_point_t& point) {
  display.fillCircle(point.x, point.y, kTouchMarkerRadius + 1,
                     kTouchBackground);
  // The diagnostic grid is deliberately not restored under erased markers.
  // This makes each bounded update a single small LCD operation.
}

void drawTouchMarker(const lgfx::touch_point_t& point, size_t index) {
  const uint16_t color = kTouchMarkerColors[index % kTouchPointCapacity];
  display.fillCircle(point.x, point.y, kTouchMarkerRadius, color);
  display.drawCircle(point.x, point.y, kTouchMarkerRadius, TFT_WHITE);
  display.drawLine(point.x - 5, point.y, point.x + 5, point.y, TFT_BLACK);
  display.drawLine(point.x, point.y - 5, point.x, point.y + 5, TFT_BLACK);
}

void updateTouchDiagnostic(uint32_t now) {
  if (static_cast<int32_t>(now - next_touch_poll_ms) < 0) {
    return;
  }

  finishDmaTransfer(true);
  lgfx::touch_point_t points[kTouchPointCapacity];
  const uint8_t count = display.getTouch(points, kTouchPointCapacity);
  const uint8_t old_count = previous_touch_count;
  ++touch_poll_count;

  for (uint8_t i = 0; i < old_count; ++i) {
    eraseTouchMarker(previous_touch_points[i]);
  }
  for (uint8_t i = 0; i < count; ++i) {
    drawTouchMarker(points[i], i);
    previous_touch_points[i] = points[i];
  }
#if SPEAKER_DIAGNOSTIC
  if (count > 0 && old_count == 0 && !speaker.playing()) {
    speaker.play(kSpeakerTapBeep,
                 sizeof(kSpeakerTapBeep) / sizeof(kSpeakerTapBeep[0]));
  }
#endif
  if (count > 0) {
    last_touch_active_ms = now;
    ++touch_event_count;
    if (now - last_touch_report_ms >= 50 || count != old_count) {
      runtime::logPrintf("touch count=%u", static_cast<unsigned>(count));
      for (uint8_t i = 0; i < count; ++i) {
        runtime::logPrintf(" id=%u x=%d y=%d size=%u",
                      static_cast<unsigned>(points[i].id), points[i].x,
                      points[i].y, static_cast<unsigned>(points[i].size));
      }
      runtime::logLine();
      last_touch_report_ms = now;
    }
  } else if (old_count != 0) {
    runtime::logLine("touch released");
  }
  previous_touch_count = count;

  if (now - mode_started_ms >= 5000) {
    runtime::logPrintf("touch polls=%lu active_samples=%lu\n",
                  static_cast<unsigned long>(touch_poll_count),
                  static_cast<unsigned long>(touch_event_count));
    touch_poll_count = 0;
    touch_event_count = 0;
    mode_started_ms = now;
  }

  const bool active_rate =
      count > 0 || now - last_touch_active_ms < kTouchReleaseTailMs;
  next_touch_poll_ms = now +
                       (active_rate ? kTouchActivePollMs : kTouchIdlePollMs);
}
#endif

void probeScanlineReadback() {
  int minimum = INT_MAX;
  int maximum = INT_MIN;
  int changes = 0;
  int previous = -1;

  for (int sample = 0; sample < 50; ++sample) {
    const int scanline = display.getScanLine();
    minimum = std::min(minimum, scanline);
    maximum = std::max(maximum, scanline);
    if (previous >= 0 && scanline != previous) {
      ++changes;
    }
    previous = scanline;
    runtime::sleepMilliseconds(10);
  }

  runtime::logPrintf("scanline readback: min=%d max=%d changes=%d/49\n", minimum,
                maximum, changes);
}

void initializeFixture() {
  runtime::beginConsole(115200);
  runtime::sleepMilliseconds(250);
  runtime::logLine();
  runtime::logLine("XA50 dashboard ST7796 display bring-up");
  runtime::logPrintf("SPI write clock: %lu Hz; DMA: %s\n",
                static_cast<unsigned long>(board::kSpiWriteHz),
                board::kUseDma ? "enabled" : "disabled");

  runtime::configureOutput(board::kLcdBacklight, false);

  status_led.begin();

  display.init();
  display.setRotation(1);
  display.setColorDepth(16);
  runtime::writeOutput(board::kLcdBacklight, true);

  runtime::logPrintf("logical display: %d x %d\n", display.width(), display.height());
  runtime::logLine("RGB status LED: GPIO 4/16/17 (R/G/B), active-low PWM, off");
#if SPEAKER_DIAGNOSTIC
  speaker.begin();
  runtime::logPrintf("speaker: GPIO%d (DAC channel 1) to 8002A; self-test\n",
                     board::kSpeaker);
  speaker.play(kSpeakerSelfTest,
               sizeof(kSpeakerSelfTest) / sizeof(kSpeakerSelfTest[0]));
#endif
#if TOUCH_DIAGNOSTIC
  const bool touch_ready = display.initTouchController();
  runtime::logPrintf(
      "GT911: %s; I2C%d SDA=%d SCL=%d RST=%d address=0x%02X; polling\n",
      touch_ready ? "ready" : "NOT FOUND", board::kTouchI2cPort,
      board::kTouchSda, board::kTouchScl, board::kTouchReset,
      display.touchAddress());
  if (touch_ready) {
    reportTouchIdentity();
  }
  drawTouchBackground();
  mode_started_ms = runtime::milliseconds();
  last_touch_active_ms = runtime::milliseconds() - kTouchReleaseTailMs;
  next_touch_poll_ms = runtime::milliseconds();
  if (!touch_ready) {
    display.setTextDatum(textdatum_t::middle_center);
    display.setTextColor(TFT_RED, kTouchBackground);
    display.drawString("GT911 NOT FOUND - CHECK SERIAL", display.width() / 2,
                       display.height() / 2);
    status_led.setRgb(32, 0, 0);
  }
#else
  initializePiePhaseMap();
  probeScanlineReadback();
  beginSolidTest();
#endif
}

void runFixtureIteration() {
  // Release the display bus promptly after asynchronous completion instead
  // of holding its lock until the next frame.
  finishDmaTransfer(false);
  const uint32_t now = runtime::milliseconds();
#if SPEAKER_DIAGNOSTIC
  speaker.update(now);
#endif
  switch (mode) {
#if TOUCH_DIAGNOSTIC
    case TestMode::kTouch:
      updateTouchDiagnostic(now);
      break;
#else
    case TestMode::kSolid:
      updateSolidTest(now);
      break;
    case TestMode::kMovingBar:
      updateMovingBarTest(now);
      break;
    case TestMode::kFastBarGraph:
      updateFastBarGraphTest(now);
      break;
    case TestMode::kPieGauge:
      updatePieGaugeTest(now);
      break;
#endif
  }
  runtime::sleepMilliseconds(1);
}

#if NATIVE_ESP_IDF
extern "C" void app_main() {
  initializeFixture();
  while (true) {
    runFixtureIteration();
  }
}
#else
void setup() { initializeFixture(); }

void loop() { runFixtureIteration(); }
#endif
