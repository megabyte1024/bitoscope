# SPDX-License-Identifier: MIT

add_library(bitoscope_capture INTERFACE)

target_include_directories(bitoscope_capture INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

add_library(bitoscope_capture_plan INTERFACE)
target_include_directories(bitoscope_capture_plan INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_capture_plan INTERFACE bitoscope_display_text bitoscope_fixed_math)
target_compile_features(bitoscope_capture_plan INTERFACE cxx_std_23)

target_link_libraries(bitoscope_capture INTERFACE bitoscope_capture_plan bitoscope_decode bitoscope_lz4_block bitoscope_checksum
    bitoscope_trigger bitoscope_trigger_row bitoscope_window_assembler
    bitoscope_raw_capture_buffer bitoscope_history_ring_floor bitoscope_triggered_window
    bitoscope_capture_snapshot bitoscope_block_clearing bitoscope_arena_growth bitoscope_cgroup_memory_limit
    bitoscope_capture_memory)

target_compile_features(bitoscope_capture INTERFACE cxx_std_23)

add_library(bitoscope_raw_capture_buffer STATIC
    arena_block.cpp
    pack_scratch.cpp
    raw_capture_buffer.cpp
    capture_index.cpp
    live_pyramid.cpp
    open_window.cpp
)

target_include_directories(bitoscope_raw_capture_buffer
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${CMAKE_SOURCE_DIR}/libs/core
            ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

target_link_libraries(bitoscope_raw_capture_buffer
    PUBLIC bitoscope_free_worker bitoscope_capture_plan bitoscope_capture_memory bitoscope_pulse_segment
    PRIVATE bitoscope_lz4_block bitoscope_checksum bitoscope_run_segment)

target_compile_features(bitoscope_raw_capture_buffer PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_raw_capture_buffer)

add_library(bitoscope_capture_read STATIC
    read_samples.cpp
)

target_include_directories(bitoscope_capture_read PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/core
    ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

target_link_libraries(bitoscope_capture_read PUBLIC bitoscope_capture)

target_compile_features(bitoscope_capture_read PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_capture_read)

add_library(bitoscope_capture_line_source STATIC
    capture_line_source.cpp
)

target_include_directories(bitoscope_capture_line_source PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/core
    ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

target_link_libraries(bitoscope_capture_line_source PUBLIC bitoscope_capture bitoscope_trigger_row)

target_compile_features(bitoscope_capture_line_source PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_capture_line_source)

add_library(bitoscope_pack_pool STATIC
    pack_pool.cpp
)

target_include_directories(bitoscope_pack_pool PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/core
    ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

find_package(Threads REQUIRED)
target_link_libraries(bitoscope_pack_pool PUBLIC bitoscope_capture Threads::Threads)

target_compile_features(bitoscope_pack_pool PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_pack_pool)

add_library(bitoscope_run_segment STATIC
    run_segment.cpp
    run_window.cpp
    stream_lag.cpp
    run_window_assembler.cpp
)

target_include_directories(bitoscope_run_segment PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_run_segment PRIVATE bitoscope_fixed_math)

target_compile_features(bitoscope_run_segment PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_run_segment)

add_library(bitoscope_pulse_segment STATIC
    pulse_segment.cpp
)

target_include_directories(bitoscope_pulse_segment PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_pulse_segment
    PUBLIC bitoscope_zstd_block
    PRIVATE bitoscope_run_segment)

target_compile_features(bitoscope_pulse_segment PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_pulse_segment)

add_library(bitoscope_history_ring_floor STATIC
    history_ring_floor.cpp
)

target_include_directories(bitoscope_history_ring_floor PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_history_ring_floor PUBLIC bitoscope_capture_plan)

target_compile_features(bitoscope_history_ring_floor PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_history_ring_floor)

add_library(bitoscope_triggered_window STATIC
    triggered_window.cpp
)

target_include_directories(bitoscope_triggered_window PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_triggered_window PRIVATE bitoscope_trigger_row bitoscope_display_text)
target_compile_features(bitoscope_triggered_window PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_triggered_window)

add_library(bitoscope_capture_snapshot STATIC
    capture_snapshot.cpp
)

target_include_directories(bitoscope_capture_snapshot
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${CMAKE_SOURCE_DIR}/libs/core
            ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

target_link_libraries(bitoscope_capture_snapshot PUBLIC bitoscope_capture_plan)

target_compile_features(bitoscope_capture_snapshot PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_capture_snapshot)

add_library(bitoscope_block_clearing STATIC
    block_clearing.cpp
)

target_include_directories(bitoscope_block_clearing PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_block_clearing PUBLIC Threads::Threads)

target_compile_features(bitoscope_block_clearing PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_block_clearing)

add_library(bitoscope_arena_growth STATIC
    arena_growth.cpp
    block_supply_ahead.cpp
)

target_include_directories(bitoscope_arena_growth PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_arena_growth PUBLIC bitoscope_block_clearing bitoscope_history_ring_floor
    bitoscope_capture_plan bitoscope_capture_memory)

target_compile_features(bitoscope_arena_growth PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_arena_growth)

add_library(bitoscope_capture_session STATIC
    capture_session.cpp
)

target_include_directories(bitoscope_capture_session PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/core
    ${CMAKE_SOURCE_DIR}/libs/sample_chunks
)

target_link_libraries(bitoscope_capture_session PUBLIC bitoscope_pack_pool bitoscope_run_segment
    PRIVATE bitoscope_plugin_ring bitoscope_checksum bitoscope_display_text)

target_compile_features(bitoscope_capture_session PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_capture_session)

add_library(bitoscope_cgroup_memory_limit STATIC
    cgroup_memory_limit.cpp
)

target_include_directories(bitoscope_cgroup_memory_limit PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(bitoscope_cgroup_memory_limit PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cgroup_memory_limit)

add_library(bitoscope_capture_memory STATIC
    arena_memory.cpp
    guaranteed_samples.cpp
    memory_ledger.cpp
    program_words.cpp
)

target_include_directories(bitoscope_capture_memory PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_capture_memory PUBLIC bitoscope_capture_plan)
target_compile_features(bitoscope_capture_memory PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_capture_memory)
