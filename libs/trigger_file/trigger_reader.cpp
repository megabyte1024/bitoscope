/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_reader.h"

#include <algorithm>
#include <format>
#include <limits>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "duration_text.h"
#include "format_keys.h"
#include "item_text.h"
#include "json_text.h"
#include "message_text.h"
#include "numbers_as_text.h"
#include "typed_numbers.h"

namespace bitoscope::trigger_file {

namespace {

using Json = nlohmann::ordered_json;
using namespace trigger_row;
namespace key = format::key;
using display_text::withThousands;

constexpr uint32_t kMostNumber = (std::numeric_limits<uint32_t>::max)();

using Names = std::vector<std::string_view>;

std::string nameOf(std::string_view name) { return std::string(name); }

bool has(const Json& object, std::string_view name) { return object.contains(nameOf(name)); }

const Json& at(const Json& object, std::string_view name) { return object[nameOf(name)]; }

const format::Key* keyIn(std::span<const format::KeyGroup> groups, std::string_view name) {
  for (const format::KeyGroup& group : groups) {
    const auto found = std::ranges::find(group.keys, name, &format::Key::name);
    if (found != group.keys.end()) return &*found;
  }
  return nullptr;
}

void addNames(std::span<const format::KeyGroup> groups, Names& names) {
  for (const format::KeyGroup& group : groups) {
    for (const format::Key& key : group.keys) names.push_back(key.name);
  }
}

std::string joined(const Names& names) {
  std::string text;
  for (const std::string_view name : names) text += std::format("{}{}", text.empty() ? "" : ", ", shownText(name));
  return text;
}

size_t editDistance(std::string_view one, std::string_view other) {
  std::vector<size_t> row(other.size() + 1);
  std::iota(row.begin(), row.end(), size_t{0});
  for (size_t i = 1; i <= one.size(); ++i) {
    size_t diagonal = row[0];
    row[0] = i;
    for (size_t j = 1; j <= other.size(); ++j) {
      const size_t above = row[j];
      row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (one[i - 1] == other[j - 1] ? 0 : 1)});
      diagonal = above;
    }
  }
  return row.back();
}

std::optional<std::string_view> meant(std::string_view typed, const Names& names) {
  constexpr size_t kShortestBeginning = 3;
  constexpr size_t kMostDistance = 3;
  constexpr size_t kLongestCompared = 64;
  if (typed.size() > kLongestCompared) return std::nullopt;
  std::optional<std::string_view> best;
  if (typed.size() >= kShortestBeginning) {
    for (const std::string_view name : names) {
      if (name.starts_with(typed) && (!best || name.size() < best->size())) best = name;
    }
    if (best) return best;
  }
  size_t bestDistance = std::min(kMostDistance, typed.size() / 2) + 1;
  for (const std::string_view name : names) {
    if (name.size() > kLongestCompared) continue;
    const size_t distance = editDistance(typed, name);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = name;
    }
  }
  return best;
}

std::string unknownName(std::string_view typed, std::string_view title, const Names& names) {
  if (const auto near = meant(typed, names)) {
    return std::format("'{}' is not known; meant '{}'?", shownText(typed), *near);
  }
  return std::format("'{}' is not known; {} takes {}", shownText(typed), title, joined(names));
}

class Reader {
 public:
  explicit Reader(Reading reading) : draft_(reading == Reading::Draft) {}

  std::expected<TriggerFile, FileProblem> trigger(const Json& root) {
    TriggerFile file;
    head(root, file);
    if (!failed()) steps(at(root, key::kSteps), file.row);
    if (failed()) return std::unexpected(FileProblem{step_, refusal_});
    if (auto checked = draft_ ? checkSizes(file.row) : check(file.row); !checked) {
      return std::unexpected(FileProblem{checked.error().step, std::move(checked.error().text)});
    }
    return file;
  }

 private:
  bool failed() const { return !refusal_.empty(); }

  void refuse(std::string_view text) {
    if (!failed()) refusal_ = std::format("{}{}", part_, text);
  }

  void head(const Json& root, TriggerFile& file) {
    if (!root.is_object()) return refuse("trigger must be JSON object, in braces");
    if (!has(root, key::kVersion)) {
      return refuse(std::format("'{}' is missing; it is format version, write {}", key::kVersion,
                                format::kFormatVersion));
    }
    version(at(root, key::kVersion));
    if (failed()) return;
    Names names;
    addNames(format::triggerKeys(), names);
    for (const auto& [name, value] : root.items()) {
      if (!keyIn(format::triggerKeys(), name)) return refuse(unknownName(name, "trigger", names));
    }
    rules(root, format::triggerKeys(), "trigger", false);
    if (failed()) return;
    if (has(root, key::kName)) file.name = textOf(root, key::kName);
    if (has(root, key::kNote)) file.note = textOf(root, key::kNote);
    lines(at(root, key::kLines), file.row);
    if (!failed() && has(root, key::kDecoders)) decoders(at(root, key::kDecoders), file.row);
  }

