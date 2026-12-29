/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_schema.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "asked_items.h"
#include "duration_text.h"
#include "format_keys.h"
#include "row_spec.h"

namespace bitoscope::trigger_file {

namespace {

using Json = nlohmann::ordered_json;
namespace key = format::key;
using format::Key;
using format::KeyGroup;
using format::Kind;
using format::Rule;
using trigger_row::StepKind;
using format::ValueType;

constexpr uint32_t kMostNumber = (std::numeric_limits<uint32_t>::max)();

constexpr std::string_view kDescription =
    "Trigger is row of steps that happen in order, each one at least one sample after step before it. "
    "Keys 'while' and 'without' of step hold on every sample since step before it completed, and 'within' and "
    "'not_before' limit time since then. "
    "First step counts from Run, and begins anew whenever its 'while' or 'without' is broken. "
    "Step that asks for level, quiet or interval 'longer_than' or 'for' some time fires as soon as that time has "
    "passed, without waiting for its end; time counts from step before when nothing began since. "
    "Trigger fires when last step completes; steps name lines that 'lines' maps to device channels. "
    "Step 'decoded' waits for items that decoder of 'decoders' shows in its lane; names of its rows, channels and "
    "options are its own, and wrong one is answered with list of right ones.";

constexpr std::array<std::string_view, 7> kExamples{
    R"({"bitoscope_trigger": 1, "name": "Flash clock stops",
        "note": "JSON has no comments, so remarks go here",
        "lines": {"RESET": 4, "CS": 1, "CLK": 0},
        "steps": [{"pulse": "RESET", "level": "low", "shorter_than": "10 us"},
                  {"edge": "CS", "direction": "falling", "within": "5 ms"},
                  {"quiet": "CLK", "for": "200 us", "while": {"CS": "low"}}]})",
    R"({"bitoscope_trigger": 1, "name": "SPI transfer is not 8 clocks",
        "lines": {"CS": 0, "CLK": 1},
        "steps": [{"edge_count": "CLK", "direction": "rising", "outside": [8, 8], "while_level": {"CS": "low"}}]})",
    R"({"bitoscope_trigger": 1, "name": "Bus write of 0x3F breaks setup time",
        "lines": {"WR": 0, "D0": 1, "D1": 2, "D2": 3, "D3": 4, "D4": 5, "D5": 6},
        "steps": [{"edge": "WR", "direction": "falling",
                   "value": {"bus": ["D0", "D1", "D2", "D3", "D4", "D5"], "is": "0x3F"}},
                  {"setup_hold": "WR", "direction": "rising", "data": ["D0", "D1", "D2", "D3", "D4", "D5"],
                   "setup": "20 ns", "hold": "10 ns", "within": "1 us"}]})",
    R"({"bitoscope_trigger": 1, "name": "Flash is asked for its ID and clock stops",
        "lines": {"CS": 1, "CLK": 0, "MOSI": 2},
        "decoders": {"flash": {"decoder": "spi", "cs": "CS", "clk": "CLK", "mosi": "MOSI"}},
        "steps": [{"edge": "CS", "direction": "falling"},
                  {"decoded": "flash", "row": "MOSI", "items": ["9F", "??", "??", "??"], "start": "first",
                   "while": {"CS": "low"}},
                  {"quiet": "CLK", "for": "200 us", "while": {"CS": "low"}}]})",
    R"({"bitoscope_trigger": 1, "name": "Value of 24 bit converter is out of range",
        "lines": {"CS": 3, "SCLK": 4, "DOUT": 5},
        "decoders": {"adc": {"decoder": "spi", "cs": "CS", "clk": "SCLK", "miso": "DOUT",
                             "options": {"wordsize": 8}}},
        "steps": [{"edge": "CS", "direction": "falling"},
                  {"decoded": "adc", "row": "MISO", "number_of": 3, "signed": true, "above": 100000,
                   "start": "first", "while": {"CS": "low"}}]})",
    R"({"bitoscope_trigger": 1, "name": "Flash is asked for its ID",
        "lines": {"CS": 1, "CLK": 0, "MOSI": 2, "MISO": 3},
        "decoders": {"bus": {"decoder": "spi", "cs": "CS", "clk": "CLK", "mosi": "MOSI", "miso": "MISO"},
                     "flash": {"decoder": "spi_nor_flash", "in": "bus.transfers"}},
        "steps": [{"decoded": "flash", "row": "Fields", "items": ["Opcode 9F"]}]})",
    R"({"bitoscope_trigger": 1, "name": "Packet begins with 01",
        "lines": {"RX": 4},
        "decoders": {"link": {"decoder": "uart", "rx": "RX", "options": {"baudrate": 115200}},
                     "packets": {"decoder": "cobs", "in": "link.rx"}},
        "steps": [{"decoded": "packets", "row": "Data", "items": ["Delimiter", "01"]}]})"};

