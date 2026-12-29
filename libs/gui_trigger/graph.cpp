/*
 * SPDX-License-Identifier: MIT
 */

#include "graph.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>
#include <variant>

#include "decoded_sentence.h"
#include "duration_text.h"
#include "item_text.h"
#include "message_text.h"
#include "numbers_as_text.h"
#include "trigger_places.h"
#include "trigger_sentence.h"
#include "value_choice.h"
#include "value_text.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::askedText;
using trigger_sentence::beginningWords;
using trigger_sentence::countText;
using trigger_sentence::decoderName;
using trigger_sentence::lineName;
using trigger_sentence::numberLimits;
using trigger_sentence::triggerSentence;
using trigger_sentence::valueChoice;
using trigger_sentence::valueText;

namespace {

constexpr std::string_view kMissing = "...";
constexpr size_t kNamesShown = 2;

class Words {
 public:
  Words(const RowSpec& row, const i18n::Translator& translator,
        std::span<const trigger_items::Vocabulary> vocabularies)
      : row_(row), translator_(translator), vocabularies_(vocabularies) {}

  GraphStep step(size_t index, const std::string& sentence) const {
    const Step& step = row_.steps[index];
    GraphStep made;
    fill(step, index, made);
    made.limits = limits(step);
    made.endings = endings(index);
    std::string said = sentence;
    while (!said.empty() && (said.back() == '.' || said.back() == ',')) said.pop_back();
    made.tip = trf("Step {0}: {1}", index + 1, said);
    if (!made.endings.empty()) made.backTip = backTip(index, made.endings);
    return made;
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  std::string name(LineId line) const { return lineName(row_, line); }

  static std::string time(Duration duration) {
    return duration.picoseconds == 0 ? std::string(kMissing) : trigger_file::durationText(duration);
  }

  void addName(std::vector<std::string>& names, LineId line) const {
    const std::string shown = name(line);
    if (!std::ranges::contains(names, shown)) names.push_back(shown);
  }

  void namesOf(const PlainStep& plain, std::vector<std::string>& names) const {
    std::visit([&](const auto& kind) { addNames(kind, names); }, plain);
  }

  void addNames(const EdgeStep& step, std::vector<std::string>& names) const {
    for (const LineEdge& edge : step.edges) addName(names, edge.line);
  }

  void addNames(const PulseStep& step, std::vector<std::string>& names) const { addName(names, step.line); }

  void addNames(const IntervalStep& step, std::vector<std::string>& names) const { addName(names, step.edge.line); }

  void addNames(const EdgeCountStep& step, std::vector<std::string>& names) const { addName(names, step.edge.line); }

  void addNames(const QuietStep& step, std::vector<std::string>& names) const {
    for (const LineId line : step.lines) addName(names, line);
  }

  void addNames(const PatternStep& step, std::vector<std::string>& names) const {
    for (const LineLevel& level : step.pattern.levels) addName(names, level.line);
    if (!step.pattern.value) return;
    for (const LineId line : step.pattern.value->lines) addName(names, line);
  }

  void addNames(const SetupHoldStep& step, std::vector<std::string>& names) const {
    for (const LineId line : step.data) addName(names, line);
    addName(names, step.clock.line);
  }

  void addNames(const WaitStep&, std::vector<std::string>&) const {}

  void addNames(const DecodedStep& step, std::vector<std::string>& names) const {
    const std::string row = step.items.row.empty() ? std::string(kMissing) : trigger_file::shownText(step.items.row);
    const std::string shown = std::format("{} {}", decoderName(row_, step.decoder, vocabularies_), row);
    if (!std::ranges::contains(names, shown)) names.push_back(shown);
  }

  void fill(const Step& step, size_t index, GraphStep& made) const {
    if (const auto* any = std::get_if<AnyOfStep>(&step.kind)) {
      for (const PlainStep& part : any->parts) namesOf(part, made.names);
      made.condition = {trf("any of {0}", any->parts.size())};
      return;
    }
    const PlainStep& plain = std::get<PlainStep>(step.kind);
    namesOf(plain, made.names);
    std::visit([&](const auto& kind) { made.condition = condition(kind, index); }, plain);
  }

  std::string moves(EdgeKind kind) const {
    if (kind == EdgeKind::Rising) return tr("rises");
    if (kind == EdgeKind::Falling) return tr("falls");
    return tr("changes");
  }

  std::string happens(LineId line, EdgeKind kind) const {
    if (kind == EdgeKind::Rising) return trf("{0} rises", name(line));
    if (kind == EdgeKind::Falling) return trf("{0} falls", name(line));
    return trf("{0} changes", name(line));
  }

  std::string levelNamed(const LineLevel& level) const {
    return level.level == Level::Low ? trf("{0} low", name(level.line)) : trf("{0} high", name(level.line));
  }

  std::string valueWords(const BusValue& value) const {
    const ValueChoice choice = valueChoice(value);
    const std::string first = valueText(choice.first);
    switch (choice.rule) {
      case ValueRule::Is:
        return trf("is {0}", first);
      case ValueRule::IsNot:
        return trf("is not {0}", first);
      case ValueRule::FromTo:
        return trf("{0} to {1}", first, valueText(choice.second));
      case ValueRule::NotFromTo:
        return trf("not {0} to {1}", first, valueText(choice.second));
      case ValueRule::Below:
        return trf("< {0}", first);
      case ValueRule::Above:
        return trf("> {0}", first);
    }
    return {};
  }

  std::string widthWords(const Width& width) const {
    switch (width.rule) {
      case WidthRule::Shorter:
        return trf("< {0}", time(width.low));
      case WidthRule::Longer:
        return trf("> {0}", time(width.low));
      case WidthRule::Between:
        return trf("{0} to {1}", time(width.low), time(width.high));
      case WidthRule::Outside:
        return trf("not {0} to {1}", time(width.low), time(width.high));
    }
    return {};
  }

  std::vector<std::string> condition(const EdgeStep& step, size_t) const {
    if (step.edges.empty()) return {std::string(kMissing)};
    const bool oneKind =
      std::ranges::all_of(step.edges, [&](const LineEdge& e) { return e.kind == step.edges[0].kind; });
    std::vector<std::string> made{oneKind ? moves(step.edges[0].kind) : std::string(tr("edge"))};
    if (step.allWithin && step.edges.size() > 1) {
      made.push_back(step.allWithin->picoseconds == 0 ? std::string(tr("same sample"))
                                                      : trf("within {0}", time(*step.allWithin)));
    } else if (!step.other.levels.empty()) {
      std::string levels = levelNamed(step.other.levels[0]);
      for (size_t i = 1; i < step.other.levels.size(); ++i) {
        levels = trf("{0}, {1}", levels, levelNamed(step.other.levels[i]));
      }
      made.push_back(trf("with {0}", levels));
    } else if (step.other.value) {
      made.push_back(valueWords(*step.other.value));
    } else if (step.readAtPicoseconds > 0) {
      made.push_back(trf("read {0} later", time({static_cast<uint64_t>(step.readAtPicoseconds)})));
    } else if (step.readAtPicoseconds < 0) {
      made.push_back(trf("read {0} earlier", time({0 - static_cast<uint64_t>(step.readAtPicoseconds)})));
    }
    return made;
  }

  std::vector<std::string> condition(const PulseStep& step, size_t) const {
    return {std::string(step.level == Level::Low ? tr("low pulse") : tr("high pulse")), widthWords(step.width)};
  }

  std::vector<std::string> condition(const IntervalStep& step, size_t) const {
    const char* edges = step.edge.kind == EdgeKind::Rising    ? tr("rising edges")
                        : step.edge.kind == EdgeKind::Falling ? tr("falling edges")
                                                              : tr("edges");
    return {edges, trf("{0} apart", widthWords(step.width))};
  }

  std::vector<std::string> condition(const QuietStep& step, size_t) const { return {tr("quiet"), time(step.time)}; }

  std::vector<std::string> condition(const PatternStep& step, size_t) const {
    std::string state;
    if (step.pattern.value && step.pattern.levels.empty()) {
      state = valueWords(*step.pattern.value);
    } else if (step.pattern.levels.size() == 1 && !step.pattern.value) {
      state = step.pattern.levels[0].level == Level::Low ? tr("low") : tr("high");
    } else {
      state = tr("pattern");
    }
    switch (step.rule) {
      case PatternRule::Is:
        return {state};
      case PatternRule::Entered:
        return {state, tr("begins")};
      case PatternRule::Left:
        return {state, tr("ends")};
      case PatternRule::Lasts:
        return {state, trf("for {0}", time(step.time))};
      case PatternRule::Lasted:
        return {state, trf("lasts {0}", widthWords(step.width))};
    }
    return {state};
  }

  std::string edgesNamed(EdgeKind kind) const {
    if (kind == EdgeKind::Rising) return tr("rising edges");
    if (kind == EdgeKind::Falling) return tr("falling edges");
    return tr("edges");
  }

  std::string numberOfEdges(EdgeKind kind, uint32_t number) const {
    const std::string shown = std::to_string(number);
    if (kind == EdgeKind::Rising) return translator_.formatN("{0} rising edge", "{0} rising edges", number, shown);
    if (kind == EdgeKind::Falling) return translator_.formatN("{0} falling edge", "{0} falling edges", number, shown);
    return translator_.formatN("{0} edge", "{0} edges", number, shown);
  }

  std::vector<std::string> condition(const EdgeCountStep& step, size_t index) const {
    if (step.rule != CountRule::Number) {
      std::string rule;
      if (step.rule == CountRule::Fewer) rule = trf("fewer than {0}", step.low);
      if (step.rule == CountRule::More) rule = trf("more than {0}", step.low);
      if (step.rule == CountRule::Between) rule = trf("{0} to {1}", step.low, step.high);
      if (step.rule == CountRule::Outside) rule = trf("not {0} to {1}", step.low, step.high);
      return {edgesNamed(step.edge.kind), rule};
    }
    std::vector<std::string> made{numberOfEdges(step.edge.kind, step.low)};
    if (const auto* pause = std::get_if<AfterPause>(&step.counted)) {
      made.push_back(trf("after {0} pause", time(pause->pause)));
    } else if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) {
      made.push_back(trf("between {0} edges", name(between->edge.line)));
    } else if (const auto* level = std::get_if<WhileLevel>(&step.counted)) {
      made.push_back(level->level.level == Level::Low ? trf("in {0} low pulse", name(level->level.line))
                                                      : trf("in {0} high pulse", name(level->level.line)));
    } else if (index == 0) {
      made.push_back(tr("after start"));
    }
    return made;
  }

