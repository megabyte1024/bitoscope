/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace bitoscope::gui_decode {

class DecodeRun {
 public:
  using LetGo = std::function<void(std::uint64_t run)>;

  DecodeRun() = default;
  DecodeRun(std::uint64_t id, LetGo letGo, std::vector<bool> readsGrowingCapture = {});
  ~DecodeRun();
  DecodeRun(DecodeRun&& other) noexcept;
  DecodeRun& operator=(DecodeRun&& other) noexcept;
  DecodeRun(const DecodeRun&) = delete;
  DecodeRun& operator=(const DecodeRun&) = delete;

  explicit operator bool() const { return id_ != 0; }
  std::uint64_t id() const { return id_; }
  std::size_t decoders() const { return readsGrowingCapture_.size(); }
  bool readsGrowingCapture(std::size_t position) const;

 private:
  void letGo();

  std::uint64_t id_ = 0;
  LetGo letGo_;
  std::vector<bool> readsGrowingCapture_;
};

}
