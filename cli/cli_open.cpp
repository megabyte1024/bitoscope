/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_open.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bound_row.h"
#include "capture_line_source.h"
#include "cli_exit_codes.h"
#include "cli_output_check.h"
#include "cli_trigger_file.h"
#include "hdf5_capture_reader.h"
#include "listed_items.h"
#include "match_table.h"
#include "measured_text.h"
#include "mul_div.h"
#include "numbers_as_text.h"
#include "path_text.h"
#include "reached_text.h"
#include "row_from_matches.h"
#include "row_search.h"
#include "row_vocabularies.h"
#include "stored_decode.h"
#include "trigger_json.h"
#include "trigger_sentence.h"
#include "typed_path.h"

namespace bitoscope::cli {

namespace {

using display_text::withThousands;

constexpr size_t kMostPrinted = 100;
constexpr uint64_t kPsPerSecondTimesMilli = 1'000'000'000'000'000;

struct Trigger {
  trigger_row::RowSpec row;
  std::string name;
};

std::string oneLine(std::string text) {
  std::ranges::replace_if(text, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }, '?');
  return text;
}

std::string counted(uint64_t count, std::string_view one, std::string_view several) {
  return std::format("{} {}", withThousands(count), count == 1 ? one : several);
}

std::expected<std::optional<Trigger>, Refusal> readTrigger(const CliOptions& opts) {
  if (opts.trigger_file.empty()) {
    if (!opts.trigger) return std::nullopt;
    return Trigger{{}, opts.trigger->spec};
  }
  auto file = trigger_file::readTriggerFile(opts.trigger_file);
  if (!file) return std::unexpected(Refusal{kExitUsage, file.error()});
  if (auto moved = moveTriggerLines(file->row, opts); !moved) {
    return std::unexpected(Refusal{kExitUsage, moved.error()});
  }
  std::string name = file->name;
  if (name.empty()) name = display_text::pathText(typed_text::pathOf(opts.trigger_file).stem());
  return Trigger{std::move(file->row), std::move(name)};
}

std::expected<Trigger, Refusal> keptTrigger(const hdf5::LoadedDeviceMetadata& meta) {
  if (!meta.trigger_text) {
    return std::unexpected(
        Refusal{kExitUsage, "--open needs --trigger-file or --trigger; capture holds no trigger"});
  }
  auto kept = trigger_file::parseTrigger(*meta.trigger_text);
  if (!kept) {
    return std::unexpected(
        Refusal{kExitUsage, std::format("trigger in capture: {}", trigger_file::problemText(kept.error()))});
  }
  std::string name = kept->name.empty() ? std::string("kept in capture") : std::move(kept->name);
  return Trigger{std::move(kept->row), std::move(name)};
}

std::string deviceList(const std::string& path, const std::vector<hdf5::LoadedDevice>& devices) {
  std::string list = std::format("{} holds {}; pick one with --open-device N:", path,
                                 counted(devices.size(), "device", "devices"));
  for (size_t i = 0; i < devices.size(); ++i) {
    const hdf5::LoadedDeviceMetadata& meta = devices[i].metadata;
    list += std::format("{} {} ({}, {}, {})", i == 0 ? "" : ",", i + 1, oneLine(meta.device),
                        counted(meta.channels.size(), "channel", "channels"),
                        counted(meta.stored_samples, "sample", "samples"));
  }
  return list;
}

std::expected<size_t, Refusal> pickDevice(const CliOptions& opts, const std::vector<hdf5::LoadedDevice>& devices) {
  if (!opts.open_device) {
    if (devices.size() == 1) return size_t{0};
    return std::unexpected(Refusal{kExitUsage, deviceList(opts.open_file, devices)});
  }
  if (*opts.open_device > devices.size()) {
    return std::unexpected(Refusal{
        kExitUsage,
        std::format("--open-device {}: {}", *opts.open_device, deviceList(opts.open_file, devices))});
  }
  return static_cast<size_t>(*opts.open_device - 1);
}

std::vector<uint32_t> channelsOf(const hdf5::LoadedDeviceMetadata& meta) {
  std::vector<uint32_t> channels;
  for (const capture::SavedChannel& channel : meta.channels) channels.push_back(channel.index);
  return channels;
}

uint32_t maskOf(std::span<const uint32_t> channels) {
  uint32_t mask = 0;
  for (const uint32_t channel : channels) mask |= uint32_t{1} << channel;
  return mask;
}

std::expected<trigger_row::BoundRow, Refusal> bindToCapture(std::string_view source, const trigger_row::RowSpec& row,
                                                            const hdf5::LoadedDeviceMetadata& meta,
                                                            std::span<const trigger_items::Vocabulary> vocabularies) {
  const std::vector<uint32_t> captured = channelsOf(meta);
  auto bound = trigger_row::bind(row, captured, meta.sample_rate_milli_hz, vocabularies);
  if (bound) return std::move(*bound);
  std::string text = std::format("{}: {}", source, oneLine(trigger_row::problemText(bound.error())));
  if (bound.error().notCaptured) text += std::format("; capture has {}", display_text::channelsText(maskOf(captured)));
  return std::unexpected(Refusal{kExitUsage, std::move(text)});
}

trigger_row::RowSpec rowOfSpec(const CliOptions& opts, const hdf5::LoadedDeviceMetadata& meta) {
  std::vector<std::string> names(trigger_row::kMostDeviceChannel + 1);
  for (const capture::SavedChannel& channel : meta.channels) {
    if (channel.index < names.size()) names[channel.index] = channel.name;
  }
  return trigger::rowFromMatches(opts.trigger->matches, names);
}

std::string shortWarning(const hdf5::LoadedDeviceMetadata& meta) {
  return std::format("warning: capture is short: {} of {} requested samples ({})",
                     withThousands(meta.stored_samples), withThousands(meta.requested_samples),
                     oneLine(*meta.short_reason));
}

void printMatches(std::ostream& out, const std::vector<uint64_t>& samples, const match_table::MatchTime& time) {
  if (samples.empty()) return;
  const size_t numberWidth = withThousands(samples.size()).size();
  const size_t sampleWidth = withThousands(samples.back()).size();
  for (size_t i = 0; i < samples.size(); ++i) {
    out << std::format("{:>{}}  sample {:>{}}  {}\n", withThousands(i + 1), numberWidth, withThousands(samples[i]),
                       sampleWidth, time.shown(samples[i]));
  }
}

std::expected<std::vector<trigger_row::ListedItems>, Refusal> decodedItems(
    const trigger_row::RowSpec& spec, const trigger_row::BoundRow& row, const hdf5::LoadedDevice& device,
    const OpenSeams& seams) {
  std::vector<trigger_row::ListedItems> lists;
  if (row.sources.empty()) return lists;
  const auto registry = seams.decoders();
  if (!registry) return std::unexpected(registry.error());
  const auto failed = [](std::string text) {
    return std::unexpected(Refusal{kExitFailed, std::move(text)});
  };
  const std::vector<uint32_t> captured = channelsOf(device.metadata);
  const decode::CaptureFacts facts{device.metadata.sample_rate_milli_hz, static_cast<uint32_t>(captured.size()),
                                   device.metadata.stored_samples};
  std::vector<std::vector<decode::ChainInstance>> stacks;
  for (const trigger_row::BoundSource& source : row.sources) {
    auto stack = trigger_row::chainOf(spec, source.decoder, captured, **registry);
    if (!stack) return std::unexpected(Refusal{kExitUsage, std::move(stack.error())});
    if (auto fits = decoder_host::checkStored(*stack, facts); !fits) {
      return std::unexpected(Refusal{kExitUsage, std::move(fits.error())});
    }
    stacks.push_back(std::move(*stack));
  }
  uint64_t left = seams.most_result_bytes ? seams.most_result_bytes() : std::numeric_limits<uint64_t>::max();
  for (size_t i = 0; i < row.sources.size(); ++i) {
    const std::vector<uint32_t> rows = trigger_row::rowsLookedAt(row, static_cast<uint32_t>(i));
    auto loaded = decoder_host::decodeStored(
        stacks[i], {.buffer = device.buffer, .extent = {0, device.metadata.stored_samples}, .rows = rows,
                 .mostBytes = left, .stop = seams.stop.token()});
    if (seams.stop.requested()) return failed("search was stopped while decoding");
    if (!loaded) return failed(std::move(loaded.error()));
    lists.emplace_back(std::move(loaded->items));
    left -= (std::min)(left, uint64_t{lists.back().memoryBytes()});
  }
  return lists;
}

std::expected<int, Refusal> search(const CliOptions& opts, const OpenSeams& seams) {
  auto given = readTrigger(opts);
  if (!given) return std::unexpected(given.error());
  if (!opts.matches_to.empty()) {
    CliOptions target;
    target.output_file = opts.matches_to;
    if (const auto free = checkOutputTarget(target); !free) {
      return std::unexpected(Refusal{kExitFailed, free.error()});
    }
  }

  hdf5::Hdf5ReaderOptions reader;
  reader.build_pyramid = false;
  auto session = hdf5::loadSession(opts.open_file, reader);
  if (!session) return std::unexpected(Refusal{kExitFailed, session.error()});
  const auto picked = pickDevice(opts, session->devices);
  if (!picked) return std::unexpected(picked.error());
  const hdf5::LoadedDevice& device = session->devices[*picked];
  const hdf5::LoadedDeviceMetadata& meta = device.metadata;

  const bool own = !given->has_value();
  std::string_view source_name = "trigger in capture";
  std::optional<Trigger> trigger = std::move(*given);
  if (own) {
    auto kept = keptTrigger(meta);
    if (!kept) return std::unexpected(kept.error());
    trigger = std::move(*kept);
  } else if (opts.trigger_file.empty()) {
    source_name = "--trigger";
    trigger->row = rowOfSpec(opts, meta);
  } else {
    source_name = opts.trigger_file;
  }
  const auto vocabularies = triggerVocabularies(trigger->row, source_name, opts, seams.decoders);
  if (!vocabularies) return std::unexpected(vocabularies.error());
  auto row = bindToCapture(source_name, trigger->row, meta, *vocabularies);
  if (!row) return std::unexpected(row.error());
  auto source = capture::CaptureLineSource::create(device.buffer, {0, meta.stored_samples});
  if (!source) return std::unexpected(Refusal{kExitFailed, source.error()});

  for (const std::string& warning : meta.warnings) seams.err << "bitoscope_cli: warning: " << warning << std::endl;
  if (meta.short_reason) seams.err << "bitoscope_cli: " << shortWarning(meta) << std::endl;

  auto decoded = decodedItems(trigger->row, *row, device, seams);
  if (!decoded) return std::unexpected(decoded.error());

  match_table::MatchTime time{meta.sample_rate_milli_hz, 0};
  if (meta.origin_sample_index && meta.trigger_sample_index) {
    time.zero = *meta.trigger_sample_index - *meta.origin_sample_index;
  }

  std::optional<match_table::MatchTable> csv;
  std::optional<capture::CaptureLineSource> widths;
  if (!opts.matches_to.empty()) {
    auto second = capture::CaptureLineSource::create(device.buffer, {0, meta.stored_samples});
    if (!second) return std::unexpected(Refusal{kExitFailed, second.error()});
    widths.emplace(std::move(*second));
    csv.emplace(opts.matches_to, time);
    if (auto started = csv->start(); !started) {
      return std::unexpected(Refusal{kExitFailed, std::move(started.error())});
    }
  }

  const auto span = static_cast<int64_t>(
      fixed_math::mulDivFloor(source->samples(), kPsPerSecondTimesMilli, meta.sample_rate_milli_hz));
  seams.out << std::format("{}: {}, {} at {}, {}\ntrigger: {}\n", opts.open_file,
                           counted(source->samples(), "sample", "samples"), measured_text::formatTimePs(span),
                           display_text::formatFrequency(meta.sample_rate_milli_hz),
                           counted(meta.channels.size(), "channel", "channels"), oneLine(trigger->name));
  for (const std::string& step : trigger_sentence::triggerSentence(trigger->row, i18n::Translator(), *vocabularies)) {
    seams.out << std::format("  {}\n", step);
  }
  seams.out << std::flush;

  uint64_t done = 0;
  uint64_t found = 0;
  trigger_row::FindMatchesOptions options;
  options.mostListed = kMostPrinted;
  for (const trigger_row::ListedItems& items : *decoded) options.items.push_back(&items);
  std::string widthProblem;
  options.match = [&](uint64_t sample) {
    ++found;
    if (!csv || !widthProblem.empty()) return;
    if (auto added = csv->add(sample, *row, *widths); !added) widthProblem = std::move(added.error());
  };
  options.progress = [&](uint64_t samples) {
    done = samples;
    (void)seams.stop.requested();
  };
  (void)seams.stop.requested();
  const auto matches = trigger_row::findMatches(*row, *source, options, seams.stop.token());
  if (seams.stop.requested()) {
    std::string text = std::format("search was stopped: {} matches up to sample {}", withThousands(found),
                                   withThousands(done));
    if (csv) text += std::format("; {} was not written", opts.matches_to);
    return std::unexpected(Refusal{kExitFailed, std::move(text)});
  }
  if (!matches) {
    return std::unexpected(Refusal{kExitFailed, trigger_row::problemText(matches.error())});
  }
  if (!widthProblem.empty()) return std::unexpected(Refusal{kExitFailed, std::move(widthProblem)});
  if (csv) {
    if (auto finished = csv->finish(match_table::Existing::Keep); !finished) {
      return std::unexpected(Refusal{kExitFailed, std::move(finished.error().why)});
    }
  }

  printMatches(seams.out, matches->samples, time);
  if (matches->found > matches->samples.size()) {
    const std::string more = withThousands(matches->found - matches->samples.size());
    seams.out << (csv ? std::format("{} more are in {}\n", more, opts.matches_to)
                      : std::format("{} more; write all with --matches-to FILE.csv\n", more));
  }
  const std::string total = matches->found == 0 ? std::string("no match")
                                                : counted(matches->found, "match", "matches");
  seams.out << std::format("{}; {}\n", total, trigger_row::reachedText(matches->reached)) << std::flush;
  if (own && matches->found == 0 && meta.origin_sample_index && meta.trigger_sample_index) {
    const match_table::MatchTime length{meta.sample_rate_milli_hz, 0};
    seams.err << std::format("bitoscope_cli: capture keeps {} before its trigger, so first steps may lie before "
                             "its beginning",
                             length.shown(time.zero))
              << std::endl;
  }
  return matches->found == 0 ? kExitFailed : kExitComplete;
}

}

int runOpen(const CliOptions& opts, const OpenSeams& seams) {
  try {
    const auto code = search(opts, seams);
    if (code) return *code;
    seams.err << "bitoscope_cli: " << code.error().text << std::endl;
    return code.error().code;
  } catch (const std::bad_alloc&) {
    seams.err << "bitoscope_cli: not enough memory to search capture" << std::endl;
    return kExitFailed;
  }
}

}
