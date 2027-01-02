/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class I3cOperations {
 public:
  explicit I3cOperations(plugin::Annotations& out) : out_(out) {}

  void tell(uint64_t begin, uint64_t end, std::string_view text);

  void open(uint64_t begin, std::string head);
  void openUnnamed(uint64_t begin) { open(begin, {}); }
  void drop() { open_ = false; }
  bool isOpen() const { return open_; }
  void rename(std::string head) { head_ = std::move(head); }
  void extend(std::string_view more) { head_ += more; }
  void sayNack() { nacked_ = true; }
  void sayNoData() { saysNoData_ = true; }
  void keepDataSilent() { silent_ = true; }
  void add(uint64_t wordBegin, uint64_t wordEnd, uint8_t byte);
  void close(uint64_t end, bool atCondition);
  void flush(uint64_t end);

  uint64_t oldestOpen() const { return open_ && begin_ ? *begin_ : UINT64_MAX; }

 private:
  void emitPiece(uint64_t end, bool atCondition);

  plugin::Annotations& out_;
  std::string head_;
  std::vector<uint8_t> data_;
  std::optional<uint64_t> begin_;
  size_t bytesBefore_ = 0;
  bool open_ = false;
  bool told_ = false;
  bool nacked_ = false;
  bool saysNoData_ = false;
  bool silent_ = false;
};

}
