# SPDX-License-Identifier: MIT

add_library(bitoscope_declared_decoder STATIC
    declared_decoder.cpp
)

target_include_directories(bitoscope_declared_decoder PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_declared_decoder PUBLIC
    bitoscope_decode
    bitoscope_decoder_ipc
)

target_compile_features(bitoscope_declared_decoder PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_declared_decoder)
