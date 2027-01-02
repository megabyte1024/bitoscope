/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "usb_lines.h"

namespace bitoscope::decoders_lowlevel {

inline constexpr size_t kUsbSyncEdges = 8;

struct UsbSyncFound {
  bool lowBus = false;
  std::array<uint64_t, kUsbSyncEdges> edges{};
};

class UsbSyncSearch {
 public:
  explicit UsbSyncSearch(uint64_t rateMilliHz) : rate_(rateMilliHz) {}

  std::optional<UsbSyncFound> edge(uint64_t at, UsbState after, uint64_t heldSince, bool afterSe0);
  std::optional<uint64_t> oldestBegin(uint64_t reached) const;
  void clear() { count_ = 0; }

 private:
  struct Edge {
    uint64_t at = 0;
    uint64_t heldSince = 0;
    UsbState after = UsbState::plus;
    bool afterSe0 = false;
  };

  std::optional<bool> lowBusOf(const std::array<Edge, kUsbSyncEdges>& edges) const;

  uint64_t rate_;
  std::array<Edge, kUsbSyncEdges> last_{};
  size_t count_ = 0;
};

}
