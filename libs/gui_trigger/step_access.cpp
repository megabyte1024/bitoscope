/*
 * SPDX-License-Identifier: MIT
 */

#include "step_access.h"

#include <algorithm>
#include <format>
#include <type_traits>
#include <utility>

#include "each_kind.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;

namespace {

LineSlot slotOf(LineEdge& edge) { return {&edge.line, nullptr, &edge.kind}; }
LineSlot slotOf(LineLevel& level) { return {&level.line, &level.level, nullptr}; }
LineSlot slotOf(LineId& line) { return {&line, nullptr, nullptr}; }

template <typename Whole, typename Part>
using PartOf = std::conditional_t<std::is_const_v<Whole>, const Part, Part>*;

template <typename Plain>
PartOf<Plain, Pattern> patternOf(Plain& plain) {
  using Answer = PartOf<Plain, Pattern>;
  return std::visit(Overloaded{[](OneOf<EdgeStep> auto& edge) -> Answer { return &edge.other; },
                               [](OneOf<PatternStep> auto& pattern) -> Answer { return &pattern.pattern; },
                               [](OneOf<PulseStep, IntervalStep, QuietStep, EdgeCountStep, SetupHoldStep, WaitStep,
                                        DecodedStep> auto&) -> Answer { return nullptr; }},
                    plain);
}

template <typename Plain>
PartOf<Plain, Width> widthOf(Plain& plain) {
  using Answer = PartOf<Plain, Width>;
  return std::visit(
      Overloaded{[](OneOf<PulseStep, IntervalStep> auto& measured) -> Answer { return &measured.width; },
                 [](OneOf<PatternStep> auto& pattern) -> Answer {
                   return pattern.rule == PatternRule::Lasted ? &pattern.width : nullptr;
                 },
                 [](OneOf<EdgeStep, QuietStep, EdgeCountStep, SetupHoldStep, WaitStep, DecodedStep> auto&) -> Answer {
                   return nullptr;
                 }},
      plain);
}

LineList listOf(PlainStep& plain, LineRole role) {
  if (role == LineRole::Bus) {
    Pattern* pattern = patternIn(plain);
    if (pattern != nullptr && pattern->value) return &pattern->value->lines;
    return {};
  }
  return std::visit(
      Overloaded{[&](EdgeStep& edge) -> LineList {
                   if (role == LineRole::Main) return &edge.edges;
                   if (role == LineRole::AtEdge) return &edge.other.levels;
                   return {};
                 },
                 [&](QuietStep& quiet) -> LineList {
                   if (role == LineRole::Main) return &quiet.lines;
                   return {};
                 },
                 [&](PatternStep& pattern) -> LineList {
                   if (role == LineRole::Main) return &pattern.pattern.levels;
                   return {};
                 },
                 [&](SetupHoldStep& setupHold) -> LineList {
                   if (role == LineRole::Data) return &setupHold.data;
                   return {};
                 },
                 [](OneOf<PulseStep, IntervalStep, EdgeCountStep, WaitStep, DecodedStep> auto&) -> LineList {
                   return {};
                 }},
      plain);
}

std::vector<LineSlot> countedIn(EdgeCountStep& count) {
  using Slots = std::vector<LineSlot>;
  return std::visit(Overloaded{[](BetweenEdges& between) -> Slots { return {slotOf(between.edge)}; },
                               [](WhileLevel& level) -> Slots { return {slotOf(level.level)}; },
                               [](OneOf<AfterPause, AfterStepBefore> auto&) -> Slots { return {}; }},
                    count.counted);
}

std::vector<LineSlot> singleOf(PlainStep& plain, LineRole role) {
  using Slots = std::vector<LineSlot>;
  const bool main = role == LineRole::Main;
  return std::visit(
      Overloaded{[&](PulseStep& pulse) { return main ? Slots{{&pulse.line, &pulse.level, nullptr}} : Slots{}; },
                 [&](IntervalStep& interval) { return main ? Slots{slotOf(interval.edge)} : Slots{}; },
                 [&](EdgeCountStep& count) {
                   if (main) return Slots{slotOf(count.edge)};
                   return role == LineRole::Counted ? countedIn(count) : Slots{};
                 },
                 [&](SetupHoldStep& setupHold) { return main ? Slots{slotOf(setupHold.clock)} : Slots{}; },
                 [](OneOf<EdgeStep, QuietStep, PatternStep, WaitStep, DecodedStep> auto&) { return Slots{}; }},
      plain);
}

std::vector<LineSlot> slotsOf(const LineList& list) {
  std::vector<LineSlot> slots;
  std::visit(
      [&](auto lines) {
        if constexpr (!std::is_same_v<decltype(lines), std::monostate>) {
          for (auto& item : *lines) slots.push_back(slotOf(item));
        }
      },
      list);
  return slots;
}

}

PlainStep* plainIn(Step& step, const std::optional<size_t>& part) {
  auto* any = std::get_if<AnyOfStep>(&step.kind);
  if (!part) return any == nullptr ? &std::get<PlainStep>(step.kind) : nullptr;
  return any != nullptr && *part < any->parts.size() ? &any->parts[*part] : nullptr;
}

PlainStep* plainIn(RowSpec& row, const StepPlace& place) {
  return place.step < row.steps.size() ? plainIn(row.steps[place.step], place.part) : nullptr;
}

Pattern* patternIn(PlainStep& plain) { return patternOf(plain); }
const Pattern* patternIn(const PlainStep& plain) { return patternOf(plain); }

Width* widthIn(PlainStep& plain) { return widthOf(plain); }
const Width* widthIn(const PlainStep& plain) { return widthOf(plain); }

