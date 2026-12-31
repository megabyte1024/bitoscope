# SPDX-License-Identifier: MIT

add_library(bitoscope_ring_consumer STATIC
    ring_consumer.cpp
    ring_consumer.h
)

target_include_directories(bitoscope_ring_consumer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_ring_consumer PUBLIC bitoscope_bulk_ring PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_ring_consumer PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_ring_consumer)
