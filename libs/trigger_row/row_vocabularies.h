/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "decoder_chain.h"
#include "decoder_registry.h"
#include "row_spec.h"
#include "vocabulary.h"

namespace bitoscope::trigger_row {

struct DecoderWords {
  trigger_items::Vocabulary vocabulary;
  std::string problem;
};

DecoderWords wordsOf(const RowSpec& row, DecoderId decoder, const decode::DecoderRegistry& decoders);

std::expected<std::vector<trigger_items::Vocabulary>, Problem> vocabulariesOf(const RowSpec& row,
                                                                              const decode::DecoderRegistry& decoders);

std::expected<std::vector<decode::ChainInstance>, std::string> chainOf(const RowSpec& row, DecoderId decoder,
                                                                       std::span<const uint32_t> captured,
                                                                       const decode::DecoderRegistry& decoders);

}
