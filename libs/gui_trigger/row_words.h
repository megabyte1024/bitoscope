/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "decoder_registry.h"
#include "row_spec.h"
#include "translator.h"
#include "vocabulary.h"

namespace bitoscope::gui_trigger {

struct RowWords {
  std::vector<trigger_items::Vocabulary> vocabularies;
  std::vector<std::string> problems;

  const trigger_items::Vocabulary* of(trigger_row::DecoderId decoder) const;
};

struct KnownDecoders {
  const decode::DecoderRegistry& registry;
  bool complete = true;
  uint64_t generation = 0;
};

class RowWordsCache {
 public:
  const RowWords& follow(const trigger_row::RowSpec& row, const KnownDecoders& decoders,
                         const i18n::Translator& translator);
  const RowWords& words() const { return words_; }
  uint64_t version() const { return version_; }

 private:
  struct Seen {
    trigger_row::RowSpec row;
    uint64_t generation = 0;
    std::string language;
  };
  struct Source {
    std::vector<trigger_row::RowDecoder> decoders;
    std::vector<uint32_t> channels;
    std::vector<trigger_row::DecoderId> used;
    uint64_t generation = 0;
    std::string language;
    bool operator==(const Source&) const = default;
  };
  std::optional<Seen> seen_;
  std::optional<Source> source_;
  RowWords words_;
  uint64_t version_ = 0;
};

RowWords rowWords(const trigger_row::RowSpec& row, const decode::DecoderRegistry& decoders, bool everyDecoderIsKnown,
                  const i18n::Translator& translator);

}
