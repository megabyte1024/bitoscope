/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "cli_args.h"
#include "cli_exit_codes.h"
#include "decoder_registry.h"
#include "vocabulary.h"

namespace bitoscope::cli {

std::expected<void, std::string> moveTriggerLines(trigger_row::RowSpec& row, const CliOptions& opts);

using DecoderSource = std::function<std::expected<const decode::DecoderRegistry*, Refusal>()>;

std::expected<std::vector<trigger_items::Vocabulary>, Refusal> triggerVocabularies(
    const trigger_row::RowSpec& row, std::string_view source, const CliOptions& opts, const DecoderSource& decoders);

std::optional<size_t> firstDecodedStep(const trigger_row::RowSpec& row);

std::expected<void, Refusal> loadTriggerFile(CliOptions& opts, const DecoderSource& decoders = {});

std::optional<std::string> keptTriggerText(const CliOptions& opts, const std::optional<trigger_row::RowSpec>& row,
                                           std::ostream& err);

}
