# SPDX-License-Identifier: MIT

add_library(bitoscope_checksum INTERFACE)

target_include_directories(bitoscope_checksum INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(bitoscope_checksum INTERFACE cxx_std_23)
