# SPDX-License-Identifier: MIT

enable_language(C)

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/third_party/zstd/lib/zstd.h")
  message(FATAL_ERROR
    "third_party/zstd is empty - run 'git submodule update --init --recursive' first.")
endif()

file(GLOB _bitoscope_zstd_sources CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/third_party/zstd/lib/common/*.c
    ${CMAKE_SOURCE_DIR}/third_party/zstd/lib/compress/*.c
    ${CMAKE_SOURCE_DIR}/third_party/zstd/lib/decompress/*.c
)
add_library(bitoscope_zstd STATIC ${_bitoscope_zstd_sources})

target_include_directories(bitoscope_zstd SYSTEM PUBLIC
    ${CMAKE_SOURCE_DIR}/third_party/zstd/lib
)

target_link_options(bitoscope_zstd INTERFACE
    $<$<PLATFORM_ID:Linux>:LINKER:--exclude-libs,$<TARGET_FILE_NAME:bitoscope_zstd>>
)

target_compile_definitions(bitoscope_zstd PRIVATE
    ZSTD_DISABLE_ASM
    ZSTD_LEGACY_SUPPORT=0
    ZSTD_EXCLUDE_DFAST_BLOCK_COMPRESSOR
    ZSTD_EXCLUDE_GREEDY_BLOCK_COMPRESSOR
    ZSTD_EXCLUDE_LAZY_BLOCK_COMPRESSOR
    ZSTD_EXCLUDE_LAZY2_BLOCK_COMPRESSOR
    ZSTD_EXCLUDE_BTLAZY2_BLOCK_COMPRESSOR
    ZSTD_EXCLUDE_BTOPT_BLOCK_COMPRESSOR
    ZSTD_EXCLUDE_BTULTRA_BLOCK_COMPRESSOR
)

add_library(bitoscope_zstd_block STATIC
    zstd_block.cpp
)

target_include_directories(bitoscope_zstd_block PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(bitoscope_zstd_block PRIVATE bitoscope_zstd)

target_compile_features(bitoscope_zstd_block PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_zstd_block)
