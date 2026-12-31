# SPDX-License-Identifier: MIT

add_library(bitoscope_driver_ipc_host STATIC
    host_firmware_update.cpp
    host_firmware_update.h
    host_la_acquisition.cpp
    host_la_acquisition.h
    host_signal_generator.cpp
    host_signal_generator.h
)

target_include_directories(bitoscope_driver_ipc_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_driver_ipc_host PUBLIC bitoscope_driver_ipc PRIVATE bitoscope_driver_capnp)
target_compile_features(bitoscope_driver_ipc_host PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_driver_ipc_host)
