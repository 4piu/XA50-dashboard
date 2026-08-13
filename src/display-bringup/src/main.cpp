#include <Arduino.h>
#include <LovyanGFX.hpp>

namespace board {
constexpr int kLcdMosi = 13;
constexpr int kLcdMiso = 12;
constexpr int kLcdSclk = 14;
constexpr int kLcdCs = 15;
constexpr int kLcdDc = 2;
constexpr int kLcdBacklight = 27;
constexpr uint32_t kSpiWriteHz = LCD_SPI_FREQUENCY;
constexpr uint32_t kSpiReadHz = 16000000;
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
      config.dma_channel = 0;  // Keep the first test synchronous and DMA-free.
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

enum class TestMode : uint8_t {
  kSolid = 0,
  kMovingBar = 1,
};

TestMode mode = TestMode::kSolid;
uint32_t mode_started_ms = 0;
uint32_t last_frame_ms = 0;
uint32_t frames = 0;
int previous_bar_x = -1;
int bar_direction = 1;

constexpr uint32_t kSolidDurationMs = 1500;
constexpr uint32_t kBarDurationMs = 20000;
constexpr uint32_t kFrameIntervalMs = 16;
constexpr int kBarWidth = 30;
constexpr int kBarHeight = 170;
constexpr int kBarY = 82;
constexpr int kBarStepPx = 4;
constexpr int kDirtyMaxWidth = kBarWidth + kBarStepPx;

constexpr uint16_t kBackground = 0xF79E;
constexpr uint16_t kBarColor = 0x04DF;
constexpr uint16_t kBarEdge = 0xFFFF;

// One complete old/new union is composed in RAM and sent with one RAM-write
// window.  Fixed-step motion guarantees the union never exceeds this buffer.
uint16_t dirty_pixels[kDirtyMaxWidth * kBarHeight];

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

void beginSolidTest() {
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
  snprintf(label, sizeof(label), "ONE WINDOW / NO DMA / %lu MHz",
           static_cast<unsigned long>(board::kSpiWriteHz / 1000000U));
  display.drawString(label, display.width() / 2, 12);
  display.drawRect(8, kBarY - 2, display.width() - 16, kBarHeight + 4,
                   TFT_DARKGREY);
}

void beginMovingBarTest() {
  mode = TestMode::kMovingBar;
  mode_started_ms = millis();
  last_frame_ms = 0;
  frames = 0;
  previous_bar_x = 10;
  bar_direction = 1;
  drawMovingBarBackground();
  Serial.println("TEST moving bar: old/new union is sent as one pixel window");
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
    const float elapsed_seconds = (now - mode_started_ms) / 1000.0F;
    Serial.printf("moving-bar complete: %lu frames, %.1f fps\n",
                  static_cast<unsigned long>(frames), frames / elapsed_seconds);
    beginSolidTest();
    return;
  }

  if (now - last_frame_ms < kFrameIntervalMs) {
    return;
  }
  last_frame_ms = now;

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

  display.pushImage(dirty_left, kBarY, dirty_width, kBarHeight, dirty_pixels);

  previous_bar_x = bar_x;
  ++frames;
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
  Serial.printf("SPI write clock: %lu Hz; DMA: disabled\n",
                static_cast<unsigned long>(board::kSpiWriteHz));

  pinMode(board::kLcdBacklight, OUTPUT);
  digitalWrite(board::kLcdBacklight, LOW);

  display.init();
  display.setRotation(1);
  display.setColorDepth(16);
  digitalWrite(board::kLcdBacklight, HIGH);

  Serial.printf("logical display: %d x %d\n", display.width(), display.height());
  probeScanlineReadback();
  beginSolidTest();
}

void loop() {
  const uint32_t now = millis();
  switch (mode) {
    case TestMode::kSolid:
      updateSolidTest(now);
      break;
    case TestMode::kMovingBar:
      updateMovingBarTest(now);
      break;
  }
  delay(1);
}