  void version(const Json& value) {
    if (!value.is_number_integer()) {
      return refuse(std::format("'{}' must be number {}", key::kVersion, format::kFormatVersion));
    }
    if (value != format::kFormatVersion) {
      refuse(std::format("format version {} is not known; this program reads version {}", value.dump(),
                         format::kFormatVersion));
    }
  }

  std::string textOf(const Json& object, std::string_view name) {
    const Json& value = at(object, name);
    if (value.is_string()) return value.get<std::string>();
    refuse(std::format("'{}' must be text", name));
    return {};
  }

  std::string labelOf(const Json& object, std::string_view name) {
    std::string text = textOf(object, name);
    const auto isControl = [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; };
    if (std::ranges::any_of(text, isControl)) refuse(std::format("'{}' has control character", name));
    if (text.empty() && !draft_) refuse(std::format("'{}' is empty", name));
    return text;
  }

  void lines(const Json& value, RowSpec& row) {
    if (!value.is_object()) {
      return refuse(std::format("'{}' must be object of line names and channels, such as {{\"CLK\": 0}}", key::kLines));
    }
    for (const auto& [name, channel] : value.items()) {
      if (!channel.is_number_unsigned() || channel.get<uint64_t>() > format::kMostChannel) {
        return refuse(std::format("line '{}' needs channel, whole number from 0 to {}", shownText(name),
                                  format::kMostChannel));
      }
      row.lines.push_back({name, channel.get<uint32_t>()});
    }
    lines_ = &row.lines;
  }

  void decoders(const Json& value, RowSpec& row) {
    if (!value.is_object()) {
      return refuse(std::format("'{}' must be object of names and decoders, such as {{\"flash\": {{\"decoder\": "
                                "\"spi\", \"clk\": \"CLK\", \"mosi\": \"MOSI\"}}}}",
                                key::kDecoders));
    }
    for (auto it = value.begin(); it != value.end(); ++it) row.decoders.push_back({it.key(), {}});
    decoders_ = &row.decoders;
    for (size_t i = 0; i < row.decoders.size() && !failed(); ++i) {
      part_ = std::format("decoder '{}': ", shownText(row.decoders[i].name));
      decoder(value[row.decoders[i].name], row.decoders[i]);
    }
    part_.clear();
  }

  void decoder(const Json& value, RowDecoder& decoder) {
    if (!value.is_object()) return refuse("must be object, in braces");
    if (!has(value, key::kDecoder)) {
      return refuse(std::format("'{}' is missing; it is kind of decoder, such as \"spi\"", key::kDecoder));
    }
    decoder.decoder = labelOf(value, key::kDecoder);
    if (has(value, key::kOptions)) options(at(value, key::kOptions), decoder);
    if (has(value, key::kInputs)) inputs(at(value, key::kInputs), decoder);
    for (const auto& [name, line] : value.items()) {
      if (failed()) return;
      if (!keyIn(format::decoderKeys(), name)) channel(name, line, decoder);
    }
  }

  void channel(const std::string& name, const Json& value, RowDecoder& decoder) {
    const std::string hint = std::format("if '{}' is option of decoder, write it into '{}'", shownText(name),
                                         key::kOptions);
    if (!value.is_string()) {
      return refuse(std::format("'{}' must be name of line, in double quotes; {}", shownText(name), hint));
    }
    const std::string line = value.get<std::string>();
    if (line.empty() || std::ranges::contains(*lines_, line, &Line::name)) {
      decoder.lines.push_back({name, lineNamed(line)});
      return;
    }
    if (idOf(line) || idOf(decoderPart(line)) || meantDecoder(line)) return input(name, line, decoder);
    refuse(std::format("'{}': {}; {}", shownText(name), noLineNamed(line), hint));
  }

  static std::string_view decoderPart(std::string_view text) {
    const size_t dot = text.rfind('.');
    return dot == std::string_view::npos ? std::string_view() : text.substr(0, dot);
  }

  Names decoderNames() const {
    Names names;
    for (size_t i = 0; decoders_ != nullptr && i < decoders_->size(); ++i) names.push_back((*decoders_)[i].name);
    return names;
  }

  std::optional<DecoderId> idOf(std::string_view name) const {
    const Names names = decoderNames();
    const auto found = std::ranges::find(names, name);
    return found == names.end() ? std::nullopt : std::optional(static_cast<DecoderId>(found - names.begin()));
  }

  bool meantDecoder(std::string_view text) const {
    Names lines;
    for (const Line& line : *lines_) lines.push_back(line.name);
    return !meant(text, lines) && meant(decoderPart(text), decoderNames());
  }

