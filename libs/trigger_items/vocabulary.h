/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "decoder.h"
#include "setting_names.h"

namespace bitoscope::trigger_items {

struct Kind {
  uint32_t id = 0;
  std::string name;
  bool hasValue = false;
  uint32_t bits = 0;
  bool framing = false;
  std::vector<uint32_t> rows{};

  bool canBeIn(uint32_t row) const;

  uint32_t digits() const { return (bits + 3) / 4; }
};

struct MadeRow {
  uint32_t row = 0;
  std::string source;
};

struct UnboundRow {
  uint32_t row = 0;
  std::string channel;
  std::string decoder;
};

struct Vocabulary {
  std::vector<decode::AnnotationRow> rows;
  std::vector<Kind> kinds;
  std::vector<MadeRow> made{};
  std::string decoder{};
  std::vector<UnboundRow> unbound{};
  std::string id{};
  decode::SettingNames settings{};

  const Kind* kind(uint32_t wanted) const;
};

Vocabulary vocabularyOf(std::span<const decode::AnnotationClass> classes,
                        std::span<const decode::AnnotationRow> rows, std::span<const decode::OptionSpec> options,
                        const decode::OptionMap& chosen);

Vocabulary vocabularyOf(const decode::Decoder& configured);

void leaveOutUnbound(Vocabulary& vocabulary, std::span<const std::string> bound, std::string_view decoder);

std::optional<std::string> whyNoTrigger(const Vocabulary& vocabulary, const decode::AnnotationRow& row);

std::expected<uint32_t, std::string> rowNamed(const Vocabulary& vocabulary, std::string_view name);

bool sameName(std::string_view a, std::string_view b);

}
