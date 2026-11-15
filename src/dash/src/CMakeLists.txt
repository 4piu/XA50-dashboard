idf_component_register(
  SRCS "main.cpp" "acquisition.cpp" "store.cpp" "view.cpp" "ui.cpp" "demo.cpp" "lights.cpp" "logger.cpp"
  INCLUDE_DIRS "."
  REQUIRES lgfx driver esp_timer fatfs sdmmc xa50_diag xa50_board
)
