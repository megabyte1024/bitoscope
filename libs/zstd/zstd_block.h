/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace bitoscope::host {

class ZstdPacker {
 public:
  ZstdPacker() = default;

  static size_t memoryBytes(size_t max_input);
  static std::expected<ZstdPacker, std::string> create(size_t max_input);

  std::expected<std::optional<size_t>, std::string> packIfFits(std::span<const uint8_t> src, std::span<uint8_t> dst);

 private:
  std::unique_ptr<uint8_t[]> memory_;
  void* context_ = nullptr;
  size_t max_input_ = 0;
};

class ZstdUnpacker {
 public:
  ZstdUnpacker() = default;

  static std::expected<ZstdUnpacker, std::string> create();

  std::expected<size_t, std::string> unpack(std::span<const uint8_t> src, std::span<uint8_t> dst);

 private:
  std::unique_ptr<uint8_t[]> memory_;
  void* context_ = nullptr;
};

}
