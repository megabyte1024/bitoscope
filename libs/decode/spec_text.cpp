/*
 * SPDX-License-Identifier: MIT
 */

#include "spec_text.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <ranges>

namespace bitoscope::decode {

namespace {

constexpr std::string_view kQuotedValue = "= \"";

bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

struct Item {
  std::string plain;
  std::optional<std::string> quoted;
};

std::expected<std::string, std::string> takeQuoted(std::string_view& rest) {
  std::string value;
  for (size_t at = 0; at < rest.size(); ++at) {
    if (rest[at] == '"') {
      rest.remove_prefix(at + 1);
      return value;
    }
    if (rest[at] == '\\' && at + 1 < rest.size()) ++at;
    value += rest[at];
  }
  return std::unexpected("decoder spec has value in quotes without closing quote");
}

std::expected<std::vector<Item>, std::string> itemsOf(std::string_view text) {
  std::vector<Item> items(1);
  for (std::string_view rest = text; !rest.empty();) {
    Item& item = items.back();
    const char c = rest.front();
    if (c == ':') {
      items.emplace_back();
      rest.remove_prefix(1);
      continue;
    }
    if (item.quoted) return std::unexpected("decoder spec has text after closing quote of value");
    if (rest.starts_with(kQuotedValue) && !item.plain.contains('=')) {
      rest.remove_prefix(kQuotedValue.size());
      auto value = takeQuoted(rest);
      if (!value) return std::unexpected(std::move(value.error()));
      item.plain += '=';
      item.quoted = std::move(*value);
      continue;
    }
    if (isSpace(c)) return std::unexpected(std::format("decoder spec '{}' contains whitespace", text));
    if (c == ',') {
      return std::unexpected(std::format(
          "'{}': comma does not stack decoders; give each decoder its own -P and bind upper one's "
          "input with in=ID.OUTPUT, e.g. -P uart:id=link:rx=D1 -P cobs:in=link.rx",
          text));
    }
    item.plain += c;
    rest.remove_prefix(1);
  }
  return items;
}

std::string quoted(std::string_view value) {
  std::string out = " \"";
  for (const char c : value) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + '"';
}

}

std::expected<DecoderSpec, std::string> parseDecoderSpec(std::string_view text) {
  if (text.empty()) return std::unexpected("decoder spec is empty");
  const auto items = itemsOf(text);
  if (!items) return std::unexpected(items.error());

  DecoderSpec spec;
  spec.name = items->front().plain;
  if (spec.name.empty()) return std::unexpected("decoder spec has no decoder name");
  if (items->front().quoted) return std::unexpected(std::format("'{}' is not decoder name", spec.name));

  for (const Item& each : *items | std::views::drop(1)) {
    const std::string_view item = each.plain;
    if (item.empty()) return std::unexpected("decoder spec has empty item (stray ':')");
    const size_t eq = item.find('=');
    if (eq == std::string_view::npos) {
      return std::unexpected(std::format("'{}' needs value: write {}=VALUE", item, item));
    }
    std::string key(item.substr(0, eq));
    std::string value = each.quoted.value_or(std::string(item.substr(eq + 1)));
    if (key.empty()) return std::unexpected(std::format("'{}' has no key before '='", item));
    if (value.empty() && !each.quoted) return std::unexpected(std::format("'{}' has no value after '='", item));
    if (std::ranges::contains(spec.settings, key, &std::pair<std::string, std::string>::first)) {
      return std::unexpected(std::format("'{}' is given twice", key));
    }
    spec.settings.emplace_back(std::move(key), std::move(value));
  }
  return spec;
}

std::string settingsText(const DecoderSpec& spec) {
  std::string out;
  for (const auto& [key, value] : spec.settings) {
    if (!out.empty()) out += ':';
    out += key + '=' + (!value.empty() && fitsSpecValue(value) ? value : quoted(value));
  }
  return out;
}

std::string specText(const DecoderSpec& spec) {
  return spec.settings.empty() ? spec.name : spec.name + ':' + settingsText(spec);
}

bool fitsSpecValue(std::string_view text) {
  return std::ranges::none_of(text, [](char c) { return c == ',' || c == ':' || isSpace(c); });
}

bool fitsSpecKey(std::string_view text) { return fitsSpecValue(text) && !text.contains('='); }

}
