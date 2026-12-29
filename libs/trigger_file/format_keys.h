/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#include "row_spec.h"

namespace bitoscope::trigger_file::format {

inline constexpr uint64_t kFormatVersion = 1;
inline constexpr uint32_t kMostChannel = trigger_row::kMostDeviceChannel;

namespace key {

inline constexpr std::string_view kVersion = "bitoscope_trigger";
inline constexpr std::string_view kName = "name";
inline constexpr std::string_view kNote = "note";
inline constexpr std::string_view kLines = "lines";
inline constexpr std::string_view kDecoders = "decoders";
inline constexpr std::string_view kSteps = "steps";

inline constexpr std::string_view kEdge = "edge";
inline constexpr std::string_view kPulse = "pulse";
inline constexpr std::string_view kInterval = "interval";
inline constexpr std::string_view kQuiet = "quiet";
inline constexpr std::string_view kPattern = "pattern";
inline constexpr std::string_view kEdgeCount = "edge_count";
inline constexpr std::string_view kSetupHold = "setup_hold";
inline constexpr std::string_view kWait = "wait";
inline constexpr std::string_view kAnyOf = "any_of";
inline constexpr std::string_view kDecoded = "decoded";

inline constexpr std::string_view kDirection = "direction";
inline constexpr std::string_view kAllWithin = "all_within";
inline constexpr std::string_view kLevels = "levels";
inline constexpr std::string_view kValue = "value";
inline constexpr std::string_view kReadAfter = "read_after";
inline constexpr std::string_view kReadBefore = "read_before";
inline constexpr std::string_view kLevel = "level";
inline constexpr std::string_view kShorterThan = "shorter_than";
inline constexpr std::string_view kLongerThan = "longer_than";
inline constexpr std::string_view kBetween = "between";
inline constexpr std::string_view kOutside = "outside";
inline constexpr std::string_view kFor = "for";
inline constexpr std::string_view kWhen = "when";
inline constexpr std::string_view kNumber = "number";
inline constexpr std::string_view kFewerThan = "fewer_than";
inline constexpr std::string_view kMoreThan = "more_than";
inline constexpr std::string_view kAfterPause = "after_pause";
inline constexpr std::string_view kAfterStepBefore = "after_step_before";
inline constexpr std::string_view kBetweenEdgesOf = "between_edges_of";
inline constexpr std::string_view kWhileLevel = "while_level";
inline constexpr std::string_view kData = "data";
inline constexpr std::string_view kSetup = "setup";
inline constexpr std::string_view kHold = "hold";

inline constexpr std::string_view kDecoder = "decoder";
inline constexpr std::string_view kInputs = "inputs";
inline constexpr std::string_view kOptions = "options";

inline constexpr std::string_view kRow = "row";
inline constexpr std::string_view kItems = "items";
inline constexpr std::string_view kNumberOf = "number_of";
inline constexpr std::string_view kKind = "kind";
inline constexpr std::string_view kFirst = "first";
inline constexpr std::string_view kSigned = "signed";
inline constexpr std::string_view kStart = "start";
inline constexpr std::string_view kItem = "item";
inline constexpr std::string_view kEvery = "every";

inline constexpr std::string_view kWithin = "within";
inline constexpr std::string_view kNotBefore = "not_before";
inline constexpr std::string_view kWhile = "while";
inline constexpr std::string_view kWithout = "without";

inline constexpr std::string_view kBus = "bus";
inline constexpr std::string_view kIs = "is";
inline constexpr std::string_view kIsNot = "is_not";
inline constexpr std::string_view kFrom = "from";
inline constexpr std::string_view kTo = "to";
inline constexpr std::string_view kNotFrom = "not_from";
inline constexpr std::string_view kNotTo = "not_to";
inline constexpr std::string_view kBelow = "below";
inline constexpr std::string_view kAbove = "above";

}

enum class ValueType {
  Version,
  Text,
  Lines,
  Steps,
  LineName,
  LineNames,
  Edges,
  Direction,
  Level,
  Time,
  TimePair,
  Count,
  CountPair,
  True,
  Levels,
  EdgeSet,
  OneEdge,
  OneLevel,
  Value,
  Number,
  When,
  Parts,
  Decoders,
  Label,
  DecoderOptions,
  DecoderInputs,
  DecoderName,
  Items,
  ItemCount,
  Flag,
  Start,
  ItemNumber,
  ItemStride,
  Limit,
};

enum class Rule { AtMostOne, ExactlyOne, ExactlyOneWithLineName, ExactlyOneBesideNumber };

struct Key {
  std::string_view name;
  ValueType type;
  std::string_view needs = {};
};

struct KeyGroup {
  std::span<const Key> keys;
  Rule rule = Rule::AtMostOne;
};

inline constexpr std::string_view kStartAny = "any";
inline constexpr std::string_view kStartFirst = "first";

struct Kind {
  trigger_row::StepKind kind;
  Key key;
  std::string_view title;
  std::span<const KeyGroup> groups;
};

std::span<const KeyGroup> triggerKeys();

std::span<const KeyGroup> valueKeys();

std::span<const KeyGroup> commonKeys();

std::span<const KeyGroup> decoderKeys();

std::span<const KeyGroup> startKeys();

std::span<const Kind> stepKinds();

struct DirectionWord {
  std::string_view word;
  trigger_row::EdgeKind kind;
};

struct LevelWord {
  std::string_view word;
  trigger_row::Level level;
};

struct WhenWord {
  std::string_view word;
  trigger_row::PatternRule rule;
};

inline constexpr std::array<DirectionWord, 3> kDirectionWords{{{"rising", trigger_row::EdgeKind::Rising},
                                                               {"falling", trigger_row::EdgeKind::Falling},
                                                               {"either", trigger_row::EdgeKind::Either}}};

inline constexpr std::array<LevelWord, 2> kLevelWords{{{"low", trigger_row::Level::Low},
                                                       {"high", trigger_row::Level::High}}};

inline constexpr std::array<WhenWord, 3> kWhenWords{{{"is", trigger_row::PatternRule::Is},
                                                     {"entered", trigger_row::PatternRule::Entered},
                                                     {"left", trigger_row::PatternRule::Left}}};

}
