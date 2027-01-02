/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "bitoscope_decoder_cpp.h"
#include "quadrature_run.h"

namespace bitoscope::decoders_lowlevel {

class QuadratureCounter {
 public:
  QuadratureCounter(uint64_t rateMilliHz, uint64_t stepsPerTurn, plugin::Annotations& out);
  QuadratureCounter(const QuadratureCounter&) = delete;
  QuadratureCounter& operator=(const QuadratureCounter&) = delete;

  void start(bool isA, bool isB, bool isIndex);
  void change(uint64_t at, bool isA, bool isB, bool isIndex);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  void restUntil(uint64_t position);
  void step(uint64_t at, int way);
  void skip(uint64_t at);
  void indexPulse(uint64_t at);
  void compareWithTurn(uint64_t at, int64_t since);
  std::string place() const;
  void tell(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text);

  const uint64_t stillAfter_;
  const int64_t stepsPerTurn_;
  plugin::Annotations& out_;
  QuadratureRun run_;
  int phase_ = 0;
  bool isIndex_ = false;
  int64_t position_ = 0;
  int way_ = 0;
  bool isUncertain_ = false;
  bool isMoving_ = false;
  uint64_t lastChange_ = 0;
  std::optional<int64_t> indexPosition_{};
  bool isIntervalBroken_ = false;
};

}
