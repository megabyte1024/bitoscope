# SPDX-License-Identifier: MIT

add_library(bitoscope_trigger_file STATIC
    duration_text.cpp
    format_keys.cpp
    json_text.cpp
    message_text.cpp
    trigger_json.cpp
    trigger_reader.cpp
    trigger_schema.cpp
    trigger_writer.cpp
)

target_include_directories(bitoscope_trigger_file PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(bitoscope_trigger_file
    PUBLIC bitoscope_trigger_row bitoscope_whole_file
    PRIVATE nlohmann_json::nlohmann_json bitoscope_display_text bitoscope_typed_text
)
target_compile_features(bitoscope_trigger_file PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_trigger_file)
