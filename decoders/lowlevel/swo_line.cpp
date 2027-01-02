/*
 * SPDX-License-Identifier: MIT
 */

#include "swo_line.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

void HeldItem::error(uint32_t cls, uint64_t begin, uint64_t end) {
  release(begin);
  error_ = Error{cls, begin, end};
}

void HeldItem::release(uint64_t notLaterThan) {
  if (byte_) {
    byte_->end = (std::min)(byte_->end, notLaterThan);
    sink_.byte(*byte_);
    byte_.reset();
  }
  if (error_) {
    sink_.lineError(error_->cls, error_->begin, (std::min)(error_->end, notLaterThan));
    error_.reset();
  }
}

void HeldItem::releaseIfOver(uint64_t position) {
  const uint64_t end = byte_ ? byte_->end : error_ ? error_->end : UINT64_MAX;
  if (position >= end) release(end);
}

uint64_t HeldItem::oldestOpen() const { return byte_ ? byte_->begin : error_ ? error_->begin : UINT64_MAX; }

}
