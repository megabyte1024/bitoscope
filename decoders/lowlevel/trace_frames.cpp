/*
 * SPDX-License-Identifier: MIT
 */

#include "trace_frames.h"

#include <algorithm>
#include <span>

namespace bitoscope::decoders_lowlevel {

uint64_t FrameTrace::oldestOpen(uint64_t reached) {
  readEdges();
  closeSilentLine(reached);
  return (std::min)(unsyncedFrom_.value_or(tpiu_.oldestOpen()), trace_.oldestOpen());
}

void FrameTrace::finish(uint64_t end) {
  readEdges();
  trace_.finish();
  if (unsyncedFrom_ && *unsyncedFrom_ < end) showUnsynced(end);
  if (const auto open = tpiu_.openFrame()) {
    out_.emit(open->begin, open->end, TraceIds::kRowErrors, TraceIds::kClassIncompleteFrame,
              open->bytes | (uint64_t{TpiuStream::kFrameBytes} << 32));
  }
}

void FrameTrace::broken(uint64_t begin, uint64_t end) {
  readEdges();
  showUnsynced(begin);
  tpiu_.breakOff(begin);
  unsyncedFrom_ = end;
}

void FrameTrace::syncFound(uint64_t syncEnd) {
  showUnsynced(syncEnd);
  unsyncedFrom_.reset();
  everSynced_ = true;
}

void FrameTrace::syncLost(uint64_t firstUnreadSample) {
  unsyncedFrom_ = firstUnreadSample;
  trace_.lost();
}

void FrameTrace::readEdges() {
  if (edgeCount_ == 0) return;
  const uint64_t last = edges_[edgeCount_ - 1].at;
  tpiu_.clockEdges(std::span(edges_).first(edgeCount_));
  edgeCount_ = 0;
  closeSilentLine(last);
}

void FrameTrace::closeSilentLine(uint64_t reached) { trace_.closeSilentLine((std::min)(reached, tpiu_.oldestOpen())); }

void FrameTrace::showUnsynced(uint64_t end) {
  if (!unsyncedFrom_ || *unsyncedFrom_ >= end) return;
  out_.emit(*unsyncedFrom_, end, TraceIds::kRowErrors,
            everSynced_ ? TraceIds::kClassSyncLost : TraceIds::kClassNoSync, 0);
}

}
