# SPDX-License-Identifier: MIT

add_library(bitoscope_gui_file_work STATIC
    chosen_file.cpp
    chosen_file.h
    dialog_folder.cpp
    dialog_folder.h
    file_worker.cpp
    file_worker.h
)

target_include_directories(bitoscope_gui_file_work PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(bitoscope_gui_file_work PUBLIC bitoscope_gui_events Threads::Threads PRIVATE bitoscope_wait_guard)
target_compile_features(bitoscope_gui_file_work PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui_file_work)
