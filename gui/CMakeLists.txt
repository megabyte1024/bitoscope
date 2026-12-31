# SPDX-License-Identifier: MIT

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Vulkan REQUIRED GLOBAL)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET GLOBAL dbus-1)
endif()

add_subdirectory(imgui)

add_library(bitoscope_gui_app STATIC
    app/assets.cpp
    app/assets.h
    app/capture_panel.cpp
    app/property_rows.cpp
    app/property_rows.h
    app/question_panel.cpp
    app/color_popup.cpp
    app/color_popup.h
    app/decoder_lanes.cpp
    app/decoder_lanes.h
    app/decoder_panel.cpp
    app/device_texts.cpp
    app/device_texts.h
    app/device_properties_panel.cpp
    app/device_properties_panel.h
    app/devices.cpp
    app/devices.h
    app/drawn_parts.cpp
    app/drawn_parts.h
    app/edited_trigger.h
    app/file_dialogs.cpp
    app/file_dialogs.h
    app/find_box.cpp
    app/find_box.h
    app/firmware_window.cpp
    app/firmware_window.h
    app/gui_app.cpp
    app/gui_app.h
    app/help_windows.cpp
    app/help_windows.h
    app/lane_dragging.cpp
    app/lane_dragging.h
    app/lane_headers.cpp
    app/lane_headers.h
    app/log_panel.cpp
    app/log_panel.h
    app/look.cpp
    app/look.h
    app/messages.cpp
    app/messages.h
    app/new_session_window.cpp
    app/new_session_window.h
    app/panels.cpp
    app/platform_services.cpp
    app/platform_services.h
    app/renderer_backend.cpp
    app/renderer_backend.h
    app/repeat_panel.cpp
    app/replace_questions.cpp
    app/replace_questions.h
    app/saved_trigger_panel.cpp
    app/saved_trigger_panel.h
    app/session_file_panel.cpp
    app/session_waveform.h
    app/stored_settings.cpp
    app/stored_settings.h
    app/system_resources.cpp
    app/system_resources.h
    app/window_style.cpp
    app/window_style.h
    app/tr.cpp
    app/tr.h
    app/signal_lanes.cpp
    app/signal_lanes.h
    app/signal_take_panel.cpp
    app/trigger_card.cpp
    app/trigger_card.h
    app/trigger_diagram.cpp
    app/trigger_diagram.h
    app/trigger_drawing.cpp
    app/trigger_graph.cpp
    app/trigger_drawing.h
    app/trigger_matches.cpp
    app/trigger_panel.cpp
    app/ui_language.cpp
    app/ui_language.h
    app/waveform_drawing.cpp
    app/waveform_drawing.h
    app/waveform_frame.cpp
    app/waveform_frame.h
    app/waveform_input.cpp
    app/waveform_input.h
    app/waveform_overlays.cpp
    app/waveform_overlays.h
    app/waveform_panel.cpp
    app/waveform_popups.cpp
    app/waveform_popups.h
    app/waveform_renderer.h
    app/waveform_shapes.cpp
    app/waveform_shapes.h
    app/widgets.cpp
    app/widgets.h
)
target_include_directories(bitoscope_gui_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/app)
target_link_libraries(bitoscope_gui_app PUBLIC bitoscope_imgui bitoscope_svg_raster bitoscope_log
    bitoscope_gui_icons bitoscope_gui_session bitoscope_gui_wizard bitoscope_gui_format
    bitoscope_i18n bitoscope_gui_locale bitoscope_gui_prefs bitoscope_waveform_view
    bitoscope_display_text bitoscope_typed_text bitoscope_measured_text bitoscope_program_config
    bitoscope_waveform_capture_source bitoscope_gui_waveform_frame bitoscope_gui_events
    bitoscope_gui_frame_pacing bitoscope_gui_devices
    bitoscope_gui_capture bitoscope_gui_properties bitoscope_gui_session_file bitoscope_gui_decode
    bitoscope_gui_popup bitoscope_gui_dock_focus bitoscope_gui_lane_header bitoscope_gui_text_field
    bitoscope_gui_frame_probe bitoscope_gui_firmware bitoscope_gui_file_work bitoscope_save_name
    bitoscope_wait_guard bitoscope_free_worker bitoscope_gui_trigger
    bitoscope_decoder_host
    bitoscope_match_table bitoscope_capture_line_source bitoscope_cpu_placement bitoscope_saved_properties
    bitoscope_whole_file)
