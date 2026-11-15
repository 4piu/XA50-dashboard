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

#ifndef LIGHT_DIAGNOSTIC
#define LIGHT_DIAGNOSTIC 0
#endif

#if LIGHT_DIAGNOSTIC
#include "esp_adc/adc_oneshot.h"
#endif

#if SPEAKER_DIAGNOSTIC && !NATIVE_ESP_IDF
#error "The speaker diagnostic is implemented for native ESP-IDF only"
#endif

#if SPEAKER_DIAGNOSTIC
#include "driver/dac_cosine.h"
#endif

#ifndef CAN_DIAGNOSTIC
#define CAN_DIAGNOSTIC 0
#endif

#ifndef DIAG_DIAGNOSTIC
#define DIAG_DIAGNOSTIC 0
#endif

#if (CAN_DIAGNOSTIC || DIAG_DIAGNOSTIC) && !(NATIVE_ESP_IDF && TOUCH_DIAGNOSTIC)
#error "The CAN and diagnostic tests need the native ESP-IDF touch build"
#endif

#if CAN_DIAGNOSTIC && DIAG_DIAGNOSTIC
#error "CAN_DIAGNOSTIC and DIAG_DIAGNOSTIC both own the TWAI controller"
#endif

#if CAN_DIAGNOSTIC
#include "driver/twai.h"
#endif

#if DIAG_DIAGNOSTIC
#include "esp_attr.h"
#include "esp_system.h"
#include "xa50_diag.hpp"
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
// The backlight has its own PWM timer above hearing: at 5 kHz the 8002A
// picked it up as a loud whine. Duty 255 is full brightness.
constexpr uint32_t kLcdBacklightPwmHz = 25000;
#if NATIVE_ESP_IDF
constexpr int kLcdBacklightPwmChannel = 4;
constexpr int kLcdBacklightPwmTimer = 2;
#else
// Arduino pairs channels on a timer; 10/11 are free.
constexpr int kLcdBacklightPwmChannel = 10;
constexpr int kLcdBacklightPwmTimer = 2;
#endif
#if SPEAKER_DIAGNOSTIC
// GPIO26 is DAC channel 1 and feeds the 8002A amplifier input. GPIO25 (DAC
// channel 0) is the touch reset and must stay untouched.
constexpr int kSpeaker = 26;
#endif
#if CAN_DIAGNOSTIC || DIAG_DIAGNOSTIC
// Both on connector CN1 (GND, IO22, IO21, 3V3) with the transceiver supply.
// Matches the case wiring (IO21 to CTX, IO22 to CRX); change only together
// with the wiring.
constexpr int kCanTx = 21;
constexpr int kCanRx = 22;
#endif
constexpr uint32_t kSpiWriteHz = LCD_SPI_FREQUENCY;
constexpr uint32_t kSpiReadHz = 16000000;
constexpr bool kUseDma = LCD_USE_DMA != 0;
constexpr int kNativeWidth = 320;
constexpr int kNativeHeight = 480;
// Landscape with the SD slot, CN1, and P1 on the bottom edge.
constexpr int kRotation = 3;
#if LIGHT_DIAGNOSTIC
// Front photoresistor R21, as on other boards of this family: GPIO34,
// ADC1 channel 6 (to be confirmed by covering it).
constexpr adc_channel_t kLightChannel = ADC_CHANNEL_6;
#endif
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
      config.invert = false;  // true showed a negative image (user, 2026-11-07)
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

#if CAN_DIAGNOSTIC
// Bench-only CAN link test at 500 kbit/s. It boots listen-only (never
// transmits or acknowledges); a tap cycles to self-test (frames read back
// through the transceiver without another node) and to normal (a second
// node such as PCAN must acknowledge). Test frames use ID 0x321, are single
// shot, and must never be sent on the vehicle.
class CanDiagnostic final {
 public:
  enum class Mode : uint8_t { kListen, kSelfTest, kNormal };

  void begin() { install(Mode::kListen); }

  void nextMode() {
    switch (mode_) {
      case Mode::kListen:
        install(Mode::kSelfTest);
        break;
      case Mode::kSelfTest:
        install(Mode::kNormal);
        break;
      case Mode::kNormal:
        install(Mode::kListen);
        break;
    }
  }

  void update(uint32_t now) {
    if (!installed_) {
      return;
    }
    readAlerts();
    receiveFrames();

    twai_status_info_t status = {};
    if (twai_get_status_info(&status) == ESP_OK) {
      status_ = status;
      if (status.state == TWAI_STATE_BUS_OFF) {
        ++bus_off_count_;
        runtime::logLine("CAN: bus-off; restarting the controller");
        install(mode_);
        return;
      }
    }

    if (mode_ != Mode::kListen &&
        static_cast<int32_t>(now - next_tx_ms_) >= 0) {
      next_tx_ms_ = now + kTxIntervalMs;
      transmit();
    }

    if (now - last_report_ms_ >= 1000) {
      last_report_ms_ = now;
      report();
      dirty_ = true;
    }
  }

  const char* modeName() const {
    switch (mode_) {
      case Mode::kListen:
        return "LISTEN-ONLY (no transmit)";
      case Mode::kSelfTest:
        return "SELF-TEST (no other node)";
      case Mode::kNormal:
        return "NORMAL (needs a second node)";
    }
    return "?";
  }

