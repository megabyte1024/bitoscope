/*
 * SPDX-License-Identifier: MIT
 */

#include "lz4_block.h"

#include <format>
#include <limits>

#include <lz4.h>

namespace bitoscope::host {

namespace {

constexpr size_t kMaxLz4Size = static_cast<size_t>(std::numeric_limits<int>::max());

}

std::expected<size_t, std::string> lz4CompressBound(size_t input_size) {
  if (input_size > kMaxLz4Size) {
    return std::unexpected(std::format("cannot bound LZ4 compression of {} bytes: LZ4 takes sizes up to {}",
                                       input_size, kMaxLz4Size));
  }
  const int bound = LZ4_compressBound(static_cast<int>(input_size));
  if (bound <= 0) {
    return std::unexpected(std::format(
        "LZ4 cannot compress {} bytes in one block: it is above LZ4's maximum input size", input_size));
  }
  return static_cast<size_t>(bound);
}

std::expected<size_t, std::string> lz4Compress(std::span<const uint8_t> src,
                                                std::span<uint8_t> dst) {
  if (src.size() > kMaxLz4Size || dst.size() > kMaxLz4Size) {
    return std::unexpected(std::format(
        "cannot compress {} bytes into {} bytes: LZ4 takes sizes up to {}", src.size(),
        dst.size(), kMaxLz4Size));
  }
  const int written = LZ4_compress_default(reinterpret_cast<const char*>(src.data()),
                                           reinterpret_cast<char*>(dst.data()),
                                           static_cast<int>(src.size()),
                                           static_cast<int>(dst.size()));
  if (written <= 0) {
    return std::unexpected(std::format(
        "LZ4 could not compress {} bytes into {} bytes: destination is too small (lz4CompressBound gives size that "
        "always fits), or input exceeds LZ4's maximum",
        src.size(), dst.size()));
  }
  return static_cast<size_t>(written);
}

std::expected<void, std::string> lz4Decompress(std::span<const uint8_t> src,
                                                std::span<uint8_t> dst) {
  if (src.size() > kMaxLz4Size || dst.size() > kMaxLz4Size) {
    return std::unexpected(std::format("cannot decompress block of {} bytes into {} bytes: LZ4 takes sizes up to {}",
                                       src.size(), dst.size(), kMaxLz4Size));
  }
  const int decoded = LZ4_decompress_safe(reinterpret_cast<const char*>(src.data()),
                                          reinterpret_cast<char*>(dst.data()),
                                          static_cast<int>(src.size()),
                                          static_cast<int>(dst.size()));
  if (decoded < 0) {
    return std::unexpected(std::format(
        "LZ4 block of {} bytes is malformed or truncated, or does not fit into {} bytes", src.size(),
        dst.size()));
  }
  if (static_cast<size_t>(decoded) != dst.size()) {
    return std::unexpected(std::format(
        "LZ4 block decoded to {} bytes but segment is {} bytes: block does not match recorded size",
        decoded, dst.size()));
  }
  return {};
}

}
