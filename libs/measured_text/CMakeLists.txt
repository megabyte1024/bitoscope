# SPDX-License-Identifier: MIT

add_library(bitoscope_measured_text STATIC
    measured_text.cpp
    measured_text.h
)

target_include_directories(bitoscope_measured_text PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_measured_text PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_measured_text PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_measured_text)
