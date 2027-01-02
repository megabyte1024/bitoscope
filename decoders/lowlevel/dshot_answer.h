/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class DshotAnswer {
 public:
  explicit DshotAnswer(plugin::Annotations& out) : out_(out) {}
  DshotAnswer(const DshotAnswer&) = delete;
  DshotAnswer& operator=(const DshotAnswer&) = delete;

  void start(uint64_t at, uint64_t commandSpan);
  void add(uint64_t at);
  void stop() { count_ = 0; }
  bool isOpen() const { return count_ > 0; }
  uint64_t begin() const { return edges_[0]; }
  bool isOverAt(uint64_t position) const;
  void finish(uint64_t samples);
  void cut(uint64_t samples);

 private:
  static constexpr size_t kMostEdges = 24;

  uint64_t end() const;
  bool readWireBits(uint32_t& bits) const;
  void error(uint32_t cls, uint64_t samples);
  void emitWord(uint32_t word, uint64_t samples);

  std::array<uint64_t, kMostEdges> edges_{};
  size_t count_ = 0;
  uint64_t commandSpan_ = 0;
  bool hasTooManyEdges_ = false;
  plugin::Annotations& out_;
};

}