  void input(const std::string& name, const std::string& text, RowDecoder& decoder) {
    const std::string_view source = decoderPart(text);
    const auto from = idOf(source);
    if (idOf(text) || (from && source.size() + 1 == text.size())) {
      const std::string_view named = idOf(text) ? std::string_view(text) : source;
      return refuse(std::format("'{}' names decoder '{}' without its output; write \"{}.OUTPUT\"", shownText(name),
                                shownText(named), shownText(named)));
    }
    if (!from) {
      return refuse(std::format("'{}': {}", shownText(name),
                                noneNamed("decoder", source, key::kDecoders, decoderNames())));
    }
    const auto [at, isNew] = decoder.reads.insert({name, {*from, text.substr(source.size() + 1)}});
    if (!isNew) refuse(std::format("'{}' is given twice", shownText(name)));
  }

  void inputs(const Json& value, RowDecoder& decoder) {
    if (!value.is_object()) {
      return refuse(std::format("'{}' must be object of inputs and outputs that they read, such as "
                                "{{\"in\": \"bus.mosi\"}}",
                                key::kInputs));
    }
    for (const auto& [name, output] : value.items()) {
      if (failed()) return;
      if (!output.is_string() || !output.get<std::string>().contains('.')) {
        return refuse(std::format("input '{}' must be decoder and output, in double quotes, such as \"bus.mosi\"",
                                  shownText(name)));
      }
      input(name, output.get<std::string>(), decoder);
    }
  }

  void options(const Json& value, RowDecoder& decoder) {
    if (!value.is_object()) {
      return refuse(std::format("'{}' must be object of options and values, such as {{\"wordsize\": 16}}",
                                key::kOptions));
    }
    for (const auto& [name, option] : value.items()) {
      if (option.is_string()) {
        decoder.options[name] = option.get<std::string>();
      } else if (option.is_number_integer()) {
        decoder.options[name] = option.dump();
      } else {
        return refuse(std::format("option '{}' must be whole number or text", shownText(name)));
      }
    }
  }

  void rules(const Json& object, std::span<const format::KeyGroup> groups, std::string_view title, bool withLineName) {
    for (const format::KeyGroup& group : groups) {
      Names present;
      Names all;
      for (const format::Key& key : group.keys) {
        all.push_back(key.name);
        if (has(object, key.name)) present.push_back(key.name);
      }
      if (present.size() > 1) return refuse(std::format("'{}' and '{}' exclude each other", present[0], present[1]));
      if (group.rule == format::Rule::ExactlyOneWithLineName) {
        if (withLineName && present.empty()) {
          return refuse(std::format("'{}' is missing; {} with one line needs it", all[0], title));
        }
        if (!withLineName && !present.empty()) {
          return refuse(std::format("'{}' is not allowed when '{}' lists lines with their directions", present[0],
                                    key::kEdge));
        }
      }
      if (group.rule == format::Rule::ExactlyOneBesideNumber) {
        const bool beside = has(object, key::kNumberOf);
        if (beside && present.empty()) {
          return refuse(std::format("{} with '{}' needs one of {}", title, key::kNumberOf, joined(all)));
        }
        if (!beside && !present.empty()) {
          return refuse(std::format("'{}' needs '{}'", present[0], key::kNumberOf));
        }
      }
      if (group.rule == format::Rule::ExactlyOne && present.empty()) {
        if (all.size() > 1) return refuse(std::format("{} needs one of {}", title, joined(all)));
        if (title == "trigger") return refuse(std::format("'{}' is missing", all[0]));
        return refuse(std::format("'{}' is missing; {} needs it", all[0], title));
      }
    }
    for (const format::KeyGroup& group : groups) {
      for (const format::Key& key : group.keys) {
        if (!key.needs.empty() && has(object, key.name) && !has(object, key.needs)) {
          return refuse(std::format("'{}' needs '{}'", key.name, key.needs));
        }
      }
    }
  }

  void steps(const Json& value, RowSpec& row) {
    if (!value.is_array()) return refuse(std::format("'{}' must be list", key::kSteps));
    for (size_t i = 0; i < value.size() && !failed(); ++i) {
      step_ = i;
      row.steps.push_back(step(value[i]));
    }
  }

  const format::Kind* kindOf(const Json& value) {
    if (!value.is_object()) {
      refuse("step must be object, in braces");
      return nullptr;
    }
    const format::Kind* found = nullptr;
    Names kinds;
    for (const format::Kind& kind : format::stepKinds()) {
      kinds.push_back(kind.key.name);
      if (!has(value, kind.key.name)) continue;
      if (found) {
        refuse(std::format("step has both '{}' and '{}'; it takes one kind", found->key.name, kind.key.name));
        return nullptr;
      }
      found = &kind;
    }
    if (found) return found;
    Names all = kinds;
    addNames(format::commonKeys(), all);
    for (const auto& [name, unused] : value.items()) {
      const auto near = meant(name, all);
      if (!knownInSteps(name) && near) {
        refuse(std::format("'{}' is not known; meant '{}'?", shownText(name), *near));
        return nullptr;
      }
    }
    refuse(std::format("step has no kind; give one of {}", joined(kinds)));
    return nullptr;
  }

