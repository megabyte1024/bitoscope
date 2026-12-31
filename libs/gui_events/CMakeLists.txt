# SPDX-License-Identifier: MIT

add_library(bitoscope_gui_events STATIC
    gui_event_queue.cpp
    failure_as_error.cpp
    unfinished_write.cpp
)

target_include_directories(bitoscope_gui_events PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

find_package(Threads REQUIRED)
target_link_libraries(bitoscope_gui_events PUBLIC Threads::Threads)

target_compile_features(bitoscope_gui_events PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_gui_events)