if(BITOSCOPE_GUI_TEST_HOOK)
  target_compile_definitions(bitoscope_gui_app PRIVATE BITOSCOPE_GUI_TEST_HOOK)
endif()
target_compile_features(bitoscope_gui_app PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui_app)
bitoscope_enable_pch(bitoscope_gui_app)

if(BITOSCOPE_GUI_TEST_HOOK)
  add_library(bitoscope_gui_test_hook STATIC
      platform/test_hook.cpp
      platform/test_hook.h
  )
  target_include_directories(bitoscope_gui_test_hook PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/platform)
  target_link_libraries(bitoscope_gui_test_hook PUBLIC bitoscope_gui_app bitoscope_gui_test_input
      bitoscope_gui_test_input_imgui)
  target_link_libraries(bitoscope_gui_test_hook PRIVATE bitoscope_png_write)
  target_compile_features(bitoscope_gui_test_hook PUBLIC cxx_std_23)
  bitoscope_enable_warnings(bitoscope_gui_test_hook)
endif()

if(WIN32)
  add_executable(bitoscope_gui WIN32
      platform/win32/main_win32.cpp
      platform/win32/d3d11_device.cpp
      platform/win32/d3d11_device.h
      platform/win32/d3d11_waveform_renderer.cpp
      platform/win32/d3d11_waveform_renderer.h
      platform/win32/win32_clipboard.cpp
      platform/win32/win32_clipboard.h
      platform/win32/win32_platform.cpp
      platform/win32/win32_platform.h
      platform/win32/bitoscope_gui.manifest
      platform/win32/app_icon.rc
      platform/win32/app_icon_id.h
  )
  target_link_libraries(bitoscope_gui PRIVATE bitoscope_minimum_processor bitoscope_gui_app bitoscope_imgui bitoscope_gui_clipboard d3d11 d3dcompiler dwmapi
      shell32 ole32)
  target_compile_definitions(bitoscope_gui PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
  if(BITOSCOPE_GUI_TEST_HOOK)
    target_sources(bitoscope_gui PRIVATE
        platform/win32/test_hook.cpp
        platform/win32/test_pipe_server.cpp
        platform/win32/test_pipe_server.h
    )
    target_compile_definitions(bitoscope_gui PRIVATE BITOSCOPE_GUI_TEST_HOOK)
    target_link_libraries(bitoscope_gui PRIVATE bitoscope_gui_test_hook bitoscope_save_name advapi32)
  endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_library(bitoscope_gui_persistent_mappings STATIC
      platform/linux/persistent_mappings.cpp
      platform/linux/persistent_mappings.h
  )
  target_include_directories(bitoscope_gui_persistent_mappings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/platform/linux)
  target_link_libraries(bitoscope_gui_persistent_mappings PUBLIC Vulkan::Vulkan)
  target_compile_features(bitoscope_gui_persistent_mappings PUBLIC cxx_std_23)
  bitoscope_enable_warnings(bitoscope_gui_persistent_mappings)

  add_executable(bitoscope_gui
      platform/linux/main_linux.cpp
      platform/linux/clipboard_thread.cpp
      platform/linux/clipboard_thread.h
      platform/linux/color_scheme_watcher.cpp
      platform/linux/color_scheme_watcher.h
      platform/linux/dynamic_library.h
      platform/linux/file_chooser_dialog.cpp
      platform/linux/file_chooser_dialog.h
      platform/linux/fontconfig_lookup.cpp
      platform/linux/fontconfig_lookup.h
      platform/linux/hang_up_watch.cpp
      platform/linux/hang_up_watch.h
      platform/linux/linux_platform.cpp
      platform/linux/linux_platform.h
      platform/linux/portal_settings.cpp
      platform/linux/portal_settings.h
      platform/linux/present_mode.cpp
      platform/linux/present_mode.h
      platform/linux/vulkan_device.cpp
      platform/linux/vulkan_device.h
      platform/linux/vulkan_pass_host.h
      platform/linux/vulkan_waveform_renderer.cpp
      platform/linux/vulkan_waveform_renderer.h
      platform/linux/waveform_spirv.cpp
      platform/linux/unique_fd.h
      platform/linux/waveform_spirv.h
      platform/linux/wayland_clipboard.cpp
      platform/linux/wayland_clipboard.h
      platform/linux/wayland_connection.cpp
      platform/linux/wayland_connection.h
      platform/linux/wayland_frames.cpp
      platform/linux/wayland_frames.h
      platform/linux/window_icon.cpp
      platform/linux/window_icon.h
      platform/linux/shaders/waveform.frag
      platform/linux/shaders/waveform.vert
      platform/linux/shaders/waveform_lane.glsl
      platform/linux/x11_clipboard.cpp
      platform/linux/x11_clipboard.h
      platform/linux/x11_theme_variant.cpp
      platform/linux/x11_theme_variant.h
  )
  target_link_libraries(bitoscope_gui PRIVATE bitoscope_minimum_processor bitoscope_gui_app bitoscope_imgui bitoscope_gui_clipboard bitoscope_gui_linux
      bitoscope_gui_persistent_mappings glfw Vulkan::Vulkan PkgConfig::DBUS ${CMAKE_DL_LIBS})
  if(BITOSCOPE_GUI_TEST_HOOK)
    target_sources(bitoscope_gui PRIVATE
        platform/linux/test_hook.cpp
    )
    target_compile_definitions(bitoscope_gui PRIVATE BITOSCOPE_GUI_TEST_HOOK)
    target_link_libraries(bitoscope_gui PRIVATE bitoscope_gui_test_hook bitoscope_gui_test_socket)
  endif()
else()
  message(FATAL_ERROR "bitoscope_gui has no platform layer for ${CMAKE_SYSTEM_NAME} (G4)")
endif()
target_compile_features(bitoscope_gui PRIVATE cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui)

add_custom_target(bitoscope_gui_assets
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:bitoscope_gui>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/share/trigger.schema.json"
            "$<TARGET_FILE_DIR:bitoscope_gui>/assets/trigger.schema.json"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/share/triggers" "$<TARGET_FILE_DIR:bitoscope_gui>/assets/triggers"
    COMMENT "Copying the GUI's assets beside bitoscope_gui"
    VERBATIM
)
add_dependencies(bitoscope_gui bitoscope_gui_assets)

get_property(_bitoscope_drivers GLOBAL PROPERTY BITOSCOPE_DRIVER_TARGETS)
add_custom_target(bitoscope_gui_drivers
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${BITOSCOPE_DRIVER_OUTPUT_DIR}" "$<TARGET_FILE_DIR:bitoscope_gui>/drivers"
    COMMENT "Copying the drivers beside bitoscope_gui"
    VERBATIM
)
if(_bitoscope_drivers)
  add_dependencies(bitoscope_gui_drivers ${_bitoscope_drivers})
endif()
add_dependencies(bitoscope_gui bitoscope_gui_drivers)

get_property(_bitoscope_decoder_plugins GLOBAL PROPERTY BITOSCOPE_DECODER_PLUGIN_TARGETS)
add_custom_target(bitoscope_gui_decoders
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${BITOSCOPE_DECODER_OUTPUT_DIR}" "$<TARGET_FILE_DIR:bitoscope_gui>/decoders"
    COMMENT "Copying the decoder plugins beside bitoscope_gui"
    VERBATIM
)
if(_bitoscope_decoder_plugins)
  add_dependencies(bitoscope_gui_decoders ${_bitoscope_decoder_plugins})
endif()
add_dependencies(bitoscope_gui bitoscope_gui_decoders)