  std::vector<std::string> condition(const SetupHoldStep& step, size_t) const {
    std::vector<std::string> made;
    if (step.setup.picoseconds != 0) made.push_back(trf("setup {0}", time(step.setup)));
    if (step.hold.picoseconds != 0) made.push_back(trf("hold {0}", time(step.hold)));
    if (made.size() < 2) made.push_back(happens(step.clock.line, step.clock.kind));
    return made;
  }

  std::vector<std::string> condition(const WaitStep& step, size_t) const { return {tr("wait"), time(step.time)}; }

  std::vector<std::string> condition(const DecodedStep& step, size_t) const {
    const trigger_items::AskedItems& asked = step.items;
    if (const auto* number = std::get_if<trigger_items::AskedNumber>(&asked.wanted)) {
      const uint32_t items = number->limits.items;
      return {translator_.formatN("{0} item as number", "{0} items as number", items, items),
              numberLimits(number->limits, translator_)};
    }
    const auto& items = std::get<std::vector<std::string>>(asked.wanted);
    const bool oneWord = std::ranges::none_of(items, [](const std::string& item) { return item.contains(' '); });
    std::vector<std::string> made{askedText(items, oneWord ? " " : ", ")};
    const std::string beginning = beginningWords(asked, translator_);
    if (!beginning.empty()) made.push_back(beginning);
    return made;
  }