std::string nameOf(std::string_view name) { return std::string(name); }

std::string_view timeHelp() {
  return "Time is text: number, optional space, unit ps, ns, us, ms, s, min or h; decimal point is '.', thousands "
         "are grouped only with apostrophe, and time finer than 1 ps is refused.";
}

std::string_view describeLimit(std::string_view name) {
  if (name == key::kIs) return "Number equals this one, such as 5, -3 or \"0x3F\".";
  if (name == key::kIsNot) return "Number differs from this one, such as 5, -3 or \"0x3F\".";
  if (name == key::kFrom) {
    return "Number is from this one to 'to', such as -5; needs 'to', and may not be above it (schema cannot check "
           "that).";
  }
  if (name == key::kNotFrom) {
    return "Number is outside this one to 'not_to', such as -5; needs 'not_to', and may not be above it.";
  }
  if (name == key::kTo) return "Highest number of range that 'from' begins, such as 9.";
  if (name == key::kNotTo) return "Highest number of range that 'not_from' begins, such as 9.";
  if (name == key::kBelow) return "Number is below this one, such as 16; negative only with 'signed'.";
  return "Number is above this one, such as 100000; negative only with 'signed'.";
}

std::string_view describe(std::string_view name, ValueType type, const Kind* kind) {
  const StepKind step = kind ? kind->kind : StepKind::Decoded;
  if (name == key::kVersion) return "Format version of this file, write 1.";
  if (name == key::kName) return "Short name of trigger, such as \"Flash clock stops\".";
  if (name == key::kNote) return "Remarks for reader of file, such as \"watch reset after power on\".";
  if (name == key::kLines) {
    return "Names of lines and device channel of each, 0 to 31, such as {\"CLK\": 0, \"CS\": 1}. Every line name "
           "used in steps has to be listed here (schema cannot check that); unused names are allowed.";
  }
  if (name == key::kSteps) {
    return "Steps in order, 1 to 8, such as [{\"wait\": \"1 ms\"}]. Key may not be given twice in one object "
           "(schema cannot check that).";
  }
  if (name == key::kDecoders) {
    return "Decoders by name you choose (not empty; schema cannot check that), such as {\"flash\": {\"decoder\": "
           "\"spi\", \"clk\": \"CLK\", \"mosi\": \"MOSI\"}}. Beside 'decoder', 'inputs' and 'options' each key is "
           "channel of decoder and its value line name, or input of decoder and its value output of other decoder, "
           "such as {\"decoder\": \"spi_nor_flash\", \"in\": \"bus.transfers\"}; channels, inputs and options are named as for "
           "-P of bitoscope_cli. Decoders may not read each other in circle (schema cannot check that).";
  }
  if (name == key::kDecoder) return "Kind of decoder, such as \"spi\", \"i2c\" or \"uart\".";
  if (name == key::kInputs) {
    return "Inputs of decoder and outputs that they read, such as {\"in\": \"bus.transfers\"}; same as writing them "
           "beside channels, and needed only when line has name of output.";
  }
  if (name == key::kOptions) {
    return "Options of decoder that differ from its defaults, such as {\"cpol\": 1, \"wordsize\": 16}; decoder checks "
           "names and values.";
  }
  if (name == key::kDecoded) {
    return "Name of decoder listed in 'decoders', such as \"flash\"; needs 'row' and either 'items' or 'number_of'. "
           "Step completes where its last item ends.";
  }
  if (name == key::kRow) {
    return "Row of decoder lane that shows items, such as \"MOSI\"; upper and lower case are same. Row made from words "
           "of other row, such as \"MOSI bits\", is refused.";
  }
  if (name == key::kItems) {
    return "Items that follow each other directly in row, written as lane shows them, such as [\"9F\", \"??\"]. "
           "Entry is hex value with all its digits, ?? for any item, 4? for unknown digit, not 00, below 10, above 80, "
           "10 to 1F, or text in quotes for its bytes, such as \"\\\"ERR\\\"\"; row with several kinds of item takes "
           "kind in front, such as \"Address write 50\", or alone, such as \"NACK\"; x7 behind entry repeats it. At "
           "most 256 items in all (schema counts entries only). Marks such as start, stop and bits are skipped unless "
           "named.";
  }
  if (name == key::kNumberOf) {
    return "Number of items, 1 to 4, that together make one number, such as 3 for converter of 24 bits; needs one "
           "comparison.";
  }
  if (name == key::kKind) {
    return "Kind of items that make number, such as \"Data read\"; left out, all items with value count.";
  }
  if (name == key::kFirst) return "Which part of number comes first: high (as when left out) or low.";
  if (name == key::kSigned) return "Number is signed (two's complement) when true.";
  if (name == key::kStart) {
    return "Item that begins: \"any\" (as when left out), \"first\" for first one after step before, {\"item\": 3} for "
           "third one, or {\"item\": 1, \"every\": 4} for first, fifth, ninth one and so on.";
  }
  if (name == key::kItem) return "Number of item after step before, 1 is first one, such as 3.";
  if (name == key::kEvery) return "Begins again after so many items, such as 4.";
  if (type == ValueType::Limit) return describeLimit(name);
  if (name == key::kEdge) {
    return "Fires at edge. Line name together with 'direction', such as \"CS\", or object of line names and edges "
           "of which any one counts, such as {\"WR\": \"falling\", \"OE\": \"falling\"}.";
  }
  if (name == key::kPulse) return "Line whose pulse is measured, such as \"RESET\"; needs 'level' and width.";
  if (name == key::kInterval) {
    return "Line whose time from one edge to next one of same direction is measured, such as \"CLK\"; needs "
           "'direction' and width. 'longer_than' needs no first edge, so line that stands still is found.";
  }
  if (name == key::kQuiet) {
    return "Line or list of lines without any edge for time given by 'for', such as \"CLK\" or [\"SCL\", \"SDA\"].";
  }
  if (name == key::kPattern) {
    return "Levels of lines that hold at same sample, such as {\"CS\": \"low\"}; may be {} when 'value' is given. "
           "Needs one of 'when', 'for' or width.";
  }
  if (name == key::kEdgeCount) {
    return "Line whose edges are counted, such as \"CLK\"; needs 'direction', one count rule and one start of "
           "counting.";
  }
  if (name == key::kSetupHold) {
    return "Clock line whose data lines change too close to its edge, such as \"CLK\"; needs 'direction', 'data' "
           "and 'setup' or 'hold'.";
  }
  if (name == key::kWait) return "Time that passes after step before, such as \"10 ms\".";
  if (name == key::kAnyOf) {
    return "List of steps of which any one completes this step, such as [{\"wait\": \"1 ms\"}, {\"edge\": \"CS\", "
           "\"direction\": \"rising\"}]; keys 'within', 'not_before', 'while' and 'without' stand beside 'any_of', "
           "not inside it.";
  }
  if (name == key::kDirection) {
    return step == StepKind::Edge ? "Edge that counts: rising, falling or either; only when 'edge' is one line name."
                                  : "Edge that counts: rising, falling or either.";
  }
  if (name == key::kAllWithin) {
    return "All listed edges have to happen within this time of each other, such as \"5 ns\"; \"0 ns\" is same "
           "sample.";
  }
  if (name == key::kLevels) return "Levels that hold at edge, such as {\"CS\": \"low\"}.";
  if (name == key::kValue) {
    return "Number on several lines, such as {\"bus\": [\"A0\", \"A1\", \"A2\"], \"is\": 5}; takes exactly one "
           "comparison. Comparison that no value of bus, or every one, can meet is refused (schema cannot check that).";
  }
  if (name == key::kReadAfter) {
    return "Levels and value are read this time after edge, such as \"20 ns\"; at most 9'223'372'036'854'775'807 ps "
           "(schema cannot check that).";
  }
  if (name == key::kReadBefore) {
    return "Levels and value are read this time before edge, such as \"20 ns\"; at most 9'223'372'036'854'775'807 ps "
           "(schema cannot check that).";
  }
  if (name == key::kLevel) return "Level of pulse: low or high.";
  if (name == key::kShorterThan) return "Lasted less than this time, such as \"10 us\".";
  if (name == key::kLongerThan) {
    return "Lasts more than this time, such as \"200 us\"; fires when time has passed, not at end.";
  }
  if (type == ValueType::TimePair) {
    return name == key::kBetween
               ? "Lasted from first time to second one, such as [\"1 us\", \"2 us\"]; first may not be above second "
                 "(schema cannot check that)."
               : "Lasted less than first time or more than second one, such as [\"1 us\", \"2 us\"]; first may not "
                 "be above second (schema cannot check that).";
  }
  if (name == key::kFor) {
    return step == StepKind::Quiet ? "Time without edge, such as \"200 us\"."
                                   : "Pattern holds for this time, such as \"3 us\"; fires when time has passed.";
  }
  if (name == key::kWhen) {
    return "Moment of pattern: is (it holds), entered (it begins to hold) or left (it stops to hold).";
  }
  if (name == key::kNumber) {
    return "Fires at this edge of counting, such as 8; whole number without decimal point (schema cannot check that).";
  }
  if (name == key::kFewerThan) {
    return "Fires when counting ends with fewer edges than this, such as 8; whole number without decimal point "
           "(schema cannot check that).";
  }
  if (name == key::kMoreThan) {
    return "Fires at first edge above this number, such as 8; whole number without decimal point (schema cannot "
           "check that).";
  }
  if (type == ValueType::CountPair) {
    return name == key::kBetween
               ? "Fires when counting ends with number of edges from first to second, such as [8, 9]; whole numbers "
                 "without decimal point, first may not be above second (schema cannot check that)."
               : "Fires when number of edges is below first or above second number, such as [8, 8]; first may not be "
                 "above second (schema cannot check that).";
  }
  if (name == key::kAfterPause) {
    return "Counting begins with first edge after this time without edge, such as \"1 us\"; this edge counts too.";
  }
  if (name == key::kAfterStepBefore) {
    return "Counting begins when step before has completed; only 'number' and 'more_than' go with it. Write true.";
  }
  if (name == key::kBetweenEdgesOf) {
    return "Edges are counted between two edges of another line, such as {\"CS\": \"falling\"}.";
  }
  if (name == key::kWhileLevel) {
    return "Edges are counted while another line has this level, such as {\"CS\": \"low\"}.";
  }
  if (name == key::kData) return "Data line or list of data lines, such as [\"D0\", \"D1\"].";
  if (name == key::kSetup) {
    return "Data may not change later than this time before clock edge, such as \"5 ns\"; \"0 ns\" is not checked, "
           "and 'setup' and 'hold' may not both be 0.";
  }
  if (name == key::kHold) {
    return "Data may not change earlier than this time after clock edge, such as \"2 ns\"; \"0 ns\" is not checked.";
  }
  if (name == key::kWithin) {
    return "Step completes at most this long after step before (for first step: after Run), such as \"5 ms\". It "
           "may not be shorter than time step itself takes, nor than 'not_before' (schema cannot check that).";
  }
  if (name == key::kNotBefore) {
    return "Step completes at least this long after step before, such as \"1 us\"; state that lasts, such as "
           "'quiet', completes it at that time when it began earlier. May not be above 'within' (schema cannot "
           "check that).";
  }
  if (name == key::kWhile) return "Levels that hold all time since step before, such as {\"CS\": \"low\"}.";
  if (name == key::kWithout) return "Edges that may not happen since step before, such as {\"SDA\": \"either\"}.";
  if (name == key::kBus) return "Lines of number, lowest bit first, 1 to 32, such as [\"A0\", \"A1\"].";
  if (name == key::kIs) return "Bus equals this number, such as 5 or \"0x3F\".";
  if (name == key::kIsNot) return "Bus differs from this number, such as 5 or \"0x3F\".";
  if (name == key::kFrom) {
    return "Bus is from this number to 'to', such as 2; needs 'to', and may not be above it (schema cannot check "
           "that).";
  }
  if (name == key::kNotFrom) {
    return "Bus is outside this number to 'not_to', such as 2; needs 'not_to', and may not be above it.";
  }
  if (name == key::kTo) return "Highest number of range that 'from' begins, such as 9.";
  if (name == key::kNotTo) return "Highest number of range that 'not_from' begins, such as 9.";
  if (name == key::kBelow) return "Bus is below this number, such as 16 or \"0x10\"; above 0.";
  return "Bus is above this number, such as 16 or \"0x10\".";
}

