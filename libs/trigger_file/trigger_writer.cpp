/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_json.h"

#include <algorithm>
#include <format>
#include <limits>
#include <string>
#include <vector>

#include "duration_text.h"
#include "format_keys.h"
#include "json_text.h"
#include "numbers_as_text.h"
#include "magnitude.h"

namespace bitoscope::trigger_file {

namespace {

using Json = nlohmann::ordered_json;
using namespace trigger_row;
namespace key = format::key;

std::string nameOf(std::string_view name) { return std::string(name); }

std::string_view wordOf(EdgeKind kind) {
  return std::ranges::find(format::kDirectionWords, kind, &format::DirectionWord::kind)->word;
}

std::string_view wordOf(Level level) {
  return std::ranges::find(format::kLevelWords, level, &format::LevelWord::level)->word;
}

class Writer {
 public:
  explicit Writer(const RowSpec& row) : lines_(row.lines), decoders_(row.decoders) {}

  Json step(const Step& step) {
    Json out = Json::object();
    if (const auto* plain = std::get_if<PlainStep>(&step.kind)) {
      std::visit([&](const auto& kind) { write(kind, out); }, *plain);
    } else {
      Json parts = Json::array();
      for (const PlainStep& part : std::get<AnyOfStep>(step.kind).parts) {
        Json one = Json::object();
        std::visit([&](const auto& kind) { write(kind, one); }, part);
        parts.push_back(std::move(one));
      }
      set(out, key::kAnyOf, std::move(parts));
    }
    if (step.atMost) set(out, key::kWithin, durationText(*step.atMost));
    if (step.atLeast) set(out, key::kNotBefore, durationText(*step.atLeast));
    if (!step.during.empty()) set(out, key::kWhile, levels(step.during));
    if (!step.without.empty()) set(out, key::kWithout, edges(step.without));
    return out;
  }

  Json decoder(const RowDecoder& decoder) const {
    Json out = Json::object();
    set(out, key::kDecoder, decoder.decoder);
    for (const DecoderLine& line : decoder.lines) set(out, line.channel, lineName(line.line));
    Json inputs = Json::object();
    for (const auto& [input, read] : decoder.reads) {
      const std::string output = std::format("{}.{}", decoderName(read.decoder), read.output);
      const bool isLine = std::ranges::contains(lines_, output, &Line::name);
      set(isLine ? inputs : out, input, output);
    }
    if (!inputs.empty()) set(out, key::kInputs, std::move(inputs));
    if (!decoder.options.empty()) set(out, key::kOptions, decoder.options);
    return out;
  }

 private:
  static void set(Json& object, std::string_view name, Json value) { object[nameOf(name)] = std::move(value); }

  std::string lineName(LineId id) const { return id < lines_.size() ? lines_[id].name : std::string{}; }

  Json names(const std::vector<LineId>& ids) const {
    if (ids.size() == 1) return lineName(ids[0]);
    Json list = Json::array();
    for (const LineId id : ids) list.push_back(lineName(id));
    return list;
  }

  template <typename Item>
  Json named(const std::vector<Item>& items) const {
    Json object = Json::object();
    Json list = Json::array();
    for (const Item& item : items) {
      const std::string name = lineName(item.line);
      const std::string word(wordOf(valueOf(item)));
      object[name] = word;
      list.push_back(Json::object({{name, word}}));
    }
    return object.size() == items.size() ? object : list;
  }

  static Level valueOf(const LineLevel& level) { return level.level; }
  static EdgeKind valueOf(const LineEdge& edge) { return edge.kind; }

  Json levels(const std::vector<LineLevel>& items) const { return named(items); }
  Json edges(const std::vector<LineEdge>& items) const { return named(items); }

  void edgeOf(const LineEdge& edge, std::string_view name, Json& out) const {
    set(out, name, lineName(edge.line));
    set(out, key::kDirection, std::string(wordOf(edge.kind)));
  }

