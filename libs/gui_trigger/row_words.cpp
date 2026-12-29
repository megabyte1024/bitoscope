/*
 * SPDX-License-Identifier: MIT
 */

#include "row_words.h"

#include <algorithm>
#include <utility>

#include "decoder_stack.h"
#include "row_vocabularies.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;

const trigger_items::Vocabulary* RowWords::of(DecoderId decoder) const {
  return decoder < vocabularies.size() && !vocabularies[decoder].rows.empty() ? &vocabularies[decoder] : nullptr;
}

const RowWords& RowWordsCache::follow(const RowSpec& row, const KnownDecoders& decoders,
                                      const i18n::Translator& translator) {
  if (seen_ && seen_->row == row && seen_->generation == decoders.generation &&
      seen_->language == translator.language()) {
    return words_;
  }
  seen_ = Seen{row, decoders.generation, std::string(translator.language())};
  Source now{row.decoders, {}, {}, decoders.generation, std::string(translator.language())};
  for (const Line& line : row.lines) now.channels.push_back(line.deviceChannel);
  now.used = decodersUsed(row);
  if (source_ == now) return words_;
  words_ = rowWords(row, decoders.registry, decoders.complete, translator);
  source_ = std::move(now);
  ++version_;
  return words_;
}

RowWords rowWords(const RowSpec& row, const decode::DecoderRegistry& decoders, bool everyDecoderIsKnown,
                  const i18n::Translator& translator) {
  const auto tr = [&](const char* text) { return translator.tr(text); };
  RowWords words;
  words.vocabularies.resize(row.decoders.size());
  words.problems.resize(row.decoders.size());
  const std::vector<std::string> known = decoders.names();
  for (const DecoderId id : decodersUsed(row)) {
    const auto stack = withThoseTheyRead(row.decoders, {{id}});
    const bool starting = !everyDecoderIsKnown && !std::ranges::all_of(stack, [&](DecoderId needed) {
      return std::ranges::contains(known, row.decoders[needed].decoder);
    });
    DecoderWords found = wordsOf(row, id, decoders);
    words.vocabularies[id] = std::move(found.vocabulary);
    words.problems[id] = starting ? std::string(tr("Decoders are starting")) : std::move(found.problem);
  }
  return words;
}

}
