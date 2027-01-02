# SPDX-License-Identifier: MIT

add_library(bitoscope_gui_trigger STATIC
    armed_counts.cpp
    asked_text.cpp
    capture_span.cpp
    capture_worker.cpp
    card_columns.cpp
    card_facts.cpp
    card_marks.cpp
    decoded_edit.cpp
    diagram.cpp
    diagram_edit.cpp
    diagram_gesture.cpp
    diagram_ghost.cpp
    diagram_ink.cpp
    diagram_layout.cpp
    diagram_shape.cpp
    diagram_time.cpp
    diagram_words.cpp
    edge_reader.cpp
    from_signal.cpp
    graph.cpp
    item_take.cpp
    lane_buttons.cpp
    lookback.cpp
    match_box.cpp
    match_search.cpp
    readable_time.cpp
    row_words.cpp
    saved_triggers.cpp
    session_follower.cpp
    searched_capture.cpp
    session_decoders.cpp
    signal_take.cpp
    simple_trigger.cpp
    step_access.cpp
    step_drawing.cpp
    trigger_edit.cpp
    trigger_history.cpp
    trigger_places.cpp
    trigger_store.cpp
    trigger_texts.cpp
    trigger_use.cpp
)

target_include_directories(bitoscope_gui_trigger PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_gui_trigger
    PUBLIC bitoscope_trigger_file bitoscope_trigger_items bitoscope_trigger_row bitoscope_trigger_sentence bitoscope_trigger
           bitoscope_i18n
    PRIVATE bitoscope_display_text bitoscope_typed_text bitoscope_fixed_math bitoscope_save_name bitoscope_match_table
            bitoscope_free_worker bitoscope_joined_text
)
target_compile_features(bitoscope_gui_trigger PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui_trigger)
