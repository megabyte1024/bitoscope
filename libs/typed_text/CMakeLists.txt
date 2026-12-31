# SPDX-License-Identifier: MIT

add_library(bitoscope_typed_text STATIC
    typed_numbers.cpp
    typed_numbers.h
    typed_path.cpp
    typed_path.h
)

target_include_directories(bitoscope_typed_text PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_typed_text PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_typed_text PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_typed_text)
