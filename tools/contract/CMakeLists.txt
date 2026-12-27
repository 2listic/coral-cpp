cmake_minimum_required(VERSION 3.20)
project(CoralContract LANGUAGES CXX)

# Intentionally external. This checks the headers and targets we ship.
find_package(coral CONFIG REQUIRED)
add_library(contract MODULE plugin.cc)
target_link_libraries(contract PRIVATE coral::core)

enable_testing()
add_test(NAME native_preflight
  COMMAND "${CMAKE_COMMAND}"
    "-DCLI=$<TARGET_FILE:coral::coral>"
    "-DPLUGIN=$<TARGET_FILE:contract>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/preflight.cmake")
