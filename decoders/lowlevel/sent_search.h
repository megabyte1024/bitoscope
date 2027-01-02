/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "sent_pulse.h"

namespace bitoscope::decoders_lowlevel {

inline constexpr size_t kSentMostDataNibbles = 6;

struct SentReading {
  SentTiming timing;
  std::optional<size_t> dataNibbles;
  bool withoutPause = true;
  bool withPause = true;
  bool legacyCrc = false;
};

struct SentFound {
  size_t dataNibbles = 0;
  std::vector<SentPulse> pulses;
};

class SentSearch {
 public:
  explicit SentSearch(const SentReading& reading) : reading_(reading) {}

  std::optional<SentFound> add(const SentPulse& pulse);
  void clear() { pulses_.clear(); }
  std::optional<uint64_t> begin() const;

 private:
  struct Chain {
    uint32_t messages = 0;
    uint32_t rightCrcs = 0;
    size_t lastMessage = 0;
  };
  using Chains = std::array<Chain, kSentMostDataNibbles + 1>;
  struct Seen {
    SentPulse pulse;
    Chains chains{};
  };

  Chain chainTo(size_t last, size_t dataNibbles) const;
  bool isMessage(size_t first, size_t last, size_t dataNibbles) const;
  bool crcIsRight(size_t first, size_t dataNibbles) const;
  std::optional<size_t> knownLength(const Chains& chains) const;
  std::optional<size_t> lengthToldBy(const Chains& chains) const;

  const SentReading reading_;
  std::deque<Seen> pulses_;
};

}
