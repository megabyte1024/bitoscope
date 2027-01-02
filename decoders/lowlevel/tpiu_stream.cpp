/*
 * SPDX-License-Identifier: MIT
 */

#include "tpiu_stream.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kFullSync = 0x7FFFFFFF;
constexpr uint32_t kHalfwordBits = 16;

}

void TpiuStream::clockEdges(std::span<const ClockedLevels> edges) {
  const size_t edgesInHalfword = kHalfwordBits / dataLines_;
  while (!edges.empty()) {
    const bool wholeHalfword = synced_ && bits_ == 0 && !fullSyncBegun_ && edges.size() >= edgesInHalfword;
    const size_t taken = wholeHalfword ? edgesInHalfword : 1;
    if (wholeHalfword) {
      readHalfword(edges.first(taken));
    } else {
      clockEdge(edges.front());
    }
    edges = edges.subspan(taken);
  }
}

void TpiuStream::readHalfword(std::span<const ClockedLevels> edges) {
  uint32_t value = 0;
  uint32_t shift = 0;
  for (const ClockedLevels& edge : edges) {
    value |= edge.levels << shift;
    shift += dataLines_;
  }
  const size_t edgesInByte = edges.size() / 2;
  byteBegin_ = {edges[0].at, edges[edgesInByte].at};
  byteEnd_ = {edges[edgesInByte - 1].at + 1, edges.back().at + 1};
  history_ = (history_ >> kHalfwordBits) | (value << kHalfwordBits);
  halfword(value);
}

void TpiuStream::clockEdge(const ClockedLevels& edge) {
  history_ = (history_ >> dataLines_) | (edge.levels << (32 - dataLines_));
  if (synced_) readEdge(edge.at);
  if (history_ == kFullSync) {
    fullSync(edge.at + 1);
  } else if (!synced_) {
    searchFrame(edge);
  } else if (bits_ == kHalfwordBits) {
    bits_ = 0;
    halfword(history_ >> kHalfwordBits);
  }
}

void TpiuStream::readEdge(uint64_t at) {
  const uint32_t byte = bits_ / 8;
  if (bits_ % 8 == 0) byteBegin_[byte] = at;
  bits_ += dataLines_;
  if (bits_ % 8 == 0) byteEnd_[byte] = at + 1;
}

void TpiuStream::searchFrame(const ClockedLevels& edge) {
  if (!search_.add(edge)) return;
  const auto found = search_.search();
  if (!found) return;
  search_.frameSeemedFound();
  synced_ = true;
  source_ = found->source;
  sink_.syncFound(found->edgesFromFrameStart.front().at);
  clockEdges(found->edgesFromFrameStart);
}

void TpiuStream::fullSync(uint64_t end) {
  const bool inPlace = synced_ && bits_ == kHalfwordBits && fullSyncBegun_ && frameBytes_ == 0;
  if (synced_ && !inPlace) lose(end - 1);
  fullSyncBegun_ = false;
  bits_ = 0;
  if (inPlace) {
    sources_.frameProvenInPlace();
    return;
  }
  synced_ = true;
  search_.frameSeemedFound();
  sink_.syncFound(end);
}

void TpiuStream::halfword(uint32_t value) {
  if (fullSyncBegun_) return lose(byteBegin_[0]);
  if (value == kTpiuFullSyncFirstHalf) {
    fullSyncBegun_ = true;
    fullSyncBegin_ = byteBegin_[0];
    return;
  }
  if (value == kTpiuHalfSync) {
    if (frameBytes_ == 0) {
      sink_.pause();
    } else {
      pausedBefore_[frameBytes_] = true;
      pausesInFrame_ = true;
    }
    return;
  }
  for (uint32_t i = 0; i < 2; ++i) {
    frame_[frameBytes_++] = {byteBegin_[i], byteEnd_[i], static_cast<uint8_t>(value >> (8 * i))};
  }
  if (frameBytes_ == kFrameBytes) frame();
}

void TpiuStream::frame() {
  TpiuFrameValues values;
  for (uint32_t i = 0; i < kFrameBytes; ++i) values[i] = frame_[i].value;
  if (hasReservedSource(values)) return lose(frame_[0].begin);
  uint32_t toldUpTo = 0;
  const auto tellPausesUpTo = [&](uint32_t end) {
    for (; toldUpTo < end; ++toldUpTo) {
      if (pausedBefore_[toldUpTo]) sink_.pause();
    }
  };
  source_ = readTpiuFrame(values, source_, [&](uint32_t place, uint32_t source, uint8_t value) {
    if (pausesInFrame_) tellPausesUpTo(place + 1);
    if (source == kTpiuNullSource) {
      sink_.pause();
    } else {
      sink_.sourceByte(source, {frame_[place].begin, frame_[place].end, value});
    }
  });
  if (pausesInFrame_) tellPausesUpTo(kFrameBytes);
  const uint64_t frameEnd = frame_[kFrameBytes - 1].end;
  emptyFrame();
  sources_.frameRead(values);
  if (++framesInPlace_ == kFramesToTrustPlace) search_.frameProvenGood();
  if (sources_.tooManyNewSources() || !sink_.bytesMakeSense()) lose(frameEnd);
}

void TpiuStream::emptyFrame() {
  frameBytes_ = 0;
  if (pausesInFrame_) pausedBefore_.fill(false);
  pausesInFrame_ = false;
}

void TpiuStream::lose(uint64_t now) {
  const uint64_t firstUnread = (std::min)(oldestOpen(), now);
  synced_ = false;
  fullSyncBegun_ = false;
  bits_ = 0;
  emptyFrame();
  source_ = kUnknownSource;
  sources_.restart();
  framesInPlace_ = 0;
  sink_.syncLost(firstUnread);
}

void TpiuStream::breakOff(uint64_t now) {
  lose(now);
  search_.forgetEdges();
  history_ = 0;
}

uint64_t TpiuStream::oldestOpen() const {
  if (!synced_) return UINT64_MAX;
  if (frameBytes_ > 0) return frame_[0].begin;
  if (fullSyncBegun_) return fullSyncBegin_;
  if (bits_ > 0) return byteBegin_[0];
  return UINT64_MAX;
}

std::optional<TpiuStream::OpenFrame> TpiuStream::openFrame() const {
  if (!synced_ || frameBytes_ == 0) return std::nullopt;
  return OpenFrame{frame_[0].begin, frame_[frameBytes_ - 1].end, frameBytes_};
}

}
