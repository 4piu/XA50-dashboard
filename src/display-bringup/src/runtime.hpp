#pragma once

#include <cstdarg>
#include <cstdint>
#include <cstdio>

#ifndef NATIVE_ESP_IDF
#define NATIVE_ESP_IDF 0
#endif

#if NATIVE_ESP_IDF
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#else
#include <Arduino.h>
#endif

namespace runtime {

inline void beginConsole(uint32_t baud) {
#if NATIVE_ESP_IDF
  (void)baud;
#else
  Serial.begin(baud);
#endif
}

inline void logPrintf(const char* format, ...) {
  va_list arguments;
  va_start(arguments, format);
#if NATIVE_ESP_IDF
  vprintf(format, arguments);
  fflush(stdout);
#else
  char buffer[256];
  vsnprintf(buffer, sizeof(buffer), format, arguments);
  Serial.print(buffer);
#endif
  va_end(arguments);
}

inline void logLine(const char* text = "") { logPrintf("%s\n", text); }

inline uint32_t milliseconds() {
#if NATIVE_ESP_IDF
  return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
#else
  return millis();
#endif
}

inline uint32_t microseconds() {
#if NATIVE_ESP_IDF
  return static_cast<uint32_t>(esp_timer_get_time());
#else
  return micros();
#endif
}

inline void sleepMilliseconds(uint32_t duration_ms) {
#if NATIVE_ESP_IDF
  vTaskDelay(pdMS_TO_TICKS(duration_ms));
#else
  delay(duration_ms);
#endif
}

inline void configureOutput(int pin, bool initial_high) {
#if NATIVE_ESP_IDF
  const gpio_num_t gpio = static_cast<gpio_num_t>(pin);
  ESP_ERROR_CHECK(gpio_set_level(gpio, initial_high ? 1 : 0));
  ESP_ERROR_CHECK(gpio_set_direction(gpio, GPIO_MODE_OUTPUT));
#else
  digitalWrite(pin, initial_high ? HIGH : LOW);
  pinMode(pin, OUTPUT);
#endif
}

inline void writeOutput(int pin, bool high) {
#if NATIVE_ESP_IDF
  ESP_ERROR_CHECK(
      gpio_set_level(static_cast<gpio_num_t>(pin), high ? 1 : 0));
#else
  digitalWrite(pin, high ? HIGH : LOW);
#endif
}

inline void configurePwmTimer(uint32_t frequency_hz, int timer = 3) {
#if NATIVE_ESP_IDF
  ledc_timer_config_t config = {};
  config.speed_mode = LEDC_HIGH_SPEED_MODE;
  config.duty_resolution = LEDC_TIMER_8_BIT;
  config.timer_num = static_cast<ledc_timer_t>(timer);
  config.freq_hz = frequency_hz;
  config.clk_cfg = LEDC_AUTO_CLK;
  ESP_ERROR_CHECK(ledc_timer_config(&config));
#else
  (void)frequency_hz;
  (void)timer;
#endif
}

inline void attachPwm(int pin, int channel, uint32_t frequency_hz,
                      uint32_t initial_duty, int timer = 3) {
#if NATIVE_ESP_IDF
  (void)frequency_hz;
  ledc_channel_config_t config = {};
  config.gpio_num = pin;
  config.speed_mode = LEDC_HIGH_SPEED_MODE;
  config.channel = static_cast<ledc_channel_t>(channel);
  config.intr_type = LEDC_INTR_DISABLE;
  config.timer_sel = static_cast<ledc_timer_t>(timer);
  config.duty = initial_duty;
  config.hpoint = 0;
  ESP_ERROR_CHECK(ledc_channel_config(&config));
#else
  (void)timer;
  ledcSetup(channel, frequency_hz, 8);
  ledcWrite(channel, initial_duty);
  ledcAttachPin(pin, channel);
#endif
}

inline void writePwm(int channel, uint32_t duty) {
#if NATIVE_ESP_IDF
  const ledc_channel_t ledc_channel = static_cast<ledc_channel_t>(channel);
  ESP_ERROR_CHECK(ledc_set_duty(LEDC_HIGH_SPEED_MODE, ledc_channel, duty));
  ESP_ERROR_CHECK(ledc_update_duty(LEDC_HIGH_SPEED_MODE, ledc_channel));
#else
  ledcWrite(channel, duty);
#endif
}

}  // namespace runtime
