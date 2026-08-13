#include <Arduino.h>
#include <LovyanGFX.hpp>

#ifndef LCD_USE_DMA
#define LCD_USE_DMA 0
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
constexpr int kRgbLedRedPwmChannel = 13;
constexpr int kRgbLedGreenPwmChannel = 14;
constexpr int kRgbLedBluePwmChannel = 15;
constexpr uint32_t kRgbLedPwmHz = 5000;
constexpr uint8_t kRgbLedPwmBits = 8;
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

    setPanel(&panel_);
  }

 private:
  lgfx::Bus_SPI bus_;
  lgfx::Panel_ST7796 panel_;
};

BoardDisplay display;

class ActiveLowRgbLed final {
 public:
  void begin() {
    configureChannel(board::kRgbLedRed, board::kRgbLedRedPwmChannel);
    configureChannel(board::kRgbLedGreen, board::kRgbLedGreenPwmChannel);
    configureChannel(board::kRgbLedBlue, board::kRgbLedBluePwmChannel);
    setRgb(0, 0, 0);
  }

  // Inputs are conventional light intensities: 0 is off and 255 is maximum.
  // PWM duty is inverted because each LED cathode is driven by its GPIO.
  void setRgb(uint8_t red, uint8_t green, uint8_t blue) {
    ledcWrite(board::kRgbLedRedPwmChannel, invert(red));
    ledcWrite(board::kRgbLedGreenPwmChannel, invert(green));
    ledcWrite(board::kRgbLedBluePwmChannel, invert(blue));
  }

  void off() { setRgb(0, 0, 0); }

 private:
  static uint8_t invert(uint8_t intensity) { return 255U - intensity; }

  static void configureChannel(int pin, int channel) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
    ledcSetup(channel, board::kRgbLedPwmHz, board::kRgbLedPwmBits);
    // Establish the inactive duty before connecting PWM to avoid a bright
    // startup flash on this common-anode, active-low LED.
    ledcWrite(channel, 255);
    ledcAttachPin(pin, channel);
  }
};

ActiveLowRgbLed status_led;

enum class TestMode : uint8_t {
  kSolid = 0,
  kMovingBar = 1,
  kFastBarGraph = 2,
  kPieGauge = 3,
};

TestMode mode = TestMode::kSolid;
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

void beginSolidTest();
void beginFastBarGraphTest();
void beginPieGaugeTest();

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
    Serial.printf("ERROR dirty window %dx%d exceeds %u-pixel buffer\n", width,
                  height, static_cast<unsigned>(kDirtyBufferPixels));
    return;
  }

  const uint32_t submit_started_us = micros();
  if (board::kUseDma) {
    display.startWrite();
    dma_transaction_open = true;
    display.pushImageDMA(x, y, width, height, dirty_pixels);
  } else {
    display.pushImage(x, y, width, height, dirty_pixels);
  }
  const uint32_t submit_us = micros() - submit_started_us;
  submit_us_total += submit_us;
  submit_us_max = max(submit_us_max, submit_us);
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
  Serial.printf(
      "%s complete: %lu frames, %.1f fps, pixels/frame=%lu, estimated wire=%lu us, submit mean=%lu us max=%lu us\n",
      name, static_cast<unsigned long>(frames), frames / elapsed_seconds,
      static_cast<unsigned long>(pixels_mean),
      static_cast<unsigned long>(estimated_wire_us),
      static_cast<unsigned long>(submit_us_mean),
      static_cast<unsigned long>(submit_us_max));
}

void beginSolidTest() {
  finishDmaTransfer(true);
  mode = TestMode::kSolid;
  solid_index = 0;
  mode_started_ms = millis();
  display.fillScreen(kSolidColors[solid_index]);
  Serial.println("TEST solid fills: inspect for fixed pixels and color errors");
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
  mode_started_ms = millis();
  resetFrameStats();
  previous_bar_x = 10;
  bar_direction = 1;
  drawMovingBarBackground();
  Serial.printf("TEST moving bar: one pixel window via %s\n",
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
    Serial.printf("solid=%u\n", static_cast<unsigned>(solid_index));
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

  const int dirty_left = min(previous_bar_x, bar_x);
  const int dirty_right = max(previous_bar_x, bar_x) + kBarWidth;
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
  mode_started_ms = millis();
  resetFrameStats();
  previous_fast_fill = 0;
  fast_bar_direction = 1;
  drawFastBarGraphBackground();
  Serial.println(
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

  const int changed_left = min(previous_fast_fill, fill);
  const int changed_width = abs(fill - previous_fast_fill);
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
  mode_started_ms = millis();
  resetFrameStats();
  previous_pie_phase = 0;
  pie_direction = 1;
  drawPieGaugeBackground();
  Serial.println(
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
        left = min(left, x);
        top = min(top, y);
        right = max(right, x);
        bottom = max(bottom, y);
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

void probeScanlineReadback() {
  int minimum = INT_MAX;
  int maximum = INT_MIN;
  int changes = 0;
  int previous = -1;

  for (int sample = 0; sample < 50; ++sample) {
    const int scanline = display.getScanLine();
    minimum = min(minimum, scanline);
    maximum = max(maximum, scanline);
    if (previous >= 0 && scanline != previous) {
      ++changes;
    }
    previous = scanline;
    delay(10);
  }

  Serial.printf("scanline readback: min=%d max=%d changes=%d/49\n", minimum,
                maximum, changes);
}

void setup() {
  Serial.begin(115200);
  delay(250);
  Serial.println();
  Serial.println("XA50 dashboard ST7796 display bring-up");
  Serial.printf("SPI write clock: %lu Hz; DMA: %s\n",
                static_cast<unsigned long>(board::kSpiWriteHz),
                board::kUseDma ? "enabled" : "disabled");

  pinMode(board::kLcdBacklight, OUTPUT);
  digitalWrite(board::kLcdBacklight, LOW);
  status_led.begin();

  display.init();
  display.setRotation(1);
  display.setColorDepth(16);
  digitalWrite(board::kLcdBacklight, HIGH);

  Serial.printf("logical display: %d x %d\n", display.width(), display.height());
  Serial.println("RGB status LED: GPIO 4/16/17 (R/G/B), active-low PWM, off");
  initializePiePhaseMap();
  probeScanlineReadback();
  beginSolidTest();
}

void loop() {
  // Release the display bus promptly after asynchronous completion instead
  // of holding its lock until the next frame.
  finishDmaTransfer(false);
  const uint32_t now = millis();
  switch (mode) {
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
  }
  delay(1);
}
