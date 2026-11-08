idf_component_register(
  SRCS "xa50_diag.cpp"
  INCLUDE_DIRS "include"
  REQUIRES driver esp_common freertos log
)
