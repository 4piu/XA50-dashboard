#pragma once

// ESP32-3248S035C (ST7796 + GT911) pin allocation and display/touch setup,
// shared by the bring-up fixture and the dashboard. Only LovyanGFX is used
// here, so the header also builds in the fixture's Arduino environments.

#include <cstdint>

#include <LovyanGFX.hpp>

namespace xa50_board {

constexpr int kLcdMosi = 13;
constexpr int kLcdMiso = 12;
constexpr int kLcdSclk = 14;
constexpr int kLcdCs = 15;
constexpr int kLcdDc = 2;
constexpr int kLcdBacklight = 27;
constexpr int kRgbLedRed = 4;
constexpr int kRgbLedGreen = 16;
constexpr int kRgbLedBlue = 17;

constexpr int kTouchSda = 33;
constexpr int kTouchScl = 32;
constexpr int kTouchReset = 25;
constexpr int kTouchI2cPort = 1;
constexpr int kTouchI2cAddress = 0x5D;
constexpr uint32_t kTouchI2cHz = 400000;

// GPIO26 is DAC channel 1 and feeds the 8002A amplifier input. GPIO25 (DAC
// channel 0) is the touch reset and must stay untouched.
constexpr int kSpeaker = 26;

// Both on connector CN1 (GND, IO22, IO21, 3V3) with the transceiver supply.
// Matches the case wiring (IO21 to CTX, IO22 to CRX); change only together
// with the wiring.
constexpr int kCanTx = 21;
constexpr int kCanRx = 22;

// microSD slot on its own SPI bus (SPI3): the usual wiring of this board
// family, not yet confirmed on this board.
constexpr int kSdCs = 5;
constexpr int kSdMosi = 23;
constexpr int kSdMiso = 19;
constexpr int kSdSclk = 18;

// Front photoresistor R21: GPIO34, ADC1 channel 6.
constexpr int kLightAdcChannel = 6;

constexpr uint32_t kSpiReadHz = 16000000;
constexpr int kNativeWidth = 320;
constexpr int kNativeHeight = 480;
// Landscape with the SD slot, CN1, and P1 on the bottom edge.
constexpr int kRotation = 3;

class Display final : public lgfx::LGFX_Device {
 public:
  // with_touch attaches the GT911, which init() then starts; builds without
  // it never touch the controller or its I2C bus.
  Display(uint32_t spi_write_hz, bool use_dma, bool with_touch) {
    {
      auto config = bus_.config();
      config.spi_host = SPI2_HOST;
      config.spi_mode = 0;
      config.freq_write = spi_write_hz;
      config.freq_read = kSpiReadHz;
      config.spi_3wire = false;
      config.use_lock = true;
      // On current ESP-IDF versions, any nonzero value requests an available
      // SPI DMA channel rather than hard-coding channel ownership.
      config.dma_channel = use_dma ? 1 : 0;
      config.pin_sclk = kLcdSclk;
      config.pin_mosi = kLcdMosi;
      config.pin_miso = kLcdMiso;
      config.pin_dc = kLcdDc;
      bus_.config(config);
      panel_.setBus(&bus_);
    }

    {
      auto config = panel_.config();
      config.pin_cs = kLcdCs;
      config.pin_rst = -1;
      config.pin_busy = -1;
      config.memory_width = kNativeWidth;
      config.memory_height = kNativeHeight;
      config.panel_width = kNativeWidth;
      config.panel_height = kNativeHeight;
      config.offset_x = 0;
      config.offset_y = 0;
      config.offset_rotation = 0;
      config.readable = true;
      config.invert = false;  // true showed a negative image (user, 2026-11-07)
      config.rgb_order = false;
      config.dlen_16bit = false;
      config.bus_shared = false;
      panel_.config(config);
    }

    {
      auto config = touch_.config();
      config.x_min = 0;
      config.x_max = kNativeWidth - 1;
      config.y_min = 0;
      config.y_max = kNativeHeight - 1;
      config.bus_shared = false;
      config.offset_rotation = 0;
      // This board's GT911 INT trace is tied to ground. Leaving pin_int
      // disconnected in software forces polling and, critically, prevents
      // the driver from ever attempting to drive the physical line.
      config.pin_int = -1;
      config.pin_rst = kTouchReset;
      config.i2c_port = kTouchI2cPort;
      config.i2c_addr = kTouchI2cAddress;
      config.freq = kTouchI2cHz;
      config.pin_sda = kTouchSda;
      config.pin_scl = kTouchScl;
      touch_.config(config);
      if (with_touch) {
        panel_.setTouch(&touch_);
      }
    }

    setPanel(&panel_);
  }

  bool initTouchController() { return touch_.init(); }

  int touchAddress() const { return touch_.config().i2c_addr; }

  bool readTouchRegister(uint16_t reg, uint8_t* data, size_t length) const {
    const uint8_t address[] = {static_cast<uint8_t>(reg >> 8),
                               static_cast<uint8_t>(reg)};
    return lgfx::i2c::transactionWriteRead(kTouchI2cPort, touchAddress(),
                                           address, sizeof(address), data,
                                           length, kTouchI2cHz)
        .has_value();
  }

 private:
  lgfx::Bus_SPI bus_;
  lgfx::Panel_ST7796 panel_;
  lgfx::Touch_GT911 touch_;
};

}  // namespace xa50_board
