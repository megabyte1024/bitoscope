# SPDX-License-Identifier: MIT

add_library(bitoscope_hdf5_file STATIC
    device_edits.cpp
    device_edits.h
    fetched_bytes.cpp
    fetched_bytes.h
    file_turns.cpp
    file_turns.h
    hdf5_attribute.cpp
    hdf5_attribute.h
    hdf5_file.cpp
    hdf5_file.h
    hdf5_handle.cpp
    hdf5_handle.h
)

target_include_directories(bitoscope_hdf5_file PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_hdf5_file PUBLIC bitoscope_hdf5_lock bitoscope_whole_file bitoscope_capture_plan
    PRIVATE bitoscope_checksum bitoscope_display_text hdf5-static)
target_link_options(bitoscope_hdf5_file INTERFACE
    $<$<AND:$<PLATFORM_ID:Linux>,$<CONFIG:Release>>:LINKER:--gc-sections>
)
target_compile_features(bitoscope_hdf5_file PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_hdf5_file)
