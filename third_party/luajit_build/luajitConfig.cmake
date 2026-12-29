# SPDX-License-Identifier: MIT


if(NOT TARGET bitoscope::luajit)
  add_library(bitoscope::luajit STATIC IMPORTED)

  if(WIN32)
    set(_luajit_release "${CMAKE_CURRENT_LIST_DIR}/../../luajit.lib")
    set(_luajit_debug   "${CMAKE_CURRENT_LIST_DIR}/../../luajitd.lib")
  else()
    set(_luajit_release "${CMAKE_CURRENT_LIST_DIR}/../../libluajit.a")
    set(_luajit_debug   "${CMAKE_CURRENT_LIST_DIR}/../../libluajitd.a")
  endif()

  if(EXISTS "${_luajit_release}")
    set_property(TARGET bitoscope::luajit APPEND PROPERTY IMPORTED_CONFIGURATIONS RELEASE)
    set_target_properties(bitoscope::luajit PROPERTIES IMPORTED_LOCATION_RELEASE "${_luajit_release}")
  endif()
  if(EXISTS "${_luajit_debug}")
    set_property(TARGET bitoscope::luajit APPEND PROPERTY IMPORTED_CONFIGURATIONS DEBUG)
    set_target_properties(bitoscope::luajit PROPERTIES IMPORTED_LOCATION_DEBUG "${_luajit_debug}")
  endif()

  set_target_properties(bitoscope::luajit PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/../../../include/luajit-2.1"
  )
  if(UNIX AND NOT APPLE)
    set_property(TARGET bitoscope::luajit APPEND PROPERTY
      INTERFACE_LINK_LIBRARIES m ${CMAKE_DL_LIBS})
  endif()

  unset(_luajit_release)
  unset(_luajit_debug)
endif()
