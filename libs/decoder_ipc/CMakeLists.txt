# SPDX-License-Identifier: MIT

add_library(bitoscope_decoder_ipc STATIC
    decoder_event_frame.cpp
    ipc_decoder.cpp
)

target_include_directories(bitoscope_decoder_ipc PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_decoder_ipc
    PUBLIC bitoscope_plugin_ipc
    PRIVATE bitoscope_capnp bitoscope_decoder_capnp
)

target_link_libraries(bitoscope_decoder_ipc PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_decoder_ipc PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_decoder_ipc)
