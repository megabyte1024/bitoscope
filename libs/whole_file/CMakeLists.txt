# SPDX-License-Identifier: MIT

add_library(bitoscope_whole_file STATIC
    disk_file.h
    file_change.cpp
    file_change.h
    replace_turn.h
    whole_file.cpp
    whole_file.h
)
if(WIN32)
  target_sources(bitoscope_whole_file PRIVATE disk_file_win32.cpp replace_turn_win32.cpp)
else()
  target_sources(bitoscope_whole_file PRIVATE disk_file_posix.cpp replace_turn_posix.cpp)
endif()

target_include_directories(bitoscope_whole_file PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_whole_file PRIVATE bitoscope_checksum bitoscope_display_text)
target_compile_features(bitoscope_whole_file PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_whole_file)