  static bool knownInSteps(std::string_view name) {
    if (keyIn(format::commonKeys(), name)) return true;
    return std::ranges::any_of(format::stepKinds(), [&](const format::Kind& kind) {
      return kind.key.name == name || keyIn(kind.groups, name);
    });
  }

  void stepKeys(const Json& value, const format::Kind& kind, bool inAnyOf) {
    Names names{kind.key.name};
    addNames(kind.groups, names);
    if (!inAnyOf) addNames(format::commonKeys(), names);
    for (const auto& [name, unused] : value.items()) {
      if (name == kind.key.name || keyIn(kind.groups, name)) continue;
      if (keyIn(format::commonKeys(), name)) {
        if (!inAnyOf) continue;
        return refuse(std::format("'{0}' is not allowed inside '{1}'; put it beside '{1}'", name, key::kAnyOf));
      }
      if (knownInSteps(name)) {
        return refuse(std::format("'{}' is not allowed in {}; {} takes {}", name, kind.title, kind.title,
                                  joined(names)));
      }
      return refuse(unknownName(name, kind.title, names));
    }
    const bool withLineName = at(value, kind.key.name).is_string();
    rules(value, kind.groups, kind.title, withLineName);
    if (!inAnyOf && !failed()) rules(value, format::commonKeys(), kind.title, false);
  }

  Step step(const Json& value) {
    Step step;
    const format::Kind* kind = kindOf(value);
    if (!kind) return step;
    stepKeys(value, *kind, false);
    if (failed()) return step;
    if (kind->kind == StepKind::AnyOf) {
      step.kind = anyOf(at(value, key::kAnyOf));
    } else {
      step.kind = plain(value, *kind);
    }
    if (failed()) return step;
    if (has(value, key::kWithin)) step.atMost = time(value, key::kWithin);
    if (has(value, key::kNotBefore)) step.atLeast = time(value, key::kNotBefore);
    if (has(value, key::kWhile)) step.during = levels(at(value, key::kWhile), key::kWhile);
    if (has(value, key::kWithout)) step.without = edgeSet(value, key::kWithout);
    return step;
  }

  AnyOfStep anyOf(const Json& value) {
    AnyOfStep any;
    if (!value.is_array()) {
      refuse(std::format("'{}' must be list of steps", key::kAnyOf));
      return any;
    }
    for (size_t i = 0; i < value.size() && !failed(); ++i) {
      part_ = std::format("part {}: ", i + 1);
      const Json& part = value[i];
      if (part.is_object() && has(part, key::kAnyOf)) {
        refuse(std::format("'{0}' is not allowed inside '{0}'", key::kAnyOf));
        break;
      }
      const format::Kind* kind = kindOf(part);
      if (!kind) break;
      stepKeys(part, *kind, true);
      if (failed()) break;
      any.parts.push_back(plain(part, *kind));
    }
    part_.clear();
    return any;
  }

  PlainStep plain(const Json& value, const format::Kind& kind) {
    switch (kind.kind) {
      case StepKind::Edge:
        return edgeStep(value);
      case StepKind::Pulse:
        return PulseStep{line(value, key::kPulse), level(at(value, key::kLevel), key::kLevel), width(value)};
      case StepKind::Interval:
        return IntervalStep{edge(value, key::kInterval), width(value)};
      case StepKind::Quiet:
        return QuietStep{lineNames(value, key::kQuiet), time(value, key::kFor)};
      case StepKind::Pattern:
        return patternStep(value);
      case StepKind::EdgeCount:
        return edgeCountStep(value);
      case StepKind::SetupHold:
        return setupHoldStep(value);
      case StepKind::Decoded:
        return decodedStep(value);
      case StepKind::Wait:
      case StepKind::AnyOf:
        break;
    }
    return WaitStep{time(value, key::kWait)};
  }

  PlainStep edgeStep(const Json& value) {
    EdgeStep step;
    if (at(value, key::kEdge).is_string()) {
      step.edges = {edge(value, key::kEdge)};
    } else {
      step.edges = edgeSet(value, key::kEdge);
    }
    if (has(value, key::kAllWithin)) step.allWithin = time(value, key::kAllWithin);
    if (has(value, key::kLevels)) step.other.levels = levels(at(value, key::kLevels), key::kLevels);
    if (has(value, key::kValue)) step.other.value = busValue(at(value, key::kValue));
    if (has(value, key::kReadAfter)) step.readAtPicoseconds = readTime(value, key::kReadAfter, false);
    if (has(value, key::kReadBefore)) step.readAtPicoseconds = readTime(value, key::kReadBefore, true);
    return step;
  }