  std::string limits(const Step& step) const {
    if (step.atLeast && step.atMost) return trf("{0} to {1}", time(*step.atLeast), time(*step.atMost));
    if (step.atMost) return trf("within {0}", time(*step.atMost));
    if (step.atLeast) return trf("not before {0}", time(*step.atLeast));
    return {};
  }

  std::optional<Level> leftAt(size_t index, LineId line) const {
    const auto* plain = std::get_if<PlainStep>(&row_.steps[index].kind);
    const auto* edge = plain != nullptr ? std::get_if<EdgeStep>(plain) : nullptr;
    if (edge == nullptr) return std::nullopt;
    if (edge->edges.size() == 1 && edge->edges[0].line == line && edge->edges[0].kind != EdgeKind::Either) {
      return edge->edges[0].kind == EdgeKind::Falling ? Level::Low : Level::High;
    }
    if (edge->readAtPicoseconds != 0) return std::nullopt;
    const auto level = std::ranges::find(edge->other.levels, line, &LineLevel::line);
    return level == edge->other.levels.end() ? std::nullopt : std::optional(level->level);
  }

  std::string lost(size_t index, const LineLevel& level) const {
    const bool low = level.level == Level::Low;
    if (index > 0 && leftAt(index - 1, level.line) == level.level) {
      return low ? trf("{0} rises", name(level.line)) : trf("{0} falls", name(level.line));
    }
    return low ? trf("{0} is high", name(level.line)) : trf("{0} is low", name(level.line));
  }

