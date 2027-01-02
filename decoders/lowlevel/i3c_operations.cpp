/*
 * SPDX-License-Identifier: MIT
 */

#include "i3c_operations.h"

#include <format>
#include <iterator>
#include <span>

#include "native_i3c.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kPieceBytes = 64;

}

void I3cOperations::tell(uint64_t begin, uint64_t end, std::string_view text) {
  out_.emitBytes(begin, end, NativeI3c::kRowOperations, NativeI3c::kClassOperation,
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

void I3cOperations::open(uint64_t begin, std::string head) {
  head_ = std::move(head);
  data_.clear();
  begin_ = begin;
  bytesBefore_ = 0;
  open_ = true;
  told_ = nacked_ = saysNoData_ = silent_ = false;
}

void I3cOperations::add(uint64_t wordBegin, uint64_t wordEnd, uint8_t byte) {
  if (!open_ || silent_) return;
  if (!begin_) begin_ = wordBegin;
  data_.push_back(byte);
  if (data_.size() == kPieceBytes) emitPiece(wordEnd, false);
}

void I3cOperations::emitPiece(uint64_t end, bool atCondition) {
  if (head_.empty() || !begin_ || (data_.empty() && told_)) return;
  std::string text = head_;
  if (bytesBefore_ != 0) std::format_to(std::back_inserter(text), ", from byte {}", bytesBefore_);
  if (nacked_) {
    text += ": NACK";
  } else if (!data_.empty()) {
    text += ':';
    for (const uint8_t byte : data_) std::format_to(std::back_inserter(text), " {:02X}", byte);
  } else if (atCondition && saysNoData_) {
    text += ": no data";
  }
  tell(*begin_, end, text);
  bytesBefore_ += data_.size();
  data_.clear();
  begin_.reset();
  told_ = true;
}

void I3cOperations::close(uint64_t end, bool atCondition) {
  if (open_) emitPiece(end, atCondition);
  open_ = false;
}

void I3cOperations::flush(uint64_t end) {
  if (head_.empty()) open_ = false;
  if (open_) emitPiece(end, false);
}

}
