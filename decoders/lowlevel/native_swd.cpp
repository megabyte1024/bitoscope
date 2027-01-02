/*
 * SPDX-License-Identifier: MIT
 */

#include "native_swd.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "swd_ports.h"
#include "swd_request.h"
#include "swd_search.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeSwd::declaration() const {
  DecoderDeclaration d;
  d.name = "swd";
  d.display = "SWD";
  d.version = "0.6.0";
  d.channels = {{.name = "swclk", .description = "clock", .display = "SWCLK"},
                {.name = "swdio", .description = "data", .display = "SWDIO"}};
  d.options = {
      {.name = "show_bits",
       .description = "one annotation per clock",
       .defaultValue = "yes",
       .allowedValues = {"yes", "no"},
       .display = "Show bits"},
  };
  const auto plain = [&d](uint32_t id, std::string_view name, AnnotationRole role, std::vector<uint32_t> rows) {
    d.classes.push_back({.id = id, .name = std::string(name), .role = role, .rows = std::move(rows)});
  };
  const auto request = [&d](uint32_t id, std::string_view name) {
    d.classes.push_back({.id = id,
                         .name = std::string(name),
                         .format = ValueFormat::hex,
                         .hexDigits = 2,
                         .role = AnnotationRole::address,
                         .rows = {kRowFields}});
  };
  d.classes.push_back(
      {.id = kClassTransfer, .format = ValueFormat::text, .role = AnnotationRole::data, .rows = {kRowTransfers}});
  request(kClassWriteDp, "Write DP");
  request(kClassReadDp, "Read DP");
  request(kClassWriteAp, "Write AP");
  request(kClassReadAp, "Read AP");
  plain(kClassOk, "OK", AnnotationRole::ok, {kRowFields});
  d.classes.push_back({.id = kClassData,
                       .name = "Data",
                       .format = ValueFormat::hex,
                       .hexDigits = 8,
                       .role = AnnotationRole::data,
                       .rows = {kRowFields}});
  d.classes.push_back({.id = kClassParity,
                       .name = "Parity",
                       .format = ValueFormat::decimal,
                       .role = AnnotationRole::control,
                       .rows = {kRowFields}});
  plain(kClassWait, "WAIT", AnnotationRole::error, {kRowFields, kRowErrors});
  plain(kClassFault, "FAULT", AnnotationRole::error, {kRowFields, kRowErrors});
  plain(kClassNoAnswer, "No answer", AnnotationRole::error, {kRowFields, kRowErrors});
  d.classes.push_back({.id = kClassWrongAck,
                       .name = "Wrong ACK",
                       .format = ValueFormat::hex,
                       .hexDigits = 1,
                       .role = AnnotationRole::error,
                       .rows = {kRowFields, kRowErrors}});
  plain(kClassWrongRequestParity, "Wrong parity of request", AnnotationRole::error, {kRowErrors});
  plain(kClassWrongRequest, "Wrong request", AnnotationRole::error, {kRowErrors});
  plain(kClassWrongDataParity, "Wrong parity of data", AnnotationRole::error, {kRowErrors});
  plain(kClassNoDpidrRead, "No read of DPIDR after line reset", AnnotationRole::error, {kRowErrors});
  d.classes.push_back({.id = kClassShortLineReset,
                       .name = "Line reset too short",
                       .format = ValueFormat::nOfM,
                       .role = AnnotationRole::error,
                       .rows = {kRowErrors}});
  plain(kClassIncompleteTransfer, "Incomplete transfer", AnnotationRole::error, {kRowErrors});
  plain(kClassLineReset, "Line reset", AnnotationRole::start, {kRowBus});
  plain(kClassJtagToSwd, "JTAG to SWD", AnnotationRole::control, {kRowBus});
  plain(kClassSwdToJtag, "SWD to JTAG", AnnotationRole::control, {kRowBus});
  plain(kClassSwdToDormant, "SWD to dormant", AnnotationRole::control, {kRowBus});
  plain(kClassJtagToDormant, "JTAG to dormant", AnnotationRole::control, {kRowBus});
  plain(kClassSelectionAlert, "Selection alert", AnnotationRole::control, {kRowBus});
  plain(kClassSwdActivation, "Activation of SWD", AnnotationRole::control, {kRowBus});
  plain(kClassJtagActivation, "Activation of JTAG", AnnotationRole::control, {kRowBus});
  plain(kClassUnknownActivation, "Unknown activation code", AnnotationRole::control, {kRowBus});
  d.classes.push_back({.id = kClassIdle,
                       .name = "Idle clocks",
                       .format = ValueFormat::decimal,
                       .role = AnnotationRole::info,
                       .rows = {kRowBus}});
  d.classes.push_back(
      {.id = kClassBit, .format = ValueFormat::decimal, .role = AnnotationRole::bit, .rows = {kRowBits}});
  d.rows = {{kRowBits, "Bits"},
            {kRowFields, "Fields"},
            {kRowTransfers, "Transfers"},
            {kRowBus, "Bus"},
            {kRowErrors, "Errors"}};
  d.outputs = {{.name = "transfers",
                .description = "request, answer and data of each transfer",
                .type = plugin::StreamType::packets,
                .width = 32,
                .display = "Transfers",
                .carries = "swd"}};
  return d;
}