  std::vector<std::string> endings(size_t index) const {
    const Step& step = row_.steps[index];
    std::vector<std::string> made;
    if (index > 0 && step.atMost) made.push_back(trf("{0} passed", time(*step.atMost)));
    for (const LineLevel& level : step.during) made.push_back(lost(index, level));
    for (const LineEdge& edge : step.without) {
      made.push_back(edge.kind == EdgeKind::Either ? trf("edge on {0}", name(edge.line))
                                                   : happens(edge.line, edge.kind));
    }
    const auto* plain = std::get_if<PlainStep>(&step.kind);
    const auto* decoded = plain != nullptr ? std::get_if<DecodedStep>(plain) : nullptr;
    if (index > 0 && decoded != nullptr && decoded->items.number != 0 && decoded->items.every == 0) {
      made.push_back(tr("items differ"));
    }
    const auto* count = plain != nullptr ? std::get_if<EdgeCountStep>(plain) : nullptr;
    if (index > 0 && step.atLeast && count != nullptr && std::holds_alternative<AfterStepBefore>(count->counted)) {
      const std::string times = countText(count->rule, count->low, count->high, translator_);
      const std::string line = name(count->edge.line);
      const std::string said = count->edge.kind == EdgeKind::Rising    ? trf("{0} rises {1}", line, times)
                               : count->edge.kind == EdgeKind::Falling ? trf("{0} falls {1}", line, times)
                                                                       : trf("{0} changes {1}", line, times);
      made.push_back(trf("{0} before {1}", said, time(*step.atLeast)));
    }
    return made;
  }

  std::string backTip(size_t index, const std::vector<std::string>& reasons) const {
    std::string made = index == 0 ? trf("Step {0} begins anew when:", 1)
                                  : trf("Attempt that waits at step {0} ends when:", index + 1);
    for (const std::string& reason : reasons) made += std::format("\n{}", reason);
    if (index > 0) made += std::format("\n{}", trf("Step {0} has to be seen again.", index));
    return made;
  }

  const RowSpec& row_;
  const i18n::Translator& translator_;
  std::span<const trigger_items::Vocabulary> vocabularies_;
};

constexpr float kRadiusEm = 3.1f;
constexpr float kLineEm = 1.07f;
constexpr float kHalfTextEm = 0.4f;
constexpr float kRingPadEm = 0.2f;
constexpr float kBoxPadEm = 0.7f;
constexpr float kMostNodeTextEm = 11.0f;
constexpr float kMostLabelEm = 18.0f;
constexpr float kBadgeEm = 0.73f;
constexpr float kBadgeInset = 0.75f;
constexpr float kBranchEm = 0.95f;
constexpr float kLeastGapEm = 3.0f;
constexpr float kMostGapEm = 20.0f;
constexpr float kMarginEm = 0.6f;
constexpr float kLoopEm = 1.2f;
constexpr float kLeastBusEm = 2.0f;
constexpr float kCountEm = 1.4f;
constexpr float kFlagEm = 2.3f;
constexpr float kLastArrowEm = 2.0f;
constexpr float kLeastEntryEm = 3.0f;
constexpr size_t kReasonsShown = 2;

class Placer {
 public:
  Placer(const Graph& graph, const GraphMeasures& measures) : graph_(graph), measures_(measures) {}

