/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include "frame_search.h"
#include "source_watch.h"
#include "tpiu_frame.h"
#include "trace_byte.h"

namespace bitoscope::decoders_lowlevel {

class TpiuSink {
 public:
  virtual ~TpiuSink() = default;
  virtual void syncFound(uint64_t syncEnd) = 0;
  virtual void syncLost(uint64_t firstUnreadSample) = 0;
  virtual void sourceByte(uint32_t source, const TraceByte& byte) = 0;
  virtual void pause() = 0;
  virtual bool bytesMakeSense() const = 0;
};

class TpiuStream {
 public:
  static constexpr uint32_t kUnknownSource = kTpiuUnknownSource;
  static constexpr uint32_t kFrameBytes = kTpiuFrameBytes;
  static constexpr uint32_t kUsualItmSource = 1;

  TpiuStream(uint32_t dataLines, TpiuSink& sink, uint32_t itmSource = kUsualItmSource)
      : dataLines_(dataLines), sink_(sink), search_(dataLines, itmSource) {}

  void clockEdges(std::span<const ClockedLevels> edges);
  void breakOff(uint64_t now);

  uint64_t oldestOpen() const;

  struct OpenFrame {
    uint64_t begin = 0;
    uint64_t end = 0;
    uint32_t bytes = 0;
  };
  std::optional<OpenFrame> openFrame() const;

 private:
  static constexpr uint64_t kFramesToTrustPlace = 64;

  void clockEdge(const ClockedLevels& edge);
  void readHalfword(std::span<const ClockedLevels> edges);
  void readEdge(uint64_t at);
  void searchFrame(const ClockedLevels& edge);
  void fullSync(uint64_t end);
  void halfword(uint32_t value);
  void frame();
  void emptyFrame();
  void lose(uint64_t now);

  uint32_t dataLines_;
  TpiuSink& sink_;

  uint32_t history_ = 0;
  bool synced_ = false;
  uint32_t bits_ = 0;
  std::array<uint64_t, 2> byteBegin_{};
  std::array<uint64_t, 2> byteEnd_{};
  bool fullSyncBegun_ = false;
  uint64_t fullSyncBegin_ = 0;

  std::array<TraceByte, kFrameBytes> frame_{};
  std::array<bool, kFrameBytes> pausedBefore_{};
  bool pausesInFrame_ = false;
  uint32_t frameBytes_ = 0;
  uint32_t source_ = kUnknownSource;

  FrameSearch search_;
  SourceWatch sources_;
  uint64_t framesInPlace_ = 0;
};

}
