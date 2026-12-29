/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <system_error>

namespace bitoscope::whole_file {

class ReplaceTurn {
 public:
  static std::expected<ReplaceTurn, std::error_code> waitFor(const std::filesystem::path& file);
  ReplaceTurn(ReplaceTurn&& other) noexcept;
  ReplaceTurn& operator=(ReplaceTurn&&) = delete;
  ~ReplaceTurn();

 private:
  explicit ReplaceTurn(intptr_t handle) : handle_(handle) {}

  static constexpr intptr_t kNone = -1;
  intptr_t handle_ = kNone;
};

}
