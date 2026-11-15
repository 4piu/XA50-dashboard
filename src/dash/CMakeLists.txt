cmake_minimum_required(VERSION 3.16)

# Shared components live in the repository root components/: the diagnostic
# library, the board definition, and lgfx (LovyanGFX from the pinned
# submodule, ESP32 sources only).
set(EXTRA_COMPONENT_DIRS
  "${CMAKE_CURRENT_LIST_DIR}/src"
  "${CMAKE_CURRENT_LIST_DIR}/../../components/xa50_diag"
  "${CMAKE_CURRENT_LIST_DIR}/../../components/xa50_board"
  "${CMAKE_CURRENT_LIST_DIR}/../../components/lgfx")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(xa50-dash)
