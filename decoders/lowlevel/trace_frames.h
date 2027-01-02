/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "tpiu_stream.h"
#include "trace_output.h"

namespace bitoscope::decoders_lowlevel {

class FrameTrace final : public TpiuSink {
 public:
  FrameTrace(plugin::Annotations& out, TraceOutput& trace, uint32_t dataLines, uint32_t source)
      : out_(out), trace_(trace), source_(source), tpiu_(dataLines, *this, source) {}

  void clockEdge(uint64_t at, uint32_t levels) {
    edges_[edgeCount_++] = {at, levels};
    if (edgeCount_ == edges_.size()) readEdges();
  }

  uint64_t oldestOpen(uint64_t reached);
  void finish(uint64_t end);
  void broken(uint64_t begin, uint64_t end);

  void syncFound(uint64_t syncEnd) override;
  void syncLost(uint64_t firstUnreadSample) override;
  void sourceByte(uint32_t source, const TraceByte& byte) override { trace_.sourceByte(source == source_, byte); }
  void pause() override { trace_.pause(); }
  bool bytesMakeSense() const override { return trace_.makesSense(); }

 private:
  void readEdges();
  void closeSilentLine(uint64_t reached);
  void showUnsynced(uint64_t end);

  plugin::Annotations& out_;
  TraceOutput& trace_;
  uint32_t source_;
  TpiuStream tpiu_;
  std::array<ClockedLevels, 256> edges_{};
  size_t edgeCount_ = 0;
  std::optional<uint64_t> unsyncedFrom_ = 0;
  bool everSynced_ = false;
};

}
