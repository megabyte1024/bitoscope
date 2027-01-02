/*
 * SPDX-License-Identifier: MIT
 */

#include "swim_frames.h"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <string>
#include <string_view>

#include "native_swim.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kSystemResetCode = 0;
constexpr uint32_t kReadCode = 1;
constexpr uint32_t kWriteCode = 2;
constexpr uint32_t kHighestExtendedByte = 0x02;

struct Register {
  uint32_t address;
  std::string_view name;
};

constexpr auto kRegisters = std::to_array<Register>({
    {0x007F00, "A"},         {0x007F01, "PCE"},       {0x007F02, "PCH"},       {0x007F03, "PCL"},
    {0x007F04, "XH"},        {0x007F05, "XL"},        {0x007F06, "YH"},        {0x007F07, "YL"},
    {0x007F08, "SPH"},       {0x007F09, "SPL"},       {0x007F0A, "CC"},        {0x007F80, "SWIM_CSR"},
    {0x007F90, "DM_BKR1E"},  {0x007F91, "DM_BKR1H"},  {0x007F92, "DM_BKR1L"},  {0x007F93, "DM_BKR2E"},
    {0x007F94, "DM_BKR2H"},  {0x007F95, "DM_BKR2L"},  {0x007F96, "DM_CR1"},    {0x007F97, "DM_CR2"},
    {0x007F98, "DM_CSR1"},   {0x007F99, "DM_CSR2"},   {0x007F9A, "DM_ENFCTR"},
});

struct Fields {
  uint32_t header = 0;
  uint32_t value = 0;
  bool parityRight = false;
  bool ack = false;
};

Fields fieldsOf(std::span<const SwimBit> bits) {
  Fields f;
  f.header = bits.front().value ? 1 : 0;
  for (size_t i = 1; i + 2 < bits.size(); ++i) f.value = f.value << 1 | (bits[i].value ? 1u : 0u);
  const uint32_t parity = bits[bits.size() - 2].value ? 1 : 0;
  f.parityRight = (std::popcount(f.value) + parity) % 2 == 0;
  f.ack = bits.back().value;
  return f;
}

std::string operationText(uint32_t count, uint32_t address, std::span<const uint8_t> data) {
  std::string text = std::format("{} {} at 0x{:06X}", count, count == 1 ? "byte" : "bytes", address);
  if (const auto r = std::ranges::find(kRegisters, address, &Register::address); r != kRegisters.end()) {
    text += std::format(" ({})", r->name);
  }
  std::string_view separator = " = ";
  for (const uint8_t byte : data) {
    text += std::format("{}{:02X}", separator, byte);
    separator = " ";
  }
  return text;
}

}

size_t SwimFrames::frameLength() const { return stage_ == Stage::command ? kCommandBits : kDataBits; }

void SwimFrames::bit(SwimBit bit) {
  bit.rested = bit.begin - previousEnd_ >= times_.commandRest;
  previousEnd_ = bit.end;
  if (synced_) {
    take(bit);
  } else {
    hunt(bit);
  }
}

void SwimFrames::hunt(const SwimBit& bit) {
  bits_.push_back(bit);
  while (bit.end - bits_.front().begin > times_.proofSpan) bits_.erase(bits_.begin());
  if (bits_.size() < kProofBits) return;
  if (!proves()) {
    bits_.erase(bits_.begin());
    return;
  }
  const std::vector<SwimBit> proof = std::move(bits_);
  bits_.clear();
  synced_ = true;
  stage_ = Stage::command;
  for (const SwimBit& b : proof) take(b);
}

bool SwimFrames::proves() const {
  const std::span all(bits_);
  if (!all.front().rested) return false;
  const Fields command = fieldsOf(all.first(kCommandBits));
  if (command.header != 0 || !command.parityRight || !command.ack) return false;
  if (command.value != kReadCode && command.value != kWriteCode) return false;
  std::array<Fields, 4> start{};
  for (size_t i = 0; i < start.size(); ++i) {
    start[i] = fieldsOf(all.subspan(kCommandBits + i * kDataBits, kDataBits));
    if (start[i].header != 0 || !start[i].parityRight || !start[i].ack) return false;
  }
  if (start[0].value == 0 || start[1].value > kHighestExtendedByte) return false;
  const Fields first = fieldsOf(all.last(kDataBits));
  return first.header == (command.value == kReadCode ? 1u : 0u) && first.parityRight && first.ack;
}

void SwimFrames::take(const SwimBit& bit) {
  if (bits_.empty()) {
    const bool chip = bit.value;
    if (stage_ == Stage::readData && !chip) {
      error({bit.begin, bit.end}, NativeSwim::kClassCut);
      open_ = false;
      stage_ = Stage::command;
    } else if (chip != (stage_ == Stage::readData)) {
      abandon({bit.begin, bit.end});
      synced_ = false;
      hunt(bit);
      return;
    }
  }
  bits_.push_back(bit);
  last_ = {bit.begin, bit.end};
  if (bits_.size() == frameLength()) frame();
}

void SwimFrames::frame() {
  if (stage_ == Stage::command) {
    command();
  } else {
    data();
  }
  bits_.clear();
}