  bool takeDirty() {
    const bool dirty = dirty_;
    dirty_ = false;
    return dirty;
  }

  void describe(char lines[][64], size_t count) const {
    if (count < 6) {
      return;
    }
    snprintf(lines[0], 64, "%s", modeName());
    snprintf(lines[1], 64, "sent %lu  ok %lu  failed %lu",
             static_cast<unsigned long>(tx_sent_),
             static_cast<unsigned long>(tx_ok_),
             static_cast<unsigned long>(tx_failed_));
    snprintf(lines[2], 64, "echo %lu  bad echo %lu  other rx %lu",
             static_cast<unsigned long>(rx_echo_),
             static_cast<unsigned long>(rx_echo_bad_),
             static_cast<unsigned long>(rx_other_));
    snprintf(lines[3], 64, "bus err %lu  TEC %lu  REC %lu  bus-off %lu",
             static_cast<unsigned long>(bus_errors_),
             static_cast<unsigned long>(status_.tx_error_counter),
             static_cast<unsigned long>(status_.rx_error_counter),
             static_cast<unsigned long>(bus_off_count_));
    snprintf(lines[4], 64, "%s", verdict());
    snprintf(lines[5], 64, "last rx %s", last_rx_);
  }

  // A short status word for the LED: 0 idle, 1 good, 2 failing.
  int health() const {
    if (mode_ == Mode::kListen) {
      return rx_other_ > 0 ? 1 : 0;
    }
    if (tx_sent_ == 0) {
      return 0;
    }
    return recent_ok_ ? 1 : 2;
  }

 private:
  static constexpr uint32_t kTestId = 0x321;
  static constexpr uint32_t kTxIntervalMs = 200;

  void uninstall() {
    if (!installed_) {
      return;
    }
    twai_stop();
    twai_driver_uninstall();
    installed_ = false;
  }

