idf_component_register(
  SRCS "main.cpp"
  INCLUDE_DIRS "."
  REQUIRES LovyanGFX driver esp_timer
)

# Keep the native-IDF configuration here so the same project also works with
# Espressif's idf.py, independently of PlatformIO build flags.
target_compile_definitions(${COMPONENT_LIB} PRIVATE
  NATIVE_ESP_IDF=1
  LCD_SPI_FREQUENCY=80000000
  LCD_USE_DMA=1
  TOUCH_DIAGNOSTIC=1
  SPEAKER_DIAGNOSTIC=1
  CAN_DIAGNOSTIC=1
)
