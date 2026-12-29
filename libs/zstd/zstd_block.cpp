/*
 * SPDX-License-Identifier: MIT
 */

#include "zstd_block.h"

#include <format>
#include <new>

#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <zstd_errors.h>

namespace bitoscope::host {

namespace {

constexpr int kLevel = 1;
constexpr unsigned kShortestMatch = 7;

ZSTD_parameters parametersFor(size_t max_input) {
  ZSTD_parameters parameters = ZSTD_getParams(kLevel, max_input, 0);
  parameters.cParams.minMatch = kShortestMatch;
  parameters.fParams = {.contentSizeFlag = 0, .checksumFlag = 0, .noDictIDFlag = 1};
  return parameters;
}

}

size_t ZstdPacker::memoryBytes(size_t max_input) {
  return ZSTD_estimateCCtxSize_usingCParams(parametersFor(max_input).cParams);
}

std::expected<ZstdPacker, std::string> ZstdPacker::create(size_t max_input) {
  const size_t bytes = memoryBytes(max_input);
  if (ZSTD_isError(bytes)) {
    return std::unexpected(std::format("zstd cannot pack {} bytes in one block", max_input));
  }
  ZstdPacker packer;
  packer.max_input_ = max_input;
  try {
    packer.memory_ = std::make_unique_for_overwrite<uint8_t[]>(bytes);
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("out of memory allocating {} bytes for zstd packer", bytes));
  }
  ZSTD_CCtx* const context = ZSTD_initStaticCCtx(packer.memory_.get(), bytes);
  if (context == nullptr) return std::unexpected(std::format("zstd packer does not start in {} bytes", bytes));
  if (const size_t set = ZSTD_CCtx_setParams(context, parametersFor(max_input)); ZSTD_isError(set)) {
    return std::unexpected(std::format("zstd packer refuses its settings: {}", ZSTD_getErrorName(set)));
  }
  packer.context_ = context;
  return packer;
}

std::expected<std::optional<size_t>, std::string> ZstdPacker::packIfFits(std::span<const uint8_t> src,
                                                                         std::span<uint8_t> dst) {
  if (context_ == nullptr || src.size() > max_input_) {
    return std::unexpected(std::format("cannot pack {} bytes: zstd packer was made for up to {}", src.size(),
                                       max_input_));
  }
  const size_t written =
      ZSTD_compress2(static_cast<ZSTD_CCtx*>(context_), dst.data(), dst.size(), src.data(), src.size());
  if (!ZSTD_isError(written)) return written;
  if (ZSTD_getErrorCode(written) == ZSTD_error_dstSize_tooSmall) return std::nullopt;
  return std::unexpected(std::format("zstd could not pack {} bytes: {}", src.size(), ZSTD_getErrorName(written)));
}

std::expected<ZstdUnpacker, std::string> ZstdUnpacker::create() {
  const size_t bytes = ZSTD_estimateDCtxSize();
  ZstdUnpacker unpacker;
  try {
    unpacker.memory_ = std::make_unique_for_overwrite<uint8_t[]>(bytes);
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("out of memory allocating {} bytes for zstd unpacker", bytes));
  }
  unpacker.context_ = ZSTD_initStaticDCtx(unpacker.memory_.get(), bytes);
  if (unpacker.context_ == nullptr) {
    return std::unexpected(std::format("zstd unpacker does not start in {} bytes", bytes));
  }
  return unpacker;
}

std::expected<size_t, std::string> ZstdUnpacker::unpack(std::span<const uint8_t> src, std::span<uint8_t> dst) {
  if (context_ == nullptr || src.empty()) return std::unexpected("zstd block is empty or has no unpacker");
  const size_t written =
      ZSTD_decompressDCtx(static_cast<ZSTD_DCtx*>(context_), dst.data(), dst.size(), src.data(), src.size());
  if (ZSTD_isError(written)) {
    return std::unexpected(std::format("zstd block of {} bytes is malformed or truncated, or does not fit into {} "
                                       "bytes: {}",
                                       src.size(), dst.size(), ZSTD_getErrorName(written)));
  }
  return written;
}

}
