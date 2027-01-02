/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

enum class ManchesterCode : uint8_t { ieee8023, thomas, biphaseMark, biphaseSpace };

struct ManchesterSetup {
  explicit ManchesterSetup(const plugin::DecodeJob& job);
  uint64_t lateSamples() const;

  ManchesterCode code = ManchesterCode::ieee8023;
  uint64_t rateHz = 0;
  uint64_t givenHalf = 0;
  uint64_t longestHalf = 0;
  uint64_t givenHalfTimes65536 = 0;
  bool lsbFirst = false;
  uint32_t wordBits = 8;
  std::string sync{};
  bool showBits = true;
};

struct ManchesterEdge {
  uint64_t at = 0;
  uint64_t half = 0;
  bool level = false;
};

class ManchesterLine {
 public:
  ManchesterLine(const ManchesterSetup& setup, plugin::Annotations& out, plugin::StreamWriter words)
      : setup_(setup), out_(out), words_(words), halfTimes65536_(setup.givenHalfTimes65536) {}
  ManchesterLine(const ManchesterLine&) = delete;
  ManchesterLine& operator=(const ManchesterLine&) = delete;

  void edge(uint64_t at, bool level);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  static constexpr size_t kKeptEdges = 129;
  static constexpr size_t kAveragedIntervals = 16;
  static constexpr size_t kSteadyIntervals = 8;
  static constexpr size_t kLeastIntervals = 4;
  static constexpr size_t kSuspects = 2;

  enum class Ended : uint8_t { silence, violation, capture };

  struct Sizes {
    uint64_t least = 0;
    uint64_t most = 0;
  };

  struct StretchBound {
    double samples = 0;
    double perHalf = 0;
  };

  struct Fit {
    double half = 0;
    double stretch = 0;
  };

  struct TimeRange {
    void take(uint32_t halves, const std::array<std::optional<Sizes>, 2>& byLevel);
    std::optional<Fit> leastStretched() const;
    std::optional<double> solvedWith(double stretch) const;

    std::vector<StretchBound> lower{};
    std::vector<StretchBound> upper{};
  };

  struct Interval {
    uint64_t length = 0;
    uint32_t halves = 0;
  };

  struct OpenBit {
    ManchesterEdge anchor{};
    std::optional<uint64_t> begin{};
    std::optional<uint64_t> middle{};
    uint64_t mirrored = 0;
  };

  struct HeldError {
    uint64_t from = 0;
    uint64_t to = 0;
    bool needsRate = false;
  };

  struct Piece {
    uint64_t begin = 0;
    uint64_t bits = 0;
    ManchesterEdge from{};
  };

  struct Burst {
    Piece piece{};
    uint64_t end = 0;
    uint64_t bits = 0;
    uint64_t word = 0;
    uint64_t wordBegin = 0;
    uint64_t taken = 0;
    uint64_t syncSeen = 0;
    uint64_t syncCount = 0;
    bool synced = false;
    bool mayBeginBeforeCapture = false;
    bool saidBeganBefore = false;
  };

  uint64_t gapSamples() const;
  uint64_t longestExtrapolation() const;
  void advance(uint64_t position);
  bool isSilentUndecided(uint64_t samples) const;
  void startSegment(const ManchesterEdge& first);
  void acquire(uint64_t at, bool level);
  void suspect(uint64_t from, uint64_t to);
  void tellError(uint64_t from, uint64_t to, uint32_t cls);
  void phaseNotKnown(uint64_t from, uint64_t to);
  void tellHeldUpToSuspect();
  void dropFirstSuspect();
  void dropAllSuspects();
  void tellAllHeld();
  bool isRecent(uint64_t at, uint64_t now) const;
  bool tooLongBeside(uint64_t length, size_t lengthLevel, uint64_t other, size_t otherLevel) const;
  void dropUpTo(size_t edges);
  void measureSizes();
  static void widen(std::optional<Sizes>& sizes, uint64_t length);
  static bool hasBothSizes(const std::optional<Sizes>& sizes);
  std::optional<uint64_t> firstEstimate() const;
  void lockIfDecided();
  void lockedInterval(ManchesterEdge edge);
  uint32_t halvesOf(uint64_t length) const;
  void average(uint64_t length, uint32_t halves);
  void lose(const ManchesterEdge& edge, uint32_t cls);
  void takeEdge(const std::optional<ManchesterEdge>& previous, const ManchesterEdge& edge);
  bool isAnchor(const ManchesterEdge& edge) const { return edge.half % 2 == *phase_; }
  void closeOpenBit(uint64_t limit);
  void takeBit(uint64_t begin, uint64_t end, bool value, uint64_t anchorHalf);
  void takeWordBit(uint64_t begin, uint64_t end, bool value, uint64_t index);
  uint64_t longestPiece() const;
  void showPiece(const ManchesterEdge& to);
  void endSegment(Ended how, uint64_t samples);

  const ManchesterSetup setup_;
  plugin::Annotations& out_;
  plugin::StreamWriter words_;

  bool inSegment_ = false;
  uint64_t halfTimes65536_ = 0;
  std::deque<ManchesterEdge> edges_;
  ManchesterEdge first_{};
  ManchesterEdge last_{};
  uint64_t segments_ = 0;
  bool mayBeginBeforeCapture_ = false;
  uint64_t startAt_ = 0;
  uint64_t floor_ = 0;

  std::array<std::optional<Sizes>, 2> sizes_{};
  std::array<uint64_t, 2> dropped_{};
  std::deque<HeldError> held_;

  std::optional<uint64_t> phase_;
  std::deque<Interval> averaged_;
  uint64_t averagedLength_ = 0;
  uint64_t averagedHalves_ = 0;
  std::optional<OpenBit> open_;
  Burst burst_{};
};

}
