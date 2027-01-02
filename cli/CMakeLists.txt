# SPDX-License-Identifier: MIT

find_package(Threads REQUIRED)

add_library(bitoscope_cli_ring_summary STATIC
    live_capture_end.cpp
    ring_summary.cpp
)

target_include_directories(bitoscope_cli_ring_summary PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(bitoscope_cli_ring_summary PUBLIC
    bitoscope_ring_consumer
    bitoscope_chunk_summary
    bitoscope_driver_ipc
    Threads::Threads
)
target_link_libraries(bitoscope_cli_ring_summary PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_cli_ring_summary PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_ring_summary)

add_library(bitoscope_cli_poll_waker STATIC
    poll_waker.cpp
)

target_include_directories(bitoscope_cli_poll_waker PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_cli_poll_waker PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_poll_waker)

add_library(bitoscope_cli_last_handler STATIC
    last_handler.cpp
)

target_include_directories(bitoscope_cli_last_handler PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(bitoscope_cli_last_handler PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_last_handler)

add_library(bitoscope_cli_run_stop STATIC
    run_stop.cpp
)

target_include_directories(bitoscope_cli_run_stop PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_run_stop PUBLIC Threads::Threads)
target_compile_features(bitoscope_cli_run_stop PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_run_stop)

add_library(bitoscope_cli_status_line STATIC
    status_line.cpp
    terminal_line.cpp
    watched_output.cpp
)

target_include_directories(bitoscope_cli_status_line
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(bitoscope_cli_status_line PRIVATE bitoscope_capture_plan)
target_link_libraries(bitoscope_cli_status_line PUBLIC bitoscope_acquisition bitoscope_trigger_row)
target_compile_features(bitoscope_cli_status_line PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_status_line)

add_library(bitoscope_cli_settings STATIC
    cli_settings.cpp
)

target_include_directories(bitoscope_cli_settings PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(bitoscope_cli_settings PUBLIC
    bitoscope_driver_ipc
    bitoscope_pipe_clients
    bitoscope_device_properties
)
target_link_libraries(bitoscope_cli_settings PRIVATE bitoscope_display_text bitoscope_property_text)
target_compile_features(bitoscope_cli_settings PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_settings)

add_library(bitoscope_cli_units STATIC
    cli_units.cpp
)

target_include_directories(bitoscope_cli_units PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_units PUBLIC bitoscope_capture bitoscope_trigger
                      PRIVATE bitoscope_display_text bitoscope_typed_text bitoscope_fixed_math)
target_compile_features(bitoscope_cli_units PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_units)

add_library(bitoscope_cli_args STATIC
    cli_args.cpp
)

target_include_directories(bitoscope_cli_args PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_args PUBLIC bitoscope_cli_units bitoscope_acquisition_ring_config)
target_link_libraries(bitoscope_cli_args PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_cli_args PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_args)

add_library(bitoscope_cli_trigger_file STATIC
    cli_trigger_file.cpp
)

target_include_directories(bitoscope_cli_trigger_file PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_trigger_file PUBLIC bitoscope_cli_args bitoscope_trigger_items)
target_link_libraries(bitoscope_cli_trigger_file PRIVATE bitoscope_joined_text bitoscope_trigger_file bitoscope_trigger_row)
target_compile_features(bitoscope_cli_trigger_file PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_trigger_file)

add_library(bitoscope_cli_open STATIC
    cli_open.cpp
)

target_include_directories(bitoscope_cli_open PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_open PUBLIC bitoscope_cli_args bitoscope_cli_run_stop bitoscope_cli_trigger_file)
target_link_libraries(bitoscope_cli_open PRIVATE
    bitoscope_display_text
    bitoscope_typed_text
    bitoscope_measured_text
    bitoscope_hdf5_reader
    bitoscope_capture_line_source
    bitoscope_trigger_file
    bitoscope_trigger_row
    bitoscope_trigger
    bitoscope_match_table
    bitoscope_fixed_math
    bitoscope_trigger_sentence
    bitoscope_decoder_host
)
target_compile_features(bitoscope_cli_open PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_open)

add_library(bitoscope_cli_acquire STATIC
    cli_acquire.cpp
)

target_include_directories(bitoscope_cli_acquire PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_cli_acquire PUBLIC
    bitoscope_cli_args
    bitoscope_cli_units
    bitoscope_capture
    bitoscope_capture_read
    bitoscope_capture_session
    bitoscope_acquisition
    bitoscope_cli_status_line
    bitoscope_cli_settings
    bitoscope_cli_annotation_filter
    bitoscope_pipe_clients
    bitoscope_typed_text
)
target_link_libraries(bitoscope_cli_acquire PRIVATE bitoscope_trigger_row)
target_compile_features(bitoscope_cli_acquire PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_acquire)

add_library(bitoscope_cli_decode STATIC
    cli_decode.cpp
    decoded_results.cpp
)

target_include_directories(bitoscope_cli_decode PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_decode PUBLIC
    bitoscope_annotation_groups
    bitoscope_capture
    bitoscope_capture_read
    bitoscope_cli_annotation_filter
    bitoscope_cli_args
    bitoscope_decode
)
target_link_libraries(bitoscope_cli_decode PRIVATE bitoscope_decoder_host)
target_compile_features(bitoscope_cli_decode PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_decode)

add_library(bitoscope_cli_save STATIC
    cli_save.cpp
)

target_include_directories(bitoscope_cli_save PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_save PUBLIC
    bitoscope_acquisition
    bitoscope_capture
    bitoscope_cli_args
    bitoscope_cli_decode
    bitoscope_pipe_clients
)
target_link_libraries(bitoscope_cli_save PRIVATE
    bitoscope_cli_trigger_file
    bitoscope_decoder_host
    bitoscope_display_text
    bitoscope_typed_text
    bitoscope_saved_properties
)
target_compile_features(bitoscope_cli_save PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_save)

add_library(bitoscope_cli_repeat STATIC
    cli_repeat.cpp
)

target_include_directories(bitoscope_cli_repeat PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_repeat PUBLIC
    bitoscope_cli_acquire
    bitoscope_cli_save
)
target_link_libraries(bitoscope_cli_repeat PRIVATE
    bitoscope_save_name
    bitoscope_display_text
    bitoscope_typed_text
)
target_compile_features(bitoscope_cli_repeat PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_repeat)

add_library(bitoscope_cli_annotation_filter STATIC
    cli_annotation_filter.cpp
)

target_include_directories(bitoscope_cli_annotation_filter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_annotation_filter PUBLIC bitoscope_decode PRIVATE bitoscope_joined_text)
target_compile_features(bitoscope_cli_annotation_filter PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_annotation_filter)

add_library(bitoscope_cli_drivers STATIC
    cli_drivers.cpp
)

target_include_directories(bitoscope_cli_drivers PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_drivers PRIVATE bitoscope_display_text bitoscope_driver_ipc_host bitoscope_typed_text bitoscope_property_text)
target_link_libraries(bitoscope_cli_drivers PUBLIC
    bitoscope_plugin_host
    bitoscope_pipe_clients
    bitoscope_device_properties
)
target_compile_features(bitoscope_cli_drivers PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_drivers)

add_library(bitoscope_cli_firmware STATIC
    cli_firmware.cpp
)

target_include_directories(bitoscope_cli_firmware PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_firmware PUBLIC
    bitoscope_cli_args
    bitoscope_acquisition_facets
    bitoscope_pipe_clients
)
target_link_libraries(bitoscope_cli_firmware PRIVATE bitoscope_display_text bitoscope_driver_ipc_host bitoscope_typed_text bitoscope_measured_text bitoscope_firmware_file)
target_compile_features(bitoscope_cli_firmware PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_firmware)

add_library(bitoscope_cli_decoder_plugins STATIC
    cli_decoder_plugins.cpp
)

target_include_directories(bitoscope_cli_decoder_plugins PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_decoder_plugins PUBLIC
    bitoscope_decoder_host
    bitoscope_plugin_host
)
target_link_libraries(bitoscope_cli_decoder_plugins PRIVATE bitoscope_display_text bitoscope_typed_text bitoscope_joined_text)
target_compile_features(bitoscope_cli_decoder_plugins PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_decoder_plugins)

add_library(bitoscope_cli_check_driver STATIC
    cli_check_driver.cpp
)

target_include_directories(bitoscope_cli_check_driver PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_check_driver PRIVATE bitoscope_display_text bitoscope_driver_capture_check)
target_compile_features(bitoscope_cli_check_driver PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_check_driver)

add_library(bitoscope_cli_commands STATIC
    cli_commands.cpp
)

target_include_directories(bitoscope_cli_commands PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_commands PUBLIC
    bitoscope_acquisition_facets
    bitoscope_acquisition_host_ring
    bitoscope_cli_args
    bitoscope_cli_ring_summary
    bitoscope_pipe_clients
)
target_link_libraries(bitoscope_cli_commands PRIVATE bitoscope_cli_settings bitoscope_display_text)
target_compile_features(bitoscope_cli_commands PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_commands)

add_library(bitoscope_cli_run STATIC
    cli_devices.cpp
    cli_print.cpp
    cli_run.cpp
)

target_include_directories(bitoscope_cli_run PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_cli_run PUBLIC
    bitoscope_cli_check_driver
    bitoscope_cli_commands
    bitoscope_cli_firmware
    bitoscope_cli_drivers
    bitoscope_cli_acquire
    bitoscope_cli_trigger_file
    bitoscope_cli_open
    bitoscope_cli_repeat
    bitoscope_cli_save
    bitoscope_cli_status_line
    bitoscope_cli_ring_summary
    bitoscope_cli_decoder_plugins
    bitoscope_acquisition_host_ring
    bitoscope_acquisition_ring_config
    bitoscope_capture
    bitoscope_capture_session
    bitoscope_hdf5_writer
    bitoscope_cli_poll_waker
    bitoscope_cli_run_stop
    bitoscope_program_config
)
target_link_libraries(bitoscope_cli_run PRIVATE bitoscope_display_text bitoscope_typed_text bitoscope_joined_text bitoscope_trigger_file)
target_compile_features(bitoscope_cli_run PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli_run)

add_executable(bitoscope_cli main.cpp)

target_link_libraries(bitoscope_cli PRIVATE
    bitoscope_minimum_processor
    bitoscope_cli_run
    bitoscope_cli_drivers
    bitoscope_cli_last_handler
    bitoscope_cli_status_line
    bitoscope_console_code_page
    bitoscope_program_config
)

add_custom_target(bitoscope_cli_trigger_schema
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/share/trigger.schema.json" "${BITOSCOPE_CLI_OUTPUT_DIR}/assets/trigger.schema.json"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/share/triggers" "${BITOSCOPE_CLI_OUTPUT_DIR}/assets/triggers"
    COMMENT "Copying trigger schema and example triggers beside bitoscope_cli"
    VERBATIM
)
add_dependencies(bitoscope_cli bitoscope_cli_trigger_schema)

set_target_properties(bitoscope_cli PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${BITOSCOPE_CLI_OUTPUT_DIR}")

target_compile_features(bitoscope_cli PRIVATE cxx_std_23)
bitoscope_enable_warnings(bitoscope_cli)