std::string timePattern(bool nonZero) {
  constexpr std::string_view kSpace = "[ \\t\\r\\n]*";
  std::string units;
  for (const TimeUnit& unit : kTimeUnits) {
    uint64_t rest = unit.picoseconds;
    size_t decimals = 0;
    for (; rest % 10 == 0; rest /= 10) ++decimals;
    std::string fraction = "[0-9']*";
    if (rest == 1) {
      fraction = decimals == 0 ? std::string("[0']*") : std::format("'*(?:[0-9]'*){{0,{}}}(?:0'*)*", decimals);
    }
    units += std::format("{}[0-9']*(?:\\.{})?{}{}", units.empty() ? "" : "|", fraction, kSpace, unit.name);
  }
  return std::format("^{}(?=[.']*[0-9]){}(?:{}){}$", kSpace, nonZero ? "(?=[0.']*[1-9])" : "", units, kSpace);
}

Json timeRule(bool nonZero) {
  return Json{{"description", timeHelp()}, {"type", "string"}, {"pattern", timePattern(nonZero)}};
}

Json numberRule(bool nonZero) {
  Json integer{{"type", "integer"}, {"minimum", nonZero ? 1 : 0}, {"maximum", kMostNumber}};
  const std::string_view hex = nonZero ? "^0[xX](?=[0']*[1-9a-fA-F])'*(?:0'*)*(?:[0-9a-fA-F]'*){1,8}$"
                                       : "^0[xX]'*(?:0'*)*(?:[0-9a-fA-F]'*){1,8}$";
  Json text{{"type", "string"}, {"pattern", hex}};
  return Json{{"description", "Whole number from 0 to 4'294'967'295 written without decimal point, or hex number "
                              "as text, such as 63 or \"0x3F\"."},
              {"anyOf", Json::array({std::move(integer), std::move(text)})}};
}

