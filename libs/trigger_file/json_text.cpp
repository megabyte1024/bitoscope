/*
 * SPDX-License-Identifier: MIT
 */

#include "json_text.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <set>
#include <vector>

#include "format_keys.h"
#include "message_text.h"
#include "numbers_as_text.h"

namespace bitoscope::trigger_file {

namespace {

using Json = nlohmann::ordered_json;

constexpr size_t kMostLevels = 32;
constexpr size_t kMostEntries = 1'000;
constexpr size_t kColumns = 120;
constexpr std::string_view kByteOrderMark = "\xEF\xBB\xBF";

bool beginsCharacter(char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }

std::string placeText(std::string_view text, size_t offset) {
  const std::string_view before = text.substr(0, std::min(offset, text.size()));
  const size_t line = 1 + static_cast<size_t>(std::ranges::count(before, '\n'));
  const size_t lineStart = before.rfind('\n') + 1;
  const size_t column = 1 + static_cast<size_t>(std::ranges::count_if(before.substr(lineStart), beginsCharacter));
  return std::format("line {}, column {}", line, column);
}

std::string_view faultOf(std::string_view library) {
  const auto has = [&](std::string_view part) { return library.find(part) != std::string_view::npos; };
  if (has("number overflow")) return "number is too large";
  if (has("; expected end of input")) return "text goes on after end of trigger";
  if (has("control character")) return "string has line break or tab; write \\n or \\t";
  if (has("missing closing quote")) return "closing quote is missing";
  if (has("ill-formed UTF-8")) return "text is not valid UTF-8";
  if (has("invalid string")) return "string has broken '\\' sequence";
  if (has("parsing object key")) return "name in double quotes is expected";
  if (has("invalid number")) return "number is not written right";
  if (has("unexpected end of input")) return "text ends too early";
  if (has("invalid literal")) return "word is not known; text goes in double quotes";
  if (has("; expected ']'") || has("; expected '}'")) return "comma or closing bracket is missing";
  if (has("; expected ':'")) return "':' is missing after name";
  return "value is missing";
}

class Scan final : public nlohmann::json_sax<Json> {
 public:
  explicit Scan(std::string_view text) : text_(text) {}

  bool null() override { return value(); }
  bool boolean(bool) override { return value(); }
  bool number_integer(number_integer_t) override { return value(); }
  bool number_unsigned(number_unsigned_t) override { return value(); }
  bool number_float(number_float_t, const string_t&) override { return value(); }
  bool string(string_t&) override { return value(); }
  bool binary(binary_t&) override { return value(); }
  bool start_object(std::size_t) override { return open(false); }
  bool start_array(std::size_t) override { return open(true); }
  bool end_object() override { return close(); }
  bool end_array() override { return close(); }

  bool key(string_t& name) override {
    Level& level = levels_.back();
    if (!level.names.insert(name).second) {
      problem_ = {stepNow(), std::format("'{}' is given twice in one object", shownText(name))};
      return false;
    }
    level.name = name;
    return fits(level.names.size());
  }

  bool parse_error(std::size_t position, const std::string& token, const Json::exception& error) override {
    const std::string_view library = error.what();
    const auto has = [&](std::string_view part) { return library.find(part) != std::string_view::npos; };
    const bool wholeToken = has("number overflow") || (has("unexpected ") && has("literal; expected"));
    const size_t back = wholeToken ? token.size() : 1;
    const size_t offset = position >= back ? position - back : 0;
    problem_ = {std::nullopt, std::format("{}: {}", placeText(text_, offset), faultOf(library))};
    return false;
  }

  const TextProblem& problem() const { return problem_; }

 private:
  struct Level {
    bool array = false;
    size_t count = 0;
    std::string name;
    std::set<std::string> names;
  };

  bool value() { return levels_.empty() || fits(++levels_.back().count); }

  bool fits(size_t entries) {
    if (entries <= kMostEntries) return true;
    const bool named = levels_.size() > 1 && !levels_[levels_.size() - 2].array;
    const std::string what = named ? std::format("'{}'", shownText(levels_[levels_.size() - 2].name)) : "trigger";
    problem_ = {stepNow(), std::format("{} has more than {} entries", what, display_text::withThousands(kMostEntries))};
    return false;
  }

  bool open(bool array) {
    if (!value()) return false;
    if (levels_.size() == kMostLevels) {
      problem_ = {std::nullopt, std::format("nesting is deeper than {} levels", kMostLevels)};
      return false;
    }
    levels_.push_back({array, 0, {}, {}});
    return true;
  }

  bool close() {
    levels_.pop_back();
    return true;
  }

  std::optional<size_t> stepNow() const {
    if (levels_.size() < 3 || levels_[0].name != format::key::kSteps || !levels_[1].array) return std::nullopt;
    return levels_[1].count - 1;
  }

  std::string_view text_;
  std::vector<Level> levels_;
  TextProblem problem_;
};

std::string dumped(const Json& value) { return value.dump(-1, ' ', false, Json::error_handler_t::replace); }

std::string inlineText(const Json& value) {
  if (!value.is_structured()) return dumped(value);
  const bool object = value.is_object();
  std::string text(1, object ? '{' : '[');
  for (auto it = value.begin(); it != value.end(); ++it) {
    if (it != value.begin()) text += ", ";
    if (object) text += std::format("{}: ", dumped(it.key()));
    text += inlineText(*it);
  }
  text += object ? '}' : ']';
  return text;
}

void render(const Json& value, size_t indent, size_t used, bool broken, std::string& out) {
  const std::string oneLine = inlineText(value);
  const size_t width = static_cast<size_t>(std::ranges::count_if(oneLine, beginsCharacter));
  constexpr size_t kComma = 1;
  if (!value.is_structured() || value.empty() || (!broken && used + width + kComma <= kColumns)) {
    out += oneLine;
    return;
  }
  const bool object = value.is_object();
  out += object ? '{' : '[';
  const std::string pad(indent + 2, ' ');
  for (auto it = value.begin(); it != value.end(); ++it) {
    out += it != value.begin() ? ",\n" : "\n";
    const std::string prefix = object ? std::format("{}{}: ", pad, dumped(it.key())) : pad;
    out += prefix;
    const bool steps = object && indent == 0 && it.key() == format::key::kSteps;
    render(*it, indent + 2, static_cast<size_t>(std::ranges::count_if(prefix, beginsCharacter)), steps, out);
  }
  out += std::format("\n{}{}", std::string(indent, ' '), object ? '}' : ']');
}

}

std::expected<Json, TextProblem> parseJsonText(std::string_view text) {
  if (text.starts_with(kByteOrderMark)) text.remove_prefix(kByteOrderMark.size());
  if (text.find_first_not_of(" \t\r\n") == std::string_view::npos) {
    return std::unexpected(TextProblem{std::nullopt, "trigger is empty"});
  }
  if (const size_t zero = text.find('\0'); zero != std::string_view::npos) {
    return std::unexpected(
        TextProblem{std::nullopt, std::format("{}: byte 0 is not allowed in text", placeText(text, zero))});
  }
  Scan scan(text);
  if (!Json::sax_parse(text.begin(), text.end(), &scan)) return std::unexpected(scan.problem());
  return Json::parse(text.begin(), text.end(), nullptr, false);
}

std::string writeJsonText(const Json& object) {
  std::string out;
  render(object, 0, 0, true, out);
  out += '\n';
  return out;
}

}
