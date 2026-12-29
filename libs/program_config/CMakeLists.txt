# SPDX-License-Identifier: MIT

add_library(bitoscope_program_config STATIC
    program_config.cpp
    program_config.h
)

target_include_directories(bitoscope_program_config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_program_config PUBLIC cxx_std_23)
target_link_libraries(bitoscope_program_config PRIVATE bitoscope_display_text bitoscope_whole_file)
bitoscope_enable_warnings(bitoscope_program_config)
