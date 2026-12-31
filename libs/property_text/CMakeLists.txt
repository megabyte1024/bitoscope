# SPDX-License-Identifier: MIT

add_library(bitoscope_property_text STATIC
    property_text.cpp
    property_text.h
)

target_include_directories(bitoscope_property_text PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_property_text
    PUBLIC bitoscope_plugin_ipc
    PRIVATE bitoscope_device_properties bitoscope_typed_text
)
target_compile_features(bitoscope_property_text PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_property_text)
