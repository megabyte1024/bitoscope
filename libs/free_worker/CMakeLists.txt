# SPDX-License-Identifier: MIT

add_library(bitoscope_free_worker STATIC
    free_worker.cpp
    free_worker.h
    large_memory.cpp
    large_memory.h
)

target_include_directories(bitoscope_free_worker PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Threads REQUIRED)
target_link_libraries(bitoscope_free_worker PUBLIC Threads::Threads PRIVATE bitoscope_wait_guard)
target_compile_features(bitoscope_free_worker PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_free_worker)