  GraphLayout run() {
    if (graph_.steps.empty()) return {};
    const size_t count = graph_.steps.size();
    made_.badgeRadius = em(kBadgeEm);
    made_.nodes.resize(count);
    made_.into.resize(count);
    made_.back.resize(count);
    for (size_t i = 0; i < count; ++i) node(i);
    for (size_t i = 0; i < count; ++i) {
      limits_.push_back(graph_.steps[i].limits.empty() ? std::string()
                                                       : fit(graph_.steps[i].limits, em(kMostLabelEm)));
      reasons_.push_back(reasonsOf(i));
    }
    across();
    down();
    return made_;
  }

 private:
  float em(float times) const { return times * measures_.em; }
  float widthOf(const std::string& text) const { return text.empty() ? 0.0f : measures_.textWidth(text); }

  GraphText text(std::string words, float x, float y) const {
    const float width = widthOf(words);
    return {std::move(words), x, y, width};
  }

  std::string fit(const std::string& words, float most) const {
    if (widthOf(words) <= most) return words;
    std::string cut = words;
    while (!cut.empty()) {
      do {
        const auto last = static_cast<unsigned char>(cut.back());
        cut.pop_back();
        if ((last & 0xC0) != 0x80) break;
      } while (!cut.empty());
      if (widthOf(std::format("{}...", cut)) <= most) break;
    }
    return std::format("{}...", cut);
  }

  std::string namesLine(const std::vector<std::string>& names) const {
    std::string joined = graphNames(names);
    if (widthOf(joined) <= em(kMostNodeTextEm)) return joined;
    std::vector<std::string> cut = names;
    const size_t shown = (std::min)(cut.size(), kNamesShown);
    for (size_t i = 0; i < shown; ++i) cut[i] = fit(cut[i], em(kMostNodeTextEm) / static_cast<float>(shown) - em(1));
    return graphNames(cut);
  }

  void node(size_t index) {
    const GraphStep& step = graph_.steps[index];
    GraphNodePlace& place = made_.nodes[index];
    std::vector<std::string> lines;
    place.named = !step.names.empty();
    if (place.named) lines.push_back(namesLine(step.names));
    for (const std::string& line : step.condition) lines.push_back(fit(line, em(kMostNodeTextEm)));
    const float radius = em(kRadiusEm);
    float widest = 0.0f;
    bool round = true;
    for (size_t i = 0; i < lines.size(); ++i) {
      const float dy = (static_cast<float>(i) - static_cast<float>(lines.size() - 1) / 2) * em(kLineEm);
      place.words.push_back(text(lines[i], 0.0f, dy));
      const float half = place.words.back().width / 2;
      widest = (std::max)(widest, half);
      round = round && std::hypot(half, std::abs(dy) + em(kHalfTextEm)) <= radius - em(kRingPadEm);
    }
    place.round = round;
    place.halfHeight = radius;
    place.halfWidth = round ? radius : (std::max)(radius, widest + em(kBoxPadEm));
  }

  std::vector<std::string> reasonsOf(size_t index) const {
    const std::vector<std::string>& all = graph_.steps[index].endings;
    std::vector<std::string> shown;
    for (size_t i = 0; i < (std::min)(all.size(), kReasonsShown); ++i) {
      shown.push_back(fit(all[i], em(kMostLabelEm)));
    }
    if (all.size() > kReasonsShown) shown.push_back(std::format("+{}", all.size() - kReasonsShown));
    return shown;
  }

  float widestReason(size_t index) const {
    float widest = 0.0f;
    for (const std::string& reason : reasons_[index]) widest = (std::max)(widest, widthOf(reason));
    return widest;
  }

  float countWidth(size_t index) const {
    return index < measures_.counts.size() ? widthOf(measures_.counts[index]) : 0.0f;
  }

  float entryLength() const {
    if (limits_[0].empty()) return 0.0f;
    return (std::max)(em(kLeastEntryEm), widthOf(limits_[0]) + em(1.5f));
  }