  void install(Mode mode) {
    uninstall();
    mode_ = mode;
    twai_mode_t twai_mode = TWAI_MODE_LISTEN_ONLY;
    if (mode == Mode::kSelfTest) {
      twai_mode = TWAI_MODE_NO_ACK;
    } else if (mode == Mode::kNormal) {
      twai_mode = TWAI_MODE_NORMAL;
    }
    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        static_cast<gpio_num_t>(board::kCanTx),
        static_cast<gpio_num_t>(board::kCanRx), twai_mode);
    general.rx_queue_len = 16;
    general.alerts_enabled = TWAI_ALERT_TX_SUCCESS | TWAI_ALERT_TX_FAILED |
                             TWAI_ALERT_BUS_ERROR | TWAI_ALERT_ERR_PASS |
                             TWAI_ALERT_BUS_OFF | TWAI_ALERT_RX_QUEUE_FULL;
    const twai_timing_config_t timing = TWAI_TIMING_CONFIG_500KBITS();
    const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
    esp_err_t result = twai_driver_install(&general, &timing, &filter);
    if (result == ESP_OK) {
      result = twai_start();
      if (result != ESP_OK) {
        twai_driver_uninstall();
      }
    }
    installed_ = result == ESP_OK;
    resetCounters();
    runtime::logPrintf("CAN: %s, 500 kbit/s, TX GPIO%d RX GPIO%d: %s\n",
                       modeName(), board::kCanTx, board::kCanRx,
                       installed_ ? "started" : esp_err_to_name(result));
  }

  void resetCounters() {
    tx_sent_ = tx_ok_ = tx_failed_ = 0;
    rx_echo_ = rx_echo_bad_ = rx_other_ = 0;
    bus_errors_ = 0;
    window_ok_ = window_failed_ = 0;
    recent_ok_ = false;
    status_ = {};
    snprintf(last_rx_, sizeof(last_rx_), "-");
    next_tx_ms_ = runtime::milliseconds() + kTxIntervalMs;
    last_report_ms_ = runtime::milliseconds();
    dirty_ = true;
  }

  void transmit() {
    twai_message_t message = {};
    message.identifier = kTestId;
    message.data_length_code = 8;
    message.ss = 1;  // single shot: no automatic retransmission
    message.self = mode_ == Mode::kSelfTest ? 1 : 0;
    const uint32_t sequence = tx_sent_ + 1;
    message.data[0] = 'X';
    message.data[1] = 'A';
    message.data[2] = '5';
    message.data[3] = '0';
    message.data[4] = static_cast<uint8_t>(sequence >> 24);
    message.data[5] = static_cast<uint8_t>(sequence >> 16);
    message.data[6] = static_cast<uint8_t>(sequence >> 8);
    message.data[7] = static_cast<uint8_t>(sequence);
    if (twai_transmit(&message, 0) == ESP_OK) {
      ++tx_sent_;
    }
  }

  void readAlerts() {
    uint32_t alerts = 0;
    if (twai_read_alerts(&alerts, 0) != ESP_OK) {
      return;
    }
    if (alerts & TWAI_ALERT_TX_SUCCESS) {
      ++tx_ok_;
      ++window_ok_;
    }
    if (alerts & TWAI_ALERT_TX_FAILED) {
      ++tx_failed_;
      ++window_failed_;
    }
    if (alerts & TWAI_ALERT_BUS_ERROR) {
      ++bus_errors_;
    }
    // A listen-only controller reports itself error passive by design.
    if ((alerts & TWAI_ALERT_ERR_PASS) && mode_ != Mode::kListen) {
      runtime::logLine("CAN: error passive");
    }
    if (alerts & TWAI_ALERT_RX_QUEUE_FULL) {
      runtime::logLine("CAN: receive queue full, frames lost");
    }
  }

  void receiveFrames() {
    twai_message_t message = {};
    while (twai_receive(&message, 0) == ESP_OK) {
      const bool echo = message.identifier == kTestId && !message.extd &&
                        message.data_length_code == 8 &&
                        memcmp(message.data, "XA50", 4) == 0;
      if (echo) {
        ++rx_echo_;
        const uint32_t sequence =
            (static_cast<uint32_t>(message.data[4]) << 24) |
            (static_cast<uint32_t>(message.data[5]) << 16) |
            (static_cast<uint32_t>(message.data[6]) << 8) | message.data[7];
        if (sequence == 0 || sequence > tx_sent_) {
          ++rx_echo_bad_;
        }
        continue;
      }
      ++rx_other_;
      int used = snprintf(last_rx_, sizeof(last_rx_), "%s%03lX [%u]",
                          message.extd ? "x" : "",
                          static_cast<unsigned long>(message.identifier),
                          static_cast<unsigned>(message.data_length_code));
      for (uint8_t i = 0; i < message.data_length_code && i < 8; ++i) {
        used += snprintf(last_rx_ + used, sizeof(last_rx_) - used, " %02X",
                         message.data[i]);
      }
      runtime::logPrintf("CAN rx: %s\n", last_rx_);
    }
  }

  const char* verdict() const {
    if (!installed_) {
      return "DRIVER NOT STARTED - check serial";
    }
    switch (mode_) {
      case Mode::kListen:
        return rx_other_ > 0 ? "receiving frames from the bus"
                             : "waiting; tap to start transmitting";
      case Mode::kSelfTest:
        if (tx_sent_ == 0) return "starting";
        if (recent_ok_ && rx_echo_ > 0) return "PASS: frames read back";
        return "FAIL: no read-back; check TX/RX wiring, 3V3";
      case Mode::kNormal:
        if (tx_sent_ == 0) return "starting";
        if (recent_ok_) return "PASS: second node acknowledges";
        return "FAIL: no acknowledgement; is PCAN on, 500k?";
    }
    return "";
  }

  void report() {
    recent_ok_ = window_ok_ > 0 && window_failed_ == 0;
    if (mode_ != Mode::kListen || rx_other_ > 0) {
      runtime::logPrintf(
          "CAN %s: sent=%lu ok=%lu failed=%lu echo=%lu bad_echo=%lu "
          "other_rx=%lu bus_err=%lu TEC=%lu REC=%lu\n",
          mode_ == Mode::kListen     ? "listen"
          : mode_ == Mode::kSelfTest ? "self-test"
                                     : "normal",
          static_cast<unsigned long>(tx_sent_),
          static_cast<unsigned long>(tx_ok_),
          static_cast<unsigned long>(tx_failed_),
          static_cast<unsigned long>(rx_echo_),
          static_cast<unsigned long>(rx_echo_bad_),
          static_cast<unsigned long>(rx_other_),
          static_cast<unsigned long>(bus_errors_),
          static_cast<unsigned long>(status_.tx_error_counter),
          static_cast<unsigned long>(status_.rx_error_counter));
    }
    window_ok_ = window_failed_ = 0;
  }

  Mode mode_ = Mode::kListen;
  bool installed_ = false;
  bool dirty_ = true;
  bool recent_ok_ = false;
  uint32_t tx_sent_ = 0;
  uint32_t tx_ok_ = 0;
  uint32_t tx_failed_ = 0;
  uint32_t rx_echo_ = 0;
  uint32_t rx_echo_bad_ = 0;
  uint32_t rx_other_ = 0;
  uint32_t bus_errors_ = 0;
  uint32_t bus_off_count_ = 0;
  uint32_t window_ok_ = 0;
  uint32_t window_failed_ = 0;
  uint32_t next_tx_ms_ = 0;
  uint32_t last_report_ms_ = 0;
  twai_status_info_t status_ = {};
  char last_rx_[48] = "-";
};

CanDiagnostic can_diagnostic;
#endif

#if DIAG_DIAGNOSTIC
// Survives esp_restart(): set before the last-resort reboot so polling
// resumes on its own afterwards.
RTC_NOINIT_ATTR uint32_t diag_resume_after_reboot;
constexpr uint32_t kDiagResumeMagic = 0x5A1D0B05;

// Tests the dashboard's candidate signals (2026-11-08): regen and friction
// braking, tire pressure, and the car's light sensor, across four modules,
// two of them behind the gateway with 21 LL reads. One request at a time,
// a short gap between requests, each module's session opened on its first
// read and reopened when the module says it is closed. The brake values
// change with the pedal while parked in READY. Raw bytes go to the serial
// log; the screen shows decoded values where signals.csv gives a formula and
// raw numbers where it does not.
class DiagTest final {
 public:
  struct Module {
    const char* name;
    xa50_diag::Ecu ecu;
    xa50_diag::Session session;
  };
  struct Read {
    uint8_t module;  // index into kModules
    bool local;      // 21 LL instead of 22 DID
    uint16_t id;
    const char* name;
  };

