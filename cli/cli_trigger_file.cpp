/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_trigger_file.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <numeric>
#include <utility>
#include <vector>

#include "bound_row.h"
#include "decoder_stack.h"
#include "row_vocabularies.h"
#include "trigger_json.h"

namespace bitoscope::cli {

namespace {

std::vector<uint32_t> channelsOf(uint32_t mask) {
  std::vector<uint32_t> channels;
  for (uint32_t c = 0; c <= trigger_row::kMostDeviceChannel; ++c) {
    if ((mask >> c) & 1u) channels.push_back(c);
  }
  return channels;
}

std::string joined(const std::vector<std::string>& parts, std::string_view between) {
  std::string text;
  for (const std::string& part : parts) {
    if (!text.empty()) text += between;
    text += part;
  }
  return text;
}

}

std::expected<void, std::string> moveTriggerLines(trigger_row::RowSpec& row, const CliOptions& opts) {
  for (const TriggerLine& asked : opts.trigger_lines) {
    const auto line = std::ranges::find(row.lines, asked.name, &trigger_row::Line::name);
    if (line == row.lines.end()) {
      std::vector<std::string> names;
      for (const trigger_row::Line& each : row.lines) names.push_back(each.name);
      return std::unexpected(std::format("no line is named '{}' in {}; it has {}", asked.name, opts.trigger_file,
                                         joined(names, ", ")));
    }
    line->deviceChannel = asked.channel;
  }
  return {};
}

std::optional<size_t> firstDecodedStep(const trigger_row::RowSpec& row) {
  const auto found = std::ranges::find_if(row.steps, [](const auto& step) { return !decodersIn(step).empty(); });
  if (found == row.steps.end()) return std::nullopt;
  return static_cast<size_t>(found - row.steps.begin());
}

std::expected<std::vector<trigger_items::Vocabulary>, Refusal> triggerVocabularies(
    const trigger_row::RowSpec& row, std::string_view source, const CliOptions& opts, const DecoderSource& decoders) {
  if (!firstDecodedStep(row)) {
    if (!opts.decoders.empty() || (opts.decoder_plugin.empty() && !opts.decoder_script_dir)) return {};
    return std::unexpected(Refusal{
        kExitUsage, std::format("{} requires -P or decoded step in trigger (there is no decoder to run)",
                                opts.decoder_plugin.empty() ? "--decoder-script-dir" : "--decoder-plugin")});
  }
  if (!decoders) return {};
  const auto registry = decoders();
  if (!registry) return std::unexpected(registry.error());
  const auto refused = [&](std::string_view text) {
    return std::unexpected(Refusal{kExitUsage, std::format("{}: {}", source, text)});
  };
  const std::vector<std::string> names = (*registry)->names();
  for (const trigger_row::DecoderId id : trigger_row::decodersUsed(row)) {
    const trigger_row::RowDecoder& used = row.decoders[id];
    if (std::ranges::contains(names, used.decoder)) continue;
    return refused(std::format("decoder '{}' ({}) is not available; decoders are {}", used.name, used.decoder,
                               joined(names, ", ")));
  }
  auto vocabularies = trigger_row::vocabulariesOf(row, **registry);
  if (!vocabularies) return refused(trigger_row::problemText(vocabularies.error()));
  return std::move(*vocabularies);
}

std::expected<void, Refusal> loadTriggerFile(CliOptions& opts, const DecoderSource& decoders) {
  const auto refused = [](std::string text) { return std::unexpected(Refusal{kExitUsage, std::move(text)}); };
  if (opts.trigger_file.empty()) return {};
  auto file = trigger_file::readTriggerFile(opts.trigger_file);
  if (!file) return refused(file.error());
  if (auto moved = moveTriggerLines(file->row, opts); !moved) return refused(moved.error());
  auto vocabularies = triggerVocabularies(file->row, opts.trigger_file, opts, decoders);
  if (!vocabularies) return std::unexpected(vocabularies.error());

  const auto textOf = [&](const trigger_row::Problem& problem) {
    return std::format("{}: {}", opts.trigger_file, trigger_row::problemText(problem));
  };
  const std::vector<uint32_t> captured = channelsOf(opts.channel_mask);
  if (const auto bound = trigger_row::bind(file->row, captured, opts.sample_rate_milli_hz, *vocabularies); !bound) {
    if (!bound.error().notCaptured) return refused(textOf(bound.error()));
    std::vector<std::string> selected;
    for (const uint32_t c : captured) selected.push_back(std::to_string(c));
    return refused(std::format("{}; -C selects {}", textOf(bound.error()), joined(selected, ",")));
  }
  if (!opts.trigger.has_value()) opts.trigger.emplace();
  opts.trigger->row = std::move(file->row);
  opts.trigger->vocabularies = std::move(*vocabularies);
  opts.trigger->name = std::move(file->name);
  opts.trigger->note = std::move(file->note);
  return {};
}

std::optional<std::string> keptTriggerText(const CliOptions& opts, const std::optional<trigger_row::RowSpec>& row,
                                           std::ostream& err) {
  if (!row) return std::nullopt;
  trigger_file::TriggerFile made;
  made.row = *row;
  if (opts.trigger) {
    made.name = opts.trigger->name;
    made.note = opts.trigger->note;
  }
  auto text = trigger_file::captureTriggerText(made);
  if (!text) {
    err << "bitoscope_cli: warning: " << text.error() << std::endl;
    return std::nullopt;
  }
  return std::move(*text);
}

}
