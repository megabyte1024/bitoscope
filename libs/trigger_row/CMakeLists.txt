# SPDX-License-Identifier: MIT

add_library(bitoscope_trigger_row STATIC
    duration.cpp
    row_spec.cpp
    decoder_stack.cpp
    bound_row.cpp
    mark_order.cpp
    word_steps.cpp
    count_step.cpp
    block_conditions.cpp
    item_starts.cpp
    item_lanes.cpp
    decoded_way.cpp
    kept_lines.cpp
    row_search.cpp
    listed_items.cpp
    match_width.cpp
    step_ways.cpp
    row_engine.cpp
    row_vocabularies.cpp
    reached_text.cpp
)

target_include_directories(bitoscope_trigger_row PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_trigger_row
    PUBLIC bitoscope_trigger_steps bitoscope_trigger_items
    PRIVATE bitoscope_fixed_math bitoscope_display_text bitoscope_measured_text bitoscope_free_worker bitoscope_wait_guard
)
target_compile_features(bitoscope_trigger_row PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_trigger_row)
