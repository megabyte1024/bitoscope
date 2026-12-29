/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_edit.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "edit_row.h"
#include "row_from_matches.h"
#include "step_access.h"
#include "value_choice.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::valueChoice;
using trigger_file::TriggerFile;

namespace {

constexpr Duration kFirstPulse{1'000'000};
constexpr Duration kFirstTime{1'000'000'000};
constexpr Duration kFirstSetup{10'000};
constexpr int64_t kFirstReadPicoseconds = 10'000;
constexpr uint32_t kFirstCount = 8;

Level levelOf(EdgeKind edge) { return edge == EdgeKind::Falling ? Level::Low : Level::High; }
EdgeKind edgeOf(Level level) { return level == Level::Low ? EdgeKind::Falling : EdgeKind::Rising; }

PlainStep firstPlain(StepKind kind, LineId line, bool firstStep) {
  switch (kind) {
    case StepKind::Edge:
    case StepKind::AnyOf:
      break;
    case StepKind::Pulse:
      return PulseStep{line, Level::Low, {WidthRule::Shorter, kFirstPulse, {}}};
    case StepKind::Interval:
      return IntervalStep{{line, EdgeKind::Rising}, {WidthRule::Longer, kFirstTime, {}}};
    case StepKind::Quiet:
      return QuietStep{{line}, kFirstTime};
    case StepKind::Pattern:
      return PatternStep{{{{line, Level::High}}, std::nullopt}, PatternRule::Entered, {}, {}};
    case StepKind::EdgeCount: {
      EdgeCountStep count;
      count.edge = {line, EdgeKind::Rising};
      if (firstStep) {
        count.counted = AfterPause{kFirstTime};
      } else {
        count.counted = AfterStepBefore{};
      }
      count.low = kFirstCount;
      return count;
    }
    case StepKind::SetupHold:
      return SetupHoldStep{{line, EdgeKind::Rising}, {kNoLine}, kFirstSetup, {}};
    case StepKind::Wait:
      return WaitStep{firstStep ? Duration{} : kFirstTime};
    case StepKind::Decoded:
      return DecodedStep{kNoDecoder, {}};
  }
  return EdgeStep{{{line, EdgeKind::Rising}}, std::nullopt, {}, 0};
}

std::variant<PlainStep, AnyOfStep> firstKind(StepKind kind, LineId line, bool firstStep) {
  if (kind != StepKind::AnyOf) return firstPlain(kind, line, firstStep);
  return AnyOfStep{{firstPlain(StepKind::Pulse, line, firstStep), firstPlain(StepKind::Quiet, line, firstStep)}};
}

struct Kept {
  struct Used {
    LineId line = kNoLine;
    std::optional<EdgeKind> edge;
  };
  std::vector<Used> lines;
  std::vector<LineLevel> levels;
  std::optional<BusValue> value;
  std::optional<Width> width;
  std::optional<Duration> time;
};

Kept keptOf(PlainStep& plain) {
  RowSpec one;
  one.steps.push_back(Step{plain, {}, {}, {}, {}});
  Kept kept;
  for (const LineSlot& slot : slotsIn(one, {0}, LineRole::Main)) {
    Kept::Used used{*slot.line, std::nullopt};
    if (slot.edge != nullptr) used.edge = *slot.edge;
    if (slot.level != nullptr) used.edge = edgeOf(*slot.level);
    kept.lines.push_back(used);
  }
  if (const auto* edge = std::get_if<EdgeStep>(&plain)) kept.levels = edge->other.levels;
  if (const Pattern* pattern = patternIn(plain)) kept.value = pattern->value;
  if (const Width* width = widthIn(plain)) kept.width = *width;
  if (const TimeSlot slot = timeIn(one, {0}, TimeRole::Main); slot.always != nullptr) kept.time = *slot.always;
  return kept;
}

bool uses(const std::vector<LineLevel>& levels, LineId line) {
  return std::ranges::find(levels, line, &LineLevel::line) != levels.end();
}

void takeOver(EdgeStep& step, const Kept& kept, StepKind from) {
  step.other = {kept.levels, kept.value};
  if (!kept.lines.empty()) step.edges.clear();
  for (const Kept::Used& used : kept.lines) {
    if (step.edges.empty() || from == StepKind::Quiet) {
      step.edges.push_back({used.line, used.edge.value_or(EdgeKind::Rising)});
    } else if (from == StepKind::Pattern) {
      step.other.levels.push_back({used.line, levelOf(*used.edge)});
    }
  }
}

void takeOver(PatternStep& step, const Kept& kept) {
  if (kept.lines.empty() && !kept.value) return;
  step.pattern = {{}, kept.value};
  for (const Kept::Used& used : kept.lines) {
    if (uses(step.pattern.levels, used.line)) continue;
    step.pattern.levels.push_back({used.line, levelOf(used.edge.value_or(EdgeKind::Rising))});
  }
  for (const LineLevel& level : kept.levels) {
    if (!uses(step.pattern.levels, level.line)) step.pattern.levels.push_back(level);
  }
}

void takeOver(QuietStep& step, const Kept& kept) {
  if (kept.time) step.time = *kept.time;
  if (!kept.lines.empty()) step.lines.clear();
  for (const Kept::Used& used : kept.lines) {
    if (std::ranges::find(step.lines, used.line) == step.lines.end()) step.lines.push_back(used.line);
  }
}

void takeOver(SetupHoldStep& step, const Kept& kept) {
  if (kept.lines.size() > 1) step.data.clear();
  for (size_t i = 1; i < kept.lines.size(); ++i) step.data.push_back(kept.lines[i].line);
}

void takeMainLine(PlainStep& plain, const Kept::Used& main) {
  RowSpec one;
  one.steps.push_back(Step{std::move(plain), {}, {}, {}, {}});
  for (const LineSlot& slot : slotsIn(one, {0}, LineRole::Main)) {
    *slot.line = main.line;
    if (slot.edge != nullptr && main.edge) *slot.edge = *main.edge;
    if (slot.level != nullptr && main.edge && *main.edge != EdgeKind::Either) *slot.level = levelOf(*main.edge);
  }
  plain = std::get<PlainStep>(std::move(one.steps[0].kind));
}

PlainStep converted(PlainStep& before, StepKind kind, bool firstStep) {
  const StepKind from = kindOf(before);
  if (from == kind) return before;
  const Kept kept = keptOf(before);
  PlainStep after = firstPlain(kind, kNoLine, firstStep);
  if (auto* edge = std::get_if<EdgeStep>(&after)) {
    takeOver(*edge, kept, from);
  } else if (auto* pattern = std::get_if<PatternStep>(&after)) {
    takeOver(*pattern, kept);
  } else if (auto* quiet = std::get_if<QuietStep>(&after)) {
    takeOver(*quiet, kept);
  } else if (auto* wait = std::get_if<WaitStep>(&after)) {
    if (kept.time && !firstStep) wait->time = *kept.time;
  } else {
    if (auto* setupHold = std::get_if<SetupHoldStep>(&after)) takeOver(*setupHold, kept);
    if (Width* width = widthIn(after); width != nullptr && kept.width) *width = *kept.width;
    if (!kept.lines.empty()) takeMainLine(after, kept.lines[0]);
  }
  return after;
}

LineEdge another(const std::vector<LineEdge>& items, LineId line, LineRole role) {
  const EdgeKind first = role == LineRole::Without ? EdgeKind::Either : EdgeKind::Rising;
  return {line, items.empty() ? first : items.back().kind};
}

LineLevel another(const std::vector<LineLevel>& items, LineId line, LineRole) {
  return {line, items.empty() ? Level::Low : items.back().level};
}

LineId another(const std::vector<LineId>&, LineId line, LineRole) { return line; }

LineId& idOf(LineId& line) { return line; }
LineId& idOf(LineEdge& edge) { return edge.line; }
LineId& idOf(LineLevel& level) { return level.line; }

template <typename Change>
bool withList(RowSpec& row, const StepPlace& place, LineRole role, Change change) {
  return std::visit(
      [&](auto list) {
        if constexpr (std::is_same_v<decltype(list), std::monostate>) {
          return false;
        } else {
          return change(*list);
        }
      },
      listIn(row, place, role));
}

template <typename Item>
bool holds(std::vector<Item>& items, LineId line) {
  return std::ranges::any_of(items, [&](Item& item) { return idOf(item) == line; });
}

template <typename Item>
bool moveItem(std::vector<Item>& items, size_t from, size_t to) {
  if (from >= items.size() || to >= items.size()) return false;
  const auto first = items.begin();
  const auto at = [&](size_t index) { return first + static_cast<std::ptrdiff_t>(index); };
  if (from < to) {
    std::rotate(at(from), at(from + 1), at(to + 1));
  } else {
    std::rotate(at(to), at(from), at(from + 1));
  }
  return true;
}

void needOneLevel(PlainStep& plain) {
  auto* step = std::get_if<PatternStep>(&plain);
  if (step != nullptr && step->pattern.levels.empty() && !step->pattern.value) {
    step->pattern.levels.push_back({kNoLine, Level::Low});
  }
}

template <typename Kind, typename Change>
bool withKind(TriggerFile& trigger, const StepPlace& place, Change change) {
  return editRow(trigger, [&](RowSpec& row) {
    PlainStep* plain = plainIn(row, place);
    Kind* kind = plain != nullptr ? std::get_if<Kind>(plain) : nullptr;
    if (kind == nullptr) return false;
    change(*kind);
    return true;
  });
}

}

bool addStep(TriggerFile& trigger, StepKind kind, std::optional<Lane> line) {
  return insertStep(trigger, trigger.row.steps.size(), kind, line);
}

bool insertStep(TriggerFile& trigger, size_t before, StepKind kind, std::optional<Lane> line) {
  return editRow(trigger, [&](RowSpec& row) {
    if (row.steps.size() >= kMaxSteps || before > row.steps.size()) return false;
    const auto id = lineOn(row, line);
    if (!id) return false;
    Step step;
    step.kind = firstKind(kind, *id, before == 0);
    row.steps.insert(row.steps.begin() + static_cast<std::ptrdiff_t>(before), std::move(step));
    return true;
  });
}

bool removeStep(TriggerFile& trigger, size_t step) {
  return editRow(trigger, [&](RowSpec& row) {
    if (step >= row.steps.size()) return false;
    row.steps.erase(row.steps.begin() + static_cast<std::ptrdiff_t>(step));
    return true;
  });
}

bool moveStep(TriggerFile& trigger, size_t from, size_t to) {
  return editRow(trigger, [&](RowSpec& row) { return moveItem(row.steps, from, to); });
}

bool setKind(TriggerFile& trigger, const StepPlace& place, StepKind kind) {
  return editRow(trigger, [&](RowSpec& row) {
    if (place.step >= row.steps.size()) return false;
    Step& step = row.steps[place.step];
    const bool firstStep = place.step == 0;
    if (PlainStep* plain = plainIn(row, place)) {
      if (kind != StepKind::AnyOf) {
        *plain = converted(*plain, kind, firstStep);
        return true;
      }
      if (place.part) return false;
      step.kind = AnyOfStep{{std::move(*plain)}};
      return true;
    }
    if (place.part || kind == StepKind::AnyOf) return false;
    auto& parts = std::get<AnyOfStep>(step.kind).parts;
    PlainStep only = parts.empty() ? firstPlain(kind, kNoLine, firstStep) : converted(parts[0], kind, firstStep);
    step.kind = std::move(only);
    return true;
  });
}

bool addPart(TriggerFile& trigger, size_t step, StepKind kind, std::optional<Lane> line) {
  return editRow(trigger, [&](RowSpec& row) {
    if (step >= row.steps.size() || kind == StepKind::AnyOf) return false;
    auto* any = std::get_if<AnyOfStep>(&row.steps[step].kind);
    const auto id = lineOn(row, line);
    if (any == nullptr || any->parts.size() >= kMostParts || !id) return false;
    any->parts.push_back(firstPlain(kind, *id, step == 0));
    return true;
  });
}

bool removePart(TriggerFile& trigger, size_t step, size_t part) {
  return editRow(trigger, [&](RowSpec& row) {
    if (plainIn(row, {step, part}) == nullptr) return false;
    auto& parts = std::get<AnyOfStep>(row.steps[step].kind).parts;
    parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(part));
    return true;
  });
}

bool addLine(TriggerFile& trigger, const StepPlace& place, LineRole role, std::optional<Lane> line) {
  return editRow(trigger, [&](RowSpec& row) {
    PlainStep* plain = plainIn(row, place);
    Pattern* pattern = role == LineRole::Bus && plain != nullptr ? patternIn(*plain) : nullptr;
    if (pattern != nullptr && !pattern->value) pattern->value.emplace();
    return withList(row, place, role, [&](auto& items) {
      const auto id = lineOn(row, line);
      if (!id || holds(items, *id)) return false;
      items.push_back(another(items, *id, role));
      return true;
    });
  });
}

bool removeLine(TriggerFile& trigger, const LinePlace& place) {
  return editRow(trigger, [&](RowSpec& row) {
    return withList(row, place.step, place.role, [&](auto& items) {
      if (place.index >= items.size()) return false;
      if (items.size() == 1 && needsLineOf(row, place)) {
        idOf(items[0]) = kNoLine;
        return true;
      }
      items.erase(items.begin() + static_cast<std::ptrdiff_t>(place.index));
      if (place.role == LineRole::Bus && items.empty()) {
        PlainStep* plain = plainIn(row, place.step);
        patternIn(*plain)->value.reset();
        needOneLevel(*plain);
      }
      return true;
    });
  });
}

bool moveLine(TriggerFile& trigger, const LinePlace& from, size_t to) {
  return editRow(trigger, [&](RowSpec& row) {
    return withList(row, from.step, from.role, [&](auto& items) { return moveItem(items, from.index, to); });
  });
}

bool setLine(TriggerFile& trigger, const LinePlace& place, const Lane& line) {
  return editRow(trigger, [&](RowSpec& row) {
    const std::vector<LineSlot> slots = slotsIn(row, place.step, place.role);
    const auto id = lineOn(row, line);
    if (place.index >= slots.size() || !id) return false;
    if (std::ranges::any_of(slots, [&](const LineSlot& slot) { return *slot.line == *id; })) return false;
    *slots[place.index].line = *id;
    return true;
  });
}

bool setLevel(TriggerFile& trigger, const LinePlace& place, Level level) {
  return editRow(trigger, [&](RowSpec& row) {
    const std::vector<LineSlot> slots = slotsIn(row, place.step, place.role);
    if (place.index >= slots.size() || slots[place.index].level == nullptr) return false;
    *slots[place.index].level = level;
    return true;
  });
}

bool setEdge(TriggerFile& trigger, const LinePlace& place, EdgeKind edge) {
  return editRow(trigger, [&](RowSpec& row) {
    const std::vector<LineSlot> slots = slotsIn(row, place.step, place.role);
    if (place.index >= slots.size() || slots[place.index].edge == nullptr) return false;
    *slots[place.index].edge = edge;
    return true;
  });
}

bool setTime(TriggerFile& trigger, const StepPlace& place, TimeRole role, std::optional<Duration> time) {
  return editRow(trigger, [&](RowSpec& row) {
    const TimeSlot slot = timeIn(row, place, role);
    if (slot.optional != nullptr) {
      *slot.optional = time;
      return true;
    }
    const bool mayBeZero = role == TimeRole::Setup || role == TimeRole::Hold || role == TimeRole::Read;
    if (!time && !mayBeZero) return false;
    const Duration wanted = time.value_or(Duration{});
    if (slot.read != nullptr) {
      if (wanted.picoseconds > static_cast<uint64_t>(INT64_MAX)) return false;
      const auto picoseconds = static_cast<int64_t>(wanted.picoseconds);
      *slot.read = *slot.read < 0 ? -picoseconds : picoseconds;
      return true;
    }
    if (slot.always == nullptr) return false;
    *slot.always = wanted;
    return true;
  });
}

bool setReadSide(TriggerFile& trigger, const StepPlace& place, ReadSide side) {
  const auto time = timeAt(trigger.row, place, TimeRole::Read);
  return withKind<EdgeStep>(trigger, place, [&](EdgeStep& step) {
    const uint64_t most = static_cast<uint64_t>(INT64_MAX);
    const int64_t before = static_cast<int64_t>((std::min)(time->picoseconds, most));
    const int64_t picoseconds = before == 0 ? kFirstReadPicoseconds : before;
    step.readAtPicoseconds = side == ReadSide::AtEdge ? 0 : side == ReadSide::AfterEdge ? picoseconds : -picoseconds;
  });
}

bool setWidthRule(TriggerFile& trigger, const StepPlace& place, WidthRule rule) {
  return editRow(trigger, [&](RowSpec& row) {
    PlainStep* plain = plainIn(row, place);
    Width* width = plain != nullptr ? widthIn(*plain) : nullptr;
    if (width == nullptr) return false;
    width->rule = rule;
    if (width->high <= width->low) {
      const uint64_t low = width->low.picoseconds;
      width->high.picoseconds = low <= UINT64_MAX / 2 ? low * 2 : low;
    }
    return true;
  });
}

bool setPatternRule(TriggerFile& trigger, const StepPlace& place, PatternRule rule) {
  return withKind<PatternStep>(trigger, place, [&](PatternStep& step) {
    step.rule = rule;
    if (rule == PatternRule::Lasts && step.time.picoseconds == 0) step.time = kFirstTime;
    if (rule == PatternRule::Lasted && step.width.low.picoseconds == 0) {
      step.width = {WidthRule::Shorter, kFirstPulse, {}};
    }
  });
}

bool setCountRule(TriggerFile& trigger, const StepPlace& place, CountRule rule) {
  return withKind<EdgeCountStep>(trigger, place, [&](EdgeCountStep& step) {
    step.rule = rule;
    step.high = (std::max)(step.low, step.high);
  });
}

bool setCount(TriggerFile& trigger, const StepPlace& place, uint32_t low, uint32_t high) {
  return withKind<EdgeCountStep>(trigger, place, [&](EdgeCountStep& step) {
    step.low = low;
    step.high = high;
  });
}

bool setCountedFrom(TriggerFile& trigger, const StepPlace& place, CountedFrom from) {
  return withKind<EdgeCountStep>(trigger, place, [&](EdgeCountStep& step) {
    LineEdge edge{kNoLine, EdgeKind::Falling};
    if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) edge = between->edge;
    if (const auto* level = std::get_if<WhileLevel>(&step.counted)) {
      edge = {level->level.line, edgeOf(level->level.level)};
    }
    switch (from) {
      case CountedFrom::Pause:
        if (!std::holds_alternative<AfterPause>(step.counted)) step.counted = AfterPause{kFirstTime};
        break;
      case CountedFrom::StepBefore:
        step.counted = AfterStepBefore{};
        break;
      case CountedFrom::EdgesOfLine:
        step.counted = BetweenEdges{edge};
        break;
      case CountedFrom::LevelOfLine:
        step.counted = WhileLevel{{edge.line, levelOf(edge.kind)}};
        break;
    }
  });
}