namespace {

constexpr uint64_t kAlertFirstHalf = 0x8685'2D95'6209'F392;
constexpr uint64_t kAlertSecondHalf = 0x19BC'0EA2'E3DD'AFE9;
constexpr uint32_t kAlertClocks = 128;
constexpr uint32_t kLineResetClocks = 50;

struct Sequence {
  uint32_t cls;
  uint32_t clocks;
  uint64_t firstHalf;
  uint64_t secondHalf = 0;

  constexpr bool bit(uint32_t clock) const {
    return ((clock < 64 ? firstHalf >> clock : secondHalf >> (clock - 64)) & 1) != 0;
  }
};

constexpr Sequence kJtagToDormant{NativeSwd::kClassJtagToDormant, 31, 0x33BB'BBBA};
constexpr std::array<Sequence, 5> kAfterLineReset{{{NativeSwd::kClassJtagToSwd, 16, 0xE79E},
                                                   {NativeSwd::kClassSwdToJtag, 16, 0xE73C},
                                                   {NativeSwd::kClassSwdToDormant, 16, 0xE3BC},
                                                   kJtagToDormant,
                                                   {NativeSwd::kClassSelectionAlert, kAlertClocks, kAlertFirstHalf,
                                                    kAlertSecondHalf}}};

constexpr bool noSequenceReadsAsRequest() {
  for (const Sequence& sequence : kAfterLineReset) {
    const auto firstHigh = static_cast<uint32_t>(std::countr_zero(sequence.firstHalf));
    if (swdRequestFits(static_cast<uint32_t>(sequence.firstHalf >> firstHigh) & 0xFF)) return false;
  }
  return true;
}
static_assert(noSequenceReadsAsRequest());

struct Run {
  uint64_t from = 0;
  uint32_t clocks = 0;

  void clock(uint64_t at) {
    if (clocks++ == 0) from = at;
  }
};

class SwdJob {
 public:
  SwdJob(plugin::Annotations& out, plugin::StreamWriter transfers, bool showBits)
      : out_(out), transfers_(transfers), showBits_(showBits) {}

  void clock(uint64_t at, bool bit) {
    showBit(at);
    bitAt_ = at;
    bit_ = bit;
    history_.add(at, bit);
    highsOnLine_ = bit ? highsOnLine_ + 1 : 0;
    lowsOnLine_ = bit ? 0 : lowsOnLine_ + 1;
    if (bit) {
      highs_.clock(at);
    } else if (state_ != State::shortLineReset && state_ != State::lineReset) {
      highs_ = {};
    }
    if (highsOnLine_ == kLineResetClocks) {
      state_ = State::lineReset;
      ports_.lineReset();
      return;
    }
    switch (state_) {
      case State::searching: return search(at);
      case State::lineReset: return inLineReset(at, bit);
      case State::switchedToSwd: return bit ? void() : beginAfterReset(at, bit);
      case State::afterReset: return afterReset(at, bit);
      case State::idle: return idle(at, bit);
      case State::shortLineReset: return shortLineReset(at, bit);
      case State::transfer: return transfer(at, bit);
      case State::activation: return activation(at, bit);
    }
  }

  void finish(uint64_t end) {
    showBit(end);
    if (state_ == State::lineReset) bus(highs_.from, end, NativeSwd::kClassLineReset);
    if (state_ == State::idle && request_.clocks == 0) showIdle(end);
    if (state_ == State::afterReset && request_.clocks == 0) showIdleAfterReset(end);
    if (state_ == State::transfer && !shown_) {
      error(transferFrom_, end, NativeSwd::kClassIncompleteTransfer);
      if (packetOpen_) transfers_.put(end - 1, end, plugin::kItemBoundary, 0, plugin::kItemDamaged);
    }
  }

  uint64_t oldestOpen() const {
    return showBits_ && bitAt_ != 0 ? (std::min)(bitAt_, oldestOpenResult()) : oldestOpenResult();
  }

 private:
  enum class State { searching, lineReset, switchedToSwd, afterReset, idle, shortLineReset, transfer, activation };

  class History {
   public:
    void add(uint64_t at, bool bit) {
      older_ = older_ >> 1 | newer_ << 63;
      newer_ = newer_ >> 1 | uint64_t{bit} << 63;
      at_[clocks_++ % at_.size()] = at;
    }
    uint64_t last64() const { return newer_; }
    bool endsWithAlert() const { return older_ == kAlertFirstHalf && newer_ == kAlertSecondHalf; }
    bool endsWithJtagToDormant() const {
      constexpr uint32_t kHighsBefore = 5;
      constexpr uint64_t kExpected = kJtagToDormant.firstHalf << kHighsBefore | 0x1F;
      return newer_ >> (64 - kJtagToDormant.clocks - kHighsBefore) == kExpected;
    }
    uint64_t at(uint32_t clocksAgo) const { return at_[(clocks_ - 1 - clocksAgo) % at_.size()]; }

   private:
    uint64_t older_ = 0;
    uint64_t newer_ = 0;
    std::array<uint64_t, kAlertClocks> at_{};
    uint64_t clocks_ = 0;
  };

  struct Collected {
    uint64_t from = 0;
    uint32_t clocks = 0;
    uint32_t bits = 0;

    void add(uint64_t at, bool bit) {
      if (clocks == 0) from = at;
      bits |= (bit ? 1u : 0u) << clocks++;
    }
  };

  uint64_t oldestOpenResult() const {
    const uint64_t highs = highs_.clocks > 0 ? highs_.from : UINT64_MAX;
    switch (state_) {
      case State::searching:
        return (std::min)(highs, clocksSearched_ > 0 ? searchedClock(kAlertClocks - 1) : UINT64_MAX);
      case State::switchedToSwd:
      case State::lineReset:
      case State::shortLineReset: return highs;
      case State::afterReset: return sequenceFrom_;
      case State::idle: return request_.clocks > 0 ? request_.from : idle_.clocks > 0 ? idle_.from : UINT64_MAX;
      case State::transfer: return shown_ ? UINT64_MAX : transferFrom_;
      case State::activation: return (std::min)(highs, code_.clocks > 0 ? code_.from : UINT64_MAX);
    }
    return 0;
  }

  void showBit(uint64_t end) {
    if (showBits_ && bitAt_ != 0) out_.emit(bitAt_, end, NativeSwd::kRowBits, NativeSwd::kClassBit, bit_ ? 1 : 0);
  }
  void bus(uint64_t from, uint64_t end, uint32_t cls, uint64_t value = 0) {
    out_.emit(from, end, NativeSwd::kRowBus, cls, value);
  }
  void field(uint64_t from, uint64_t end, uint32_t cls, uint64_t value = 0) {
    out_.emit(from, end, NativeSwd::kRowFields, cls, value);
  }
  void error(uint64_t from, uint64_t end, uint32_t cls, uint64_t value = 0) {
    out_.emit(from, end, NativeSwd::kRowErrors, cls, value);
  }

  void goIdle(bool sure) {
    state_ = State::idle;
    sure_ = sure;
    idle_ = {};
    request_ = {};
    highs_ = {};
  }

  void goSearching() {
    state_ = State::searching;
    clocksSearched_ = 0;
    highs_ = {};
    search_.restart();
    inResetState_ = false;
  }

  void loseTrack(uint64_t at) {
    transfers_.put(at, at + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged);
    ports_.transfersMissed();
    goSearching();
  }

  uint64_t searchedClock(uint32_t clocksAgo) const {
    return history_.at((std::min)(clocksAgo, clocksSearched_ - 1));
  }

  void search(uint64_t at) {
    if (clocksSearched_ < kAlertClocks) ++clocksSearched_;
    if (history_.endsWithAlert()) {
      bus(searchedClock(kAlertClocks - 1), at + 1, NativeSwd::kClassSelectionAlert);
      return awaitActivation();
    }
    if (history_.endsWithJtagToDormant()) {
      bus(searchedClock(kJtagToDormant.clocks - 1), at + 1, NativeSwd::kClassJtagToDormant);
      switchAway();
    }
    if (otherProtocol_) return;
    if (search_.transferEndsHere(history_.last64(), ports_.turnaround())) {
      if (const auto found = search_.overrunDetectionFound()) ports_.overrunDetectionIs(*found);
      return goIdle(true);
    }
    constexpr uint32_t kMoreLowsThanAnyTransferHas = 38;
    if (lowsOnLine_ >= kMoreLowsThanAnyTransferHas) goIdle(false);
  }

  void switchAway() {
    otherProtocol_ = true;
    ports_.connectionBegins();
    goSearching();
  }

  void inLineReset(uint64_t at, bool bit) {
    if (bit) return;
    bus(highs_.from, at, NativeSwd::kClassLineReset);
    beginAfterReset(at, bit);
  }

  void beginAfterReset(uint64_t at, bool bit) {
    state_ = State::afterReset;
    highs_ = {};
    idle_ = {};
    request_ = {};
    sequenceFrom_ = at;
    sequenceClocks_ = 0;
    possible_.fill(true);
    afterReset(at, bit);
  }

  void afterReset(uint64_t at, bool bit) {
    bool anyPossible = false;
    for (size_t i = 0; i < kAfterLineReset.size(); ++i) {
      const Sequence& sequence = kAfterLineReset[i];
      possible_[i] = possible_[i] && sequence.bit(sequenceClocks_) == bit;
      if (possible_[i] && sequence.clocks == sequenceClocks_ + 1) return sequenceSeen(at, sequence.cls);
      anyPossible = anyPossible || possible_[i];
    }
    ++sequenceClocks_;

    const bool requestBegins = bit && request_.clocks == 0;
    if (requestBegins) showIdleAfterReset(at);
    if (request_.clocks == 0 && !bit) return idle_.clock(at);
    if (request_.clocks < kSwdRequestBits) request_.add(at, bit);
    if (request_.clocks < kSwdRequestBits) return;
    const bool fits = swdRequestFits(request_.bits) && (!otherProtocol_ || request_.bits == kSwdReadOfDpidr);
    if (fits) {
      otherProtocol_ = false;
      return beginTransfer(at, true);
    }
    if (!anyPossible) wrongRequest(at, !otherProtocol_);
  }

  void sequenceSeen(uint64_t at, uint32_t cls) {
    bus(sequenceFrom_, at + 1, cls);
    if (cls == NativeSwd::kClassSelectionAlert) return awaitActivation();
    if (cls != NativeSwd::kClassJtagToSwd) return switchAway();
    ports_.connectionBegins();
    otherProtocol_ = false;
    highs_ = {};
    state_ = State::switchedToSwd;
  }

  void awaitActivation() {
    state_ = State::activation;
    clocksBeforeCode_ = 4;
    code_ = {};
    highs_ = {};
  }

  void activation(uint64_t at, bool bit) {
    if (clocksBeforeCode_ > 0) {
      --clocksBeforeCode_;
      return;
    }
    code_.add(at, bit);
    constexpr uint32_t kShortCode = 8, kLongCode = 12;
    if (code_.clocks < kShortCode) return;
    constexpr uint32_t kSwdCode = 0x1A, kJtagCode = 0x0A;
    uint32_t cls = NativeSwd::kClassUnknownActivation;
    if (code_.clocks == kShortCode) {
      if (code_.bits == 0) return;
      if (code_.bits == kSwdCode) cls = NativeSwd::kClassSwdActivation;
      if (code_.bits == kJtagCode) cls = NativeSwd::kClassJtagActivation;
    } else {
      if (code_.clocks < kLongCode) return;
      if (code_.bits == 0) cls = NativeSwd::kClassJtagActivation;
    }
    bus(code_.from, at + 1, cls);
    switchAway();
    otherProtocol_ = cls != NativeSwd::kClassSwdActivation;
  }

  void showIdle(uint64_t end) {
    if (idle_.clocks > 0) bus(idle_.from, end, NativeSwd::kClassIdle, idle_.clocks);
  }

  void showIdleAfterReset(uint64_t end) {
    constexpr uint32_t kBelongToLineReset = 2;
    if (idle_.clocks > kBelongToLineReset && !otherProtocol_) showIdle(end);
  }

  void idle(uint64_t at, bool bit) {
    if (request_.clocks == 0) {
      if (!bit) return idle_.clock(at);
      showIdle(at);
      idle_ = {};
    }
    request_.add(at, bit);
    if (request_.clocks < kSwdRequestBits) return;
    swdRequestFits(request_.bits) ? beginTransfer(at, false) : wrongRequest(at, sure_);
  }

  void wrongRequest(uint64_t at, bool report) {
    sure_ = report;
    if (request_.bits == 0xFF) {
      state_ = State::shortLineReset;
      return;
    }
    if (!report) return goSearching();
    error(request_.from, at + 1, swdStartStopParkFit(request_.bits) ? NativeSwd::kClassWrongRequestParity
                                                                    : NativeSwd::kClassWrongRequest);
    loseTrack(at);
  }

  void shortLineReset(uint64_t at, bool bit) {
    if (bit) return;
    if (sure_) {
      error(highs_.from, at, NativeSwd::kClassShortLineReset, highs_.clocks | uint64_t{kLineResetClocks} << 32);
      loseTrack(at);
    } else {
      goSearching();
    }
    search(at);
  }

  void beginTransfer(uint64_t at, bool firstAfterReset) {
    state_ = State::transfer;
    asked_ = swdRequestOf(request_.bits);
    transferFrom_ = request_.from;
    turnaround_ = ports_.turnaround();
    clock_ = kSwdRequestBits;
    clocksOfTransfer_ = swdClocksWithData(turnaround_);
    answer_ = {};
    data_ = {};
    shown_ = false;
    packetOpen_ = false;
    refused_ = false;
    selectsTarget_ = firstAfterReset && !asked_.ap && !asked_.read && asked_.address == kTargetSelAddress;
    inResetState_ = inResetState_ || firstAfterReset;
    const uint32_t ofDp = asked_.read ? NativeSwd::kClassReadDp : NativeSwd::kClassWriteDp;
    const uint32_t ofAp = asked_.read ? NativeSwd::kClassReadAp : NativeSwd::kClassWriteAp;
    field(transferFrom_, at + 1, asked_.ap ? ofAp : ofDp, asked_.address);
    if (inResetState_ && !selectsTarget_ && request_.bits != kSwdReadOfDpidr) {
      error(transferFrom_, at + 1, NativeSwd::kClassNoDpidrRead);
    }
  }

  void transfer(uint64_t at, bool bit) {
    const uint32_t clock = clock_++;
    const uint32_t firstAnswer = kSwdRequestBits + turnaround_;
    const uint32_t firstData = swdFirstDataClock(asked_, turnaround_);
    if (clock >= firstAnswer && clock < firstAnswer + kSwdAnswerBits) {
      answer_.add(at, bit);
      if (answer_.clocks == kSwdAnswerBits) answered(at);
      if (state_ != State::transfer) return;
    } else if (!refused_ && clock >= firstData && clock < firstData + kSwdDataBits) {
      data_.add(at, bit);
      if (data_.clocks == kSwdDataBits) field(data_.from, at + 1, NativeSwd::kClassData, data_.bits);
    } else if (!refused_ && clock == firstData + kSwdDataBits) {
      dataComplete(at, bit);
    }
    if (clock_ == clocksOfTransfer_) {
      inResetState_ = selectsTarget_;
      goIdle(true);
    }
  }

  void answered(uint64_t at) {
    const uint32_t answer = selectsTarget_ ? 0 : answer_.bits;
    transfers_.put(transferFrom_, at + 1, plugin::kItemBegin, ((request_.bits >> 1) & 0xF) | answer << 4);
    packetOpen_ = true;
    if (selectsTarget_) return;
    switch (answer) {
      case kSwdOk: return field(answer_.from, at + 1, NativeSwd::kClassOk);
      case kSwdWait: return refused(at, NativeSwd::kClassWait, "WAIT");
      case kSwdFault: ports_.transferFaulted(); return refused(at, NativeSwd::kClassFault, "FAULT");
      case kSwdLineNotDriven: withoutData(at, NativeSwd::kClassNoAnswer, 0, "no answer"); break;
      default: withoutData(at, NativeSwd::kClassWrongAck, answer, std::format("wrong ACK 0x{:X}", answer));
    }
    loseTrack(at);
  }

  void withoutData(uint64_t at, uint32_t cls, uint64_t value, std::string_view text) {
    field(answer_.from, at + 1, cls, value);
    error(answer_.from, at + 1, cls, value);
    showTransfer(at, text);
  }

  void refused(uint64_t at, uint32_t cls, std::string_view text) {
    withoutData(at, cls, 0, text);
    const std::optional<bool> dataFollows = ports_.overrunDetection();
    if (!dataFollows) {
      loseTrack(at);
      return search_.restartAfterRefusal(turnaround_);
    }
    transfers_.put(at, at + 1, plugin::kItemBoundary);
    refused_ = true;
    if (!*dataFollows) clocksOfTransfer_ = swdClocksWithoutData(turnaround_);
  }

  void dataComplete(uint64_t at, bool parity) {
    const bool fits = (std::popcount(data_.bits) % 2 != 0) == parity;
    field(at, at + 1, NativeSwd::kClassParity, parity ? 1 : 0);
    if (!fits) error(data_.from, at + 1, NativeSwd::kClassWrongDataParity);
    const std::string origin = ports_.originOfReadValue(asked_);
    showTransfer(at, origin.empty() ? std::format("0x{:08X}", data_.bits)
                                    : std::format("0x{:08X} (value of {})", data_.bits, origin));
    transfers_.put(data_.from, at + 1, plugin::kItemData, data_.bits, fits ? 0u : plugin::kItemDamaged);
    transfers_.put(at, at + 1, plugin::kItemBoundary);
    if (!selectsTarget_) {
      ports_.transferDone(asked_, data_.bits, fits, inResetState_);
    } else if (fits) {
      ports_.targetSelected(data_.bits);
    }
  }

  void showTransfer(uint64_t at, std::string_view result) {
    const std::string name = selectsTarget_ ? "DP TARGETSEL" : ports_.registerName(asked_, inResetState_);
    const std::string text = std::format("{} {}: {}", asked_.read ? "Read" : "Write", name, result);
    out_.emitBytes(transferFrom_, at + 1, NativeSwd::kRowTransfers, NativeSwd::kClassTransfer,
                   std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
    shown_ = true;
  }

  static constexpr uint32_t kTargetSelAddress = 0xC;

  plugin::Annotations& out_;
  plugin::StreamWriter transfers_;
  bool showBits_;

  State state_ = State::searching;
  SwdPorts ports_;
  SwdSearch search_;
  History history_;
  uint32_t clocksSearched_ = 0;
  bool otherProtocol_ = false;
  bool sure_ = false;
  bool inResetState_ = false;

  uint64_t bitAt_ = 0;
  bool bit_ = false;
  uint32_t highsOnLine_ = 0;
  uint32_t lowsOnLine_ = 0;
  Run highs_;
  Run idle_;
  Collected request_;

  uint64_t sequenceFrom_ = 0;
  uint32_t sequenceClocks_ = 0;
  std::array<bool, kAfterLineReset.size()> possible_{};
  uint32_t clocksBeforeCode_ = 0;
  Collected code_;

  SwdRequest asked_;
  uint64_t transferFrom_ = 0;
  uint32_t turnaround_ = 1;
  uint32_t clock_ = 0;
  uint32_t clocksOfTransfer_ = 0;
  Collected answer_;
  Collected data_;
  bool shown_ = false;
  bool packetOpen_ = false;
  bool refused_ = false;
  bool selectsTarget_ = false;
};

}

std::expected<void, std::string> NativeSwd::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto swclk = job.channel("swclk");
  const auto swdio = job.channel("swdio");
  if (!swclk || !swdio) return std::unexpected("SWD needs both SWCLK and SWDIO");
  const auto transfers = out.output(job, "transfers");
  if (!transfers) return std::unexpected(transfers.error());
  SwdJob swd(out, *transfers, job.option("show_bits") == "yes");
  auto oldestOpen = [&swd] { return swd.oldestOpen(); };
  input.onProgress(oldestOpen);

  const std::array<plugin::WatchedLine, 2> lines{{{*swclk, plugin::Edge::rising}, {*swdio, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, lines, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&swd](const auto& c) {
        // WHY: Target changes SWDIO at rising edge, so level after edge can already be next bit.
        if (c.changed(0)) swd.clock(c.at(), c.before(1));
        return true;
      });
  if (end) swd.finish(*end);
  return {};
}

}
