/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "fold_steps.h"
#include "kept_queue.h"
#include "word.h"

namespace bitoscope::trigger_row::words {

using bitoscope::trigger::StepCombine;
using bitoscope::trigger::StepTest;

struct LineBytes {
  std::span<const uint8_t> bytes;
  std::optional<bool> sampleBefore;
};

struct LineTest {
  uint32_t line = 0;
  StepTest test = StepTest::kHigh;
  bool operator==(const LineTest&) const = default;
};
using Condition = std::vector<LineTest>;

void conditionWords(std::span<const LineBytes> lines, const Condition& condition, size_t firstWord,
                    std::span<Word> out, StepCombine combine = StepCombine::kAnd);

void valueWords(std::span<const LineBytes> lines, std::span<const uint32_t> valueLines, uint32_t lowest,
                uint32_t highest, size_t firstWord, std::span<Word> out);

class QuietStep {
 public:
  enum class Keep { EveryStart, FirstStart };

  explicit QuietStep(uint64_t quietSamples, Keep keep = Keep::EveryStart);

  void step(Words previous, Words change, OutWords out);
  bool open() const { return due_ != 0 || !starts_.empty(); }
  size_t keptBytes() const { return starts_.bytes(); }

 private:
  struct Start {
    uint64_t at;
    Word word;
  };

  void stepWithinWord(Words previous, Words change, OutWords out);
  void stepOverWords(Words previous, Words change, OutWords out);

  uint64_t words_;
  unsigned bits_;
  bool firstOnly_;
  Word due_ = 0;
  uint64_t now_ = 0;
  KeptQueue<Start> starts_;
};

class Recent {
 public:
  explicit Recent(uint64_t reachSamples);

  void step(Words events, OutWords out);
  bool open() const { return left_ != 0; }

 private:
  uint64_t reach_;
  uint64_t left_ = 0;
};

class LaterStep {
 public:
  LaterStep(uint64_t minSamples, uint64_t maxSamples);

  void step(Words previous, Words event, Words startOver, OutWords out);
  bool open() const { return delay_.open() || (waiting_.open() && (!recent_ || recent_->open())); }
  bool keepsNothing() const { return delaySamples_ == 0; }
  size_t keptBytes() const { return delay_.keptBytes(); }

 private:
  uint64_t delaySamples_;
  QuietStep delay_;
  Waiting waiting_;
  std::optional<Recent> recent_;
};

class SeenSinceStart {
 public:
  SeenSinceStart(size_t kindsOfEvents, Limits limits);

  void step(Words starts, std::span<const Words> events, Words broken, OutWords out);
  bool open() const { return open_.open() && (most_ == kNoLimit || newestLeft_ != 0); }
  size_t keptBytes() const { return notTooEarly_ ? notTooEarly_->keptBytes() : 0; }

 private:
  struct Kind {
    Waiting seen;
    uint64_t seenLeft = 0;
    Word eventsBefore = 0;
  };

  void keepUnbroken(Words starts, std::span<const Words> events, Words broken, OutWords out);
  void keepNotTooLate(Words starts, std::span<const Words> events, OutWords out);
  void keepNotTooLateWithinWord(Words starts, std::span<const Words> events, OutWords out);
  uint64_t leftAfter(Word starts, uint64_t leftOfOlder) const;

  uint64_t most_;
  std::vector<Kind> kinds_;
  Waiting open_;
  uint64_t newestLeft_ = 0;
  Word startsBefore_ = 0;
  std::optional<LaterStep> notTooEarly_;
};

class Pauses {
 public:
  explicit Pauses(uint64_t pauseSamples);

  void step(Words edges, uint64_t base, OutWords firstEdges, OutWords over);

 private:
  QuietStep calm_;
  Waiting paused_;
};

class CalmAfterStep {
 public:
  CalmAfterStep(uint64_t calmSamples, Limits limits);

  struct Begins {
    Words atPrevious;
    Words later;
  };

  void step(Words previous, Begins begins, Words disturbed, Words broken, OutWords out);
  bool open() const { return calm_.open() || later_.open() || (atEarliest_ && atEarliest_->passed.open()); }
  size_t keptBytes() const {
    return calm_.keptBytes() + later_.keptBytes() + (atEarliest_ ? atEarliest_->passed.keptBytes() : 0);
  }

 private:
  struct AtEarliest {
    QuietStep passed;
    Recent disturbed;
  };

  void addCalmAtEarliest(Words previous, Words disturbed, Words broken, OutWords out);

  Word mayBeginAtOnce_;
  LaterStep later_;
  QuietStep calm_;
  std::optional<AtEarliest> atEarliest_;
};

class QuietAfterStep {
 public:
  explicit QuietAfterStep(uint64_t quietSamples, Limits limits = {});

  void step(Words previous, Words change, Words broken, OutWords out);
  bool open() const { return calm_.open(); }
  size_t keptBytes() const { return calm_.keptBytes(); }

 private:
  CalmAfterStep calm_;
};

class LastsAfterStep {
 public:
  explicit LastsAfterStep(uint64_t afterSamples, Limits limits = {});

  void step(Words previous, Words holds, Words broken, OutWords out);
  bool open() const { return calm_.open(); }
  size_t keptBytes() const { return calm_.keptBytes(); }

 private:
  Word heldBefore_ = 0;
  CalmAfterStep calm_;
};

class TogetherStep {
 public:
  TogetherStep(size_t lines, uint64_t withinMaxSamples);

  void step(std::span<const Words> edges, OutWords out);

 private:
  std::vector<Recent> recent_;
};

}