  static constexpr int kStatusLines = 2;
  static constexpr int kLineCount = kStatusLines + 9;

  void begin() {
    xa50_diag::Config config = {};
    config.tx_gpio = board::kCanTx;
    config.rx_gpio = board::kCanRx;
    const esp_err_t result = xa50_diag::begin(config);
    runtime::logPrintf("diag: TWAI 500 kbit/s TX GPIO%d RX GPIO%d: %s\n",
                       board::kCanTx, board::kCanRx, esp_err_to_name(result));
    resetLines();
    if (diag_resume_after_reboot == kDiagResumeMagic) {
      diag_resume_after_reboot = 0;
      runtime::logPrintf("diag: resuming after a bus-error reboot\n");
      toggle();
    }
  }

  // Switches between the read sets; polling continues with the new set.
  void nextSet() {
    set_ = (set_ + 1) % kSetCount;
    next_read_ = 0;
    resetLines();
    runtime::logPrintf("diag: set %s\n", kSets[set_].title);
  }

  void toggle() {
    polling_ = !polling_;
    for (size_t i = 0; i < kModuleCount; ++i) {
      session_open_[i] = false;
      session_retry_ms_[i] = 0;
    }
    next_request_ms_ = runtime::milliseconds();
    runtime::logPrintf("diag: polling %s\n", polling_ ? "on" : "off");
    setStatus();
  }

  void update(uint32_t now) {
    if (!polling_ || static_cast<int32_t>(now - next_request_ms_) < 0) {
      return;
    }
    dirty_ = true;
    const Read& item = kSets[set_].reads[next_read_];
    const size_t m = item.module;

    if (!session_open_[m]) {
      if (static_cast<int32_t>(now - session_retry_ms_[m]) < 0) {
        advance();  // this module's session waits for its retry
        return;
      }
      const Module& module = kModules[m];
      const uint32_t started = runtime::milliseconds();
      const xa50_diag::Result result =
          xa50_diag::openSession(module.ecu, module.session);
      session_open_[m] = result.ok();
      watchBus(result, now);
      snprintf(lines_[1], sizeof(lines_[1]), "%s session %s %02X %lums R%lu",
               module.name, xa50_diag::statusName(result.status), result.code,
               static_cast<unsigned long>(runtime::milliseconds() - started),
               static_cast<unsigned long>(xa50_diag::driverRestarts()));
      runtime::logPrintf("diag: %s\n", lines_[1]);
      if (!session_open_[m]) {
        session_retry_ms_[m] = now + 1000;
        snprintf(lines_[kStatusLines + next_read_], sizeof(lines_[0]),
                 "%-5s no session", item.name);
        advance();
      }
      next_request_ms_ = now + kRequestGapMs;
      return;
    }

    read(next_read_);
    advance();
    next_request_ms_ = now + kRequestGapMs;
  }

  bool takeDirty() {
    const bool dirty = dirty_;
    dirty_ = false;
    return dirty;
  }

  const char* line(int index) const { return lines_[index]; }
  bool polling() const { return polling_; }

 private:
  // No fixed pacing rule (user, 2026-11-08): one request in flight, then a
  // short gap. Busy replies (7F xx 21) and timeouts show in the log.
  static constexpr uint32_t kRequestGapMs = 20;
  static constexpr Module kModules[] = {
      {"HYB", xa50_diag::ecu(0x7D2), xa50_diag::Session::kExtended},
      {"BRK", xa50_diag::ecu(0x7B0), xa50_diag::Session::kExtended},
      {"TPMS", xa50_diag::gateway(0x2A),
       xa50_diag::Session::kExtendedOptional},
      {"BODY", xa50_diag::gateway(0x40), xa50_diag::Session::kTesterPresent},
      {"MTR", xa50_diag::ecu(0x7C0), xa50_diag::Session::kExtended},
      {"ENG", xa50_diag::ecu(0x700), xa50_diag::Session::kExtended},
      {"MG", xa50_diag::ecu(0x724), xa50_diag::Session::kExtended},
      {"RMG", xa50_diag::ecu(0x705), xa50_diag::Session::kExtended},
  };
  static constexpr size_t kModuleCount = sizeof(kModules) / sizeof(kModules[0]);
  // Set 1: braking, tires, and the rheostat (candidates, 2026-11-08).
  static constexpr Read kCandidateReads[] = {
      {1, false, 0x1004, "MC"},   {0, false, 0x1067, "MCtq"},
      {0, false, 0x1069, "regF"}, {0, false, 0x106A, "regR"},
      {1, false, 0x1022, "brkP"}, {2, true, 0x30, "tPres"},
      {4, false, 0x1024, "rheo"}, {2, true, 0x16, "tTemp"},
      {0, false, 0x15EC, "force"},
  };
  // Set 2: the rest of the dashboard's signals.
  static constexpr Read kDashReads[] = {
      {5, false, 0x1F0C, "rpm"},  {5, false, 0x1074, "oil"},
      {5, false, 0x101F, "inj"},  {6, false, 0x120D, "MG1"},
      {6, false, 0x120C, "MG2"},  {7, false, 0x1226, "rear"},
      {0, false, 0x1060, "accel"}, {1, false, 0x100D, "steer"},
      {1, false, 0x104C, "pedal"},
  };
  struct ReadSet {
    const Read* reads;
    size_t count;
    const char* title;
  };
  static constexpr ReadSet kSets[] = {
      {kCandidateReads, sizeof(kCandidateReads) / sizeof(Read), "brake/tires"},
      {kDashReads, sizeof(kDashReads) / sizeof(Read), "dash"},
  };
  static constexpr size_t kSetCount = sizeof(kSets) / sizeof(kSets[0]);

