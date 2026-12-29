/*
 * SPDX-License-Identifier: MIT
 */

#include "format_keys.h"

namespace bitoscope::trigger_file::format {

using trigger_row::StepKind;

namespace {

using enum Rule;

constexpr Key kVersionKey[]{{key::kVersion, ValueType::Version}};
constexpr Key kNameKey[]{{key::kName, ValueType::Text}};
constexpr Key kNoteKey[]{{key::kNote, ValueType::Text}};
constexpr Key kLinesKey[]{{key::kLines, ValueType::Lines}};
constexpr Key kDecodersKey[]{{key::kDecoders, ValueType::Decoders}};
constexpr Key kStepsKey[]{{key::kSteps, ValueType::Steps}};

constexpr KeyGroup kTriggerGroups[]{{kVersionKey, ExactlyOne}, {kNameKey},  {kNoteKey},
                                    {kLinesKey, ExactlyOne},   {kDecodersKey}, {kStepsKey, ExactlyOne}};

constexpr Key kBusKey[]{{key::kBus, ValueType::LineNames}};
constexpr Key kNumberKeys[]{{key::kIs, ValueType::Number},
                            {key::kIsNot, ValueType::Number},
                            {key::kFrom, ValueType::Number, key::kTo},
                            {key::kNotFrom, ValueType::Number, key::kNotTo},
                            {key::kBelow, ValueType::Number},
                            {key::kAbove, ValueType::Number}};
constexpr Key kEndKeys[]{{key::kTo, ValueType::Number, key::kFrom}, {key::kNotTo, ValueType::Number, key::kNotFrom}};

constexpr KeyGroup kValueGroups[]{{kBusKey, ExactlyOne}, {kNumberKeys, ExactlyOne}, {kEndKeys}};

constexpr Key kWithinKey[]{{key::kWithin, ValueType::Time}};
constexpr Key kNotBeforeKey[]{{key::kNotBefore, ValueType::Time}};
constexpr Key kWhileKey[]{{key::kWhile, ValueType::Levels}};
constexpr Key kWithoutKey[]{{key::kWithout, ValueType::EdgeSet}};

constexpr KeyGroup kCommonGroups[]{{kWithinKey}, {kNotBeforeKey}, {kWhileKey}, {kWithoutKey}};

constexpr Key kDirectionKey[]{{key::kDirection, ValueType::Direction}};
constexpr Key kAllWithinKey[]{{key::kAllWithin, ValueType::Time}};
constexpr Key kLevelsKey[]{{key::kLevels, ValueType::Levels}};
constexpr Key kValueKey[]{{key::kValue, ValueType::Value}};
constexpr Key kReadKeys[]{{key::kReadAfter, ValueType::Time}, {key::kReadBefore, ValueType::Time}};
constexpr Key kLevelKey[]{{key::kLevel, ValueType::Level}};
constexpr Key kWidthKeys[]{{key::kShorterThan, ValueType::Time},
                           {key::kLongerThan, ValueType::Time},
                           {key::kBetween, ValueType::TimePair},
                           {key::kOutside, ValueType::TimePair}};
constexpr Key kForKey[]{{key::kFor, ValueType::Time}};
constexpr Key kPatternRuleKeys[]{{key::kWhen, ValueType::When},
                                 {key::kFor, ValueType::Time},
                                 {key::kShorterThan, ValueType::Time},
                                 {key::kLongerThan, ValueType::Time},
                                 {key::kBetween, ValueType::TimePair},
                                 {key::kOutside, ValueType::TimePair}};
constexpr Key kCountRuleKeys[]{{key::kNumber, ValueType::Count},
                               {key::kFewerThan, ValueType::Count},
                               {key::kMoreThan, ValueType::Count},
                               {key::kBetween, ValueType::CountPair},
                               {key::kOutside, ValueType::CountPair}};
constexpr Key kCountedKeys[]{{key::kAfterPause, ValueType::Time},
                             {key::kAfterStepBefore, ValueType::True},
                             {key::kBetweenEdgesOf, ValueType::OneEdge},
                             {key::kWhileLevel, ValueType::OneLevel}};
constexpr Key kDataKey[]{{key::kData, ValueType::LineNames}};
constexpr Key kSetupKey[]{{key::kSetup, ValueType::Time}};
constexpr Key kHoldKey[]{{key::kHold, ValueType::Time}};

constexpr Key kDecoderKey[]{{key::kDecoder, ValueType::Label}};
constexpr Key kOptionsKey[]{{key::kOptions, ValueType::DecoderOptions}};
constexpr Key kInputsKey[]{{key::kInputs, ValueType::DecoderInputs}};
constexpr KeyGroup kDecoderGroups[]{{kDecoderKey, ExactlyOne}, {kInputsKey}, {kOptionsKey}};

constexpr Key kItemKey[]{{key::kItem, ValueType::ItemNumber}};
constexpr Key kEveryKey[]{{key::kEvery, ValueType::ItemStride}};
constexpr KeyGroup kStartGroups[]{{kItemKey, ExactlyOne}, {kEveryKey}};

constexpr Key kRowKey[]{{key::kRow, ValueType::Label}};
constexpr Key kWantedKeys[]{{key::kItems, ValueType::Items}, {key::kNumberOf, ValueType::ItemCount}};
constexpr Key kKindKey[]{{key::kKind, ValueType::Label, key::kNumberOf}};
constexpr Key kFirstKey[]{{key::kFirst, ValueType::Level, key::kNumberOf}};
constexpr Key kSignedKey[]{{key::kSigned, ValueType::Flag, key::kNumberOf}};
constexpr Key kLimitKeys[]{{key::kIs, ValueType::Limit},
                           {key::kIsNot, ValueType::Limit},
                           {key::kFrom, ValueType::Limit, key::kTo},
                           {key::kNotFrom, ValueType::Limit, key::kNotTo},
                           {key::kBelow, ValueType::Limit},
                           {key::kAbove, ValueType::Limit}};
constexpr Key kLimitEndKeys[]{{key::kTo, ValueType::Limit, key::kFrom}, {key::kNotTo, ValueType::Limit, key::kNotFrom}};
constexpr Key kStartKey[]{{key::kStart, ValueType::Start}};

constexpr KeyGroup kEdgeGroups[]{{kDirectionKey, ExactlyOneWithLineName},
                                 {kAllWithinKey},
                                 {kLevelsKey},
                                 {kValueKey},
                                 {kReadKeys}};
constexpr KeyGroup kPulseGroups[]{{kLevelKey, ExactlyOne}, {kWidthKeys, ExactlyOne}};
constexpr KeyGroup kIntervalGroups[]{{kDirectionKey, ExactlyOne}, {kWidthKeys, ExactlyOne}};
constexpr KeyGroup kQuietGroups[]{{kForKey, ExactlyOne}};
constexpr KeyGroup kPatternGroups[]{{kValueKey}, {kPatternRuleKeys, ExactlyOne}};
constexpr KeyGroup kEdgeCountGroups[]{
    {kDirectionKey, ExactlyOne}, {kCountRuleKeys, ExactlyOne}, {kCountedKeys, ExactlyOne}};
constexpr KeyGroup kSetupHoldGroups[]{{kDirectionKey, ExactlyOne}, {kDataKey, ExactlyOne}, {kSetupKey}, {kHoldKey}};
constexpr KeyGroup kDecodedGroups[]{{kRowKey, ExactlyOne},
                                    {kWantedKeys, ExactlyOne},
                                    {kKindKey},
                                    {kFirstKey},
                                    {kSignedKey},
                                    {kLimitKeys, ExactlyOneBesideNumber},
                                    {kLimitEndKeys},
                                    {kStartKey}};

constexpr Kind kStepKinds[]{
    {StepKind::Edge, {key::kEdge, ValueType::Edges}, "edge step", kEdgeGroups},
    {StepKind::Pulse, {key::kPulse, ValueType::LineName}, "pulse step", kPulseGroups},
    {StepKind::Interval, {key::kInterval, ValueType::LineName}, "interval step", kIntervalGroups},
    {StepKind::Quiet, {key::kQuiet, ValueType::LineNames}, "quiet step", kQuietGroups},
    {StepKind::Pattern, {key::kPattern, ValueType::Levels}, "pattern step", kPatternGroups},
    {StepKind::EdgeCount, {key::kEdgeCount, ValueType::LineName}, "edge count step", kEdgeCountGroups},
    {StepKind::SetupHold, {key::kSetupHold, ValueType::LineName}, "setup and hold step", kSetupHoldGroups},
    {StepKind::Wait, {key::kWait, ValueType::Time}, "wait step", {}},
    {StepKind::AnyOf, {key::kAnyOf, ValueType::Parts}, "any of step", {}},
    {StepKind::Decoded, {key::kDecoded, ValueType::DecoderName}, "decoded step", kDecodedGroups},
};

}

std::span<const KeyGroup> triggerKeys() { return kTriggerGroups; }

std::span<const KeyGroup> valueKeys() { return kValueGroups; }

std::span<const KeyGroup> commonKeys() { return kCommonGroups; }

std::span<const KeyGroup> decoderKeys() { return kDecoderGroups; }

std::span<const KeyGroup> startKeys() { return kStartGroups; }

std::span<const Kind> stepKinds() { return kStepKinds; }

}