  Json value(const BusValue& bus) const {
    constexpr uint32_t kMostNumber = (std::numeric_limits<uint32_t>::max)();
    const size_t width = bus.lines.size();
    const uint32_t top = width >= 32 ? kMostNumber : static_cast<uint32_t>((uint64_t{1} << width) - 1);
    Json out = Json::object();
    set(out, key::kBus, names(bus.lines));
    if (bus.lowest == bus.highest) {
      set(out, bus.inverted ? key::kIsNot : key::kIs, bus.lowest);
    } else if (bus.inverted) {
      set(out, key::kNotFrom, bus.lowest);
      set(out, key::kNotTo, bus.highest);
    } else if (bus.lowest == 0 && bus.highest != kMostNumber && (width == 0 || bus.highest <= top)) {
      set(out, key::kBelow, bus.highest + 1);
    } else if (bus.highest == top && bus.lowest != 0 && bus.lowest <= top) {
      set(out, key::kAbove, bus.lowest - 1);
    } else {
      set(out, key::kFrom, bus.lowest);
      set(out, key::kTo, bus.highest);
    }
    return out;
  }

  static void widthOf(const Width& width, Json& out) {
    const auto pair = [&] { return Json::array({durationText(width.low), durationText(width.high)}); };
    switch (width.rule) {
      case WidthRule::Shorter:
        return set(out, key::kShorterThan, durationText(width.low));
      case WidthRule::Longer:
        return set(out, key::kLongerThan, durationText(width.low));
      case WidthRule::Between:
        return set(out, key::kBetween, pair());
      case WidthRule::Outside:
        return set(out, key::kOutside, pair());
    }
  }

  void write(const EdgeStep& step, Json& out) const {
    if (step.edges.size() == 1) {
      edgeOf(step.edges[0], key::kEdge, out);
    } else {
      set(out, key::kEdge, edges(step.edges));
    }
    if (step.allWithin) set(out, key::kAllWithin, durationText(*step.allWithin));
    if (!step.other.levels.empty()) set(out, key::kLevels, levels(step.other.levels));
    if (step.other.value) set(out, key::kValue, value(*step.other.value));
    const int64_t readAt = step.readAtPicoseconds;
    if (readAt > 0) set(out, key::kReadAfter, durationText({static_cast<uint64_t>(readAt)}));
    if (readAt < 0) set(out, key::kReadBefore, durationText({display_text::magnitudeOf(readAt)}));
  }

  void write(const PulseStep& step, Json& out) const {
    set(out, key::kPulse, lineName(step.line));
    set(out, key::kLevel, std::string(wordOf(step.level)));
    widthOf(step.width, out);
  }

  void write(const IntervalStep& step, Json& out) const {
    edgeOf(step.edge, key::kInterval, out);
    widthOf(step.width, out);
  }

  void write(const QuietStep& step, Json& out) const {
    set(out, key::kQuiet, names(step.lines));
    set(out, key::kFor, durationText(step.time));
  }

  void write(const PatternStep& step, Json& out) const {
    set(out, key::kPattern, levels(step.pattern.levels));
    if (step.pattern.value) set(out, key::kValue, value(*step.pattern.value));
    if (step.rule == PatternRule::Lasts) {
      set(out, key::kFor, durationText(step.time));
    } else if (step.rule == PatternRule::Lasted) {
      widthOf(step.width, out);
    } else {
      const auto found = std::ranges::find(format::kWhenWords, step.rule, &format::WhenWord::rule);
      set(out, key::kWhen, std::string(found->word));
    }
  }

  void write(const EdgeCountStep& step, Json& out) const {
    edgeOf(step.edge, key::kEdgeCount, out);
    const auto pair = [&] { return Json::array({step.low, step.high}); };
    switch (step.rule) {
      case CountRule::Number:
        set(out, key::kNumber, step.low);
        break;
      case CountRule::Fewer:
        set(out, key::kFewerThan, step.low);
        break;
      case CountRule::More:
        set(out, key::kMoreThan, step.low);
        break;
      case CountRule::Between:
        set(out, key::kBetween, pair());
        break;
      case CountRule::Outside:
        set(out, key::kOutside, pair());
        break;
    }
    if (const auto* pause = std::get_if<AfterPause>(&step.counted)) {
      set(out, key::kAfterPause, durationText(pause->pause));
    } else if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) {
      set(out, key::kBetweenEdgesOf, edges({between->edge}));
    } else if (const auto* level = std::get_if<WhileLevel>(&step.counted)) {
      set(out, key::kWhileLevel, levels({level->level}));
    } else {
      set(out, key::kAfterStepBefore, true);
    }
  }

