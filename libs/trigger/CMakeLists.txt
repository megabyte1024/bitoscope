# SPDX-License-Identifier: MIT

add_library(bitoscope_trigger_split STATIC
    trigger_split.cpp
)

target_include_directories(bitoscope_trigger_split PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_trigger_split PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_trigger_split)

add_library(bitoscope_trigger STATIC
    row_from_matches.cpp
)

target_include_directories(bitoscope_trigger PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_trigger PUBLIC cxx_std_23)
target_link_libraries(bitoscope_trigger PUBLIC bitoscope_trigger_split bitoscope_trigger_row)
bitoscope_enable_warnings(bitoscope_trigger)
