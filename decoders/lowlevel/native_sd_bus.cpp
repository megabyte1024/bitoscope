/*
 * SPDX-License-Identifier: MIT
 */

#include "native_sd_bus.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "sd_bus_data.h"
#include "sd_bus_tokens.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kNone = UINT64_MAX;
constexpr uint32_t kTokenBits = 48;
constexpr uint32_t kLongTokenBits = 136;
constexpr uint32_t kResponseClocks = 64;
constexpr uint32_t kQuietClocks = 8;
constexpr uint32_t kMostSetBytes = 512;

struct Clock {
  uint64_t at = 0;
  uint64_t before = 0;
};

struct Options {
  uint32_t fixedWidth = 0;
  uint32_t dataLines = 0;
  uint32_t blockBytes = 512;
};

struct Awaited {
  SdResponse response = SdResponse::none;
  std::string name;
  std::optional<SdTransfer> write;
};

class SdBusJob {
 public:
  SdBusJob(plugin::Annotations& out, plugin::StreamWriter blocks, const Options& options)
      : out_(out), data_(out, blocks), options_(options) {
    if (options_.fixedWidth != 0) width_ = options_.fixedWidth;
    resetCard();
  }

  void clock(uint64_t at, bool cmd, uint32_t dataLevels) {
    const Clock now{at, lastClock_.value_or(at)};
    data_.clock(now.at, now.before, dataLevels);
    commandBit(now, cmd);
    lastClock_ = at;
  }

  void finish(uint64_t samples) {
    if (lastClock_) data_.finish(*lastClock_, samples);
  }

  uint64_t oldestOpen() const {
    const uint64_t token = count_ > 0 ? at_[0] : kNone;
    return (std::min)({token, data_.oldestOpen(), lastClock_.value_or(kNone)});
  }

 private:
  void commandBit(Clock now, bool bit) {
    const uint32_t highBefore = high_;
    high_ = bit ? (std::min)(high_ + 1, kQuietClocks) : 0;
    if (count_ == 0) {
      if (bit || highBefore == 0) return countSilence(now);
      quietStart_ = highBefore == kQuietClocks;
      return take(now.at, bit);
    }
    take(now.at, bit);
    if (count_ == 2) startToken(now);
    if (count_ == length_) endToken(now);
  }

  void take(uint64_t at, bool bit) {
    bits_[count_] = bit ? 1 : 0;
    at_[count_] = at;
    ++count_;
  }

  bool fromHost() const { return bits_[1] != 0; }

  void startToken(Clock now) {
    length_ = kTokenBits;
    if (fromHost()) {
      if (awaited_) noResponse(now);
    } else if (awaited_ && awaited_->response == SdResponse::r2) {
      length_ = kLongTokenBits;
    }
  }

  void countSilence(Clock now) {
    if (awaited_ && ++silence_ > kResponseClocks) noResponse(now);
  }

  void noResponse(Clock now) {
    out_.emitBytes(now.before, now.at + 1, NativeSdBus::kRowErrors, NativeSdBus::kClassNoResponse,
                   bytesOf(awaited_->name));
    application_ = false;
    awaited_.reset();
  }

  static std::span<const uint8_t> bytesOf(std::string_view text) {
    return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
  }

  void endToken(Clock now) {
    const std::span<const uint8_t> token(bits_.data(), length_);
    const auto index = static_cast<uint32_t>(sdNumber(token, 2, 6));
    const SdResponse expected = awaited_ ? awaited_->response : sdResponseByIndex(index);
    const SdResponse kind = fromHost() ? SdResponse::none : expected;
    const bool crcRight = sdCrcMatches(token, kind);
    const bool endRight = token.back() != 0;
    if (!synced_ && !(fromHost() && quietStart_ && crcRight && endRight)) return searchAgain();
    synced_ = true;
    count_ = 0;
    showFields(token, kind);
    if (!endRight) error(now, NativeSdBus::kClassWrongEndBit);
    if (!crcRight) error(now, NativeSdBus::kClassWrongCrc7);
    if (token[1] != 0) {
      command(token, now, crcRight && endRight);
    } else {
      response(token, kind, now, crcRight && endRight);
    }
  }

  void searchAgain() {
    const uint32_t taken = count_;
    const std::array<uint8_t, kLongTokenBits> bits = bits_;
    const std::array<uint64_t, kLongTokenBits> at = at_;
    count_ = 0;
    high_ = 0;
    for (uint32_t i = 1; i < taken; ++i) commandBit({at[i], at[i - 1]}, bits[i] != 0);
  }

  void error(Clock now, uint32_t cls) { out_.emit(now.before, now.at + 1, NativeSdBus::kRowErrors, cls, 0); }

