/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "row_search.h"

namespace bitoscope::gui_trigger {

struct SearchedCapture {
  std::shared_ptr<const void> data;
  uint64_t firstSample = 0;
  uint64_t samples = 0;
  std::vector<uint32_t> channels;
  uint64_t rateMilliHz = 0;
  uint64_t zeroSample = 0;
  std::optional<std::string> triggerText{};
};

using OpenLines = std::function<std::expected<std::unique_ptr<trigger_row::LineSource>, std::string>(
    const SearchedCapture& capture)>;

class CaptureKey {
 public:
  explicit CaptureKey(const SearchedCapture& capture);

  bool isOf(const SearchedCapture& capture) const;
  uint64_t samples() const { return samples_; }
  bool expired() const { return data_.expired(); }

 private:
  std::weak_ptr<const void> data_;
  uint64_t firstSample_ = 0;
  uint64_t samples_ = 0;
  std::vector<uint32_t> channels_;
  uint64_t rateMilliHz_ = 0;
};

}
