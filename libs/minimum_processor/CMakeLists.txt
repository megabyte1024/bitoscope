# SPDX-License-Identifier: MIT

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  add_library(bitoscope_minimum_processor INTERFACE)
  return()
endif()

add_library(bitoscope_minimum_processor OBJECT
    minimum_processor.cpp
    processor_registers.cpp
)

target_compile_features(bitoscope_minimum_processor PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_minimum_processor)
if(NOT MSVC)
  set(level_of_processor_that_is_refused -march=x86-64)
  set_source_files_properties(minimum_processor.cpp processor_registers.cpp PROPERTIES
      COMPILE_OPTIONS ${level_of_processor_that_is_refused})
endif()
set_target_properties(bitoscope_minimum_processor PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
