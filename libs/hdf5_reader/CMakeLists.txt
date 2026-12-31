# SPDX-License-Identifier: MIT

add_library(bitoscope_hdf5_reader STATIC
    chunk_inflate.cpp
    chunk_inflate.h
    hdf5_capture_reader.cpp
    stored_channel.cpp
    stored_channel.h
)

target_include_directories(bitoscope_hdf5_reader PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_hdf5_reader
    PUBLIC bitoscope_capture bitoscope_pack_pool
    PRIVATE bitoscope_display_text bitoscope_hdf5_file hdf5-static ZLIB::ZLIBSTATIC
)

target_compile_features(bitoscope_hdf5_reader PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_hdf5_reader)