Json limitRule() {
  using Limits = std::numeric_limits<int64_t>;
  Json integer{{"type", "integer"}, {"minimum", (Limits::min)()}, {"maximum", (Limits::max)()}};
  Json text{{"type", "string"},
            {"pattern", "^0[xX]'*(?:0'*)*(?:[0-7]'*(?:[0-9a-fA-F]'*){15}|(?:[0-9a-fA-F]'*){1,15})$"}};
  return Json{{"description", "Whole number written without decimal point, or hex number as text, such as -63 or "
                              "\"0x3F\"."},
              {"anyOf", Json::array({std::move(integer), std::move(text)})}};
}

Json labelRule() { return Json{{"type", "string"}, {"pattern", R"(^[^\x00-\x1F\x7F]+$)"}}; }

Json itemTextRule() {
  return Json{{"type", "string"},
              {"pattern", R"(^(?=[ ,]*[^ ,])[^\x00-\x1F\x7F]+$)"},
              {"maxLength", trigger_items::kMostAskedCharacters}};
}

Json reference(std::string_view name) { return Json{{"$ref", std::format("#/$defs/{}", name)}}; }

Json countRule(uint32_t least) { return Json{{"type", "integer"}, {"minimum", least}, {"maximum", kMostNumber}}; }

Json listOf(Json item, size_t least, size_t most = 0) {
  Json list{{"type", "array"}, {"items", std::move(item)}};
  if (least > 0) list["minItems"] = least;
  if (most > 0) list["maxItems"] = most;
  return list;
}