  int64_t readTime(const Json& value, std::string_view name, bool before) {
    const uint64_t picoseconds = time(value, name).picoseconds;
    const uint64_t most = static_cast<uint64_t>((std::numeric_limits<int64_t>::max)()) + (before ? 1 : 0);
    if (picoseconds > most) {
      refuse(std::format("'{}' is too long", name));
      return 0;
    }
    return static_cast<int64_t>(before ? 0 - picoseconds : picoseconds);
  }

  PlainStep patternStep(const Json& value) {
    PatternStep step;
    step.pattern.levels = levels(at(value, key::kPattern), key::kPattern);
    if (has(value, key::kValue)) step.pattern.value = busValue(at(value, key::kValue));
    if (has(value, key::kWhen)) {
      step.rule = whenRule(at(value, key::kWhen));
    } else if (has(value, key::kFor)) {
      step.rule = PatternRule::Lasts;
      step.time = time(value, key::kFor);
    } else {
      step.rule = PatternRule::Lasted;
      step.width = width(value);
    }
    return step;
  }

  PatternRule whenRule(const Json& value) {
    for (const format::WhenWord& word : format::kWhenWords) {
      if (value.is_string() && value.get<std::string>() == word.word) return word.rule;
    }
    refuse(std::format("'{}' must be is, entered or left", key::kWhen));
    return PatternRule::Is;
  }

  PlainStep edgeCountStep(const Json& value) {
    EdgeCountStep step;
    step.edge = edge(value, key::kEdgeCount);
    constexpr std::array<std::pair<std::string_view, CountRule>, 5> rules{{{key::kNumber, CountRule::Number},
                                                                          {key::kFewerThan, CountRule::Fewer},
                                                                          {key::kMoreThan, CountRule::More},
                                                                          {key::kBetween, CountRule::Between},
                                                                          {key::kOutside, CountRule::Outside}}};
    for (const auto& [name, rule] : rules) {
      if (!has(value, name)) continue;
      step.rule = rule;
      if (rule == CountRule::Between || rule == CountRule::Outside) {
        std::tie(step.low, step.high) = countPair(value, name);
      } else {
        step.low = count(at(value, name), name);
      }
    }
    if (has(value, key::kAfterPause)) {
      step.counted = AfterPause{time(value, key::kAfterPause)};
    } else if (has(value, key::kAfterStepBefore)) {
      if (at(value, key::kAfterStepBefore) != true) {
        refuse(std::format("'{}' can only be true", key::kAfterStepBefore));
      }
      step.counted = AfterStepBefore{};
    } else if (has(value, key::kBetweenEdgesOf)) {
      step.counted = BetweenEdges{oneEdge(at(value, key::kBetweenEdgesOf))};
    } else {
      step.counted = WhileLevel{oneLevel(at(value, key::kWhileLevel))};
    }
    return step;
  }

  PlainStep setupHoldStep(const Json& value) {
    SetupHoldStep step;
    step.clock = edge(value, key::kSetupHold);
    step.data = lineNames(value, key::kData);
    if (has(value, key::kSetup)) step.setup = time(value, key::kSetup);
    if (has(value, key::kHold)) step.hold = time(value, key::kHold);
    return step;
  }

  PlainStep decodedStep(const Json& value) {
    DecodedStep step;
    step.decoder = decoderNamed(value);
    step.items.row = labelOf(value, key::kRow);
    if (has(value, key::kNumberOf)) {
      step.items.wanted = askedNumber(value);
    } else {
      step.items.wanted = itemTexts(at(value, key::kItems));
    }
    if (has(value, key::kStart)) start(at(value, key::kStart), step.items);
    return step;
  }

  DecoderId decoderNamed(const Json& step) {
    const std::string name = textOf(step, key::kDecoded);
    if (failed() || name.empty()) return kNoDecoder;
    if (const auto id = idOf(name)) return *id;
    refuse(noneNamed("decoder", name, key::kDecoders, decoderNames()));
    return kNoDecoder;
  }

  std::vector<std::string> itemTexts(const Json& value) {
    if (value.is_string()) return {value.get<std::string>()};
    if (value.is_array() && std::ranges::all_of(value, [](const Json& one) { return one.is_string(); })) {
      return value.get<std::vector<std::string>>();
    }
    refuse(std::format("'{}' must be list of texts, such as [\"9F\", \"??\"]", key::kItems));
    return {};
  }

