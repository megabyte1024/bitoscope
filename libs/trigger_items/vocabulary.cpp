/*
 * SPDX-License-Identifier: MIT
 */

#include "vocabulary.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace bitoscope::trigger_items {

namespace {

constexpr uint32_t kAddressBits = 7;

uint32_t optionBits(const std::string& option, std::span<const decode::OptionSpec> options,
                    const decode::OptionMap& chosen) {
  std::string_view text;
  if (const auto it = chosen.find(option); it != chosen.end()) {
    text = it->second;
  } else {
    const auto spec = std::ranges::find(options, option, &decode::OptionSpec::name);
    if (spec != options.end()) text = spec->default_value;
  }
  uint32_t bits = 0;
  std::from_chars(text.data(), text.data() + text.size(), bits);
  return bits;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

}

bool Kind::canBeIn(uint32_t row) const { return rows.empty() || std::ranges::find(rows, row) != rows.end(); }

const Kind* Vocabulary::kind(uint32_t wanted) const {
  const auto it = std::ranges::find(kinds, wanted, &Kind::id);
  return it == kinds.end() ? nullptr : &*it;
}

Vocabulary vocabularyOf(std::span<const decode::AnnotationClass> classes,
                        std::span<const decode::AnnotationRow> rows, std::span<const decode::OptionSpec> options,
                        const decode::OptionMap& chosen) {
  using decode::AnnotationRole;
  using decode::ValueFormatKind;
  Vocabulary vocabulary;
  vocabulary.rows.assign(rows.begin(), rows.end());
  for (const decode::AnnotationClass& cls : classes) {
    Kind kind{.id = cls.id, .name = cls.name};
    kind.rows = cls.rows;
    kind.framing = cls.role == AnnotationRole::Start || cls.role == AnnotationRole::Stop ||
                   cls.role == AnnotationRole::Bit;
    const ValueFormatKind format = cls.format.kind;
    kind.hasValue = format == ValueFormatKind::Hex || format == ValueFormatKind::Address7 ||
                    format == ValueFormatKind::Decimal;
    if (format == ValueFormatKind::Address7) kind.bits = kAddressBits;
    if (format == ValueFormatKind::Hex) {
      kind.bits = cls.format.hex_digits_option.empty()
                      ? 4 * cls.format.hex_min_digits
                      : optionBits(cls.format.hex_digits_option, options, chosen);
    }
    vocabulary.kinds.push_back(std::move(kind));
  }
  return vocabulary;
}

Vocabulary vocabularyOf(const decode::Decoder& configured) {
  Vocabulary vocabulary = vocabularyOf(configured.annotationClasses(), configured.rows(), configured.options(),
                                       configured.resolvedOptions());
  vocabulary.decoder = decode::displayOf(configured);
  vocabulary.id = configured.name();
  vocabulary.settings = decode::SettingNames(configured);
  for (const decode::RowSource& made : configured.rowSources()) {
    const auto source = std::ranges::find(vocabulary.rows, made.source_row, &decode::AnnotationRow::id);
    const std::string name = source == vocabulary.rows.end() ? std::to_string(made.source_row) : source->name;
    vocabulary.made.push_back({made.row, name});
  }
  return vocabulary;
}

void leaveOutUnbound(Vocabulary& vocabulary, std::span<const std::string> bound, std::string_view decoder) {
  for (const decode::AnnotationRow& row : vocabulary.rows) {
    if (row.requires_channel.empty() || std::ranges::find(bound, row.requires_channel) != bound.end()) continue;
    vocabulary.unbound.push_back({row.id, row.requires_channel, std::string(decoder)});
  }
}

std::optional<std::string> whyNoTrigger(const Vocabulary& vocabulary, const decode::AnnotationRow& row) {
  const auto unbound = std::ranges::find(vocabulary.unbound, row.id, &UnboundRow::row);
  if (unbound != vocabulary.unbound.end()) {
    return std::format("row '{}' needs line '{}' of decoder '{}'", row.name, unbound->channel, unbound->decoder);
  }
  const auto made = std::ranges::find(vocabulary.made, row.id, &MadeRow::row);
  if (made != vocabulary.made.end()) {
    return std::format("row '{}' is made from words of row '{}': trigger on row '{}'", row.name, made->source,
                       made->source);
  }
  if (row.told_late) {
    return std::format("row '{}' of decoder '{}' comes any time after it has ended, too late for trigger: trigger on "
                       "other row",
                       row.name, vocabulary.id);
  }
  return std::nullopt;
}

std::expected<uint32_t, std::string> rowNamed(const Vocabulary& vocabulary, std::string_view name) {
  std::string names;
  for (const decode::AnnotationRow& row : vocabulary.rows) {
    auto refusal = whyNoTrigger(vocabulary, row);
    if (sameName(row.name, name)) {
      if (refusal) return std::unexpected(std::move(*refusal));
      return row.id;
    }
    if (!refusal) names += std::format("{}{}", names.empty() ? "" : ", ", row.name);
  }
  return std::unexpected(std::format("no row is named '{}'; rows: {}", name, names));
}

bool sameName(std::string_view a, std::string_view b) {
  return std::ranges::equal(a, b, {}, lower, lower);
}

}