  void across() {
    const size_t count = made_.nodes.size();
    std::vector<float> gaps(count, 0.0f);
    for (size_t i = 1; i < count; ++i) {
      const float nodes = made_.nodes[i - 1].halfWidth + made_.nodes[i].halfWidth;
      gaps[i] = em(kLeastGapEm);
      if (!limits_[i].empty()) gaps[i] = (std::max)(gaps[i], widthOf(limits_[i]) + em(2));
      if (!reasons_[i].empty()) {
        gaps[i] = (std::max)(gaps[i], widestReason(i) + em(1) - (nodes - 2 * em(kBranchEm)));
      }
      const float counted = (countWidth(i - 1) + countWidth(i)) / 2;
      if (counted > 0.0f) gaps[i] = (std::max)(gaps[i], counted + em(1) - nodes);
    }
    const GraphNodePlace& first = made_.nodes.front();
    float left = em(kMarginEm) + first.halfWidth;
    if (entryLength() > 0.0f) {
      left = em(kMarginEm) + widthOf(measures_.start) / 2 + entryLength() + first.halfWidth;
    }
    const float overFirst = (std::max)(widestReason(0), countWidth(0)) / 2;
    left = (std::max)(left, em(kMarginEm) + overFirst);
    const float flagWidth = widthOf(measures_.trigger) + em(1.5f);
    const auto totalOf = [&] {
      float x = left;
      for (size_t i = 1; i < count; ++i) x += made_.nodes[i - 1].halfWidth + gaps[i] + made_.nodes[i].halfWidth;
      const float flagged = x + made_.nodes.back().halfWidth + em(kLastArrowEm) + flagWidth;
      const float counted = x + countWidth(count - 1) / 2;
      const float looped = count == 1 ? left + overFirst : 0.0f;
      return (std::max)({flagged, counted, looped}) + em(kMarginEm);
    };
    float total = totalOf();
    if (total < measures_.width && count > 1) {
      spread(gaps, measures_.width - total);
      total = totalOf();
    }
    made_.width = (std::max)(total, measures_.width);
    float x = left + (made_.width - total) / 2;
    for (size_t i = 0; i < count; ++i) {
      if (i > 0) x += made_.nodes[i - 1].halfWidth + gaps[i] + made_.nodes[i].halfWidth;
      made_.nodes[i].x = x;
    }
  }

  void spread(std::vector<float>& gaps, float room) const {
    float low = 0.0f;
    float high = em(kMostGapEm);
    const auto takenBy = [&](float level) {
      float taken = 0.0f;
      for (size_t i = 1; i < gaps.size(); ++i) taken += (std::max)(0.0f, level - gaps[i]);
      return taken;
    };
    for (int halving = 0; halving < 30; ++halving) {
      const float level = (low + high) / 2;
      (takenBy(level) > room ? high : low) = level;
    }
    for (size_t i = 1; i < gaps.size(); ++i) gaps[i] = (std::max)(gaps[i], low);
  }

  float edgeAt(const GraphNodePlace& node, float offset, float direction) const {
    const float reach = node.round ? std::sqrt(node.halfHeight * node.halfHeight - offset * offset) : node.halfHeight;
    return node.y + direction * reach;
  }

  void down() {
    const size_t count = made_.nodes.size();
    const float radius = em(kRadiusEm);
    const float loopLabels = static_cast<float>(reasons_[0].size()) * em(kLineEm);
    const float above = reasons_[0].empty() ? 0.0f : loopLabels + em(0.5f) + em(kLoopEm);
    const float y = em(kMarginEm) + above + radius;
    for (GraphNodePlace& node : made_.nodes) {
      node.y = y;
      for (GraphText& word : node.words) {
        word.x = node.x;
        word.y += y;
      }
    }
    size_t most = 0;
    for (size_t i = 1; i < count; ++i) most = (std::max)(most, reasons_[i].size());
    const float bus = y + radius +
                      (most == 0 ? 0.0f
                                 : (std::max)(em(kLeastBusEm), static_cast<float>(most) * em(kLineEm) + em(0.9f)));
    arrows(bus);
    float bottom = bus;
    if (!measures_.counts.empty()) {
      for (size_t i = 0; i < count && i < measures_.counts.size(); ++i) {
        made_.counts.push_back(text(measures_.counts[i], made_.nodes[i].x, bus + em(kCountEm)));
      }
      bottom = bus + em(kCountEm) + em(0.5f);
    }
    made_.height = bottom + em(kMarginEm);
  }

