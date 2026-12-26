cmake_minimum_required(VERSION 3.20)
project(CoralContract LANGUAGES CXX)

# Intentionally external. This checks the headers and targets we ship.
find_package(coral CONFIG REQUIRED)
add_library(contract MODULE plugin.cc)
target_link_libraries(contract PRIVATE coral::core)
