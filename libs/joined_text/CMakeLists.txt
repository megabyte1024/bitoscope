# SPDX-License-Identifier: MIT

add_library(bitoscope_joined_text STATIC
    joined_text.cpp
)

target_include_directories(bitoscope_joined_text PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_joined_text PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_joined_text)