LineList listIn(RowSpec& row, const StepPlace& place, LineRole role) {
  if (place.step >= row.steps.size()) return {};
  Step& step = row.steps[place.step];
  if (role == LineRole::While || role == LineRole::Without) {
    if (place.part) return {};
    if (role == LineRole::While) return &step.during;
    return &step.without;
  }
  PlainStep* plain = plainIn(step, place.part);
  return plain != nullptr ? listOf(*plain, role) : LineList{};
}

std::vector<LineSlot> slotsIn(RowSpec& row, const StepPlace& place, LineRole role) {
  std::vector<LineSlot> slots = slotsOf(listIn(row, place, role));
  if (!slots.empty()) return slots;
  PlainStep* plain = plainIn(row, place);
  if (plain == nullptr) return slots;
  if (role != LineRole::Decoder) return singleOf(*plain, role);
  const auto* decoded = std::get_if<DecodedStep>(plain);
  if (decoded == nullptr || decoded->decoder >= row.decoders.size()) return slots;
  for (DecoderLine& used : row.decoders[decoded->decoder].lines) slots.push_back(slotOf(used.line));
  return slots;
}

bool needsLineOf(RowSpec& row, const LinePlace& place) {
  if (place.role == LineRole::Data) return true;
  if (place.role != LineRole::Main) return false;
  PlainStep* plain = plainIn(row, place.step);
  const Pattern* pattern = plain != nullptr ? patternIn(*plain) : nullptr;
  return pattern == nullptr || !std::holds_alternative<PatternStep>(*plain) || !pattern->value;
}

TimeSlot timeIn(RowSpec& row, const StepPlace& place, TimeRole role) {
  if (place.step >= row.steps.size()) return {};
  if (role == TimeRole::Within || role == TimeRole::NotBefore) {
    if (place.part) return {};
    Step& step = row.steps[place.step];
    return {.optional = role == TimeRole::Within ? &step.atMost : &step.atLeast};
  }
  PlainStep* plain = plainIn(row, place);
  if (plain == nullptr) return {};
  if (role == TimeRole::WidthLow || role == TimeRole::WidthHigh) {
    Width* width = widthIn(*plain);
    if (width == nullptr) return {};
    if (role == TimeRole::WidthLow) return {.always = &width->low};
    const bool two = width->rule == WidthRule::Between || width->rule == WidthRule::Outside;
    return two ? TimeSlot{.always = &width->high} : TimeSlot{};
  }
  return std::visit(
      Overloaded{[&](EdgeStep& edge) -> TimeSlot {
                   if (role == TimeRole::AllWithin) return {.optional = &edge.allWithin};
                   if (role == TimeRole::Read) return {.read = &edge.readAtPicoseconds};
                   return {};
                 },
                 [&](SetupHoldStep& setupHold) -> TimeSlot {
                   if (role == TimeRole::Setup) return {.always = &setupHold.setup};
                   if (role == TimeRole::Hold) return {.always = &setupHold.hold};
                   return {};
                 },
                 [&](EdgeCountStep& count) -> TimeSlot {
                   auto* pause = std::get_if<AfterPause>(&count.counted);
                   if (role == TimeRole::Pause && pause != nullptr) return {.always = &pause->pause};
                   return {};
                 },
                 [&](OneOf<QuietStep, WaitStep> auto& lasting) -> TimeSlot {
                   if (role == TimeRole::Main) return {.always = &lasting.time};
                   return {};
                 },
                 [&](PatternStep& pattern) -> TimeSlot {
                   if (role == TimeRole::Main && pattern.rule == PatternRule::Lasts) return {.always = &pattern.time};
                   return {};
                 },
                 [](OneOf<PulseStep, IntervalStep, DecodedStep> auto&) -> TimeSlot { return {}; }},
      *plain);
}

void forEachLine(RowSpec& row, const std::function<void(LineId&)>& visit) {
  for (Step& step : row.steps) forEachLine(step, visit);
  for (RowDecoder& decoder : row.decoders) {
    for (DecoderLine& used : decoder.lines) visit(used.line);
  }
}

void forEachLine(Step& step, const std::function<void(LineId&)>& visit) {
  const auto visitAll = [&](PlainStep& plain) {
    for (const LineRole role : {LineRole::Main, LineRole::AtEdge, LineRole::Bus, LineRole::Data, LineRole::Counted}) {
      for (const LineSlot& slot : slotsOf(listOf(plain, role))) visit(*slot.line);
      for (const LineSlot& slot : singleOf(plain, role)) visit(*slot.line);
    }
  };
  if (auto* any = std::get_if<AnyOfStep>(&step.kind)) {
    for (PlainStep& part : any->parts) visitAll(part);
  } else {
    visitAll(std::get<PlainStep>(step.kind));
  }
  for (LineLevel& level : step.during) visit(level.line);
  for (LineEdge& edge : step.without) visit(edge.line);
}

std::optional<LineId> lineOn(RowSpec& row, const std::optional<Lane>& lane) {
  if (!lane) return kNoLine;
  if (lane->channel > kMostDeviceChannel) return std::nullopt;
  auto found = std::ranges::find(row.lines, lane->channel, &Line::deviceChannel);
  if (found == row.lines.end()) {
    if (row.lines.size() >= kMostLines) return std::nullopt;
    std::string name = lane->name.empty() ? std::format("D{}", lane->channel) : std::string(lane->name);
    while (std::ranges::find(row.lines, name, &Line::name) != row.lines.end()) {
      name = std::format("{} {}", name, lane->channel);
    }
    row.lines.push_back({std::move(name), lane->channel});
    found = row.lines.end() - 1;
  }
  return static_cast<LineId>(found - row.lines.begin());
}

}
