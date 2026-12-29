/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_sentence.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "decoded_sentence.h"
#include "display_text.h"
#include "duration_text.h"
#include "message_text.h"
#include "numbers_as_text.h"
#include "unfinished_step.h"
#include "value_choice.h"
#include "value_text.h"
#include "magnitude.h"

namespace bitoscope::trigger_sentence {

using namespace trigger_row;
using display_text::withThousands;

namespace {

constexpr std::string_view kMissing = "...";
constexpr size_t kFewestInRange = 3;

struct NumberedName {
  std::string_view stem;
  uint32_t number = 0;
};

std::optional<NumberedName> numberedName(std::string_view name) {
  const size_t last = name.find_last_not_of("0123456789");
  const size_t digits = last == std::string_view::npos ? 0 : last + 1;
  NumberedName found{name.substr(0, digits), 0};
  const auto read = std::from_chars(name.data() + digits, name.data() + name.size(), found.number);
  if (digits == name.size() || read.ec != std::errc{}) return std::nullopt;
  if (name[digits] == '0' && digits + 1 != name.size()) return std::nullopt;
  return found;
}

bool countsOn(const std::vector<std::string>& names) {
  if (names.size() < kFewestInRange) return false;
  const auto first = numberedName(names[0]);
  const auto second = numberedName(names[1]);
  if (!first || !second) return false;
  const int64_t step = int64_t{second->number} - first->number;
  if (step != 1 && step != -1) return false;
  for (size_t i = 0; i < names.size(); ++i) {
    const auto name = numberedName(names[i]);
    if (!name || name->stem != first->stem) return false;
    if (name->number != first->number + step * static_cast<int64_t>(i)) return false;
  }
  return true;
}

class Words {
 public:
  Words(const RowSpec& row, const i18n::Translator& translator,
        std::span<const trigger_items::Vocabulary> vocabularies = {})
      : row_(row), translator_(translator), vocabularies_(vocabularies) {}

  std::string line(size_t index) const {
    const Step& step = row_.steps[index];
    std::string text = withLimits(step, index == 0);
    if (const auto problem = unfinishedText(row_, index)) text = std::format("{} ({})", text, *problem);
    const bool last = index + 1 == row_.steps.size();
    if (index == 0) return last ? trf("{0}.", text) : trf("{0},", text);
    return last ? trf("then {0}.", text) : trf("then {0},", text);
  }

  std::string summary(size_t index) const { return measured(row_.steps[index], index == 0).text; }

  std::string busName(const std::vector<LineId>& lines) const {
    const std::vector<std::string> names = namesOf(lines);
    return countsOn(names) ? trf("{0} to {1}", names.front(), names.back()) : commas(names);
  }

 private:
  struct Clause {
    std::string text;
    bool closesWithComma = false;
  };

  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  template <typename... Args>
  std::string trfn(const char* one, const char* many, uint64_t n, const Args&... args) const {
    return translator_.formatN(one, many, static_cast<unsigned long>(n), args...);
  }

  std::string name(LineId id) const { return lineName(row_, id); }

  static std::string time(Duration duration) {
    return duration.picoseconds == 0 ? std::string(kMissing) : trigger_file::durationText(duration);
  }

  std::string commas(const std::vector<std::string>& items) const {
    if (items.empty()) return std::string(kMissing);
    std::string text = items[0];
    for (size_t i = 1; i < items.size(); ++i) text = trf("{0}, {1}", text, items[i]);
    return text;
  }

  std::string all(const std::vector<std::string>& items) const {
    if (items.size() < 2) return commas(items);
    return trf("{0} and {1}", commas({items.begin(), items.end() - 1}), items.back());
  }

  std::string any(const std::vector<std::string>& items) const {
    if (items.size() < 2) return commas(items);
    return trf("{0} or {1}", commas({items.begin(), items.end() - 1}), items.back());
  }

  std::vector<std::string> namesOf(const std::vector<LineId>& lines) const {
    std::vector<std::string> names;
    for (const LineId line : lines) names.push_back(name(line));
    return names;
  }