template <typename Words, typename Text>
Json wordRule(const Words& words, Text text) {
  Json names = Json::array();
  for (const auto& word : words) names.push_back(text(word));
  return Json{{"enum", std::move(names)}};
}

Json oneName(std::string_view word) {
  return Json{{"type", "object"}, {"minProperties", 1}, {"maxProperties", 1},
              {"additionalProperties", reference(word)}};
}

Json lineMap(std::string_view word, size_t least) {
  Json map{{"type", "object"},
           {"maxProperties", trigger_row::kMostLines},
           {"additionalProperties", reference(word)}};
  Json list = listOf(oneName(word), least, trigger_row::kMostLines);
  if (least > 0) map["minProperties"] = least;
  return Json{{"anyOf", Json::array({std::move(map), std::move(list)})}};
}

Json lineNamesRule() {
  return Json{{"anyOf", Json::array({reference("line_name"),
                                     listOf(reference("line_name"), 1, trigger_row::kMostLines)})}};
}

Json objectOf(std::span<const KeyGroup> groups, const Kind* kind, std::string_view what);

Json valueRule(const Key& key, const Kind* kind) {
  const bool nonZeroTime = key.type == ValueType::Time && key.name != key::kAllWithin &&
                           key.name != key::kReadAfter && key.name != key::kReadBefore && key.name != key::kSetup &&
                           key.name != key::kHold;
  switch (key.type) {
    case ValueType::Version:
      return Json{{"const", format::kFormatVersion}};
    case ValueType::Text:
      return Json{{"type", "string"}};
    case ValueType::Lines:
      return Json{{"type", "object"},
                  {"maxProperties", trigger_row::kMostLines},
                  {"additionalProperties",
                   {{"type", "integer"}, {"minimum", 0}, {"maximum", format::kMostChannel}}}};
    case ValueType::Steps:
      return listOf(reference("step"), 1, trigger_row::kMaxSteps);
    case ValueType::LineName:
      return reference("line_name");
    case ValueType::LineNames:
      return lineNamesRule();
    case ValueType::Edges: {
      Json rule = lineMap("direction", 1);
      rule["anyOf"].insert(rule["anyOf"].begin(), reference("line_name"));
      return rule;
    }
    case ValueType::Direction:
      return reference("direction");
    case ValueType::Level:
      return reference("level");
    case ValueType::Time:
      return reference(nonZeroTime ? "nonzero_time" : "time");
    case ValueType::TimePair:
      return listOf(reference("nonzero_time"), 2, 2);
    case ValueType::Count:
      return countRule(key.name == key::kMoreThan ? 0 : 1);
    case ValueType::CountPair:
      return listOf(countRule(0), 2, 2);
    case ValueType::True:
      return Json{{"const", true}};
    case ValueType::Levels:
      return lineMap("level", 0);
    case ValueType::EdgeSet:
      return lineMap("direction", 0);
    case ValueType::OneEdge:
      return oneName("direction");
    case ValueType::OneLevel:
      return oneName("level");
    case ValueType::Value:
      return objectOf(format::valueKeys(), kind, key::kValue);
    case ValueType::Number:
      return reference(key.name == key::kBelow ? "nonzero_number" : "number");
    case ValueType::When:
      return wordRule(format::kWhenWords, [](const format::WhenWord& word) { return word.word; });
    case ValueType::Parts: {
      Json notInside = Json::array();
      for (const KeyGroup& group : format::commonKeys()) {
        for (const Key& common : group.keys) notInside.push_back({{"required", {common.name}}});
      }
      notInside.push_back({{"required", {key::kAnyOf}}});
      Json part = reference("step");
      part["not"] = {{"anyOf", std::move(notInside)}};
      return listOf(std::move(part), 1, trigger_row::kMostParts);
    }
    case ValueType::Label: {
      Json rule = labelRule();
      if (key.name != key::kDecoder) rule["maxLength"] = trigger_items::kMostAskedCharacters;
      return rule;
    }
    case ValueType::Decoders:
      return Json{{"type", "object"},
                  {"maxProperties", trigger_row::kMostDecoders},
                  {"additionalProperties", reference("decoder")}};
    case ValueType::DecoderOptions: {
      const Json textOrNumber{{"anyOf", Json::array({Json{{"type", "string"}}, Json{{"type", "integer"}}})}};
      return Json{{"type", "object"}, {"additionalProperties", textOrNumber}};
    }
    case ValueType::DecoderInputs:
      return Json{{"type", "object"},
                  {"maxProperties", trigger_row::kMostDecoders},
                  {"additionalProperties", {{"type", "string"}, {"pattern", "\\.[^.]+$"}}}};
    case ValueType::DecoderName:
      return reference("decoder_name");
    case ValueType::Items:
      return Json{{"anyOf", Json::array({reference("item_text"),
                                         listOf(reference("item_text"), 1, trigger_items::kMostItems)})}};
    case ValueType::ItemCount:
      return Json{{"type", "integer"}, {"minimum", 1}, {"maximum", trigger_items::kMostNumberItems}};
    case ValueType::Flag:
      return Json{{"type", "boolean"}};
    case ValueType::Start: {
      const Json words{{"enum", {format::kStartAny, format::kStartFirst}}};
      return Json{{"anyOf", Json::array({words, objectOf(format::startKeys(), nullptr, key::kStart)})}};
    }
    case ValueType::ItemNumber:
      return Json{{"type", "integer"}, {"minimum", 1}, {"maximum", trigger_items::kMostItemNumber}};
    case ValueType::ItemStride:
      return Json{{"type", "integer"}, {"minimum", 1}, {"maximum", trigger_items::kMostEvery}};
    case ValueType::Limit:
      return reference("limit");
  }
  return Json::object();
}

