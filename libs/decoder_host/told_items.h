/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ipc_decoder.h"
#include "item_rule.h"

namespace bitoscope::decoder_host {

inline constexpr size_t kMostItemsNotTaken = size_t{1} << 20;

class ToldItems {
 public:
  ToldItems(ipc::decoder::DecoderInfo decoder, std::span<const uint32_t> rows);

  std::expected<void, std::string> add(std::span<const ipc::decoder::Annotation> batch, uint64_t given_samples);
  std::expected<void, std::string> checkPut(std::string_view output, std::span<const ipc::decoder::StreamItem> batch,
                                            uint64_t given_samples) const;
  std::expected<void, std::string> settled(uint64_t mark, uint64_t given_samples);
  std::expected<void, std::string> told(uint64_t mark, uint64_t given_samples);

  std::vector<trigger_items::DecodedItem> take();
  uint64_t toldTo() const { return told_; }
  uint64_t laterItemsBeginAt() const { return later_begin_; }

 private:
  struct Row {
    uint32_t id = 0;
    uint64_t last_begin = 0;
  };

  Row* wanted(uint32_t row);
  std::unexpected<std::string> impossible(const ipc::decoder::Annotation& result, uint64_t given_samples) const;
  std::unexpected<std::string> readTooFar(uint64_t mark, uint64_t given_samples) const;
  void moveLaterBegin();

  ipc::decoder::DecoderInfo decoder_;
  std::vector<Row> rows_;
  std::vector<trigger_items::DecodedItem> held_;
  std::vector<trigger_items::DecodedItem> ready_;
  uint64_t settled_ = 0;
  uint64_t told_ = 0;
  uint64_t later_begin_ = 0;
};

}