  std::string allNames(const std::vector<LineId>& lines) const {
    const std::vector<std::string> names = namesOf(lines);
    return countsOn(names) ? trf("{0} to {1}", names.front(), names.back()) : all(names);
  }

  std::string happens(const std::string& lines, EdgeKind kind) const {
    if (kind == EdgeKind::Rising) return trf("{0} rises", lines);
    if (kind == EdgeKind::Falling) return trf("{0} falls", lines);
    return trf("{0} changes", lines);
  }

  std::string happenTogether(const std::string& lines, EdgeKind kind) const {
    if (kind == EdgeKind::Rising) return trf("{0} rise", lines);
    if (kind == EdgeKind::Falling) return trf("{0} fall", lines);
    return trf("{0} change", lines);
  }

  std::string edges(const EdgeStep& step) const {
    const std::vector<LineEdge>& edges = step.edges;
    if (edges.empty()) return happens(std::string(kMissing), EdgeKind::Rising);
    const bool oneKind = std::ranges::all_of(edges, [&](const LineEdge& e) { return e.kind == edges[0].kind; });
    std::vector<std::string> parts;
    for (const LineEdge& edge : edges) parts.push_back(oneKind ? name(edge.line) : happens(name(edge.line), edge.kind));
    if (!step.allWithin || edges.size() == 1) return oneKind ? happens(any(parts), edges[0].kind) : any(parts);
    const std::string together = oneKind ? happenTogether(all(parts), edges[0].kind) : all(parts);
    if (step.allWithin->picoseconds == 0) return trf("{0} on same sample", together);
    return trf("{0} at most {1} apart", together, time(*step.allWithin));
  }

  std::string valueHolds(const BusValue& value) const {
    const std::string bus = busName(value.lines);
    const ValueChoice choice = valueChoice(value);
    const std::string first = valueText(choice.first);
    switch (choice.rule) {
      case ValueRule::Is:
        return trf("{0} is {1}", bus, first);
      case ValueRule::IsNot:
        return trf("{0} is not {1}", bus, first);
      case ValueRule::FromTo:
        return trf("{0} is {1} to {2}", bus, first, valueText(choice.second));
      case ValueRule::NotFromTo:
        return trf("{0} is not {1} to {2}", bus, first, valueText(choice.second));
      case ValueRule::Below:
        return trf("{0} is below {1}", bus, first);
      case ValueRule::Above:
        return trf("{0} is above {1}", bus, first);
    }
    return {};
  }

  std::string valueNamed(const BusValue& value) const {
    const std::string bus = busName(value.lines);
    const ValueChoice choice = valueChoice(value);
    const std::string first = valueText(choice.first);
    switch (choice.rule) {
      case ValueRule::Is:
        return trf("{0} at {1}", bus, first);
      case ValueRule::IsNot:
        return trf("{0} not at {1}", bus, first);
      case ValueRule::FromTo:
        return trf("{0} from {1} to {2}", bus, first, valueText(choice.second));
      case ValueRule::NotFromTo:
        return trf("{0} not from {1} to {2}", bus, first, valueText(choice.second));
      case ValueRule::Below:
        return trf("{0} below {1}", bus, first);
      case ValueRule::Above:
        return trf("{0} above {1}", bus, first);
    }
    return {};
  }

  std::string patternHolds(const Pattern& pattern) const {
    std::vector<std::string> parts;
    for (const LineLevel& level : pattern.levels) {
      parts.push_back(level.level == Level::Low ? trf("{0} is low", name(level.line))
                                                : trf("{0} is high", name(level.line)));
    }
    if (pattern.value) parts.push_back(valueHolds(*pattern.value));
    return all(parts);
  }

  std::string patternNamed(const Pattern& pattern) const {
    std::vector<std::string> parts;
    for (const LineLevel& level : pattern.levels) {
      parts.push_back(level.level == Level::Low ? trf("{0} low", name(level.line)) : trf("{0} high", name(level.line)));
    }
    if (pattern.value) parts.push_back(valueNamed(*pattern.value));
    return all(parts);
  }

