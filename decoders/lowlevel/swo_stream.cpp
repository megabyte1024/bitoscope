/*
 * SPDX-License-Identifier: MIT
 */

#include "swo_stream.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

void SwoStream::byte(const TraceByte& byte) {
  restUntil(byte.begin);
  if (!anyByte_) firstByteIsWhole_ = byte.begin - restsFrom_ >= swoWholeSamples(bitsOfRestBeforeByte_ * bit_);
  anyByte_ = true;
  restsFrom_ = byte.end;
  paused_ = false;
  if (frames_ == nullptr) {
    trace_.closeSilentLine(byte.begin);
    trace_.sourceByte(true, byte);
    return;
  }
  const uint64_t span = byte.end - byte.begin - 1;
  for (uint32_t k = 0; k < 8; ++k) frames_->clockEdge(byte.begin + span * k / 7, (byte.value >> k) & 1u);
}

void SwoStream::lineError(uint32_t cls, uint64_t begin, uint64_t end) {
  restUntil(begin);
  restsFrom_ = end;
  paused_ = false;
  const bool passed = cls == framingErrorClass_ && !inStep_ && errorsToPass_ > 0;
  if (frames_ != nullptr) {
    frames_->broken(begin, end);
  } else {
    if (passed) trace_.discardUnproven();
    firstByteIsWhole_ = false;
    trace_.lost();
  }
  if (passed) {
    --errorsToPass_;
    return;
  }
  out_.emit(begin, end, TraceIds::kRowErrors, cls, 0);
}

uint64_t SwoStream::oldestOpen(uint64_t reached) {
  if (frames_ != nullptr) return frames_->oldestOpen(reached);
  trace_.closeSilentLine(reached);
  return trace_.oldestOpen();
}

void SwoStream::finish(uint64_t samples) {
  if (frames_ != nullptr) {
    frames_->finish(samples);
  } else {
    trace_.finish();
  }
}

void SwoStream::restUntil(uint64_t sample) {
  const bool rested = bit_ != 0 && sample > restsFrom_ &&
                      sample - restsFrom_ >= swoWholeSamples(kBitsOfIdleProvingBoundary * bit_);
  if (!rested || paused_) return;
  paused_ = true;
  const bool wasInStep = inStep_;
  inStep_ = true;
  if (frames_ != nullptr) return;
  if (!wasInStep && !firstByteIsWhole_) trace_.discardUnproven();
  trace_.pause();
}

}