Json property(const Key& key, const Kind* kind) {
  Json rule{{"description", describe(key.name, key.type, kind)}};
  rule.update(valueRule(key, kind));
  return rule;
}

void addGroup(const KeyGroup& group, const Kind* kind, Json& object, Json& conditions) {
  std::vector<std::string_view> names;
  for (const Key& key : group.keys) {
    names.push_back(key.name);
    object["properties"][nameOf(key.name)] = property(key, kind);
    if (!key.needs.empty()) object["dependentRequired"][nameOf(key.name)] = {key.needs};
  }
  for (size_t i = 0; i < names.size(); ++i) {
    for (size_t j = i + 1; j < names.size(); ++j) {
      conditions.push_back({{"not", {{"required", {names[i], names[j]}}}}});
    }
  }
  if (group.rule == Rule::ExactlyOne && !names.empty()) {
    if (names.size() == 1) {
      object["required"].push_back(names[0]);
    } else {
      Json choices = Json::array();
      for (const std::string_view name : names) choices.push_back({{"required", {name}}});
      conditions.push_back({{"anyOf", std::move(choices)}});
    }
  }
  if (group.rule == Rule::ExactlyOneBesideNumber) {
    Json choices = Json::array();
    for (const std::string_view name : names) choices.push_back({{"required", {name}}});
    const Json one{{"anyOf", std::move(choices)}};
    conditions.push_back({{"if", {{"required", {key::kNumberOf}}}}, {"then", one}, {"else", {{"not", one}}}});
  }
  if (group.rule == Rule::ExactlyOneWithLineName && kind) {
    const Json needed{{"required", {names[0]}}};
    conditions.push_back({{"if", {{"properties", {{nameOf(kind->key.name), {{"type", "string"}}}}}}},
                          {"then", needed},
                          {"else", {{"not", needed}}}});
  }
}

