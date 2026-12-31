# SPDX-License-Identifier: MIT

add_library(bitoscope_ring_creation STATIC
    ring_creation.cpp
    ring_creation.h
    ring_objects_creation.h
)
if(WIN32)
  target_sources(bitoscope_ring_creation PRIVATE ring_objects_creation_win32.cpp)
else()
  target_sources(bitoscope_ring_creation PRIVATE ring_objects_creation_posix.cpp)
endif()

target_include_directories(bitoscope_ring_creation PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_ring_creation PUBLIC bitoscope_bulk_ring bitoscope_ring_consumer PRIVATE bitoscope_display_text)
target_compile_features(bitoscope_ring_creation PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_ring_creation)

if(UNIX AND NOT APPLE)
  target_link_libraries(bitoscope_ring_creation PRIVATE rt)
endif()
