/*
 * SPDX-License-Identifier: MIT
 */

#include "native_parallel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

DecoderDeclaration NativeParallel::declaration() const {
  DecoderDeclaration d;
  d.name = "parallel";
  d.display = "Parallel bus";
  d.version = "0.6.0";
  d.channels = {{.name = "clk", .description = "clock", .optional = true, .display = "CLK"}};
  for (uint32_t i = 0; i < kDataLines; ++i) {
    d.channels.push_back({.name = std::format("d{}", i),
                          .description = std::format("data bit {}", i),
                          .optional = i > 0,
                          .display = std::format("D{}", i)});
  }
  d.channels.push_back({.name = "enable", .description = "chip select or enable", .optional = true, .display = "Enable"});
  d.options = {
      {.name = "clock_edge",
       .description = "clock edge at which lines are read",
       .defaultValue = "rising",
       .allowedValues = {"rising", "falling", "both"},
       .display = "Clock edge"},
      {.name = "enable_active",
       .description = "level of enable at which bus is read",
       .defaultValue = "low",
       .allowedValues = {"low", "high"},
       .display = "Enable active"},
      {.name = "transfers_per_value",
       .description = "transfers joined to one value",
       .defaultValue = "1",
       .allowedValues = {"1", "2", "4"},
       .display = "Transfers per value"},
      {.name = "first_transfer",
       .description = "part of joined value that comes first",
       .defaultValue = "low",
       .allowedValues = {{"low", "Low part"}, {"high", "High part"}},
       .display = "First transfer"},
      {.name = "settle_samples",
       .description = "samples that lines keep still after change, without clock",
       .type = OptionType::integer,
       .defaultValue = "1",
       .min = 1,
       .max = 65535,
       .display = "Settle samples"},
  };
  for (uint32_t digits = 1; digits <= kValueDigits; ++digits) {
    d.classes.push_back({.id = kClassValue + digits - 1,
                         .name = "Value",
                         .format = ValueFormat::hex,
                         .hexDigits = digits,
                         .role = AnnotationRole::data,
                         .rows = {kRowValues}});
  }
  d.classes.push_back(
      {.id = kClassIncomplete, .name = "Incomplete value", .role = AnnotationRole::error, .rows = {kRowErrors}});
  d.classes.push_back(
      {.id = kClassBeganBefore, .name = "Began before capture", .role = AnnotationRole::info, .rows = {kRowErrors}});
  d.rows = {{kRowValues, "Values"}, {kRowErrors, "Errors"}};
  d.outputs = {{.name = "words",
                .description = "values of bus, one of more than 32 bits as two words, low one first",
                .type = plugin::StreamType::words,
                .width = 32,
                .display = "Words",
                .carries = "parallel"}};
  return d;
}

std::expected<void, std::string> NativeParallel::check(const plugin::DecodeJob& job) const {
  uint32_t width = 0;
  for (uint32_t i = 0; i < kDataLines; ++i) {
    if (!job.channel(std::format("d{}", i))) continue;
    if (i != width) {
      return std::unexpected(std::format("channel 'd{}' is missing: data lines go from 'd0' without gap", width));
    }
    ++width;
  }
  if (job.option("transfers_per_value") != "1" && !job.channel("clk")) {
    return std::unexpected("joined values need channel 'clk'");
  }
  return {};
}

namespace {

constexpr uint64_t kNone = UINT64_MAX;

struct BusShape {
  uint32_t width = 0;
  uint32_t count = 1;
  bool highFirst = false;

  uint32_t valueClass() const { return NativeParallel::kClassValue + (width * count + 3) / 4 - 1; }
};

class ValueOutput {
 public:
  ValueOutput(plugin::Annotations& out, plugin::StreamWriter words, const BusShape& shape)
      : out_(out), words_(words), shape_(shape) {}

  void value(uint64_t begin, uint64_t end, uint64_t number) const {
    out_.emit(begin, end, NativeParallel::kRowValues, shape_.valueClass(), number);
    constexpr uint32_t kWordBits = 32;
    if (shape_.width * shape_.count <= kWordBits) {
      words_.put(begin, end, plugin::kItemData, number);
      return;
    }
    words_.put(begin, end, plugin::kItemData, number & 0xFFFF'FFFF);
    words_.put(begin, end, plugin::kItemData, number >> kWordBits);
  }

  void error(uint64_t begin, uint64_t end, uint32_t cls) const {
    out_.emit(begin, end, NativeParallel::kRowErrors, cls, 0);
  }

 private:
  plugin::Annotations& out_;
  plugin::StreamWriter words_;
  BusShape shape_;
};

class ClockedBus {
 public:
  ClockedBus(const ValueOutput& output, const BusShape& shape) : output_(output), shape_(shape) {}

