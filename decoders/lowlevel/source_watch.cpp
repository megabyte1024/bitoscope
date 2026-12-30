/*
 * SPDX-License-Identifier: MIT
 */

#include "source_watch.h"

#include <numeric>

namespace bitoscope::decoders_lowlevel {

void SourceWatch::frameRead(const TpiuFrameValues& frame) {
  forEachTpiuSourceNamed(frame, [this](uint32_t source) {
    if (source != kTpiuNullSource) named_.set(source);
  });
  if (++frames_ == kFramesInWindow) endWindow();
}

void SourceWatch::frameProvenInPlace() {
  known_ |= named_;
  newInWindow_.fill(0);
}

void SourceWatch::endWindow() {
  newInWindow_[window_++ % kWindowsCounted] = firstWindow_ ? 0 : (named_ & ~known_).count();
  tooMany_ = std::accumulate(newInWindow_.begin(), newInWindow_.end(), size_t{0}) > kMostNewSources;
  known_ |= named_;
  named_.reset();
  frames_ = 0;
  firstWindow_ = false;
}

}
