/*
 * SPDX-License-Identifier: MIT
 */

#include "dshot_answer.h"

#include <algorithm>
#include <optional>

#include "dshot_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kWireBits = 21;
constexpr uint64_t kSpanSharesInBit = 75;
constexpr uint64_t kSpanSharesOfBit = 4;
constexpr uint64_t kMicrosecondsPerMinute = 60'000'000;
constexpr uint32_t kLongestPeriodField = 0xFFF;

constexpr std::array<uint32_t, 16> kGcrCodes{0x19, 0x1B, 0x12, 0x13, 0x1D, 0x15, 0x16, 0x17,
                                             0x1A, 0x09, 0x0A, 0x0B, 0x1E, 0x0D, 0x0E, 0x0F};

std::optional<uint32_t> wordOf(uint32_t wireBits) {
  const uint32_t code = (wireBits ^ (wireBits >> 1)) & 0xFFFFFu;
  uint32_t word = 0;
  for (int group = 3; group >= 0; --group) {
    const auto found = std::ranges::find(kGcrCodes, code >> (5 * group) & 0x1Fu);
    if (found == kGcrCodes.end()) return std::nullopt;
    word = word << 4 | static_cast<uint32_t>(found - kGcrCodes.begin());
  }
  return word;
}

struct Reading {
  uint32_t cls;
  uint64_t value;
};

Reading telemetryOf(uint32_t twelve) {
  const uint32_t value = twelve & 0xFFu;
  switch (twelve >> 8) {
    case 0x2: return {dshot::kClassTemperature, value};
    case 0x4: return {dshot::kClassVoltage, uint64_t{value} * 250};
    case 0x6: return {dshot::kClassCurrent, value};
    case 0x8: return {dshot::kClassDebug1, value};
    case 0xA: return {dshot::kClassDebug2, value};
    case 0xC: return {dshot::kClassStress, value};
    default: return {dshot::kClassStatus, value};
  }
}

}

void DshotAnswer::start(uint64_t at, uint64_t commandSpan) {
  edges_[0] = at;
  count_ = 1;
  commandSpan_ = commandSpan;
  hasTooManyEdges_ = false;
}

void DshotAnswer::add(uint64_t at) {
  if (count_ == kMostEdges) {
    hasTooManyEdges_ = true;
    return;
  }
  edges_[count_++] = at;
}

bool DshotAnswer::isOverAt(uint64_t position) const {
  return (position - begin()) * kSpanSharesInBit > (kWireBits + 4) * kSpanSharesOfBit * commandSpan_;
}

uint64_t DshotAnswer::end() const {
  return begin() + (kWireBits * kSpanSharesOfBit * commandSpan_ + kSpanSharesInBit / 2) / kSpanSharesInBit;
}

bool DshotAnswer::readWireBits(uint32_t& bits) const {
  uint32_t total = 0;
  uint32_t level = 0;
  bits = 0;
  for (size_t i = 0; i < count_ && total < kWireBits; ++i) {
    uint64_t run = kWireBits - total;
    if (i + 1 < count_) {
      const uint64_t length = edges_[i + 1] - edges_[i];
      const uint64_t bit = kSpanSharesOfBit * commandSpan_;
      run = (std::min)(run, (length * kSpanSharesInBit * 2 + bit) / (bit * 2));
      if (run == 0) return false;
    }
    for (uint64_t k = 0; k < run; ++k) bits = bits << 1 | level;
    total += static_cast<uint32_t>(run);
    level ^= 1u;
  }
  return !hasTooManyEdges_;
}

void DshotAnswer::error(uint32_t cls, uint64_t samples) {
  out_.emit(begin(), (std::min)(end(), samples), dshot::kRowErrors, cls, 0);
}

void DshotAnswer::cut(uint64_t samples) {
  out_.emit(begin(), samples, dshot::kRowErrors, dshot::kClassCutAnswer, 0);
  stop();
}

void DshotAnswer::emitWord(uint32_t word, uint64_t samples) {
  const uint32_t twelve = word >> 4;
  const bool isTelemetry = (twelve & 0x100u) == 0 && twelve >> 9 != 0;
  Reading reading = telemetryOf(twelve);
  if (!isTelemetry) {
    const uint64_t period = uint64_t{twelve & 0x1FFu} << (twelve >> 9);
    if (period == 0) {
      error(dshot::kClassZeroPeriod, samples);
      return;
    }
    const uint32_t cls = twelve == kLongestPeriodField ? dshot::kClassErpmLongest : dshot::kClassErpm;
    reading = {cls, (kMicrosecondsPerMinute + period / 2) / period};
  }
  out_.emit(begin(), (std::min)(end(), samples), dshot::kRowAnswers, reading.cls, reading.value);
}

void DshotAnswer::finish(uint64_t samples) {
  if (samples < end()) {
    cut(samples);
    return;
  }
  uint32_t bits = 0;
  const std::optional<uint32_t> word = readWireBits(bits) ? wordOf(bits) : std::nullopt;
  if (!word) {
    error(dshot::kClassWrongCode, samples);
  } else if (((*word ^ *word >> 4 ^ *word >> 8 ^ *word >> 12) & 0xFu) != 0xFu) {
    error(dshot::kClassWrongAnswerChecksum, samples);
  } else {
    emitWord(*word, samples);
  }
  stop();
}

}
