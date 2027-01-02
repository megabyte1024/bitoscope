# SPDX-License-Identifier: MIT

add_library(bitoscope_trigger_items STATIC
    asked_items.cpp
    vocabulary.cpp
    item_text.cpp
    item_matcher.cpp
    item_order.cpp
)

target_include_directories(bitoscope_trigger_items PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_trigger_items PUBLIC bitoscope_decode PRIVATE bitoscope_display_text bitoscope_joined_text)
target_compile_features(bitoscope_trigger_items PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_trigger_items)
