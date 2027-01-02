/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class QuadratureRun {
 public:
  QuadratureRun(uint64_t rateMilliHz, uint64_t stepsPerTurn, plugin::Annotations& out)
      : rate_(rateMilliHz), stepsPerTurn_(stepsPerTurn), out_(out) {}
  QuadratureRun(const QuadratureRun&) = delete;
  QuadratureRun& operator=(const QuadratureRun&) = delete;

  void add(uint64_t at, int way, std::string place);
  void close();
  bool isOpen() const { return count_ > 0; }
  uint64_t begin() const { return begin_; }
  uint64_t last() const { return last_; }

 private:
  std::string speedText() const;

  const uint64_t rate_;
  const uint64_t stepsPerTurn_;
  plugin::Annotations& out_;
  uint64_t count_ = 0;
  uint64_t begin_ = 0;
  uint64_t last_ = 0;
  int way_ = 0;
  std::string place_{};
};

}