void SwimFrames::command() {
  const Fields f = fieldsOf(bits_);
  const SwimSpan where{bits_.front().begin, bits_.back().end};
  uint32_t cls = NativeSwim::kClassReserved;
  if (f.value == kSystemResetCode) cls = NativeSwim::kClassSrst;
  if (f.value == kReadCode) cls = NativeSwim::kClassRotf;
  if (f.value == kWriteCode) cls = NativeSwim::kClassWotf;
  out_.emit(where.begin, where.end, NativeSwim::kRowBytes, cls, cls == NativeSwim::kClassReserved ? f.value : 0);
  if (!f.parityRight) error({bits_[4].begin, bits_[4].end}, NativeSwim::kClassParity);
  if (!f.ack) {
    error({bits_[5].begin, bits_[5].end}, NativeSwim::kClassNack);
    return;
  }
  if (cls == NativeSwim::kClassSrst) {
    out_.emit(where.begin, where.end, NativeSwim::kRowOperations, NativeSwim::kClassSystemReset, 0);
  } else if (cls != NativeSwim::kClassReserved) {
    open_ = true;
    writing_ = f.value == kWriteCode;
    opBegin_ = where.begin;
    data_.clear();
    stage_ = Stage::count;
  }
}

void SwimFrames::data() {
  const Fields f = fieldsOf(bits_);
  const SwimSpan where{bits_.front().begin, bits_.back().end};
  out_.emit(where.begin, where.end, NativeSwim::kRowBytes,
            f.header != 0 ? NativeSwim::kClassChipByte : NativeSwim::kClassHostByte, f.value);
  if (!f.parityRight) error({bits_[9].begin, bits_[9].end}, NativeSwim::kClassParity);
  if (!f.ack) {
    error({bits_[10].begin, bits_[10].end}, NativeSwim::kClassNack);
    return;
  }
  accept(f.value, where);
}

void SwimFrames::accept(uint32_t value, const SwimSpan& where) {
  switch (stage_) {
    case Stage::command: break;
    case Stage::count:
      count_ = value;
      field(where, NativeSwim::kClassCount, value);
      stage_ = Stage::addressExtended;
      break;
    case Stage::addressExtended:
      address_ = value;
      addressBegin_ = where.begin;
      stage_ = Stage::addressHigh;
      break;
    case Stage::addressHigh:
      address_ = address_ << 8 | value;
      stage_ = Stage::addressLow;
      break;
    case Stage::addressLow:
      address_ = address_ << 8 | value;
      field({addressBegin_, where.end}, NativeSwim::kClassAddress, address_);
      stage_ = writing_ ? Stage::writeData : Stage::readData;
      if (count_ == 0) finishOperation(where.end);
      break;
    case Stage::readData:
    case Stage::writeData:
      data_.push_back(static_cast<uint8_t>(value));
      field(where, writing_ ? NativeSwim::kClassDataWritten : NativeSwim::kClassDataRead, value);
      if (data_.size() == count_) finishOperation(where.end);
      break;
  }
}

void SwimFrames::finishOperation(uint64_t end) {
  const std::string text = operationText(count_, address_, data_);
  out_.emitBytes(opBegin_, end, NativeSwim::kRowOperations,
                 writing_ ? NativeSwim::kClassWrite : NativeSwim::kClassRead,
                 std::vector<uint8_t>(text.begin(), text.end()));
  open_ = false;
  stage_ = Stage::command;
}

void SwimFrames::abandon(const SwimSpan& where) {
  if (open_) {
    error(where, NativeSwim::kClassCut);
  } else if (!bits_.empty() && synced_) {
    error(where, NativeSwim::kClassIncomplete);
  }
  open_ = false;
  stage_ = Stage::command;
  bits_.clear();
}

void SwimFrames::cut(const SwimSpan& where) {
  abandon(where);
  synced_ = true;
}

void SwimFrames::broken(const SwimSpan& pulse) {
  error(pulse, NativeSwim::kClassWrongPulse);
  open_ = false;
  synced_ = false;
  bits_.clear();
}

void SwimFrames::advance(uint64_t position) {
  if (!synced_) {
    while (!bits_.empty() && position > bits_.front().begin + times_.proofSpan) bits_.erase(bits_.begin());
    return;
  }
  if (!bits_.empty() && position > last_.end + times_.bitTimeout) {
    error(last_, bits_.size() + 1 == frameLength() ? NativeSwim::kClassNoAck : NativeSwim::kClassIncomplete);
    bits_.clear();
  }
  if (open_ && position > last_.end + times_.operationTimeout) {
    error(last_, NativeSwim::kClassCut);
    open_ = false;
    stage_ = Stage::command;
  }
}

uint64_t SwimFrames::oldestOpen() const {
  uint64_t oldest = bits_.empty() ? UINT64_MAX : bits_.front().begin;
  if (open_) oldest = (std::min)(oldest, opBegin_);
  return oldest;
}

void SwimFrames::error(const SwimSpan& where, uint32_t cls) {
  out_.emit(where.begin, where.end, NativeSwim::kRowErrors, cls, 0);
}

void SwimFrames::field(const SwimSpan& where, uint32_t cls, uint32_t value) {
  out_.emit(where.begin, where.end, NativeSwim::kRowFields, cls, value);
}

}
