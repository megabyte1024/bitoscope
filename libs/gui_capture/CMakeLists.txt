# SPDX-License-Identifier: MIT

add_library(bitoscope_gui_capture STATIC
    capture_end_recorder.cpp
    capture_events.h
    capture_end_recorder.h
    capture_history.cpp
    capture_history.h
    capture_outcome.cpp
    capture_outcome.h
    capture_run.cpp
    capture_run.h
    capture_saving.cpp
    capture_saving.h
    capture_settings.cpp
    capture_trim.cpp
    capture_trim.h
    capture_settings.h
    capture_status.cpp
    capture_status.h
    channel_names.cpp
    channel_names.h
    close_flow.cpp
    close_flow.h
    count_text.h
    default_channel_colors.cpp
    default_channel_colors.h
    device_abilities.cpp
    device_abilities.h
    length_text.cpp
    length_text.h
    live_capture_slot.cpp
    live_capture_slot.h
    panel_capture.cpp
    panel_capture.h
    posting_acquisition_events.cpp
    posting_acquisition_events.h
    repeat_run.cpp
    repeat_run.h
    run_capture.cpp
    run_capture.h
    save_all.cpp
    save_all.h
    start_flow.cpp
    start_flow.h
    start_memory.cpp
    start_memory.h
    unsaved_captures.cpp
    unsaved_captures.h
    unsaved_mark.cpp
    unsaved_mark.h
    unsaved_policy.h
)

target_include_directories(bitoscope_gui_capture PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

find_package(Threads REQUIRED)
target_link_libraries(bitoscope_gui_capture
    PUBLIC bitoscope_acquisition bitoscope_gui_events bitoscope_trigger bitoscope_trigger_file
           bitoscope_waveform_view bitoscope_display_text bitoscope_typed_text
    PRIVATE Threads::Threads bitoscope_fixed_math bitoscope_driver_ipc_host
)

target_compile_features(bitoscope_gui_capture PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui_capture)
bitoscope_enable_pch(bitoscope_gui_capture)