  void field(size_t first, size_t last, uint32_t cls, uint64_t value) {
    out_.emit(at_[first], at_[last] + 1, NativeSdBus::kRowFields, cls, value);
  }

  void showFields(std::span<const uint8_t> token, SdResponse kind) {
    field(2, 7, NativeSdBus::kClassIndex, sdNumber(token, 2, 6));
    if (kind == SdResponse::r2) {
      std::array<uint8_t, 15> content{};
      for (size_t i = 0; i < content.size(); ++i) content[i] = static_cast<uint8_t>(sdNumber(token, 8 + 8 * i, 8));
      out_.emitBytes(at_[8], at_[127] + 1, NativeSdBus::kRowFields, NativeSdBus::kClassRegisterContent, content);
      field(128, 134, NativeSdBus::kClassCrc7, sdNumber(token, 128, 7));
      return;
    }
    const uint32_t cls = token[1] != 0 ? NativeSdBus::kClassArgument : NativeSdBus::kClassContent;
    field(8, 39, cls, sdNumber(token, 8, 32));
    if (kind == SdResponse::r3 || kind == SdResponse::r4) return;
    field(40, 46, NativeSdBus::kClassCrc7, sdNumber(token, 40, 7));
  }

  void show(Clock now, uint32_t row, uint32_t cls, std::string_view text) {
    out_.emitBytes(at_[0], now.at + 1, row, cls, bytesOf(text));
  }

  void command(std::span<const uint8_t> token, Clock now, bool sound) {
    const auto index = static_cast<uint32_t>(sdNumber(token, 2, 6));
    const auto argument = static_cast<uint32_t>(sdNumber(token, 8, 32));
    const SdCommand* special = application_ ? findSdApplicationCommand(index) : nullptr;
    const SdCommand* known = special != nullptr ? special : findSdCommand(index);
    const bool isApplication = special != nullptr;
    application_ = false;
    const std::string name = std::format("{}{}", isApplication ? "ACMD" : "CMD", index);
    if (known == nullptr) {
      show(now, NativeSdBus::kRowCommands, NativeSdBus::kClassCommand, std::format("{}: 0x{:08X}", name, argument));
    } else {
      const uint32_t kinds = isApplication ? NativeSdBus::kClassNamedApplicationCommand : NativeSdBus::kClassNamedCommand;
      out_.emit(at_[0], now.at + 1, NativeSdBus::kRowCommands, kinds + index, argument);
    }
    awaited_.reset();
    if (!sound || known == nullptr) return;
    const uint32_t count = count23_;
    count23_ = 0;
    applyToCard(*known, isApplication, argument, now);
    await(*known, argument, name);
    if (known->data != SdData::none) startTransfer(*known, argument, count, now);
  }

  void await(const SdCommand& command, uint32_t argument, std::string_view name) {
    const bool deselectsAll = command.index == 7 && (argument >> 16) == 0;
    if (command.response == SdResponse::none || deselectsAll) return;
    awaited_ = Awaited{command.response, std::string(name), std::nullopt};
    silence_ = 0;
  }

  void applyToCard(const SdCommand& command, bool isApplication, uint32_t argument, Clock now) {
    if (isApplication) {
      if (command.index == 6) selectWidth(argument & 3u);
      return;
    }
    switch (command.index) {
      case 0:
        data_.stop(now.at, now.before, false);
        resetCard();
        selectWidth(0);
        return;
      case 7:
      case 15: data_.stop(now.at, now.before, false); return;
      case 12: data_.stop(now.at, now.before, true); return;
      case 16:
        if (argument >= 1 && argument <= kMostSetBytes) setBytes_ = argument;
        return;
      case 23: count23_ = argument; return;
      case 55: application_ = true; return;
      default: return;
    }
  }

  void resetCard() {
    setBytes_ = options_.blockBytes;
    highCapacity_ = false;
    count23_ = 0;
  }

  void selectWidth(uint32_t code) {
    if (options_.fixedWidth != 0) return;
    if (code == 0) width_ = 1;
    if (code == 2) width_ = 4;
  }

  uint32_t blockBytesOf(const SdCommand& command) const {
    if (command.length == SdLength::fixed) return command.bytes;
    return command.length == SdLength::memory && highCapacity_ ? kMostSetBytes : setBytes_;
  }