Json objectOf(std::span<const KeyGroup> groups, const Kind* kind, std::string_view what) {
  Json object{{"type", "object"}, {"properties", Json::object()}, {"required", Json::array()}};
  Json conditions = Json::array();
  for (const KeyGroup& group : groups) addGroup(group, what == key::kValue ? nullptr : kind, object, conditions);
  object["additionalProperties"] = false;
  if (!conditions.empty()) object["allOf"] = std::move(conditions);
  return object;
}

Json when(std::string_view present, Json then) {
  return Json{{"if", {{"required", {present}}}}, {"then", std::move(then)}};
}

void addKindConditions(StepKind kind, Json& conditions) {
  if (kind == StepKind::Pattern) {
    const Json empty{{"anyOf", Json::array({Json{{"type", "object"}, {"maxProperties", 0}},
                                            Json{{"type", "array"}, {"maxItems", 0}}})}};
    conditions.push_back({{"if", {{"properties", {{nameOf(key::kPattern), empty}}}}},
                          {"then", {{"required", {key::kValue}}}}});
  }
  if (kind == StepKind::EdgeCount) {
    Json onlyNumberAndMore = Json::array();
    for (const std::string_view name : {key::kFewerThan, key::kBetween, key::kOutside}) {
      onlyNumberAndMore.push_back({{"not", {{"required", {name}}}}});
    }
    conditions.push_back(when(key::kAfterStepBefore, {{"allOf", std::move(onlyNumberAndMore)}}));
    conditions.push_back(when(key::kAfterPause, {{"properties", {{nameOf(key::kFewerThan), {{"minimum", 2}}}}}}));
  }
  if (kind == StepKind::SetupHold) {
    Json sides = Json::array();
    for (const std::string_view name : {key::kSetup, key::kHold}) {
      sides.push_back({{"required", {name}}, {"properties", {{nameOf(name), reference("nonzero_time")}}}});
    }
    conditions.push_back({{"anyOf", std::move(sides)}});
  }
}