  void start(bool enableActive) {
    if (enableActive && shape_.count > 1) output_.error(0, 1, NativeParallel::kClassBeganBefore);
  }

  void clockEdge(uint64_t at) {
    closeValue(at);
    if (edgeBefore_ != kNone) phaseEnd_ = at + (at - edgeBefore_);
    edgeBefore_ = at;
  }

  void transfer(uint64_t at, uint32_t word) {
    if (taken_ == 0) {
      groupBegin_ = at;
      group_ = 0;
    }
    const uint32_t place = shape_.highFirst ? shape_.count - 1 - taken_ : taken_;
    group_ |= uint64_t{word} << (place * shape_.width);
    if (++taken_ < shape_.count) return;
    taken_ = 0;
    open_ = true;
    openBegin_ = groupBegin_;
    openValue_ = group_;
    openEnd_ = phaseEnd_;
  }

  void disabled(uint64_t at) {
    if (open_) closeValue((std::max)(at, edgeBefore_ + 1));
    if (taken_ > 0) output_.error(groupBegin_, (std::max)(at, groupBegin_ + 1), NativeParallel::kClassIncomplete);
    taken_ = 0;
  }

  void advance(uint64_t position) {
    if (open_ && position >= openEnd_) closeValue(openEnd_);
  }

  void finish(uint64_t samples) { closeValue(samples); }

  uint64_t oldestOpen() const {
    if (open_) return openBegin_;
    return taken_ > 0 ? groupBegin_ : kNone;
  }

 private:
  void closeValue(uint64_t end) {
    if (!open_) return;
    open_ = false;
    output_.value(openBegin_, (std::min)(end, openEnd_), openValue_);
  }

  ValueOutput output_;
  BusShape shape_;
  uint64_t edgeBefore_ = kNone;
  uint64_t phaseEnd_ = kNone;
  uint32_t taken_ = 0;
  uint64_t groupBegin_ = 0;
  uint64_t group_ = 0;
  bool open_ = false;
  uint64_t openBegin_ = 0;
  uint64_t openEnd_ = 0;
  uint64_t openValue_ = 0;
};

class SettledBus {
 public:
  SettledBus(const ValueOutput& output, uint64_t settle) : output_(output), settle_(settle) {}

  void levels(uint64_t at, uint32_t word, bool enableActive) {
    if (word == word_ && enableActive == active_) return;
    accept(at);
    if (open_) output_.value(since_, at, value_);
    open_ = false;
    begin(at, word, enableActive);
  }

  void begin(uint64_t at, uint32_t word, bool enableActive) {
    word_ = word;
    active_ = enableActive;
    pending_ = enableActive;
    pendingSince_ = at;
  }

  void finish(uint64_t samples) {
    accept(samples);
    if (open_) output_.value(since_, samples, value_);
  }

  uint64_t oldestOpen() const {
    if (open_) return since_;
    return pending_ ? pendingSince_ : kNone;
  }

 private:
  void accept(uint64_t position) {
    if (!pending_ || position - pendingSince_ <= settle_) return;
    pending_ = false;
    open_ = true;
    since_ = pendingSince_;
    value_ = word_;
  }