  size_t readCount() const { return kSets[set_].count; }

  void resetLines() {
    for (size_t i = 0; i < kLineCount - kStatusLines; ++i) {
      snprintf(lines_[kStatusLines + i], sizeof(lines_[0]), "%-5s -",
               i < readCount() ? kSets[set_].reads[i].name : "");
    }
    setStatus();
  }

  // xa50_diag reinstalls the TWAI driver after 1 s of bus errors. If that
  // still fails for 10 s (it should not), reboot and resume polling.
  static constexpr uint32_t kRebootAfterMs = 10000;

  void watchBus(const xa50_diag::Result& result, uint32_t now) {
    if (result.status != xa50_diag::Status::kBusError) {
      bus_error_since_ms_ = 0;
      return;
    }
    if (bus_error_since_ms_ == 0) {
      bus_error_since_ms_ = now | 1;  // 0 means "no bus error"
      return;
    }
    if (now - bus_error_since_ms_ >= kRebootAfterMs) {
      runtime::logPrintf("diag: bus errors for %lu ms (%lu driver restarts); "
                         "rebooting\n",
                         static_cast<unsigned long>(now - bus_error_since_ms_),
                         static_cast<unsigned long>(
                             xa50_diag::driverRestarts()));
      diag_resume_after_reboot = kDiagResumeMagic;
      esp_restart();
    }
  }

  void advance() {
    next_read_ = (next_read_ + 1) % readCount();
    if (next_read_ == 0) {
      ++round_;
    }
  }

  void setStatus() {
    snprintf(lines_[0], sizeof(lines_[0]), "%s %s - tap title",
             polling_ ? "POLLING" : "IDLE", kSets[set_].title);
    dirty_ = true;
  }

  void read(size_t index) {
    const Read& item = kSets[set_].reads[index];
    const xa50_diag::Ecu ecu = kModules[item.module].ecu;
    uint8_t data[64];
    size_t length = 0;
    const uint32_t started = runtime::milliseconds();
    const xa50_diag::Result result =
        item.local ? xa50_diag::readLocalId(ecu, static_cast<uint8_t>(item.id),
                                            data, sizeof(data), &length)
                   : xa50_diag::readDid(ecu, item.id, data, sizeof(data),
                                        &length);
    const uint32_t elapsed = runtime::milliseconds() - started;
    watchBus(result, runtime::milliseconds());

    char decoded[32] = "";
    if (result.ok()) {
      decode(item, data, length, decoded, sizeof(decoded));
    } else if (result.status == xa50_diag::Status::kNegative &&
               (result.code == 0x22 || result.code == 0x7E ||
                result.code == 0x7F)) {
      session_open_[item.module] = false;  // reopen before the next read
    }

    char hex[64] = "";
    int used = 0;
    for (size_t i = 0; i < length && used < 58; ++i) {
      used += snprintf(hex + used, sizeof(hex) - used, "%02X ", data[i]);
    }
    char request[8];
    if (item.local) {
      snprintf(request, sizeof(request), "21 %02X", item.id);
    } else {
      snprintf(request, sizeof(request), "22 %04X", item.id);
    }
    runtime::logPrintf("diag #%lu %-4s %s %-5s %-9s %02X %3lums [%u] %s| %s\n",
                       static_cast<unsigned long>(round_),
                       kModules[item.module].name, request, item.name,
                       xa50_diag::statusName(result.status), result.code,
                       static_cast<unsigned long>(elapsed),
                       static_cast<unsigned>(length), hex, decoded);
    char* line = lines_[kStatusLines + index];
    if (result.ok()) {
      snprintf(line, sizeof(lines_[0]), "%-5s %s", item.name, decoded);
    } else {
      snprintf(line, sizeof(lines_[0]), "%-5s %s %02X", item.name,
               xa50_diag::statusName(result.status), result.code);
    }
  }

