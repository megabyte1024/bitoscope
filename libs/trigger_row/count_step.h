/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

#include "kept_queue.h"
#include "word.h"
#include "word_steps.h"

namespace bitoscope::trigger_row::words {

class NextEvents {
 public:
  static constexpr uint64_t kMostEvents = 16;

  explicit NextEvents(uint64_t events) : events_(static_cast<size_t>(events)) {}

  Word step(Word marks, Word event, Word breaks, Word* evenIfBroken);
  uint64_t waiting() const;
  size_t keptBytes() const { return 0; }

 private:
  using Carries = std::array<Word, kMostEvents>;

  Word afterAll(Word marks, Word event, Word breaks, Carries& carries) const;

  size_t events_;
  Carries carries_{};
};

class EventDelay {
 public:
  explicit EventDelay(uint64_t events) : delay_(events) {}

  Word step(Word marks, Word event, Word breaks, Word* evenIfBroken);
  uint64_t waiting() const { return waiting_; }
  size_t keptBytes() const { return due_.bytes(); }

 private:
  struct Group {
    uint64_t firstEvent;
    Word marks;
  };

  Word stepOverEvents(Word marks, Word event, Word breaks, Word* evenIfBroken);
  void add(uint64_t dueAt, Word marks);
  Word takeDue(unsigned events);
  void forget();

  uint64_t delay_;
  uint64_t now_ = 0;
  uint64_t waiting_ = 0;
  KeptQueue<Group> due_;
};

class StartTimes {
 public:
  explicit StartTimes(uint64_t samples);

  void add(uint64_t base, Words starts, Words event, Words items, bool openBefore);
  Word whereNotLater(uint64_t now, Word completions, uint64_t nowGone);
  uint64_t lastStart() const { return lastStart_; }
  size_t keptBytes() const { return starts_.bytes(); }

 private:
  struct Starts {
    uint64_t base;
    Word marks;
  };

  void push(uint64_t base, Word marks);
  Word takeReachedLimits(uint64_t now);

  uint64_t samples_;
  uint64_t lastStart_ = 0;
  int64_t goneBeforeLimit_ = 0;
  KeptQueue<Starts> starts_;
};

class CountStep {
 public:
  explicit CountStep(uint64_t count, Limits limits = {});

  void step(Words previous, Words event, Words startOver, OutWords out);
  bool open() const;
  size_t keptBytes() const;

 private:
  struct Counted {
    bool openBeforeBlock;
    BlockWords ends;
    BlockWords openBefore;
    BlockWords evenIfBroken;
    std::array<uint64_t, kBlockWords> nowGone;
  };

  uint64_t waiting() const;
  void count(Words previous, Words event, Words startOver, OutWords out);
  void keepInTime(Words previous, Words event, const Counted& counted, OutWords out);

  uint64_t most_;
  Waiting started_;
  std::variant<NextEvents, EventDelay> later_;
  std::optional<StartTimes> newest_;
  std::optional<StartTimes> oldest_;
  std::optional<LaterStep> between_;
  uint64_t now_ = 0;
};

class EdgeCountStep {
 public:
  EdgeCountStep(uint64_t leastEdges, uint64_t mostEdges);

  void step(Words begin, Words edges, Words end, OutWords out);
  size_t keptBytes() const { return (enough_ ? enough_->keptBytes() : 0) + (tooMany_ ? tooMany_->keptBytes() : 0); }

 private:
  class Reached {
   public:
    explicit Reached(uint64_t number) : counted_(number) {}
    void step(Words begin, Words edges, Words mark, OutWords out);
    size_t keptBytes() const { return counted_.keptBytes(); }

   private:
    CountStep counted_;
    Waiting seen_;
  };

  Waiting open_;
  std::optional<Reached> enough_;
  std::optional<Reached> tooMany_;
};

}
