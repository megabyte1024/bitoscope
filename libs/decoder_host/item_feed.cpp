/*
 * SPDX-License-Identifier: MIT
 */

#include "item_feed.h"

#include <format>
#include <utility>

namespace bitoscope::decoder_host {

bool isGiven(const ItemInput& input) {
  return std::visit([](const auto* source) { return source != nullptr; }, input);
}

InputItemFeed::InputItemFeed(std::string input, ItemInput source, uint32_t batch)
    : input_(std::move(input)), source_(source), batch_(batch == 0 ? 1 : batch) {}

RunningItems* InputItemFeed::running() const {
  const auto* running = std::get_if<RunningItems*>(&source_);
  return running == nullptr ? nullptr : *running;
}

std::expected<std::optional<ipc::decoder::ItemFeed>, std::string> InputItemFeed::next() {
  if (ended_) {
    return std::unexpected(std::format("decoder plugin asked for items of input '{}' after their last batch", input_));
  }
  ipc::decoder::ItemFeed feed;
  if (RunningItems* const source = running()) {
    auto taken = source->take(batch_);
    if (!taken) return std::unexpected(std::format("input '{}': {}", input_, taken.error()));
    if (!*taken) return std::nullopt;
    feed = {input_, std::move((*taken)->items), (*taken)->last, (*taken)->told};
  } else {
    feed = stored(*std::get<decode::StreamInput*>(source_));
  }
  ended_ = feed.last;
  fed_ += feed.items.size();
  return feed;
}

ipc::decoder::ItemFeed InputItemFeed::stored(decode::StreamInput& source) {
  ipc::decoder::ItemFeed feed;
  feed.input = input_;
  feed.items.reserve(batch_);
  const auto take = [&feed](const decode::StreamItem& i) {
    feed.items.push_back({i.begin, i.end, i.value, i.kind, i.flags});
  };
  if (ahead_) {
    take(*ahead_);
    ahead_.reset();
  }
  while (feed.items.size() < batch_) {
    const std::optional<decode::StreamItem> item = source.next();
    if (!item) break;
    take(*item);
  }
  if (feed.items.size() == batch_) ahead_ = source.next();
  feed.last = !ahead_.has_value();
  return feed;
}

}
