/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "bitoscope_decoder_cpp.h"
#include "swo_line.h"
#include "trace_frames.h"
#include "trace_output.h"

namespace bitoscope::decoders_lowlevel {

class SwoStream final : public SwoSink {
 public:
  SwoStream(plugin::Annotations& out, TraceOutput& trace, FrameTrace* frames, uint32_t framingErrorClass,
            uint64_t bitsOfRestBeforeByte)
      : out_(out),
        trace_(trace),
        frames_(frames),
        framingErrorClass_(framingErrorClass),
        bitsOfRestBeforeByte_(bitsOfRestBeforeByte) {}
  SwoStream(const SwoStream&) = delete;
  SwoStream& operator=(const SwoStream&) = delete;

  void rests(uint64_t from) override { restsFrom_ = from; }
  void bitTime(uint64_t samplesTimes65536) override { bit_ = samplesTimes65536; }
  void byte(const TraceByte& byte) override;
  void lineError(uint32_t cls, uint64_t begin, uint64_t end) override;

  void restUntil(uint64_t sample);
  uint64_t oldestOpen(uint64_t reached);
  void finish(uint64_t samples);

 private:
  static constexpr uint64_t kBitsOfIdleProvingBoundary = 20;
  static constexpr uint32_t kErrorsPassedAtStart = 8;

  plugin::Annotations& out_;
  TraceOutput& trace_;
  FrameTrace* frames_;
  uint64_t bit_ = 0;
  uint64_t restsFrom_ = 0;
  bool inStep_ = false;
  uint32_t framingErrorClass_;
  uint64_t bitsOfRestBeforeByte_;
  bool anyByte_ = false;
  bool firstByteIsWhole_ = false;
  uint32_t errorsToPass_ = kErrorsPassedAtStart;
  bool paused_ = false;
};

}
