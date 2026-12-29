/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>

#include "source_news.h"

namespace bitoscope::trigger_items {

class ItemSource {
 public:
  virtual ~ItemSource() = default;

  virtual std::span<const uint32_t> places() const = 0;
  virtual void give(std::span<const std::span<const uint8_t>> lines, uint64_t firstSample, uint64_t samples) = 0;
  virtual SourceNews take() = 0;
  virtual void end() = 0;
  virtual void letGo() = 0;
};

}
