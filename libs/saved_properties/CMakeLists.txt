# SPDX-License-Identifier: MIT

add_library(bitoscope_saved_properties STATIC
    saved_properties.cpp
)

target_include_directories(bitoscope_saved_properties PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_saved_properties
    PUBLIC bitoscope_capture bitoscope_plugin_ipc
    PRIVATE bitoscope_device_properties bitoscope_property_text bitoscope_driver_ipc
)
target_compile_features(bitoscope_saved_properties PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_saved_properties)