  std::string widthText(const Width& width) const {
    const std::string low = time(width.low);
    switch (width.rule) {
      case WidthRule::Shorter:
        return trf("less than {0}", low);
      case WidthRule::Longer:
        return trf("more than {0}", low);
      case WidthRule::Between:
        return trf("{0} to {1}", low, time(width.high));
      case WidthRule::Outside:
        return trf("less than {0} or more than {1}", low, time(width.high));
    }
    return {};
  }

  std::string noEdge(size_t lines, const std::string& names, const std::string& time) const {
    return trfn("{0} has no edge for {1}", "{0} have no edge for {1}", lines, names, time);
  }

  std::string clause(const EdgeStep& step, bool) const {
    std::string text = edges(step);
    if (!step.other.levels.empty() || step.other.value) text = trf("{0} with {1}", text, patternNamed(step.other));
    return text;
  }

  std::string clause(const PulseStep& step, bool) const {
    const std::string line = name(step.line);
    const std::string width = widthText(step.width);
    return step.level == Level::Low ? trf("{0} is low for {1}", line, width) : trf("{0} is high for {1}", line, width);
  }

  std::string clause(const IntervalStep& step, bool) const {
    const std::string line = name(step.edge.line);
    const std::string width = widthText(step.width);
    if (step.width.rule == WidthRule::Longer) {
      if (step.edge.kind == EdgeKind::Rising) return trf("{0} has no rising edge for {1}", line, width);
      if (step.edge.kind == EdgeKind::Falling) return trf("{0} has no falling edge for {1}", line, width);
      return noEdge(1, line, width);
    }
    if (step.edge.kind == EdgeKind::Rising) return trf("rising edges of {0} are {1} apart", line, width);
    if (step.edge.kind == EdgeKind::Falling) return trf("falling edges of {0} are {1} apart", line, width);
    return trf("edges of {0} are {1} apart", line, width);
  }

  std::string clause(const QuietStep& step, bool) const {
    return noEdge((std::max)(step.lines.size(), size_t{1}), allNames(step.lines), time(step.time));
  }

  std::string clause(const PatternStep& step, bool) const {
    if (step.pattern.levels.empty() && !step.pattern.value) return std::string(kMissing);
    switch (step.rule) {
      case PatternRule::Is:
        return patternHolds(step.pattern);
      case PatternRule::Entered:
        return trf("pattern {0} begins", patternNamed(step.pattern));
      case PatternRule::Left:
        return trf("pattern {0} ends", patternNamed(step.pattern));
      case PatternRule::Lasts:
        return trf("{0} for {1}", patternHolds(step.pattern), time(step.time));
      case PatternRule::Lasted:
        return trf("pattern {0} lasts {1}", patternNamed(step.pattern), widthText(step.width));
    }
    return {};
  }

  std::string clause(const EdgeCountStep& step, bool firstStep) const {
    const std::string line = name(step.edge.line);
    const std::string count = countText(step.rule, step.low, step.high, translator_);
    const std::string text = step.edge.kind == EdgeKind::Rising    ? trf("{0} rises {1}", line, count)
                             : step.edge.kind == EdgeKind::Falling ? trf("{0} falls {1}", line, count)
                                                                   : trf("{0} changes {1}", line, count);
    if (const auto* pause = std::get_if<AfterPause>(&step.counted)) {
      return trf("{0} after pause of {1}", text, time(pause->pause));
    }
    if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) {
      const std::string other = name(between->edge.line);
      if (between->edge.kind == EdgeKind::Rising) return trf("{0} between two rising edges of {1}", text, other);
      if (between->edge.kind == EdgeKind::Falling) return trf("{0} between two falling edges of {1}", text, other);
      return trf("{0} between two edges of {1}", text, other);
    }
    if (const auto* level = std::get_if<WhileLevel>(&step.counted)) {
      const std::string other = name(level->level.line);
      return level->level.level == Level::Low ? trf("{0} in one low pulse of {1}", text, other)
                                              : trf("{0} in one high pulse of {1}", text, other);
    }
    return firstStep ? trf("{0} after start", text) : text;
  }

