idf_component_register(
  SRCS "main.cpp"
  INCLUDE_DIRS "."
  REQUIRES lgfx driver esp_adc esp_timer xa50_diag xa50_board
)

# Keep the native-IDF configuration here so the same project also works with
# Espressif's idf.py, independently of PlatformIO build flags.
target_compile_definitions(${COMPONENT_LIB} PRIVATE
  NATIVE_ESP_IDF=1
  LCD_SPI_FREQUENCY=80000000
  LCD_USE_DMA=1
  TOUCH_DIAGNOSTIC=1
  SPEAKER_DIAGNOSTIC=1
  LIGHT_DIAGNOSTIC=1
  # At most one of these two owns the TWAI controller.
  CAN_DIAGNOSTIC=0
  DIAG_DIAGNOSTIC=1
)
