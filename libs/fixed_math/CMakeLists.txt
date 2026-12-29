# SPDX-License-Identifier: MIT

add_library(bitoscope_fixed_math STATIC
    mul_div.cpp
)

target_include_directories(bitoscope_fixed_math PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_fixed_math PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_fixed_math)
