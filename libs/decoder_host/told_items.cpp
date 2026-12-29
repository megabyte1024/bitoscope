/*
 * SPDX-License-Identifier: MIT
 */

#include "told_items.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "capture_plan.h"
#include "item_order.h"
#include "told_promise.h"

namespace bitoscope::decoder_host {

namespace dec = ipc::decoder;
using capture::plan_detail::withThousands;
using trigger_items::DecodedItem;

ToldItems::ToldItems(dec::DecoderInfo decoder, std::span<const uint32_t> rows) : decoder_(std::move(decoder)) {
  for (const uint32_t row : rows) rows_.push_back({row});
}

ToldItems::Row* ToldItems::wanted(uint32_t row) {
  const auto found = std::ranges::find(rows_, row, &Row::id);
  return found == rows_.end() ? nullptr : &*found;
}

std::unexpected<std::string> ToldItems::impossible(const dec::Annotation& result, uint64_t given_samples) const {
  return std::unexpected(std::format(
      "decoder '{}' tells impossible result in row '{}': from sample {} to {}, of {} samples it was given", decoder_.name,
      rowName(decoder_, result.row), withThousands(result.begin), withThousands(result.end),
      withThousands(given_samples)));
}

std::unexpected<std::string> ToldItems::readTooFar(uint64_t mark, uint64_t given_samples) const {
  return std::unexpected(std::format("decoder '{}' says it has read {} samples, but was given {}", decoder_.name,
                                     withThousands(mark), withThousands(given_samples)));
}

std::expected<void, std::string> ToldItems::add(std::span<const dec::Annotation> batch, uint64_t given_samples) {
  for (const dec::Annotation& a : batch) {
    if (wanted(a.row) == nullptr) continue;
    if (a.begin >= a.end || a.end > given_samples) return impossible(a, given_samples);
    if (a.begin < settled_) return std::unexpected(toldTooLateText(decoder_, a.row));
    if (held_.size() + ready_.size() >= kMostItemsNotTaken) {
      return std::unexpected(std::format("decoder '{}' tells more results at once than trigger can hold ({})",
                                         decoder_.name, withThousands(kMostItemsNotTaken)));
    }
    held_.push_back({a.begin, a.end, a.row, a.cls, a.value});
  }
  return {};
}

std::expected<void, std::string> ToldItems::checkPut(std::string_view output, std::span<const dec::StreamItem> batch,
                                                     uint64_t given_samples) const {
  const auto behind = [given_samples](const dec::StreamItem& item) { return item.end > given_samples; };
  const auto wrong = std::ranges::find_if(batch, behind);
  if (wrong == batch.end()) return {};
  return std::unexpected(
      std::format("decoder '{}' tells impossible item in output '{}': from sample {} to {}, of {} samples it was given",
                  decoder_.name, output, withThousands(wrong->begin), withThousands(wrong->end),
                  withThousands(given_samples)));
}

std::expected<void, std::string> ToldItems::settled(uint64_t mark, uint64_t given_samples) {
  if (mark > given_samples) return readTooFar(mark, given_samples);
  settled_ = (std::max)(settled_, mark);
  moveLaterBegin();
  return {};
}

std::expected<void, std::string> ToldItems::told(uint64_t mark, uint64_t given_samples) {
  if (mark > given_samples) return readTooFar(mark, given_samples);
  if (mark <= told_) return {};
  const auto kept =
      std::stable_partition(held_.begin(), held_.end(), [mark](const DecodedItem& item) { return item.end <= mark; });
  std::sort(held_.begin(), kept, trigger_items::comesBefore);
  for (auto item = held_.begin(); item != kept; ++item) {
    Row& row = *wanted(item->row);
    if (item->begin < row.last_begin) {
      return std::unexpected(
          std::format("row '{}' of decoder '{}' has results inside other results: trigger cannot use this row",
                      rowName(decoder_, row.id), decoder_.name));
    }
    row.last_begin = item->begin;
  }
  ready_.insert(ready_.end(), held_.begin(), kept);
  held_.erase(held_.begin(), kept);
  told_ = mark;
  moveLaterBegin();
  return {};
}

void ToldItems::moveLaterBegin() {
  if (rows_.empty()) return;
  const Row* const slowest = &*std::ranges::min_element(rows_, {}, &Row::last_begin);
  uint64_t earliest = (std::max)(settled_, slowest->last_begin);
  for (const DecodedItem& item : held_) earliest = (std::min)(earliest, item.begin);
  later_begin_ = (std::max)(later_begin_, earliest);
}

std::vector<DecodedItem> ToldItems::take() { return std::exchange(ready_, {}); }

}
