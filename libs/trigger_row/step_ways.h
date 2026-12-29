/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "block_conditions.h"
#include "bound_row.h"
#include "count_step.h"
#include "decoded_way.h"
#include "item_lanes.h"
#include "word_steps.h"

namespace bitoscope::trigger_row {

struct Block {
  BlockConditions& conditions;
  uint64_t base = 0;
  words::Words previous;
  words::Words broken;

  size_t words() const { return previous.size(); }
};

class MomentWay {
 public:
  struct Plain {
    ConditionId events;
  };
  struct EdgeReadLater {
    ConditionId edges;
    ConditionId read;
    words::QuietStep delay;
  };
  struct EdgeReadEarlier {
    ConditionId edges;
    ConditionId read;
    words::QuietStep delay;
  };
  struct FirstEdgeAfterPause {
    ConditionId edges;
    words::Pauses pauses;
  };
  using Source = std::variant<Plain, EdgeReadLater, EdgeReadEarlier, FirstEdgeAfterPause>;

  MomentWay(Source source, words::Limits limits, bool completesAtRun);

  void step(Block& block, words::OutWords out);
  bool open() const;
  size_t keptBytes() const;
  std::optional<ConditionId> everyEvent() const;
  bool keepsNothing() const { return std::holds_alternative<Plain>(source_) && later_.keepsNothing(); }

 private:
  Source source_;
  words::LaterStep later_;
  bool completesAtRun_;
  bool completesAtEveryEvent_;
};

class MeasuredWay {
 public:
  struct Quiet {
    ConditionId changes;
    words::QuietAfterStep step;
  };
  struct Held {
    ConditionId holds;
    words::LastsAfterStep step;
  };
  struct Wait {
    words::QuietStep step;
  };
  using Measure = std::variant<Quiet, Held, Wait>;

  explicit MeasuredWay(Measure measure);

  void step(Block& block, words::OutWords out);
  bool open() const;
  size_t keptBytes() const;

 private:
  Measure measure_;
};

class SpanWay {
 public:
  struct Length {
    words::LaterStep inside;
    bool endCloses;
  };
  struct EdgesAtEnd {
    words::EdgeCountStep counted;
  };
  struct NthEdge {
    words::CountStep counted;
  };
  using Measure = std::variant<Length, EdgesAtEnd, NthEdge>;
  struct Between {
    ConditionId begins;
    ConditionId ends;
  };
  using Bounds = std::variant<Between, words::Pauses>;

  SpanWay(Bounds bounds, ConditionId edges, std::vector<Measure> measures, words::Limits limits);

  void step(Block& block, words::OutWords out);
  bool open() const;
  size_t keptBytes() const;

 private:
  Bounds bounds_;
  ConditionId edges_;
  std::vector<Measure> measures_;
  words::SeenSinceStart begun_;
  words::Word begunBefore_ = 0;
};

class CountFromStartWay {
 public:
  struct Level {
    ConditionId holds;
    ConditionId ends;
  };

  CountFromStartWay(ConditionId edges, std::optional<Level> level, uint64_t number, words::Limits limits);

  void step(Block& block, words::OutWords out);
  bool open() const { return counted_.open(); }
  size_t keptBytes() const { return counted_.keptBytes(); }

 private:
  ConditionId edges_;
  std::optional<Level> level_;
  words::CountStep counted_;
};

class TogetherWay {
 public:
  TogetherWay(std::vector<ConditionId> edges, uint64_t withinSamples, std::optional<ConditionId> read,
              int64_t readAtSamples, words::Limits limits);

  void step(Block& block, words::OutWords out);
  bool open() const { return seen_.open() || later_.open(); }
  size_t keptBytes() const { return seen_.keptBytes() + later_.keptBytes() + earlier_.keptBytes(); }

 private:
  void keepSeenSinceStart(const Block& block, words::OutWords candidates);

  std::vector<ConditionId> edges_;
  std::optional<ConditionId> read_;
  bool readsLater_;
  words::TogetherStep together_;
  words::SeenSinceStart seen_;
  std::vector<words::Words> edgeWords_;
  words::QuietStep earlier_;
  words::QuietStep later_;
};

using Way = std::variant<MomentWay, MeasuredWay, SpanWay, CountFromStartWay, TogetherWay>;

struct StepWays {
  std::vector<Way> ways;
  std::vector<DecodedWay> decoded;
};

StepWays waysOf(const BoundStep& step, bool isFirst, BlockConditions& conditions, ItemLanes& lanes);

}
