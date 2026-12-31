# SPDX-License-Identifier: MIT

add_library(bitoscope_decoder_ring STATIC
    decode_ring_encoding.cpp
    decode_ring_reader.cpp
)

target_include_directories(bitoscope_decoder_ring PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_decoder_ring PUBLIC
    bitoscope_ring_consumer
)

target_link_libraries(bitoscope_decoder_ring PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_decoder_ring PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_decoder_ring)
