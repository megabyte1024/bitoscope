# SPDX-License-Identifier: MIT

add_library(bitoscope_match_table STATIC
    match_table.cpp
)

target_include_directories(bitoscope_match_table PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_match_table
    PUBLIC bitoscope_trigger_row bitoscope_whole_file
    PRIVATE bitoscope_display_text bitoscope_measured_text bitoscope_fixed_math
)
target_compile_features(bitoscope_match_table PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_match_table)