  void write(const SetupHoldStep& step, Json& out) const {
    edgeOf(step.clock, key::kSetupHold, out);
    set(out, key::kData, names(step.data));
    if (step.setup.picoseconds != 0) set(out, key::kSetup, durationText(step.setup));
    if (step.hold.picoseconds != 0) set(out, key::kHold, durationText(step.hold));
  }

  void write(const WaitStep& step, Json& out) const { set(out, key::kWait, durationText(step.time)); }

  static void limits(const trigger_items::NumberEntry& number, Json& out) {
    using trigger_items::NumberTest;
    if (number.test == NumberTest::Below) return set(out, key::kBelow, number.low);
    if (number.test == NumberTest::Above) return set(out, key::kAbove, number.low);
    if (number.low == number.high) return set(out, number.inverted ? key::kIsNot : key::kIs, number.low);
    set(out, number.inverted ? key::kNotFrom : key::kFrom, number.low);
    set(out, number.inverted ? key::kNotTo : key::kTo, number.high);
  }

  static void start(const trigger_items::AskedItems& asked, Json& out) {
    if (asked.number == 0) return;
    if (asked.number == 1 && asked.every == 0) return set(out, key::kStart, std::string(format::kStartFirst));
    Json from = Json::object();
    set(from, key::kItem, asked.number);
    if (asked.every != 0) set(from, key::kEvery, asked.every);
    set(out, key::kStart, std::move(from));
  }

  std::string decoderName(trigger_row::DecoderId decoder) const {
    return decoder < decoders_.size() ? decoders_[decoder].name : std::string{};
  }

  void write(const DecodedStep& step, Json& out) const {
    const trigger_items::AskedItems& asked = step.items;
    set(out, key::kDecoded, decoderName(step.decoder));
    set(out, key::kRow, asked.row);
    if (const auto* number = std::get_if<trigger_items::AskedNumber>(&asked.wanted)) {
      set(out, key::kNumberOf, number->limits.items);
      if (!number->kind.empty()) set(out, key::kKind, number->kind);
      if (!number->limits.highFirst) set(out, key::kFirst, std::string(wordOf(Level::Low)));
      if (number->limits.isSigned) set(out, key::kSigned, true);
      limits(number->limits, out);
    } else {
      set(out, key::kItems, std::get<std::vector<std::string>>(asked.wanted));
    }
    start(asked, out);
  }

  const std::vector<Line>& lines_;
  const std::vector<RowDecoder>& decoders_;
};

}

std::string writeTrigger(const TriggerFile& trigger) {
  Json root = Json::object();
  root[nameOf(key::kVersion)] = format::kFormatVersion;
  if (!trigger.name.empty()) root[nameOf(key::kName)] = trigger.name;
  if (!trigger.note.empty()) root[nameOf(key::kNote)] = trigger.note;
  Json lines = Json::object();
  for (const Line& line : trigger.row.lines) lines[line.name] = line.deviceChannel;
  root[nameOf(key::kLines)] = std::move(lines);
  Writer writer(trigger.row);
  Json decoders = Json::object();
  for (const RowDecoder& decoder : trigger.row.decoders) decoders[decoder.name] = writer.decoder(decoder);
  if (!decoders.empty()) root[nameOf(key::kDecoders)] = std::move(decoders);
  Json steps = Json::array();
  for (const Step& step : trigger.row.steps) steps.push_back(writer.step(step));
  root[nameOf(key::kSteps)] = std::move(steps);
  return writeJsonText(root);
}

std::expected<std::string, std::string> captureTriggerText(const TriggerFile& trigger) {
  std::string text = writeTrigger(trigger);
  if (text.size() > kMostCaptureTextBytes) {
    return std::unexpected(std::format("trigger is longer than {} bytes and is not saved with capture",
                                       display_text::withThousands(kMostCaptureTextBytes)));
  }
  return text;
}

}
