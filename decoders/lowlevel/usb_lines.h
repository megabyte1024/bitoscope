/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

namespace bitoscope::decoders_lowlevel {

enum class UsbState : uint8_t { se0 = 0, plus = 1, minus = 2, se1 = 3 };

inline bool usbDifferential(UsbState state) { return state == UsbState::plus || state == UsbState::minus; }

inline UsbState usbOther(UsbState state) { return state == UsbState::plus ? UsbState::minus : UsbState::plus; }

struct UsbSingleEnded {
  UsbState state = UsbState::se0;
  uint64_t begin = 0;
  uint64_t end = 0;
  std::optional<UsbState> before{};
  UsbState after = UsbState::plus;
};

struct UsbEvent {
  std::optional<uint64_t> transition{};
  std::optional<UsbSingleEnded> singleEnded{};
};

class UsbLines {
 public:
  void start(UsbState state);
  UsbEvent change(uint64_t at, UsbState state, uint64_t artifactSamples);
  uint64_t reached(uint64_t position) const { return pending_ ? pending_->begin : position; }
  const std::optional<UsbSingleEnded>& pending() const { return pending_; }
  std::optional<UsbState> level() const { return level_; }

 private:
  std::optional<UsbState> level_;
  std::optional<UsbSingleEnded> pending_;
};

}
