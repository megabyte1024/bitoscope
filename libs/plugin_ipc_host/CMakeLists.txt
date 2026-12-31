# SPDX-License-Identifier: MIT

add_library(bitoscope_plugin_ipc_host STATIC
    host_messages.cpp
    host_messages.h
    host_properties_wire.cpp
    host_properties_wire.h
)

target_include_directories(bitoscope_plugin_ipc_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_plugin_ipc_host PUBLIC bitoscope_plugin_ipc PRIVATE bitoscope_capnp)
target_compile_features(bitoscope_plugin_ipc_host PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_plugin_ipc_host)
