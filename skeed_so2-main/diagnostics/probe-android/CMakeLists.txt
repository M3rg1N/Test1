cmake_minimum_required(VERSION 3.22)
project(vmm_probe LANGUAGES CXX)

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "Use the Android NDK toolchain with ANDROID_ABI=arm64-v8a")
endif()

add_library(probe SHARED probe.cpp)
set_target_properties(probe PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_compile_options(probe PRIVATE -Wall -Wextra -Wpedantic)
target_link_options(probe PRIVATE -Wl,-z,max-page-size=16384)
target_link_libraries(probe PRIVATE dl)