  trigger_items::AskedNumber askedNumber(const Json& value) {
    trigger_items::AskedNumber asked;
    trigger_items::NumberEntry& limits = asked.limits;
    limits.items = static_cast<uint32_t>(
        wholeNumber(at(value, key::kNumberOf), key::kNumberOf, 1, trigger_items::kMostNumberItems));
    if (has(value, key::kKind)) asked.kind = labelOf(value, key::kKind);
    if (has(value, key::kFirst)) limits.highFirst = level(at(value, key::kFirst), key::kFirst) == Level::High;
    if (has(value, key::kSigned)) limits.isSigned = flag(value, key::kSigned);
    using trigger_items::NumberTest;
    if (has(value, key::kBelow) || has(value, key::kAbove)) {
      limits.test = has(value, key::kBelow) ? NumberTest::Below : NumberTest::Above;
      limits.low = limit(value, has(value, key::kBelow) ? key::kBelow : key::kAbove);
      return asked;
    }
    limits.test = NumberTest::Range;
    limits.inverted = has(value, key::kIsNot) || has(value, key::kNotFrom);
    if (has(value, key::kIs) || has(value, key::kIsNot)) {
      limits.low = limits.high = limit(value, limits.inverted ? key::kIsNot : key::kIs);
    } else {
      limits.low = limit(value, limits.inverted ? key::kNotFrom : key::kFrom);
      limits.high = limit(value, limits.inverted ? key::kNotTo : key::kTo);
    }
    return asked;
  }

  void start(const Json& value, trigger_items::AskedItems& items) {
    if (value == std::string(format::kStartAny)) return;
    if (value == std::string(format::kStartFirst)) {
      items.number = 1;
      return;
    }
    if (!value.is_object()) {
      return refuse(std::format("'{}' must be any, first or object such as {{\"item\": 3}}", key::kStart));
    }
    Names names;
    addNames(format::startKeys(), names);
    for (const auto& [name, unused] : value.items()) {
      if (!keyIn(format::startKeys(), name)) return refuse(unknownName(name, key::kStart, names));
    }
    rules(value, format::startKeys(), key::kStart, false);
    if (failed()) return;
    items.number = wholeNumber(at(value, key::kItem), key::kItem, 1, trigger_items::kMostItemNumber);
    if (has(value, key::kEvery)) {
      items.every = wholeNumber(at(value, key::kEvery), key::kEvery, 1, trigger_items::kMostEvery);
    }
  }

  uint64_t wholeNumber(const Json& value, std::string_view name, uint64_t least, uint64_t most) {
    if (value.is_number_unsigned() && value.get<uint64_t>() >= least && value.get<uint64_t>() <= most) {
      return value.get<uint64_t>();
    }
    refuse(std::format("'{}' must be whole number from {} to {}", name, least, withThousands(most)));
    return least;
  }

  bool flag(const Json& object, std::string_view name) {
    const Json& value = at(object, name);
    if (value.is_boolean()) return value.get<bool>();
    refuse(std::format("'{}' must be true or false", name));
    return false;
  }

  int64_t limit(const Json& object, std::string_view name) {
    constexpr int64_t kMost = (std::numeric_limits<int64_t>::max)();
    constexpr int64_t kLeast = (std::numeric_limits<int64_t>::min)();
    const Json& value = at(object, name);
    if (value.is_string()) return static_cast<int64_t>(hexNumber(value.get<std::string>(), uint64_t{kMost}));
    const bool tooLarge = value.is_number_unsigned() && value.get<uint64_t>() > uint64_t{kMost};
    if (value.is_number_integer() && !tooLarge) return value.get<int64_t>();
    refuse(std::format("'{}' must be whole number from {} to {} or text such as \"0x3F\"", name,
                       trigger_items::numberText(kLeast), trigger_items::numberText(kMost)));
    return 0;
  }

  Duration durationOf(const Json& value, std::string_view name, const std::string& wrongType) {
    if (value.is_number()) {
      refuse("time needs unit, such as 5 ms");
    } else if (!value.is_string()) {
      refuse(wrongType.empty() ? std::format("'{}' must be time in double quotes, such as \"5 ms\"", name) : wrongType);
    } else {
      const auto parsed = parseDuration(value.get<std::string>());
      if (parsed) return *parsed;
      refuse(parsed.error());
    }
    return {};
  }

  Duration time(const Json& object, std::string_view name) { return durationOf(at(object, name), name, {}); }

  Width width(const Json& value) {
    Width width;
    if (has(value, key::kShorterThan)) return {WidthRule::Shorter, time(value, key::kShorterThan), {}};
    if (has(value, key::kLongerThan)) return {WidthRule::Longer, time(value, key::kLongerThan), {}};
    const bool between = has(value, key::kBetween);
    const std::string_view name = between ? key::kBetween : key::kOutside;
    width.rule = between ? WidthRule::Between : WidthRule::Outside;
    const Json& pair = at(value, name);
    const std::string wrongType = std::format("'{}' must be list of two times, such as [\"1 us\", \"2 us\"]", name);
    if (!pair.is_array() || pair.size() != 2) {
      refuse(wrongType);
      return width;
    }
    width.low = durationOf(pair[0], name, wrongType);
    width.high = durationOf(pair[1], name, wrongType);
    return width;
  }

  uint32_t count(const Json& value, std::string_view name) {
    if (value.is_number_unsigned() && value.get<uint64_t>() <= kMostNumber) return value.get<uint32_t>();
    refuse(std::format("'{}' must be whole number from 0 to {}", name, withThousands(kMostNumber)));
    return 0;
  }