  ValueOutput output_;
  uint64_t settle_;
  uint32_t word_ = 0;
  bool active_ = false;
  bool pending_ = false;
  uint64_t pendingSince_ = 0;
  bool open_ = false;
  uint64_t since_ = 0;
  uint32_t value_ = 0;
};

struct BusLines {
  std::optional<uint32_t> clk;
  std::optional<uint32_t> enable;
  std::array<uint32_t, NativeParallel::kDataLines> data{};
  bool activeHigh = false;
};

template <typename On>
uint32_t wordOf(uint32_t width, On&& level) {
  uint32_t word = 0;
  for (uint32_t i = 0; i < NativeParallel::kDataLines; ++i) word |= (level(i) ? 1u : 0u) << i;
  return word & ((1u << width) - 1);
}

std::optional<uint64_t> walkClocked(plugin::DecodeInput& input, const BusLines& lines, uint32_t width,
                                    plugin::Edge wanted, ClockedBus& bus) {
  constexpr uint32_t kFirstData = 2;
  std::array<plugin::WatchedLine, kFirstData + NativeParallel::kDataLines> watched{};
  watched[0] = {*lines.clk, plugin::Edge::any};
  watched[1] = {lines.enable.value_or(*lines.clk), plugin::Edge::any};
  for (uint32_t i = 0; i < NativeParallel::kDataLines; ++i) {
    watched[kFirstData + i] = {lines.data[i], plugin::Edge::any};
  }
  const bool hasEnable = lines.enable.has_value();
  const bool activeHigh = lines.activeHigh;
  return plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{},
      [&bus, hasEnable, activeHigh](uint32_t levels) {
        bus.start(hasEnable && ((levels & 2u) != 0) == activeHigh);
        return true;
      },
      [&bus, hasEnable, activeHigh, width, wanted](const auto& c) {
        const bool edge = c.changed(0);
        const bool was = !hasEnable || c.before(1) == activeHigh;
        const bool now = !hasEnable || c.after(1) == activeHigh;
        if (edge) bus.clockEdge(c.at());
        const bool sampling = wanted == plugin::Edge::any || c.after(0) == (wanted == plugin::Edge::rising);
        // WHY: Sender may change lines at clock edge itself, so level after edge can already be next value.
        if (edge && sampling && was) {
          bus.transfer(c.at(), wordOf(width, [&c](uint32_t i) { return c.before(kFirstData + i); }));
        }
        if (was && !now) bus.disabled(c.at());
        return true;
      });
}

std::optional<uint64_t> walkSettled(plugin::DecodeInput& input, const BusLines& lines, uint32_t width, SettledBus& bus) {
  constexpr size_t kEnable = NativeParallel::kDataLines;
  std::array<plugin::WatchedLine, NativeParallel::kDataLines + 1> watched{};
  for (size_t i = 0; i < NativeParallel::kDataLines; ++i) watched[i] = {lines.data[i], plugin::Edge::any};
  watched[kEnable] = {lines.enable.value_or(lines.data[0]), plugin::Edge::any};
  const bool hasEnable = lines.enable.has_value();
  const bool activeHigh = lines.activeHigh;
  return plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{},
      [&bus, hasEnable, activeHigh, width](uint32_t levels) {
        const bool active = !hasEnable || ((levels >> kEnable & 1u) != 0) == activeHigh;
        bus.begin(0, wordOf(width, [levels](uint32_t i) { return (levels >> i & 1u) != 0; }), active);
        return true;
      },
      [&bus, hasEnable, activeHigh, width](const auto& c) {
        const bool active = !hasEnable || c.after(kEnable) == activeHigh;
        bus.levels(c.at(), wordOf(width, [&c](uint32_t i) { return c.after(i); }), active);
        return true;
      });
}

}

std::expected<void, std::string> NativeParallel::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                        plugin::Annotations& out) {
  const auto first = job.channel("d0");
  if (!first) return std::unexpected("parallel bus needs D0");
  BusLines lines{.clk = job.channel("clk"), .enable = job.channel("enable")};
  lines.activeHigh = job.option("enable_active") == "high";
  BusShape shape;
  for (uint32_t i = 0; i < kDataLines; ++i) {
    const auto line = job.channel(std::format("d{}", i));
    lines.data[i] = line.value_or(*first);
    if (line) shape.width = i + 1;
  }
  shape.count = static_cast<uint32_t>(job.option("transfers_per_value").front() - '0');
  shape.highFirst = job.option("first_transfer") == "high";
  const auto words = out.output(job, "words");
  if (!words) return std::unexpected(words.error());
  const ValueOutput output(out, *words, shape);

  if (lines.clk) {
    ClockedBus bus(output, shape);
    auto progress = [&bus](uint64_t position) {
      bus.advance(position);
      return bus.oldestOpen();
    };
    input.onProgress(progress);
    const std::string_view edge = job.option("clock_edge");
    const plugin::Edge wanted = edge == "both"      ? plugin::Edge::any
                                : edge == "falling" ? plugin::Edge::falling
                                                    : plugin::Edge::rising;
    if (const auto end = walkClocked(input, lines, shape.width, wanted, bus)) bus.finish(*end);
  } else {
    SettledBus bus(output, static_cast<uint64_t>(job.optionInt("settle_samples").value_or(1)));
    auto oldestOpen = [&bus] { return bus.oldestOpen(); };
    input.onProgress(oldestOpen);
    if (const auto end = walkSettled(input, lines, shape.width, bus)) bus.finish(*end);
  }
  return {};
}

}
