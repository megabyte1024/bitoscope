/*
 * SPDX-License-Identifier: MIT
 */

#include "native_manchester.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

#include "manchester_line.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

DecoderDeclaration NativeManchester::declaration() const {
  DecoderDeclaration d;
  d.name = "manchester";
  d.display = "Manchester code";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "coded line", .display = "Line"}};
  d.options = {
      {.name = "bit_rate",
       .description = "bits per second, 0: from signal, 500 and more",
       .type = OptionType::integer,
       .defaultValue = "0",
       .min = 0,
       .max = kMostBitRate,
       .display = "Bit rate"},
      {.name = "code",
       .description = "which edges carry bits",
       .defaultValue = "ieee_802_3",
       .allowedValues = {{"ieee_802_3", "Manchester, 1 rising (IEEE 802.3)"},
                         {"thomas", "Manchester, 1 falling (G. E. Thomas)"},
                         {"biphase_mark", "Biphase mark"},
                         {"biphase_space", "Biphase space"}},
       .display = "Code"},
      {.name = "bit_order",
       .description = "bit of word that comes first",
       .defaultValue = "msb_first",
       .allowedValues = {{"msb_first", "MSB first"}, {"lsb_first", "LSB first"}},
       .display = "Bit order"},
      {.name = "word_bits",
       .description = "bits per word",
       .type = OptionType::integer,
       .defaultValue = "8",
       .min = 1,
       .max = 64,
       .display = "Bits per word"},
      {.name = "sync",
       .description = "bits in front of first word, as 0 and 1; empty: words begin with first bit of burst",
       .defaultValue = "",
       .display = "Sync bits"},
      {.name = "show_bits",
       .description = "show every bit",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  const auto on = [](uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                     ValueFormat format = ValueFormat::none) {
    return plugin::AnnotationClass{.id = id, .name = std::string(name), .format = format, .role = role, .rows = {row}};
  };
  d.classes = {
      on(kRowBits, kClassBit, "", AnnotationRole::bit, ValueFormat::decimal),
      {.id = kClassWord,
       .name = "Word",
       .format = ValueFormat::hex,
       .hexDigitsOption = "word_bits",
       .role = AnnotationRole::data,
       .rows = {kRowWords}},
      on(kRowBursts, kClassBurst, "", AnnotationRole::info, ValueFormat::text),
      on(kRowErrors, kClassEdgeMissing, "Edge missing", AnnotationRole::error),
      on(kRowErrors, kClassEdgeAtWrongPlace, "Edge at wrong place", AnnotationRole::error),
      on(kRowErrors, kClassPhaseNotKnown, "Phase not known", AnnotationRole::error),
      on(kRowErrors, kClassIncompleteWord, "Incomplete word", AnnotationRole::info),
      on(kRowErrors, kClassBeganBefore, "Began before capture", AnnotationRole::info),
  };
  d.rows = {{kRowBits, "Bits"}, {kRowWords, "Words"}, {kRowBursts, "Bursts"}, {kRowErrors, "Errors"}};
  d.outputs = {{.name = "words",
                .description = "words of bursts, one of more than 32 bits as two words, low one first",
                .type = plugin::StreamType::words,
                .width = 32,
                .display = "Words",
                .carries = "manchester"}};
  return d;
}

std::expected<void, std::string> NativeManchester::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const uint64_t bitRate = static_cast<uint64_t>(job.optionInt("bit_rate").value_or(0));
  const uint64_t least = bitRate * 4'000;
  if (job.sampleRateMilliHz < least) {
    return std::unexpected(std::format("sample rate {} is too low for {} bit/s: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::withThousands(bitRate), display_text::formatFrequency(least)));
  }
  const std::string_view sync = job.option("sync");
  if (!std::ranges::all_of(sync, [](char bit) { return bit == '0' || bit == '1'; })) {
    return std::unexpected(std::format("sync '{}' is not bits: write 0 and 1", sync));
  }
  if (sync.size() > kMostSyncBits) {
    return std::unexpected(std::format("sync of {} bits is too long: at most {}", sync.size(), kMostSyncBits));
  }
  return {};
}

uint64_t NativeManchester::lateSamples(const plugin::DecodeJob& job) const {
  return ManchesterSetup(job).lateSamples();
}

std::expected<void, std::string> NativeManchester::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                          plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("Manchester code needs its line");
  const auto words = out.output(job, "words");
  if (!words) return std::unexpected(words.error());
  ManchesterLine coded(ManchesterSetup(job), out, *words);
  auto progress = [&coded](uint64_t position) { return coded.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [](uint32_t) { return true; },
      [&coded](const auto& c) {
        coded.edge(c.at(), c.after(0));
        return true;
      });
  if (end) coded.finish(*end);
  return {};
}

}