  std::pair<uint32_t, uint32_t> countPair(const Json& object, std::string_view name) {
    const Json& pair = at(object, name);
    if (!pair.is_array() || pair.size() != 2 || !pair[0].is_number_unsigned() || !pair[1].is_number_unsigned()) {
      refuse(std::format("'{}' must be list of two whole numbers, such as [2, 5]", name));
      return {};
    }
    return {count(pair[0], name), count(pair[1], name)};
  }

  LineId lineNamed(const std::string& name) {
    const auto found = std::ranges::find(*lines_, name, &Line::name);
    if (found != lines_->end()) return static_cast<LineId>(found - lines_->begin());
    if (name.empty()) return kNoLine;
    refuse(noLineNamed(name));
    return 0;
  }

  std::string noLineNamed(std::string_view name) const {
    Names names;
    for (const Line& line : *lines_) names.push_back(line.name);
    return noneNamed("line", name, key::kLines, names);
  }

  static std::string noneNamed(std::string_view what, std::string_view name, std::string_view list,
                               const Names& names) {
    if (const auto near = meant(name, names)) {
      return std::format("no {} is named '{}'; meant '{}'?", what, shownText(name), shownText(*near));
    }
    if (names.empty()) return std::format("no {} is named '{}'; '{}' is empty", what, shownText(name), list);
    return std::format("no {} is named '{}'; '{}' has {}", what, shownText(name), list, joined(names));
  }

  LineId line(const Json& object, std::string_view name) {
    const Json& value = at(object, name);
    if (value.is_string()) return lineNamed(value.get<std::string>());
    refuse(std::format("'{}' must be name of line, in double quotes", name));
    return 0;
  }

  std::vector<LineId> lineNames(const Json& object, std::string_view name) {
    const Json& value = at(object, name);
    const bool list = value.is_array() && std::ranges::all_of(value, [](const Json& one) { return one.is_string(); });
    std::vector<LineId> ids;
    if (value.is_string()) {
      ids.push_back(lineNamed(value.get<std::string>()));
    } else if (list) {
      for (const Json& one : value) ids.push_back(lineNamed(one.get<std::string>()));
    } else {
      refuse(std::format("'{}' must be line name or list of line names", name));
    }
    return ids;
  }

  std::vector<std::pair<std::string, const Json*>> pairs(const Json& value, const std::string& wrongType) {
    std::vector<std::pair<std::string, const Json*>> found;
    if (value.is_object()) {
      for (auto it = value.begin(); it != value.end(); ++it) found.emplace_back(it.key(), &it.value());
    } else if (value.is_array() && std::ranges::all_of(value, [](const Json& one) {
                 return one.is_object() && one.size() == 1;
               })) {
      for (const Json& one : value) found.emplace_back(one.begin().key(), &one.begin().value());
    } else {
      refuse(wrongType);
    }
    return found;
  }

  Level level(const Json& value, std::string_view name) {
    for (const format::LevelWord& word : format::kLevelWords) {
      if (value.is_string() && value.get<std::string>() == word.word) return word.level;
    }
    refuse(std::format("'{}' must be low or high", name));
    return Level::Low;
  }

  EdgeKind direction(const Json& value, std::string_view name) {
    for (const format::DirectionWord& word : format::kDirectionWords) {
      if (value.is_string() && value.get<std::string>() == word.word) return word.kind;
    }
    refuse(std::format("'{}' must be rising, falling or either", name));
    return EdgeKind::Rising;
  }

  LineEdge edge(const Json& object, std::string_view name) {
    const LineId id = line(object, name);
    return {id, direction(at(object, key::kDirection), key::kDirection)};
  }

  std::vector<LineLevel> levels(const Json& value, std::string_view name) {
    std::vector<LineLevel> found;
    const std::string wrongType =
        std::format("'{}' must be object of line names and levels, such as {{\"CS\": \"low\"}}", name);
    for (const auto& [line, word] : pairs(value, wrongType)) {
      const LineId id = lineNamed(line);
      found.push_back({id, level(*word, name)});
    }
    return found;
  }

  std::vector<LineEdge> edgeSet(const Json& object, std::string_view name) {
    std::vector<LineEdge> found;
    const std::string wrongType =
        name == key::kEdge
            ? std::format("'{}' must be line name or object such as {{\"WR\": \"falling\"}}", name)
            : std::format("'{}' must be object of line names and edges, such as {{\"SDA\": \"either\"}}", name);
    for (const auto& [line, word] : pairs(at(object, name), wrongType)) {
      const LineId id = lineNamed(line);
      found.push_back({id, direction(*word, name)});
    }
    return found;
  }

  LineEdge oneEdge(const Json& value) {
    if (!value.is_object() || value.size() != 1) {
      refuse(std::format("'{}' must be one line name and edge, such as {{\"CS\": \"falling\"}}", key::kBetweenEdgesOf));
      return {};
    }
    const LineId id = lineNamed(value.begin().key());
    return {id, direction(value.begin().value(), key::kBetweenEdgesOf)};
  }

