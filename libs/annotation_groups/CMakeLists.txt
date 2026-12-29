# SPDX-License-Identifier: MIT

add_library(bitoscope_annotation_groups STATIC
    annotation_block.cpp
    annotation_groups.cpp
    annotation_reader.cpp
    coverage_pyramid.cpp
    result_budget.cpp
)

target_include_directories(bitoscope_annotation_groups PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_annotation_groups PUBLIC bitoscope_decode)

target_compile_features(bitoscope_annotation_groups PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_annotation_groups)
bitoscope_enable_pch(bitoscope_annotation_groups)