  // Application-side decoding, from signals.csv. Older-module reads have no
  // formula yet: their raw numbers are shown for calibration.
  static void decode(const Read& item, const uint8_t* data, size_t length,
                     char* out, size_t size) {
    using xa50_diag::bits;
    const auto torque = [&](int first) {
      return bits(data, length, first, first + 15) * 0.125 - 4096;
    };
    if (item.local) {
      switch (item.id) {
        case 0x30:    // ID 1-5 Tire Inflation Pressure, raw
        case 0x16: {  // ID 1-5 Temperature in Tire, raw
          int used = 0;
          for (size_t i = 0; i < 5 && i < length; ++i) {
            used += snprintf(out + used, size - used, "%u ", data[i]);
          }
          return;
        }
        case 0xAB:  // Light Sensor Illuminance, bits 3..15, raw
          snprintf(out, size, "%lu",
                   static_cast<unsigned long>(bits(data, length, 3, 15)));
          return;
      }
    } else {
      switch (item.id) {
        case 0x1004:  // Master Cylinder Sensor 1
          snprintf(out, size, "%.2f MPa",
                   bits(data, length, 0, 7) * 0.098 - 1);
          return;
        case 0x1067:  // Master Cylinder Control Torque
          snprintf(out, size, "%.0f Nm", torque(0));
          return;
        case 0x1069:  // front: request, execution
        case 0x106A:  // rear: request, execution
          snprintf(out, size, "req %.0f exe %.0f Nm", torque(0), torque(16));
          return;
        case 0x1024: {  // Rheostat value: raw * 50 / 127 %, 1 = Unset
          const uint32_t raw = bits(data, length, 0, 7);
          snprintf(out, size, "%.1f %% (raw %lu)", raw * 50 / 127.0,
                   static_cast<unsigned long>(raw));
          return;
        }
        case 0x1F0C:  // Engine Speed
          snprintf(out, size, "%.0f rpm", bits(data, length, 0, 15) * 0.25);
          return;
        case 0x1074:  // Engine Oil Pressure
          snprintf(out, size, "%.0f kPa",
                   bits(data, length, 0, 15) * 0.078125);
          return;
        case 0x101F: {  // Injection Mode
          const uint32_t raw = bits(data, length, 0, 7);
          static const char* const kModes[] = {"Port", "Direct", "Either"};
          snprintf(out, size, "%s (raw %lu)", raw <= 2 ? kModes[raw] : "?",
                   static_cast<unsigned long>(raw));
          return;
        }
        case 0x120D:  // Generator (MG1): revolution, torque
        case 0x120C:  // Motor (MG2): revolution, torque
        case 0x1226:  // Rear motor: revolution, torque
          snprintf(out, size, "%ld rpm %.1f Nm",
                   static_cast<long>(bits(data, length, 0, 15)) - 32768,
                   torque(16));
          return;
        case 0x1060:  // Accelerator Position
          snprintf(out, size, "%.1f %%", bits(data, length, 0, 7) * 0.5);
          return;
        case 0x100D:  // Steering Angle Value
          snprintf(out, size, "%.1f deg",
                   bits(data, length, 0, 15) * 0.1 - 3276.8);
          return;
        case 0x104C:  // Quantity of Brake Pedal Stroke
          snprintf(out, size, "%lu mm",
                   static_cast<unsigned long>(bits(data, length, 0, 7)));
          return;
        case 0x15EC:  // Output Driving Force (Cruise Control section)
          snprintf(out, size, "%.2f kN",
                   bits(data, length, 32, 39) * 0.078125 - 10);
          return;
        case 0x1022:  // FR FL RR RL Target Oil Pressure, MPa
          snprintf(out, size, "%.1f %.1f %.1f %.1f",
                   bits(data, length, 0, 7) * 4 / 51.0,
                   bits(data, length, 8, 15) * 4 / 51.0,
                   bits(data, length, 16, 23) * 4 / 51.0,
                   bits(data, length, 24, 31) * 4 / 51.0);
          return;
      }
    }
    snprintf(out, size, "(raw only)");
  }

  bool polling_ = false;
  uint32_t bus_error_since_ms_ = 0;
  bool session_open_[kModuleCount] = {};
  uint32_t session_retry_ms_[kModuleCount] = {};
  bool dirty_ = true;
  size_t set_ = 0;
  size_t next_read_ = 0;
  uint32_t round_ = 1;
  uint32_t next_request_ms_ = 0;
  char lines_[kLineCount][40] = {};
};

constexpr DiagTest::Module DiagTest::kModules[];
constexpr DiagTest::Read DiagTest::kCandidateReads[];
constexpr DiagTest::Read DiagTest::kDashReads[];
constexpr DiagTest::ReadSet DiagTest::kSets[];
DiagTest diag_test;
#endif

#if LIGHT_DIAGNOSTIC
// Reads the photoresistor twice a second; covering R21 should move the value.
class LightSensor final {
 public:
  void begin() {
    adc_oneshot_unit_init_cfg_t unit = {};
    unit.unit_id = ADC_UNIT_1;
    adc_oneshot_chan_cfg_t channel = {};
    // 0 dB (about 0-1 V): in daylight the divider sits near 0 V, and covered
    // it reached only ~1100 of 4095 at 12 dB.
    channel.atten = ADC_ATTEN_DB_0;
    channel.bitwidth = ADC_BITWIDTH_12;
    const esp_err_t result =
        adc_oneshot_new_unit(&unit, &adc_) == ESP_OK
            ? adc_oneshot_config_channel(adc_, board::kLightChannel, &channel)
            : ESP_FAIL;
    runtime::logPrintf("light: GPIO34 ADC1 channel 6: %s\n",
                       esp_err_to_name(result));
  }

