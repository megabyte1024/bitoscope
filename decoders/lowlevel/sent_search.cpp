/*
 * SPDX-License-Identifier: MIT
 */

#include "sent_search.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kMostPulsesOfMessage = 1 + 1 + kSentMostDataNibbles + 1 + 1;
constexpr size_t kMessagesShownFromSearch = 2;

constexpr uint32_t kMessagesOfKnownLength = 2;
constexpr uint32_t kFewestMessagesThatTellLength = 2;
constexpr uint32_t kMessagesThatEndDoubt = 4;

}

std::optional<uint64_t> SentSearch::begin() const {
  if (pulses_.empty()) return std::nullopt;
  return pulses_.front().pulse.begin;
}

std::optional<SentFound> SentSearch::add(const SentPulse& pulse) {
  pulses_.push_back({pulse});
  if (pulses_.size() > kMessagesShownFromSearch * kMostPulsesOfMessage + 1) pulses_.pop_front();
  if (!reading_.timing.mayBeCalibration(pulse.length())) return std::nullopt;

  const size_t last = pulses_.size() - 1;
  auto& chains = pulses_.back().chains;
  const size_t fewest = reading_.dataNibbles.value_or(1), most = reading_.dataNibbles.value_or(kSentMostDataNibbles);
  for (size_t n = fewest; n <= most; ++n) chains[n] = chainTo(last, n);
  const std::optional<size_t> found = reading_.dataNibbles ? knownLength(chains) : lengthToldBy(chains);
  if (!found) return std::nullopt;
  size_t first = last - chains[*found].lastMessage;
  first -= pulses_[first].chains[*found].lastMessage;
  SentFound result{.dataNibbles = *found, .pulses = {}};
  for (size_t i = first; i <= last; ++i) result.pulses.push_back(pulses_[i].pulse);
  return result;
}

SentSearch::Chain SentSearch::chainTo(size_t last, size_t dataNibbles) const {
  for (const bool pause : {false, true}) {
    if (!(pause ? reading_.withPause : reading_.withoutPause)) continue;
    const size_t pulses = 1 + 1 + dataNibbles + 1 + (pause ? 1 : 0);
    if (pulses > last || !isMessage(last - pulses, last, dataNibbles)) continue;
    const Chain& before = pulses_[last - pulses].chains[dataNibbles];
    return {before.messages + 1, before.rightCrcs + (crcIsRight(last - pulses, dataNibbles) ? 1 : 0), pulses};
  }
  return {};
}

bool SentSearch::isMessage(size_t first, size_t last, size_t dataNibbles) const {
  const uint64_t calibration = pulses_[first].pulse.length();
  if (!reading_.timing.mayBeCalibration(calibration)) return false;
  if (!isSameCalibration(pulses_[last].pulse.length(), calibration)) return false;
  const size_t behindCrc = first + 1 + 1 + dataNibbles + 1;
  for (size_t i = first + 1; i < behindCrc; ++i) {
    if (!isSentNibble(pulses_[i].pulse.length(), calibration)) return false;
  }
  return behindCrc == last || isSentPause(pulses_[behindCrc].pulse.length(), calibration);
}

bool SentSearch::crcIsRight(size_t first, size_t dataNibbles) const {
  const uint64_t calibration = pulses_[first].pulse.length();
  std::array<uint8_t, kSentMostDataNibbles + 1> nibbles{};
  for (size_t i = 0; i <= dataNibbles; ++i) nibbles[i] = sentNibble(pulses_[first + 2 + i].pulse.length(), calibration);
  return sentCrc(std::span(nibbles).first(dataNibbles), reading_.legacyCrc) == nibbles[dataNibbles];
}

std::optional<size_t> SentSearch::knownLength(const Chains& chains) const {
  const Chain& chain = chains[*reading_.dataNibbles];
  if (chain.rightCrcs == 0 && chain.messages < kMessagesOfKnownLength) return std::nullopt;
  return reading_.dataNibbles;
}

std::optional<size_t> SentSearch::lengthToldBy(const Chains& chains) const {
  std::optional<size_t> best;
  uint32_t bestProof = 0;
  bool inDoubt = false;
  const bool noReadingIsYoung = std::ranges::all_of(
      chains, [](uint32_t messages) { return messages == 0 || messages >= kMessagesThatEndDoubt; }, &Chain::messages);
  for (size_t n = 1; n < chains.size(); ++n) {
    const Chain& chain = chains[n];
    if (chain.messages < kFewestMessagesThatTellLength) continue;
    const bool mayMissOne = chain.messages >= kMessagesThatEndDoubt;
    const uint32_t proof = chain.rightCrcs + (mayMissOne ? 1 : 0) >= chain.messages ? chain.rightCrcs : 0;
    if (proof == 0 && !(mayMissOne && noReadingIsYoung)) continue;
    if (best && proof < bestProof) continue;
    inDoubt = best && proof == bestProof && !mayMissOne;
    best = n;
    bestProof = proof;
  }
  return inDoubt ? std::nullopt : best;
}

}
