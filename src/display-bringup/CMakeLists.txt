cmake_minimum_required(VERSION 3.16)

# PlatformIO treats src/ as the application component automatically. Declare
# it explicitly as well so a stock ESP-IDF `idf.py build` discovers it.
# The shared diagnostic library lives at the repository root.
set(EXTRA_COMPONENT_DIRS
  "${CMAKE_CURRENT_LIST_DIR}/src"
  "${CMAKE_CURRENT_LIST_DIR}/../../components/xa50_diag")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(xa50-display-bringup)
