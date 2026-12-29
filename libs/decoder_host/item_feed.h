/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <variant>

#include "ipc_decoder.h"
#include "running_items.h"
#include "stream.h"

namespace bitoscope::decoder_host {

inline constexpr uint32_t kItemFeedBatch = 1024;

using ItemInput = std::variant<decode::StreamInput*, RunningItems*>;

bool isGiven(const ItemInput& input);

class InputItemFeed {
 public:
  InputItemFeed(std::string input, ItemInput source, uint32_t batch);

  std::expected<std::optional<ipc::decoder::ItemFeed>, std::string> next();

  const std::string& input() const { return input_; }
  bool ended() const { return ended_; }
  RunningItems* running() const;
  uint64_t fed() const { return fed_; }

 private:
  ipc::decoder::ItemFeed stored(decode::StreamInput& source);

  std::string input_;
  ItemInput source_;
  uint32_t batch_;
  std::optional<decode::StreamItem> ahead_;
  bool ended_ = false;
  uint64_t fed_ = 0;
};

}
