# SPDX-License-Identifier: MIT

add_library(bitoscope_decoder_host STATIC
    decoded_source.cpp
    decoder_launch.cpp
    stored_decode.cpp
    decode_job.cpp
    decode_job_run.cpp
    decoder_plugin_client.cpp
    decoder_plugin_pool.cpp
    growing_capture.cpp
    item_feed.cpp
    job_verdict.cpp
    lent_program.cpp
    pacing_policy.cpp
    pacing_policy.h
    plugin_decoder.cpp
    ring_feed.cpp
    running_items.cpp
    stack_job.cpp
    stacked_decoders.cpp
    thrown_text.cpp
    told_items.cpp
    told_promise.cpp
    trigger_decoders.cpp
    trigger_lines.cpp
)

target_include_directories(bitoscope_decoder_host PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/core
    ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

find_package(Threads REQUIRED)
target_link_libraries(bitoscope_decoder_host
    PUBLIC
        bitoscope_plugin_host
        bitoscope_decoder_ipc
        bitoscope_decode_ring_producer
        bitoscope_bulk_ring
        bitoscope_declared_decoder
        bitoscope_decode
        bitoscope_capture
        bitoscope_program_config
        bitoscope_trigger_items
    PRIVATE
        Threads::Threads
        bitoscope_display_text
        bitoscope_free_worker
        bitoscope_wait_guard
)

target_compile_features(bitoscope_decoder_host PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_decoder_host)
