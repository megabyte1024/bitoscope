# SPDX-License-Identifier: MIT

add_library(bitoscope_firmware_file STATIC
    firmware_file.cpp
    firmware_file.h
)

target_include_directories(bitoscope_firmware_file PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_firmware_file PRIVATE bitoscope_display_text bitoscope_whole_file)
target_compile_features(bitoscope_firmware_file PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_firmware_file)
