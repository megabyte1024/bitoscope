# SPDX-License-Identifier: MIT

add_library(bitoscope_save_name STATIC
    save_name.cpp
    save_name.h
)

target_include_directories(bitoscope_save_name PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_save_name PRIVATE bitoscope_display_text bitoscope_typed_text)
target_compile_features(bitoscope_save_name PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_save_name)
