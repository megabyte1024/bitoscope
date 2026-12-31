/*
 * SPDX-License-Identifier: MIT
 */

#include "native_spi.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>


namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::RowRule;
using plugin::StreamType;
using plugin::StreamWriter;
using plugin::ValueFormat;

DecoderDeclaration NativeSpi::declaration() const {
  DecoderDeclaration d;
  d.name = "spi";
  d.display = "SPI";
  d.version = "0.6.0";
  d.channels = {{.name = "clk", .description = "clock", .display = "CLK"},
                {.name = "miso", .description = "master in, slave out", .optional = true, .display = "MISO"},
                {.name = "mosi", .description = "master out, slave in", .optional = true, .display = "MOSI"},
                {.name = "cs", .description = "chip select", .optional = true, .display = "CS"},
                {.name = "io2", .description = "third data line of quad SPI", .optional = true, .display = "IO2"},
                {.name = "io3", .description = "fourth data line of quad SPI", .optional = true, .display = "IO3"}};
  d.options = {
      {.name = "cs_polarity",
       .description = "chip select polarity",
       .defaultValue = "active-low",
       .allowedValues = {"active-low", "active-high"},
       .display = "CS polarity"},
      {.name = "cpol",
       .description = "clock polarity",
       .type = OptionType::integer,
       .defaultValue = "0",
       .min = 0,
       .max = 1,
       .display = "CPOL"},
      {.name = "cpha",
       .description = "clock phase",
       .type = OptionType::integer,
       .defaultValue = "0",
       .min = 0,
       .max = 1,
       .display = "CPHA"},
      {.name = "bitorder",
       .description = "order of bits in word",
       .defaultValue = "msb-first",
       .allowedValues = {{"msb-first", "MSB first"}, {"lsb-first", "LSB first"}},
       .display = "Bit order"},
      {.name = "wordsize",
       .description = "bits per word",
       .type = OptionType::integer,
       .defaultValue = "8",
       .min = 1,
       .max = 32,
       .display = "Word size"},
      {.name = "show_bits",
       .description = "one annotation per data bit",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  d.classes = {
      {.id = kClassWord,
       .format = ValueFormat::hex,
       .hexDigitsOption = "wordsize",
       .role = AnnotationRole::data,
       .rows = {kRowMosi, kRowMiso}},
      {.id = kClassIncompleteWord,
       .name = "Incomplete word",
       .format = ValueFormat::nOfM,
       .role = AnnotationRole::error,
       .rows = {kRowErrors}},
      {.id = kClassBit,
       .format = ValueFormat::decimal,
       .role = AnnotationRole::bit,
       .rows = {kRowMosiBits, kRowMisoBits}},
      {.id = kClassLineTransfer,
       .name = "Line transfer",
       .format = ValueFormat::decimal,
       .role = AnnotationRole::control,
       .rows = {kRowMosiTransfer, kRowMisoTransfer}},
      {.id = kClassBeganBeforeCapture,
       .name = "Began before capture",
       .role = AnnotationRole::info,
       .rows = {kRowErrors}},
  };
  d.rows = {{kRowMosiBits, "MOSI bits", "mosi"}, {kRowMosi, "MOSI", "mosi"},
            {kRowMosiTransfer, "MOSI transfer", "mosi"}, {kRowMisoBits, "MISO bits", "miso"},
            {kRowMiso, "MISO", "miso"}, {kRowMisoTransfer, "MISO transfer", "miso"},
            {kRowErrors, "Errors"}};
  d.rowSources = {{.row = kRowMosiBits,
                   .cls = kClassBit,
                   .sourceRow = kRowMosi,
                   .sourceClasses = {kClassWord},
                   .enableOption = "show_bits",
                   .rule = RowRule::clockEdges,
                   .edges = {.clockChannel = "clk", .dataChannel = "mosi", .countOption = "wordsize"}},
                  {.row = kRowMosiTransfer,
                   .cls = kClassLineTransfer,
                   .sourceRow = kRowMosi,
                   .sourceClasses = {kClassWord},
                   .rule = RowRule::wordList},
                  {.row = kRowMisoBits,
                   .cls = kClassBit,
                   .sourceRow = kRowMiso,
                   .sourceClasses = {kClassWord},
                   .enableOption = "show_bits",
                   .rule = RowRule::clockEdges,
                   .edges = {.clockChannel = "clk", .dataChannel = "miso", .countOption = "wordsize"}},
                  {.row = kRowMisoTransfer,
                   .cls = kClassLineTransfer,
                   .sourceRow = kRowMiso,
                   .sourceClasses = {kClassWord},
                   .rule = RowRule::wordList}};
  d.outputs = {{.name = "mosi",
                .description = "MOSI words, boundary at each CS release",
                .widthOption = "wordsize",
                .requiresChannel = "mosi",
                .display = "MOSI"},
               {.name = "miso",
                .description = "MISO words, boundary at each CS release",
                .widthOption = "wordsize",
                .requiresChannel = "miso",
                .display = "MISO"},
               {.name = "transfers",
                .description = "CS-framed MOSI/MISO word pairs",
                .type = StreamType::spiTransfers,
                .widthOption = "wordsize",
                .requiresChannel = "cs",
                .carries = "spi"}};
  return d;
}

std::expected<void, std::string> NativeSpi::check(const plugin::DecodeJob& job) const {
  if (!job.channel("mosi") && !job.channel("miso")) return std::unexpected("SPI needs at least one of MISO and MOSI");
  const bool quad = job.channel("io2") || job.channel("io3");
  const bool passesQuadOn = job.channel("cs") && job.optionInt("wordsize").value_or(8) == kWordSizeWithIo2AndIo3;
  if (quad && !passesQuadOn) return std::unexpected("SPI reads IO2 and IO3 only with CS and words of 8 bits");
  return {};
}

namespace {

struct SpiLevels {
  uint32_t mosi = 0;
  uint32_t miso = 0;
  uint32_t io2 = 0;
  uint32_t io3 = 0;
};

struct SpiOutputs {
  StreamWriter mosi;
  StreamWriter miso;
  StreamWriter transfers;
};

class SpiJob {
 public:
  SpiJob(plugin::Annotations& out, const SpiOutputs& outputs, bool has_cs, bool has_mosi, bool has_miso,
         uint32_t io_flags, bool active_level, bool msb_first, uint32_t word_size)
      : out_(out),
        outputs_(outputs),
        hasCs_(has_cs),
        hasMosi_(has_mosi),
        hasMiso_(has_miso),
        activeLevel_(active_level),
        msbFirst_(msb_first),
        wordSize_(word_size),
        lineFlags_((has_mosi ? 0u : plugin::kItemNoMosi) | (has_miso ? 0u : plugin::kItemNoMiso) | io_flags) {}

  bool active() const { return active_; }
  bool nextEdgeIsInsideWord() const { return bits_ > 0 || wordSize_ == 1; }

  uint64_t oldestOpen() const {
    if (lineWords_ > 0) return lineFirst_;
    if (bits_ > 0) return first_;
    return UINT64_MAX;
  }

  void start(bool active) {
    active_ = active;
    if (!active_ || !hasCs_) return;
    out_.emit(0, 1, NativeSpi::kRowErrors, NativeSpi::kClassBeganBeforeCapture, 0);
    outputs_.transfers.put(0, 1, plugin::kItemBegin, 0, plugin::kItemDamaged);
  }

  void clock(uint64_t at, const SpiLevels& now) {
    if (!hasCs_) {
      if (hasLastEdge_) {
        const uint64_t gap = at - lastEdge_;
        const uint64_t wordTime = uint64_t{wordSize_} * lastGap_;
        if (lastGap_ > 0 && gap > wordTime) endLine();
        if (lastGap_ > 0 && gap > NativeSpi::kPauseWordsThatEndCutWord * wordTime) endCutWord(at);
        lastGap_ = gap;
      }
      hasLastEdge_ = true;
      lastEdge_ = at;
    }
    if (bits_ == 0) first_ = at;
    if (bits_ < NativeSpi::kWordSizeWithIo2AndIo3) clockAt_[bits_] = at;
    if (msbFirst_) {
      mosi_ = (mosi_ << 1) | now.mosi;
      miso_ = (miso_ << 1) | now.miso;
      io2_ = (io2_ << 1) | now.io2;
      io3_ = (io3_ << 1) | now.io3;
    } else {
      mosi_ |= uint64_t{now.mosi} << bits_;
      miso_ |= uint64_t{now.miso} << bits_;
    }
    if (++bits_ < wordSize_) return;
    const uint64_t end = at + 1;
    if (hasMosi_) out_.emit(first_, end, NativeSpi::kRowMosi, NativeSpi::kClassWord, mosi_);
    if (hasMiso_) out_.emit(first_, end, NativeSpi::kRowMiso, NativeSpi::kClassWord, miso_);
    outputs_.mosi.put(first_, end, plugin::kItemData, mosi_);
    outputs_.miso.put(first_, end, plugin::kItemData, miso_);
    if (outputs_.transfers) passWordOn(end);
    if (lineWords_++ == 0) lineFirst_ = first_;
    lineEnd_ = end;
    emptyWord();
    if (!hasCs_ && lineWords_ >= NativeSpi::kMaxPieceWords) endLine();
  }

  void chipSelect(uint64_t at, bool level) {
    const bool selected = level == activeLevel_;
    if (selected && !active_) {
      active_ = true;
      outputs_.transfers.put(at, at + 1, plugin::kItemBegin);
    } else if (!selected && active_) {
      endTransfer(at, false);
    }
  }

  void endTransfer(uint64_t at, bool atEnd) {
    const bool partial = bits_ > 0;
    const bool partPassedOn = partial && hasCs_ && wordSize_ == NativeSpi::kWordSizeWithIo2AndIo3;
    const uint64_t sinceLastClock = partPassedOn && outputs_.transfers ? passPartOn(at) : 0;
    if (partial) dropCutWord(at);
    endLine();
    active_ = false;
    if (!atEnd) {
      const uint32_t damaged = partial ? plugin::kItemDamaged : 0u;
      endWords(at, at + 1, damaged);
      const uint32_t afterPart = partPassedOn ? plugin::kItemAfterPart : 0u;
      outputs_.transfers.put(at, at + 1, plugin::kItemBoundary, sinceLastClock, damaged | afterPart);
    } else if (hasCs_ || partial) {
      endWords(at - 1, at, plugin::kItemDamaged);
      outputs_.transfers.put(at - 1, at, plugin::kItemBoundary, sinceLastClock, plugin::kItemDamaged);
    }
  }

 private:
  uint64_t bitsOfAllLines() const { return mosi_ | (io2_ << 8) | (miso_ << 32) | (io3_ << 40); }

  void passWordOn(uint64_t end) {
    const bool withClocks = wordSize_ == NativeSpi::kWordSizeWithIo2AndIo3;
    const uint64_t value = withClocks ? bitsOfAllLines() : mosi_ | (miso_ << 32);
    outputs_.transfers.put(first_, end, plugin::kItemData, value, lineFlags_ | (withClocks ? clockOffsets(end) : 0u));
  }

  uint64_t passPartOn(uint64_t released) {
    const uint64_t clocksEnd = clockAt_[bits_ - 1] + 1;
    const uint64_t end = (std::max)(released, clocksEnd);
    const uint32_t missing = msbFirst_ ? wordSize_ - bits_ : 0;
    const uint64_t value = (bitsOfAllLines() << missing) | (uint64_t{bits_} << 16);
    outputs_.transfers.put(first_, end, plugin::kItemPart, value, lineFlags_ | clockOffsets(clocksEnd));
    return end - clocksEnd;
  }

  uint32_t clockOffsets(uint64_t end) const {
    const uint64_t length = end - first_;
    const int unit = (std::max)(0, static_cast<int>(std::bit_width(length)) - 8);
    uint32_t offsets = 0;
    for (uint32_t clock = 2; clock < bits_; clock += 2) {
      const uint64_t offset = clockAt_[clock] - first_;
      const uint64_t evenOffsetTimesGaps = (length - 1) * clock;
      const uint64_t gaps = bits_ - 1;
      const bool even = evenOffsetTimesGaps - offset * gaps < gaps;
      if (!even) offsets |= static_cast<uint32_t>((std::max)(uint64_t{1}, offset >> unit)) << (4 * clock);
    }
    return offsets;
  }

  void emptyWord() {
    bits_ = 0;
    mosi_ = 0;
    miso_ = 0;
    io2_ = 0;
    io3_ = 0;
  }

  void dropCutWord(uint64_t end) {
    const uint64_t n_of_m = uint64_t{bits_} | (uint64_t{wordSize_} << 32);
    out_.emit(first_, end, NativeSpi::kRowErrors, NativeSpi::kClassIncompleteWord, n_of_m);
    emptyWord();
  }

  void endCutWord(uint64_t nextWord) {
    if (bits_ == 0) return;
    dropCutWord(nextWord);
    endWords(nextWord - 1, nextWord, plugin::kItemDamaged);
  }

  void endLine() {
    if (lineWords_ != 0) {
      if (hasMosi_) {
        out_.emit(lineFirst_, lineEnd_, NativeSpi::kRowMosiTransfer, NativeSpi::kClassLineTransfer, lineWords_);
      }
      if (hasMiso_) {
        out_.emit(lineFirst_, lineEnd_, NativeSpi::kRowMisoTransfer, NativeSpi::kClassLineTransfer, lineWords_);
      }
    }
    lineWords_ = 0;
  }

  void endWords(uint64_t begin, uint64_t end, uint32_t flags) {
    outputs_.mosi.put(begin, end, plugin::kItemBoundary, 0, flags);
    outputs_.miso.put(begin, end, plugin::kItemBoundary, 0, flags);
  }

  plugin::Annotations& out_;
  SpiOutputs outputs_;
  bool hasCs_;
  bool hasMosi_;
  bool hasMiso_;
  bool activeLevel_;
  bool msbFirst_;
  uint32_t wordSize_;
  uint32_t lineFlags_;

  bool active_ = false;
  uint32_t bits_ = 0;
  uint64_t mosi_ = 0;
  uint64_t miso_ = 0;
  uint64_t io2_ = 0;
  uint64_t io3_ = 0;
  uint64_t first_ = 0;
  std::array<uint64_t, NativeSpi::kWordSizeWithIo2AndIo3> clockAt_{};

  uint64_t lineWords_ = 0;
  uint64_t lineFirst_ = 0;
  uint64_t lineEnd_ = 0;

  bool hasLastEdge_ = false;
  uint64_t lastEdge_ = 0;
  uint64_t lastGap_ = 0;
};

}

std::expected<void, std::string> NativeSpi::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto clk = job.channel("clk");
  if (!clk) return std::unexpected("SPI needs CLK channel");
  const auto mosi = job.channel("mosi");
  const auto miso = job.channel("miso");
  const auto cs = job.channel("cs");
  const auto io2 = job.channel("io2");
  const auto io3 = job.channel("io3");
  const bool cpol = job.optionInt("cpol").value_or(0) != 0;
  const bool cpha = job.optionInt("cpha").value_or(0) != 0;
  const int kind = cpol == cpha ? BITOSCOPE_EDGE_RISING : BITOSCOPE_EDGE_FALLING;
  const bool active_level = job.option("cs_polarity") == "active-high";
  SpiOutputs outputs;
  for (const auto& [name, writer] : {std::pair{"mosi", &outputs.mosi}, std::pair{"miso", &outputs.miso},
                                     std::pair{"transfers", &outputs.transfers}}) {
    auto w = out.output(job, name);
    if (!w) return std::unexpected(w.error());
    *writer = *w;
  }
  const uint32_t ioFlags = (io2 ? plugin::kItemIo2 : 0u) | (io3 ? plugin::kItemIo3 : 0u);
  SpiJob spi(out, outputs, cs.has_value(), mosi.has_value(), miso.has_value(), ioFlags, active_level,
             job.option("bitorder") == "msb-first", static_cast<uint32_t>(job.optionInt("wordsize").value_or(8)));
  auto oldestOpen = [&spi] { return spi.oldestOpen(); };
  input.onProgress(oldestOpen);

  const plugin::Edge clockEdge = kind == BITOSCOPE_EDGE_RISING ? plugin::Edge::rising : plugin::Edge::falling;
  const auto changes = [&]<size_t Lines>(const std::array<uint32_t, Lines>& data) {
    const auto clocked = [&](const auto& c) {
      SpiLevels now{mosi && c.sampled(0) ? 1u : 0u, miso && c.sampled(1) ? 1u : 0u};
      if constexpr (Lines == 4) {
        now.io2 = io2 && c.sampled(2) ? 1u : 0u;
        now.io3 = io3 && c.sampled(3) ? 1u : 0u;
      }
      spi.clock(c.at(), now);
    };
    if (!cs) {
      const std::array<plugin::WatchedLine, 1> clockOnly{{{*clk, clockEdge}}};
      return plugin::forEachChange(
          input, clockOnly, data,
          [&](uint32_t) {
            spi.start(true);
            return true;
          },
          [&](const auto& c) {
            clocked(c);
            return true;
          });
    }
    const std::array<plugin::WatchedLine, 2> clockAndSelect{{{*clk, clockEdge}, {*cs, plugin::Edge::any}}};
    return plugin::forEachChange(
        input, clockAndSelect, data,
        [&](uint32_t levels) {
          spi.start(((levels & 2u) != 0) == active_level);
          return true;
        },
        [&](const auto& c) {
          const bool releasedOnLastEdge = c.changed(0) && c.changed(1) && spi.active() && spi.nextEdgeIsInsideWord();
          if (releasedOnLastEdge) clocked(c);
          if (c.changed(1)) spi.chipSelect(c.at(), c.after(1));
          if (c.changed(0) && spi.active()) clocked(c);
          return true;
        });
  };
  const uint32_t mosiLine = mosi.value_or(*clk);
  const uint32_t misoLine = miso.value_or(*clk);
  const bool quad = io2 || io3;
  const std::optional<uint64_t> end =
      quad ? changes(std::array<uint32_t, 4>{mosiLine, misoLine, io2.value_or(*clk), io3.value_or(*clk)})
           : changes(std::array<uint32_t, 2>{mosiLine, misoLine});
  if (end && spi.active()) spi.endTransfer(*end, true);
  return {};
}

}
