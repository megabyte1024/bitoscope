# SPDX-License-Identifier: MIT

add_library(bitoscope_gui_clipboard STATIC
    paste_into_field.cpp
    paste_into_field.h
    system_clipboard.h
)

target_include_directories(bitoscope_gui_clipboard PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_gui_clipboard PUBLIC bitoscope_imgui)
target_compile_features(bitoscope_gui_clipboard PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui_clipboard)