std::string definitionName(const Kind& kind) { return std::format("{}_step", kind.key.name); }

Json stepRule(const Kind& kind) {
  Json object{{"type", "object"}, {"properties", Json::object()}, {"required", {kind.key.name}}};
  Json conditions = Json::array();
  object["properties"][nameOf(kind.key.name)] = property(kind.key, &kind);
  for (const KeyGroup& group : kind.groups) addGroup(group, &kind, object, conditions);
  for (const KeyGroup& group : format::commonKeys()) addGroup(group, &kind, object, conditions);
  addKindConditions(kind.kind, conditions);
  object["additionalProperties"] = false;
  if (!conditions.empty()) object["allOf"] = std::move(conditions);
  return object;
}

Json definitions() {
  Json defs{
      {"line_name", {{"description", "Name listed under 'lines', such as \"CS\"."}, {"type", "string"}}},
      {"line_or_output",
       {{"description",
         "Name listed under 'lines', such as \"CS\", or output of other decoder, such as \"bus.transfers\"."},
        {"type", "string"}}},
      {"direction", wordRule(format::kDirectionWords, [](const format::DirectionWord& word) { return word.word; })},
      {"level", wordRule(format::kLevelWords, [](const format::LevelWord& word) { return word.word; })},
      {"time", timeRule(false)},
      {"nonzero_time", timeRule(true)},
      {"number", numberRule(false)},
      {"nonzero_number", numberRule(true)},
      {"limit", limitRule()},
      {"item_text", itemTextRule()},
      {"decoder_name", {{"description", "Name listed under 'decoders', such as \"flash\"."}, {"type", "string"}}},
  };
  Json decoder = objectOf(format::decoderKeys(), nullptr, key::kDecoders);
  decoder["additionalProperties"] = reference("line_or_output");
  defs["decoder"] = std::move(decoder);
  Json choices = Json::array();
  for (const Kind& kind : format::stepKinds()) {
    choices.push_back(reference(definitionName(kind)));
    defs[definitionName(kind)] = stepRule(kind);
  }
  defs["step"] = {{"description", "One step: exactly one key names its kind."}, {"oneOf", std::move(choices)}};
  return defs;
}

}

std::string triggerSchema() {
  Json schema{{"$schema", "https://json-schema.org/draft/2020-12/schema"},
              {"$id", std::format("urn:bitoscope:trigger:{}", format::kFormatVersion)},
              {"title", "bitoscope trigger file"},
              {"description", kDescription}};
  schema.update(objectOf(format::triggerKeys(), nullptr, "trigger"));
  Json examples = Json::array();
  for (const std::string_view example : kExamples) examples.push_back(Json::parse(example));
  schema["examples"] = std::move(examples);
  schema["$defs"] = definitions();
  return std::format("{}\n", schema.dump(2, ' ', true));
}

}