  LineLevel oneLevel(const Json& value) {
    if (!value.is_object() || value.size() != 1) {
      refuse(std::format("'{}' must be one line name and level, such as {{\"CS\": \"low\"}}", key::kWhileLevel));
      return {};
    }
    const LineId id = lineNamed(value.begin().key());
    return {id, level(value.begin().value(), key::kWhileLevel)};
  }

  uint32_t number(const Json& object, std::string_view name) {
    const Json& value = at(object, name);
    if (value.is_string()) return static_cast<uint32_t>(hexNumber(value.get<std::string>(), kMostNumber));
    if (value.is_number_unsigned() && value.get<uint64_t>() <= kMostNumber) return value.get<uint32_t>();
    refuse(std::format("'{}' must be whole number from 0 to {} or text such as \"0x3F\"", name,
                       withThousands(kMostNumber)));
    return 0;
  }

  uint64_t hexNumber(const std::string& text, uint64_t most) {
    const auto number = typed_text::readWholeNumber(text, "number", typed_text::WrittenAs::AnyBase);
    if (!number && text.contains(',')) {
      refuse(number.error());
    } else if (!text.starts_with("0x") && !text.starts_with("0X")) {
      refuse(std::format("'{}' is text without 0x; write 0x3F or 63", shownText(text)));
    } else if (!number || text.find_first_of(" \t\r\n") != std::string::npos) {
      refuse(std::format("'{}' is not hex number", shownText(text)));
    } else if (!number->magnitude || *number->magnitude > most) {
      refuse(std::format("value is above {}", withThousands(most)));
    } else if (!failed()) {
      return *number->magnitude;
    }
    return 0;
  }

  BusValue busValue(const Json& value) {
    BusValue bus;
    if (!value.is_object()) {
      refuse(std::format("'{}' must be object such as {{\"bus\": [\"A0\", \"A1\"], \"is\": 2}}", key::kValue));
      return bus;
    }
    Names names;
    addNames(format::valueKeys(), names);
    for (const auto& [name, unused] : value.items()) {
      if (!keyIn(format::valueKeys(), name)) {
        refuse(unknownName(name, key::kValue, names));
        return bus;
      }
    }
    rules(value, format::valueKeys(), key::kValue, false);
    if (failed()) return bus;
    bus.lines = lineNames(value, key::kBus);
    if (has(value, key::kBelow)) {
      below(number(value, key::kBelow), bus);
    } else if (has(value, key::kAbove)) {
      above(number(value, key::kAbove), bus);
    } else {
      limits(value, bus);
    }
    return bus;
  }

  void limits(const Json& value, BusValue& bus) {
    if (has(value, key::kIs) || has(value, key::kIsNot)) {
      bus.inverted = has(value, key::kIsNot);
      bus.lowest = bus.highest = number(value, bus.inverted ? key::kIsNot : key::kIs);
    } else {
      bus.inverted = has(value, key::kNotFrom);
      bus.lowest = number(value, bus.inverted ? key::kNotFrom : key::kFrom);
      bus.highest = number(value, bus.inverted ? key::kNotTo : key::kTo);
    }
  }

  static uint32_t highestOf(size_t lines) {
    return lines >= 32 ? kMostNumber : static_cast<uint32_t>((uint64_t{1} << lines) - 1);
  }

  void below(uint32_t limit, BusValue& bus) {
    if (failed()) return;
    if (limit == 0) return refuse("no value is below 0");
    const size_t width = bus.lines.size();
    if (width >= 1 && width < 32 && limit - 1 > highestOf(width)) {
      return refuse(std::format("'{}' {} is above every value of bus of {} lines; highest limit is {}", key::kBelow,
                                withThousands(limit), width, withThousands(uint64_t{highestOf(width)} + 1)));
    }
    bus.highest = limit - 1;
  }

  void above(uint32_t limit, BusValue& bus) {
    const size_t width = bus.lines.size();
    const uint32_t highest = highestOf(width);
    if (width >= 1 && width <= 32 && limit >= highest) {
      return refuse(std::format("no value of bus of {} lines is above {}", width, withThousands(limit)));
    }
    bus.lowest = limit == kMostNumber ? limit : limit + 1;
    bus.highest = std::max(highest, bus.lowest);
  }

  bool draft_;
  const std::vector<Line>* lines_ = nullptr;
  const std::vector<RowDecoder>* decoders_ = nullptr;
  std::optional<size_t> step_;
  std::string part_;
  std::string refusal_;
};

}

std::expected<TriggerFile, FileProblem> readTrigger(std::string_view json, Reading reading) {
  auto root = parseJsonText(json);
  if (!root) return std::unexpected(FileProblem{root.error().step, std::move(root.error().text)});
  return Reader{reading}.trigger(*root);
}

}