  // True when a new reading is available.
  bool update(uint32_t now) {
    if (adc_ == nullptr || static_cast<int32_t>(now - next_ms_) < 0) {
      return false;
    }
    next_ms_ = now + 500;
    int raw = 0;
    if (adc_oneshot_read(adc_, board::kLightChannel, &raw) != ESP_OK) {
      return false;
    }
    raw_ = raw;
    runtime::logPrintf("light: %d\n", raw_);
    return true;
  }

  int raw() const { return raw_; }

 private:
  adc_oneshot_unit_handle_t adc_ = nullptr;
  uint32_t next_ms_ = 0;
  int raw_ = -1;
};

LightSensor light_sensor;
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

#if DIAG_DIAGNOSTIC
void handleDiagTouch(const lgfx::touch_point_t* points, uint8_t count,
                     uint8_t old_count);
#endif

void updateTouchDiagnostic(uint32_t now) {
  if (static_cast<int32_t>(now - next_touch_poll_ms) < 0) {
    return;
  }

  finishDmaTransfer(true);
  lgfx::touch_point_t points[kTouchPointCapacity];
  const uint8_t count = display.getTouch(points, kTouchPointCapacity);
  const uint8_t old_count = previous_touch_count;
  ++touch_poll_count;

#if CAN_DIAGNOSTIC
  if (count > 0 && old_count == 0) {
    can_diagnostic.nextMode();
  }
#elif DIAG_DIAGNOSTIC
  handleDiagTouch(points, count, old_count);
#else
  for (uint8_t i = 0; i < old_count; ++i) {
    eraseTouchMarker(previous_touch_points[i]);
  }
  for (uint8_t i = 0; i < count; ++i) {
    drawTouchMarker(points[i], i);
    previous_touch_points[i] = points[i];
  }
#endif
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

#if CAN_DIAGNOSTIC
constexpr uint16_t kCanBackground = 0x0841;
constexpr int kCanLineCount = 6;
constexpr int kCanFirstLineY = 64;
constexpr int kCanLineHeight = 34;

void drawCanBackground() {
  display.fillScreen(kCanBackground);
  display.setTextSize(2);
  display.setTextColor(TFT_WHITE, kCanBackground);
  display.setTextDatum(textdatum_t::top_center);
  display.drawString("CAN 500k  TX 21 / RX 22", display.width() / 2, 12);
  display.setTextSize(1);
  display.setTextColor(TFT_LIGHTGREY, kCanBackground);
  display.setTextDatum(textdatum_t::bottom_center);
  display.drawString("BENCH ONLY - TAP TO CHANGE MODE", display.width() / 2,
                     display.height() - 8);
}

void renderCanDiagnostic() {
  if (!can_diagnostic.takeDirty()) {
    return;
  }
  finishDmaTransfer(true);
  char lines[kCanLineCount][64];
  can_diagnostic.describe(lines, kCanLineCount);
  display.setTextDatum(textdatum_t::top_left);
  for (int i = 0; i < kCanLineCount; ++i) {
    uint16_t color = TFT_WHITE;
    if (i == 0) {
      color = TFT_CYAN;
    } else if (i == 4) {
      color = strncmp(lines[i], "PASS", 4) == 0   ? TFT_GREEN
              : strncmp(lines[i], "FAIL", 4) == 0 ? TFT_RED
                                                  : TFT_YELLOW;
    }
    display.setTextSize(i == 0 || i == 4 ? 2 : 1);
    display.setTextColor(color, kCanBackground);
    display.setTextPadding(display.width() - 32);
    display.drawString(lines[i], 16, kCanFirstLineY + i * kCanLineHeight);
  }
  display.setTextPadding(0);
  display.setTextSize(1);

  switch (can_diagnostic.health()) {
    case 1:
      status_led.setRgb(0, 24, 0);
      break;
    case 2:
      status_led.setRgb(24, 0, 0);
      break;
    default:
      status_led.off();
      break;
  }
}
#endif

#if DIAG_DIAGNOSTIC
constexpr uint16_t kDiagBackground = 0x0841;

void drawBacklightSlider();
void drawPollButton();

void drawDiagBackground() {
  display.fillScreen(kDiagBackground);
  display.setTextSize(2);
  display.setTextColor(TFT_WHITE, kDiagBackground);
  display.setTextDatum(textdatum_t::top_center);
  display.drawString("DIAG candidates  TX 21 / RX 22", display.width() / 2, 12);
  display.setTextSize(1);
  drawBacklightSlider();
  drawPollButton();
}

// Slider and POLL button along the bottom edge.
constexpr int kSliderX = 16;
constexpr int kSliderY = 266;
constexpr int kSliderWidth = 300;
constexpr int kSliderHeight = 24;
constexpr int kButtonX = 352;
constexpr int kButtonY = 256;
constexpr int kButtonWidth = 112;
constexpr int kButtonHeight = 44;
uint8_t backlight_duty = 255;

bool inside(const lgfx::touch_point_t& point, int x, int y, int width,
            int height, int margin) {
  return point.x >= x - margin && point.x < x + width + margin &&
         point.y >= y - margin && point.y < y + height + margin;
}

void drawBacklightSlider() {
  finishDmaTransfer(true);
  const int filled = backlight_duty * kSliderWidth / 255;
  display.fillRect(kSliderX, kSliderY, filled, kSliderHeight, TFT_YELLOW);
  display.fillRect(kSliderX + filled, kSliderY, kSliderWidth - filled,
                   kSliderHeight, TFT_DARKGREY);
  display.drawRect(kSliderX - 1, kSliderY - 1, kSliderWidth + 2,
                   kSliderHeight + 2, TFT_WHITE);
  char text[24];
  snprintf(text, sizeof(text), "BACKLIGHT %3d/255", backlight_duty);
  display.setTextSize(1);
  display.setTextDatum(textdatum_t::bottom_left);
  display.setTextColor(TFT_LIGHTGREY, kDiagBackground);
  display.setTextPadding(kSliderWidth / 2);
  display.drawString(text, kSliderX, kSliderY - 4);
  display.setTextPadding(0);
}

void drawPollButton() {
  finishDmaTransfer(true);
  const bool polling = diag_test.polling();
  const uint16_t color = polling ? TFT_RED : TFT_DARKGREEN;
  display.fillRoundRect(kButtonX, kButtonY, kButtonWidth, kButtonHeight, 8,
                        color);
  display.setTextSize(2);
  display.setTextDatum(textdatum_t::middle_center);
  display.setTextColor(TFT_WHITE, color);
  display.drawString(polling ? "STOP" : "POLL", kButtonX + kButtonWidth / 2,
                     kButtonY + kButtonHeight / 2);
  display.setTextSize(1);
}

void handleDiagTouch(const lgfx::touch_point_t* points, uint8_t count,
                     uint8_t old_count) {
  if (count == 0) {
    return;
  }
  const lgfx::touch_point_t& point = points[0];
  if (old_count == 0 &&
      inside(point, kButtonX, kButtonY, kButtonWidth, kButtonHeight, 8)) {
    diag_test.toggle();
    drawPollButton();
    return;
  }
  if (old_count == 0 && point.y < 32) {  // the title row switches the set
    diag_test.nextSet();
    return;
  }
  if (inside(point, kSliderX, kSliderY, kSliderWidth, kSliderHeight, 16)) {
    const int x = std::min(std::max(point.x - kSliderX, 0), kSliderWidth);
    const uint8_t duty = static_cast<uint8_t>(x * 255 / kSliderWidth);
    if (duty != backlight_duty) {
      backlight_duty = duty;
      runtime::writePwm(board::kLcdBacklightPwmChannel, duty);
      drawBacklightSlider();
    }
  }
}

#if LIGHT_DIAGNOSTIC
void renderLight() {
  char text[24];
  snprintf(text, sizeof(text), "LIGHT %4d", light_sensor.raw());
  finishDmaTransfer(true);
  display.setTextSize(1);
  display.setTextDatum(textdatum_t::bottom_left);
  display.setTextColor(TFT_YELLOW, kDiagBackground);
  display.drawString(text, 8, display.height() - 8);
}
#endif

void renderDiagTest() {
  if (!diag_test.takeDirty()) {
    return;
  }
  finishDmaTransfer(true);
  display.setTextDatum(textdatum_t::top_left);
  display.setTextSize(2);
  display.setTextPadding(display.width() - 32);
  for (int i = 0; i < DiagTest::kLineCount; ++i) {
    display.setTextColor(i == 0 ? TFT_CYAN : TFT_WHITE, kDiagBackground);
    display.drawString(diag_test.line(i), 16, 36 + i * 20);
  }
  display.setTextPadding(0);
  display.setTextSize(1);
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
  display.setRotation(board::kRotation);
  display.setColorDepth(16);
  runtime::configurePwmTimer(board::kLcdBacklightPwmHz,
                             board::kLcdBacklightPwmTimer);
  runtime::attachPwm(board::kLcdBacklight, board::kLcdBacklightPwmChannel,
                     board::kLcdBacklightPwmHz, 255,
                     board::kLcdBacklightPwmTimer);

  runtime::logPrintf("logical display: %d x %d\n", display.width(), display.height());
  runtime::logLine("RGB status LED: GPIO 4/16/17 (R/G/B), active-low PWM, off");
#if SPEAKER_DIAGNOSTIC
  speaker.begin();
  runtime::logPrintf("speaker: GPIO%d (DAC channel 1) to 8002A; tap to beep\n",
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
#if CAN_DIAGNOSTIC
  drawCanBackground();
  can_diagnostic.begin();
#elif DIAG_DIAGNOSTIC
  drawDiagBackground();
  diag_test.begin();
#else
  drawTouchBackground();
#endif
#if LIGHT_DIAGNOSTIC
  light_sensor.begin();
#endif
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
#if CAN_DIAGNOSTIC
      // 'm' on the serial console does the same as a tap (stdin is
      // non-blocking without a UART driver installed).
      if (getchar() == 'm') {
        can_diagnostic.nextMode();
      }
      can_diagnostic.update(now);
      renderCanDiagnostic();
#elif DIAG_DIAGNOSTIC
      // Serial console: 'r' starts or stops polling, 's' switches the set.
      switch (getchar()) {
        case 'r':
          diag_test.toggle();
          drawPollButton();
          break;
        case 's':
          diag_test.nextSet();
          break;
      }
      diag_test.update(runtime::milliseconds());
      renderDiagTest();
#if LIGHT_DIAGNOSTIC
      if (light_sensor.update(now)) {
        renderLight();
      }
#endif
#endif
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