  void startTransfer(const SdCommand& command, uint32_t argument, uint32_t count, Clock now) {
    constexpr uint32_t kGeneralCommand = 56;
    SdTransfer transfer;
    transfer.write = command.data == SdData::write || (command.index == kGeneralCommand && (argument & 1u) == 0);
    transfer.width = width_.value_or(1);
    transfer.widthFromStartBits = !width_ && options_.dataLines == NativeSdBus::kDataLines;
    transfer.bytes = blockBytesOf(command);
    transfer.blocks = command.multiple ? count : 1;
    transfer.openEnded = command.multiple && count == 0;
    if (transfer.width > options_.dataLines) return data_.stop(now.at, now.before, false);
    if (!transfer.write) return data_.arm(transfer, now.at, now.before);
    data_.stop(now.at, now.before, false);
    awaited_->write = transfer;
  }

  void response(std::span<const uint8_t> token, SdResponse kind, Clock now, bool sound) {
    show(now, NativeSdBus::kRowResponses, NativeSdBus::kClassResponse + static_cast<uint32_t>(kind),
         sdResponseText(token, kind));
    if (!awaited_) return;
    const auto content = static_cast<uint32_t>(sdNumber(token, 8, 32));
    if (sound && kind == SdResponse::r3 && (content >> 31) != 0) highCapacity_ = (content >> 30 & 1u) != 0;
    if (awaited_->write) data_.arm(*awaited_->write, now.at, now.before);
    awaited_.reset();
  }

  plugin::Annotations& out_;
  SdDataLines data_;
  Options options_;

  std::optional<uint64_t> lastClock_;
  std::array<uint8_t, kLongTokenBits> bits_{};
  std::array<uint64_t, kLongTokenBits> at_{};
  uint32_t count_ = 0;
  uint32_t length_ = kTokenBits;
  uint32_t high_ = 0;
  bool quietStart_ = false;
  bool synced_ = false;

  std::optional<Awaited> awaited_;
  uint32_t silence_ = 0;
  bool application_ = false;

  std::optional<uint32_t> width_;
  uint32_t setBytes_ = 512;
  uint32_t count23_ = 0;
  bool highCapacity_ = false;
};

uint32_t connectedDataLines(const plugin::DecodeJob& job) {
  uint32_t lines = 0;
  while (lines < NativeSdBus::kDataLines && job.channel(std::format("d{}", lines))) ++lines;
  return lines;
}

}

std::expected<void, std::string> NativeSdBus::check(const plugin::DecodeJob& job) const {
  const uint32_t lines = connectedDataLines(job);
  for (uint32_t i = lines; i < kDataLines; ++i) {
    if (job.channel(std::format("d{}", i))) {
      return std::unexpected(std::format("channel 'd{}' is missing: data lines go from 'd0' without gap", lines));
    }
  }
  if (job.option("bus_width") == "4" && lines < kDataLines) {
    return std::unexpected("bus width 4 needs channels 'd0', 'd1', 'd2' and 'd3'");
  }
  return {};
}

std::expected<void, std::string> NativeSdBus::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                     plugin::Annotations& out) {
  const auto clk = job.channel("clk");
  const auto cmd = job.channel("cmd");
  if (!clk || !cmd) return std::unexpected("SD card bus needs CLK and CMD");
  const auto blocks = out.output(job, "blocks");
  if (!blocks) return std::unexpected(blocks.error());

  const std::string_view width = job.option("bus_width");
  const Options options{.fixedWidth = width == "4" ? 4u : width == "1" ? 1u : 0u,
                        .dataLines = connectedDataLines(job),
                        .blockBytes = static_cast<uint32_t>(job.optionInt("block_bytes").value_or(512))};
  SdBusJob bus(out, *blocks, options);
  auto oldestOpen = [&bus] { return bus.oldestOpen(); };
  input.onProgress(oldestOpen);

  constexpr size_t kFirstData = 2;
  std::array<plugin::WatchedLine, kFirstData + kDataLines> watched{};
  watched.fill({*clk, plugin::Edge::any});
  watched[0] = {*clk, plugin::Edge::rising};
  watched[1] = {*cmd, plugin::Edge::any};
  for (uint32_t i = 0; i < options.dataLines; ++i) {
    watched[kFirstData + i] = {*job.channel(std::format("d{}", i)), plugin::Edge::any};
  }
  const uint32_t dataMask = (1u << options.dataLines) - 1;

  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&bus, dataMask](const auto& c) {
        if (!c.changed(0)) return true;
        uint32_t levels = 0;
        for (uint32_t i = 0; i < kDataLines; ++i) levels |= (c.before(kFirstData + i) ? 1u : 0u) << i;
        // WHY: Sender may change lines at clock edge itself, so level after edge can already be next bit.
        bus.clock(c.at(), c.before(1), levels & dataMask);
        return true;
      });
  if (end) bus.finish(*end);
  return {};
}

}
