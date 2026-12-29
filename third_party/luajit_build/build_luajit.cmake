# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.30...4.4)

if(NOT DEFINED LUAJIT_SOURCE_DIR OR NOT EXISTS "${LUAJIT_SOURCE_DIR}/src/lua.h")
  message(FATAL_ERROR
    "LUAJIT_SOURCE_DIR ('${LUAJIT_SOURCE_DIR}') does not look like the LuaJIT submodule "
    "(third_party/luajit). Run 'git submodule update --init third_party/luajit' first.")
endif()
if(NOT DEFINED LUAJIT_STAGE_DIR)
  message(FATAL_ERROR "LUAJIT_STAGE_DIR was not set.")
endif()
if(NOT DEFINED LUAJIT_BUILD_DIR)
  message(FATAL_ERROR "LUAJIT_BUILD_DIR was not set.")
endif()
if(NOT DEFINED LUAJIT_CONFIG)
  set(LUAJIT_CONFIG "Release")
endif()

file(REMOVE_RECURSE "${LUAJIT_BUILD_DIR}")
file(MAKE_DIRECTORY "${LUAJIT_BUILD_DIR}")
file(COPY "${LUAJIT_SOURCE_DIR}/" DESTINATION "${LUAJIT_BUILD_DIR}" PATTERN ".git" EXCLUDE)

find_program(_git git)
if(_git)
  execute_process(
    COMMAND "${_git}" -C "${LUAJIT_SOURCE_DIR}" show -s --format=%ct
    OUTPUT_VARIABLE _relver
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE _git_rc
    ERROR_QUIET
  )
  if(_git_rc EQUAL 0 AND _relver MATCHES "^[0-9]+$")
    file(WRITE "${LUAJIT_BUILD_DIR}/.relver" "${_relver}\n")
  endif()
endif()

set(_src "${LUAJIT_BUILD_DIR}/src")
if(LUAJIT_CONFIG STREQUAL "Debug")
  set(_debug TRUE)
else()
  set(_debug FALSE)
endif()

if(WIN32)
  if(_debug)
    set(_bat_args debug static)
  else()
    set(_bat_args static)
  endif()
  if(_debug)
    set(_runtime_library_of_project "/MDd /Z7")
  else()
    set(_runtime_library_of_project "/MD")
  endif()
  set(_path_to_tools_the_bat_builds "${_src};$ENV{PATH}")
  execute_process(
    COMMAND ${CMAKE_COMMAND} -E env "PATH=${_path_to_tools_the_bat_builds}" "_CL_=${_runtime_library_of_project}" --
      cmd /c "${_src}/msvcbuild.bat" ${_bat_args}
    WORKING_DIRECTORY "${_src}"
    RESULT_VARIABLE _rc
  )
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR
      "LuaJIT's msvcbuild.bat failed (exit ${_rc}) for ${LUAJIT_CONFIG}. It must be run where "
      "cl.exe is on PATH (an MSVC developer command prompt).")
  endif()
  set(_built_lib "${_src}/lua51.lib")
else()
  set(_make_args BUILDMODE=static)
  if(_debug)
    list(APPEND _make_args "CCDEBUG=-g" "CCOPT=-O0" "XCFLAGS=-DLUA_USE_ASSERT -DLUA_USE_APICHECK")
  endif()
  execute_process(
    COMMAND make ${_make_args}
    WORKING_DIRECTORY "${LUAJIT_BUILD_DIR}"
    RESULT_VARIABLE _rc
  )
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "LuaJIT 'make' failed (exit ${_rc}) for ${LUAJIT_CONFIG}. UNVERIFIED path.")
  endif()
  set(_built_lib "${_src}/libluajit.a")
endif()

if(NOT EXISTS "${_built_lib}")
  message(FATAL_ERROR "LuaJIT build did not produce ${_built_lib}")
endif()

file(MAKE_DIRECTORY "${LUAJIT_STAGE_DIR}/lib")
file(MAKE_DIRECTORY "${LUAJIT_STAGE_DIR}/include/luajit-2.1")

if(WIN32)
  if(_debug)
    set(_staged_name "luajitd.lib")
  else()
    set(_staged_name "luajit.lib")
  endif()
else()
  if(_debug)
    set(_staged_name "libluajitd.a")
  else()
    set(_staged_name "libluajit.a")
  endif()
endif()
file(COPY_FILE "${_built_lib}" "${LUAJIT_STAGE_DIR}/lib/${_staged_name}")

foreach(_h lua.h lauxlib.h lualib.h luaconf.h luajit.h)
  file(COPY_FILE "${_src}/${_h}" "${LUAJIT_STAGE_DIR}/include/luajit-2.1/${_h}")
endforeach()