  std::string clause(const SetupHoldStep& step, bool) const {
    const std::string data = allNames(step.data);
    const std::string clock = happens(name(step.clock.line), step.clock.kind);
    const size_t count = (std::max)(step.data.size(), size_t{1});
    if (step.hold.picoseconds == 0) {
      return trfn("{0} changes less than {1} before {2}", "{0} change less than {1} before {2}", count, data,
                  time(step.setup), clock);
    }
    if (step.setup.picoseconds == 0) {
      return trfn("{0} changes less than {1} after {2}", "{0} change less than {1} after {2}", count, data,
                  time(step.hold), clock);
    }
    return trfn("{0} changes less than {1} before or {2} after {3}",
                "{0} change less than {1} before or {2} after {3}", count, data, time(step.setup), time(step.hold),
                clock);
  }

  std::string clause(const WaitStep& step, bool) const { return trf("wait of {0} is over", time(step.time)); }

  std::string clause(const DecodedStep& step, bool) const {
    const std::string decoder = decoderName(row_, step.decoder, vocabularies_);
    if (step.decoder < vocabularies_.size()) {
      const trigger_items::Vocabulary& vocabulary = vocabularies_[step.decoder];
      if (const auto rule = trigger_items::ruleOf(step.items, vocabulary)) {
        return decodedWords(decoder, *rule, vocabulary, translator_);
      }
    }
    return decodedWords(decoder, step.items, translator_);
  }

  Clause measured(const PlainStep& plain, bool firstStep) const {
    std::string text = std::visit([&](const auto& kind) { return clause(kind, firstStep); }, plain);
    const auto* edge = std::get_if<EdgeStep>(&plain);
    if (edge == nullptr || edge->readAtPicoseconds == 0) return {std::move(text), false};
    const std::string distance = time({display_text::magnitudeOf(edge->readAtPicoseconds)});
    text = edge->readAtPicoseconds > 0 ? trf("{0}, read {1} after edge", text, distance)
                                       : trf("{0}, read {1} before edge", text, distance);
    return {std::move(text), true};
  }

  Clause measured(const Step& step, bool firstStep) const {
    if (const auto* plain = std::get_if<PlainStep>(&step.kind)) return measured(*plain, firstStep);
    const auto& parts = std::get<AnyOfStep>(step.kind).parts;
    if (parts.empty()) return {std::string(kMissing), false};
    Clause whole = measured(parts[0], firstStep);
    if (parts.size() == 1) return whole;
    whole = {trf("either {0}", whole.text), true};
    for (size_t i = 1; i < parts.size(); ++i) {
      whole.text = trf("{0}, or {1}", whole.text, measured(parts[i], firstStep).text);
    }
    return whole;
  }

  std::string withLimits(const Step& step, bool firstStep) const {
    const bool limited = step.atLeast || step.atMost || !step.during.empty() || !step.without.empty();
    const Clause clause = measured(step, firstStep);
    std::string text = clause.closesWithComma && limited ? trf("{0},", clause.text) : clause.text;
    if (step.atLeast && step.atMost) {
      const std::string least = time(*step.atLeast);
      const std::string most = time(*step.atMost);
      text = firstStep ? trf("{0} {1} to {2} after start", text, least, most)
                       : trf("{0} after {1} to {2}", text, least, most);
    } else if (step.atLeast) {
      text = firstStep ? trf("{0} at least {1} after start", text, time(*step.atLeast))
                       : trf("{0} after at least {1}", text, time(*step.atLeast));
    } else if (step.atMost) {
      text = firstStep ? trf("{0} within {1} after start", text, time(*step.atMost))
                       : trf("{0} within {1}", text, time(*step.atMost));
    }
    std::vector<std::string> levels;
    for (const LineLevel& level : step.during) {
      levels.push_back(level.level == Level::Low ? trf("{0} stays low", name(level.line))
                                                 : trf("{0} stays high", name(level.line)));
    }
    if (!levels.empty()) text = trf("{0} while {1}", text, all(levels));
    std::vector<std::string> edges;
    for (const LineEdge& edge : step.without) {
      const std::string line = name(edge.line);
      edges.push_back(edge.kind == EdgeKind::Rising    ? trf("rising edge of {0}", line)
                      : edge.kind == EdgeKind::Falling ? trf("falling edge of {0}", line)
                                                       : trf("edge of {0}", line));
    }
    if (edges.empty()) return text;
    return levels.empty() ? trf("{0} without {1}", text, any(edges)) : trf("{0} and without {1}", text, any(edges));
  }

