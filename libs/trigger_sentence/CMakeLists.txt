# SPDX-License-Identifier: MIT

add_library(bitoscope_trigger_sentence STATIC
    decoded_sentence.cpp
    trigger_sentence.cpp
    unfinished_step.cpp
    value_choice.cpp
    value_text.cpp
)

target_include_directories(bitoscope_trigger_sentence PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_trigger_sentence
    PUBLIC bitoscope_i18n bitoscope_trigger_items bitoscope_trigger_row
    PRIVATE bitoscope_display_text bitoscope_typed_text bitoscope_trigger_file
)
target_compile_features(bitoscope_trigger_sentence PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_trigger_sentence)
