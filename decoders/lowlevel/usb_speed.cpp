/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_speed.h"

#include <algorithm>

#include "usb_packet.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kSyncRuns = 6;
constexpr uint64_t kQuietBits = 8;
constexpr uint64_t kSearchedBits = 16;
constexpr uint64_t kLeastFullRate = 48'000'000'000;

}

std::optional<UsbSyncFound> UsbSyncSearch::edge(uint64_t at, UsbState after, uint64_t heldSince, bool afterSe0) {
  std::move(last_.begin() + 1, last_.end(), last_.begin());
  last_.back() = {at, heldSince, after, afterSe0};
  count_ = (std::min)(count_ + 1, kUsbSyncEdges);
  if (count_ < kUsbSyncEdges) return std::nullopt;
  const auto low = lowBusOf(last_);
  if (!low) return std::nullopt;
  UsbSyncFound found{.lowBus = *low};
  for (size_t i = 0; i < kUsbSyncEdges; ++i) found.edges[i] = last_[i].at;
  return found;
}

std::optional<bool> UsbSyncSearch::lowBusOf(const std::array<Edge, kUsbSyncEdges>& edges) const {
  const uint64_t span = edges[kSyncRuns].at - edges[0].at;
  const auto fits = [this, span](uint64_t bits) {
    const uint64_t got = span * bits;
    const uint64_t wanted = kSyncRuns * rate_;
    return got * 10 >= wanted * 9 && got * 10 <= wanted * 11;
  };
  const bool low = fits(kUsbLowBitsPerKilosecond);
  if (!low && !(fits(kUsbFullBitsPerKilosecond) && rate_ >= kLeastFullRate)) return std::nullopt;
  for (uint64_t i = 0; i < kSyncRuns; ++i) {
    const uint64_t run = (edges[i + 1].at - edges[i].at) * kSyncRuns;
    if (2 * run < span || 2 * run > 3 * span) return std::nullopt;
  }
  if (2 * kSyncRuns * (edges[kSyncRuns + 1].at - edges[kSyncRuns].at) < 3 * span) return std::nullopt;
  const Edge& first = edges[0];
  if (!first.afterSe0 && (first.at - first.heldSince) * kSyncRuns < kQuietBits * span) return std::nullopt;
  const UsbState idle = usbOther(first.after);
  // WHY: Line that idles high and bit time must agree, else swapped lines would pass for speed of other kind.
  if (idle != (low ? UsbState::minus : UsbState::plus)) return std::nullopt;
  return low;
}

std::optional<uint64_t> UsbSyncSearch::oldestBegin(uint64_t reached) const {
  for (size_t i = kUsbSyncEdges - count_; i < kUsbSyncEdges; ++i) {
    if (reached - last_[i].at <= kSearchedBits * rate_ / kUsbLowBitsPerKilosecond) return last_[i].at;
  }
  return std::nullopt;
}

}