bool setValue(TriggerFile& trigger, const StepPlace& place, const ValueChoice& choice) {
  return editRow(trigger, [&](RowSpec& row) {
    PlainStep* plain = plainIn(row, place);
    Pattern* pattern = plain != nullptr ? patternIn(*plain) : nullptr;
    if (pattern == nullptr || !pattern->value) return false;
    BusValue& value = *pattern->value;
    const size_t width = value.lines.size();
    const uint32_t top = width >= 32 ? UINT32_MAX : (uint32_t{1} << width) - 1;
    const bool one = choice.rule == ValueRule::Is || choice.rule == ValueRule::IsNot;
    value.inverted = choice.rule == ValueRule::IsNot || choice.rule == ValueRule::NotFromTo;
    value.lowest = choice.first;
    value.highest = one ? choice.first : choice.second;
    if (choice.rule == ValueRule::Below) {
      if (choice.first == 0) return false;
      value.lowest = 0;
      value.highest = choice.first - 1;
    }
    if (choice.rule == ValueRule::Above) {
      if (choice.first == UINT32_MAX) return false;
      value.lowest = choice.first + 1;
      value.highest = (std::max)(top, value.lowest);
    }
    return true;
  });
}

bool setValueRule(TriggerFile& trigger, const StepPlace& place, ValueRule rule) {
  const PlainStep* plain = plainAt(trigger.row, place);
  PlainStep copy = plain != nullptr ? *plain : PlainStep{};
  const Pattern* pattern = patternIn(copy);
  if (pattern == nullptr || !pattern->value) return false;
  ValueChoice choice = valueChoice(*pattern->value);
  const bool range = choice.rule == ValueRule::FromTo || choice.rule == ValueRule::NotFromTo;
  if (!range) choice.second = choice.first;
  choice.rule = rule;
  return setValue(trigger, place, choice);
}