  void arrows(float bus) {
    const size_t count = made_.nodes.size();
    const float y = made_.nodes.front().y;
    const float branch = em(kBranchEm);
    for (size_t i = 1; i < count; ++i) {
      const GraphNodePlace& from = made_.nodes[i - 1];
      const GraphNodePlace& to = made_.nodes[i];
      GraphArrowPlace arrow{{{from.x + from.halfWidth, y}, {to.x - to.halfWidth, y}}, {}};
      if (!limits_[i].empty()) {
        arrow.labels.push_back(text(limits_[i], (arrow.path[0].x + arrow.path[1].x) / 2, y - em(0.8f)));
      }
      made_.into[i] = std::move(arrow);
      if (reasons_[i].empty()) continue;
      GraphArrowPlace back{{{to.x - branch, edgeAt(to, branch, 1)}, {to.x - branch, bus}, {from.x + branch, bus},
                            {from.x + branch, edgeAt(from, branch, 1)}}, {}};
      const size_t lines = reasons_[i].size();
      for (size_t line = 0; line < lines; ++line) {
        const float up = em(0.85f) + static_cast<float>(lines - 1 - line) * em(kLineEm);
        back.labels.push_back(text(reasons_[i][line], (to.x + from.x) / 2, bus - up));
      }
      made_.back[i] = std::move(back);
    }
    const GraphNodePlace& first = made_.nodes.front();
    if (!reasons_[0].empty()) {
      const float top = first.y - first.halfHeight;
      const float loop = top - em(kLoopEm);
      GraphArrowPlace back{{{first.x + branch, edgeAt(first, branch, -1)}, {first.x + branch, loop},
                            {first.x - branch, loop}, {first.x - branch, edgeAt(first, branch, -1)}}, {}};
      const size_t lines = reasons_[0].size();
      for (size_t line = 0; line < lines; ++line) {
        const float up = em(0.6f) + static_cast<float>(lines - 1 - line) * em(kLineEm);
        back.labels.push_back(text(reasons_[0][line], first.x, loop - up));
      }
      made_.back[0] = std::move(back);
    }
    if (!limits_[0].empty()) {
      const float x = first.x - first.halfWidth - entryLength();
      made_.start = GraphPoint{x, y};
      made_.startText = text(measures_.start, x, y + em(1.1f));
      GraphArrowPlace arrow{{{x, y}, {first.x - first.halfWidth, y}}, {}};
      arrow.labels.push_back(text(limits_[0], (x + first.x - first.halfWidth) / 2, y - em(0.8f)));
      made_.into[0] = std::move(arrow);
    }
    const GraphNodePlace& last = made_.nodes.back();
    const float flagLeft = last.x + last.halfWidth + em(kLastArrowEm);
    made_.last.path = {{last.x + last.halfWidth, y}, {flagLeft, y}};
    made_.flag = {flagLeft, y - em(kFlagEm) / 2, flagLeft + widthOf(measures_.trigger) + em(1.5f), y + em(kFlagEm) / 2};
  }

  const Graph& graph_;
  const GraphMeasures& measures_;
  GraphLayout made_;
  std::vector<std::string> limits_;
  std::vector<std::vector<std::string>> reasons_;
};

}

Graph graphOf(const RowSpec& row, const i18n::Translator& translator,
              std::span<const trigger_items::Vocabulary> vocabularies) {
  const Words words(row, translator, vocabularies);
  const std::vector<std::string> sentence = triggerSentence(row, translator, vocabularies);
  Graph made;
  for (size_t i = 0; i < row.steps.size(); ++i) made.steps.push_back(words.step(i, sentence[i]));
  return made;
}

std::string graphWaitingText(std::optional<size_t> waitsAt, const i18n::Translator& translator) {
  return waitsAt ? translator.format("Waiting at step {0}", *waitsAt + 1) : std::string();
}

std::string graphNames(const std::vector<std::string>& names) {
  if (names.empty()) return {};
  std::string made = names[0];
  for (size_t i = 1; i < (std::min)(names.size(), kNamesShown); ++i) made = std::format("{}, {}", made, names[i]);
  if (names.size() > kNamesShown) made = std::format("{} +{}", made, names.size() - kNamesShown);
  return made;
}

GraphLayout graphLayout(const Graph& graph, const GraphMeasures& measures) { return Placer(graph, measures).run(); }

GraphPoint graphBadge(const GraphNodePlace& node) {
  const float boxed = node.x - node.halfWidth + 0.25f * node.halfHeight;
  const float x = node.round ? node.x - kBadgeInset * node.halfWidth : boxed;
  return {x, node.y - kBadgeInset * node.halfHeight};
}

}
