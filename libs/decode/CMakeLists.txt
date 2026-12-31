# SPDX-License-Identifier: MIT

add_library(bitoscope_decode STATIC
    annotation_budget.cpp
    annotation_format.cpp
    annotation_role.cpp
    stream.cpp
    decoder_chain.cpp
    chain_stepper.cpp
    chain_inputs.cpp
    held_items.cpp
    job_memory.cpp
    derived_rows.cpp
    derived_row_run.cpp
    row_source.cpp
    protocol_fit.cpp
    setting_names.cpp
    spec_display.cpp
    spec_text.cpp
    option_text.cpp
)

target_include_directories(bitoscope_decode PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_decode PRIVATE bitoscope_display_text bitoscope_typed_text bitoscope_joined_text)

find_package(Threads REQUIRED)
target_link_libraries(bitoscope_decode PUBLIC Threads::Threads)

target_compile_features(bitoscope_decode PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_decode)