bool removeValue(TriggerFile& trigger, const StepPlace& place) {
  return editRow(trigger, [&](RowSpec& row) {
    PlainStep* plain = plainIn(row, place);
    Pattern* pattern = plain != nullptr ? patternIn(*plain) : nullptr;
    if (pattern == nullptr || !pattern->value) return false;
    pattern->value.reset();
    needOneLevel(*plain);
    return true;
  });
}

bool setLineChannel(TriggerFile& trigger, LineId line, uint32_t channel) {
  return editRow(trigger, [&](RowSpec& row) {
    if (line >= row.lines.size() || channel > kMostDeviceChannel) return false;
    row.lines[line].deviceChannel = channel;
    return true;
  });
}

bool followLanes(TriggerFile& trigger, std::span<const std::string> laneNames) {
  return editRow(trigger, [&](RowSpec& row) {
    std::vector<LineId> newIds(row.lines.size(), kNoLine);
    forEachLine(row, [&](LineId& line) {
      if (line < newIds.size()) newIds[line] = 0;
    });
    std::vector<trigger::ChannelMatch> used;
    for (size_t i = 0; i < newIds.size(); ++i) {
      if (newIds[i] == kNoLine) continue;
      newIds[i] = static_cast<LineId>(used.size());
      used.push_back({row.lines[i].deviceChannel, trigger::MatchType::kEdge});
    }
    row.lines = trigger::rowFromMatches(used, laneNames).lines;
    forEachLine(row, [&](LineId& line) {
      if (line < newIds.size()) line = newIds[line];
    });
    return true;
  });
}

}
