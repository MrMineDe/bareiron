# This file is meant for use with ESP-IDF or PlatformIO.
# Compilation for other platforms must be done manually.

FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/main/*.*)

idf_component_register(SRCS ${app_sources}
  PRIV_REQUIRES esp_wifi nvs_flash esp_timer
  INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/include")

target_compile_options(${COMPONENT_LIB} PRIVATE -fstack-usage -fcallgraph-info=su -g)