  const RowSpec& row_;
  const i18n::Translator& translator_;
  std::span<const trigger_items::Vocabulary> vocabularies_;
};

}

std::vector<std::string> triggerSentence(const RowSpec& row, const i18n::Translator& translator,
                                         std::span<const trigger_items::Vocabulary> vocabularies) {
  const Words words(row, translator, vocabularies);
  std::vector<std::string> lines;
  for (size_t i = 0; i < row.steps.size(); ++i) lines.push_back(words.line(i));
  return lines;
}

std::string stepSummary(const RowSpec& row, size_t step, const i18n::Translator& translator,
                        std::span<const trigger_items::Vocabulary> vocabularies) {
  return step < row.steps.size() ? Words(row, translator, vocabularies).summary(step) : std::string();
}

std::string decoderName(const RowSpec& row, DecoderId decoder,
                        std::span<const trigger_items::Vocabulary> vocabularies) {
  if (decoder >= row.decoders.size()) return std::string(kMissing);
  const RowDecoder& named = row.decoders[decoder];
  const bool described = decoder < vocabularies.size() && !vocabularies[decoder].decoder.empty();
  std::string shown = described ? vocabularies[decoder].decoder
                                : display_text::displayName(trigger_file::shownText(named.decoder));
  if (std::ranges::count(row.decoders, named.decoder, &RowDecoder::decoder) < 2) return shown;
  return std::format("{} ({})", shown, trigger_file::shownText(named.name));
}

std::string lineName(const RowSpec& row, LineId line) {
  if (line >= row.lines.size()) return std::string(kMissing);
  const Line& shown = row.lines[line];
  return shown.name.empty() ? std::format("D{}", shown.deviceChannel) : trigger_file::shownText(shown.name);
}

std::string busName(const RowSpec& row, const std::vector<LineId>& lines, const i18n::Translator& translator) {
  return Words(row, translator).busName(lines);
}

std::string countText(CountRule rule, uint32_t lowest, uint32_t highest, const i18n::Translator& translator) {
  const auto trfn = [&](const char* one, const char* many, uint32_t n, const auto&... args) {
    return translator.formatN(one, many, n, args...);
  };
  const std::string low = withThousands(lowest);
  const std::string high = withThousands(highest);
  switch (rule) {
    case CountRule::Number:
      return trfn("{0} time", "{0} times", lowest, low);
    case CountRule::Fewer:
      return trfn("fewer than {0} time", "fewer than {0} times", lowest, low);
    case CountRule::More:
      return trfn("more than {0} time", "more than {0} times", lowest, low);
    case CountRule::Between:
      if (lowest == highest) return trfn("exactly {0} time", "exactly {0} times", lowest, low);
      return trfn("{0} to {1} time", "{0} to {1} times", highest, low, high);
    case CountRule::Outside:
      if (lowest == highest) return trfn("other than {0} time", "other than {0} times", lowest, low);
      return trfn("fewer than {0} or more than {1} time", "fewer than {0} or more than {1} times", highest, low, high);
  }
  return {};
}

std::string withUnitsKept(std::string_view text) {
  constexpr std::string_view kDigits = "0123456789";
  constexpr std::string_view kLetters = "abcdefghijklmnopqrstuvwxyz";
  constexpr std::string_view kSpaceThatHolds = "\xC2\xA0";
  std::string kept;
  for (size_t i = 0; i < text.size(); ++i) {
    const bool afterNumber = text[i] == ' ' && i > 0 && kDigits.contains(text[i - 1]);
    const std::string_view word = text.substr(i + 1, text.find_first_not_of(kLetters, i + 1) - i - 1);
    if (afterNumber && std::ranges::contains(trigger_file::kTimeUnits, word, &trigger_file::TimeUnit::name)) {
      kept += kSpaceThatHolds;
    } else {
      kept += text[i];
    }
  }
  return kept;
}

}
