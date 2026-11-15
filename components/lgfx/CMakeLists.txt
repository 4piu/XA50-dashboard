# LovyanGFX for the ESP32 only, from the pinned submodule in
# components/LovyanGFX. Its own CMake also compiles every other platform's
# sources; their repeated file names (Bus_SPI.cpp, common.cpp, ...) collide
# in PlatformIO's object naming for components outside the project folder.
set(LGFX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../LovyanGFX")
file(GLOB SRCS
  "${LGFX_ROOT}/src/lgfx/Fonts/efont/*.c"
  "${LGFX_ROOT}/src/lgfx/Fonts/IPA/*.c"
  "${LGFX_ROOT}/src/lgfx/Fonts/lvgl/*.c"
  "${LGFX_ROOT}/src/lgfx/utility/*.c"
  "${LGFX_ROOT}/src/lgfx/v1/*.cpp"
  "${LGFX_ROOT}/src/lgfx/v1/lv_font/*.c"
  "${LGFX_ROOT}/src/lgfx/v1/misc/*.cpp"
  "${LGFX_ROOT}/src/lgfx/v1/panel/*.cpp"
  "${LGFX_ROOT}/src/lgfx/v1/platforms/esp32/*.cpp"
  "${LGFX_ROOT}/src/lgfx/v1/touch/*.cpp")

idf_component_register(
  SRCS ${SRCS}
  INCLUDE_DIRS "${LGFX_ROOT}/src"
  REQUIRES nvs_flash efuse esp_lcd driver esp_timer esp_mm
)
