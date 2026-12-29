/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_history.h"

#include <algorithm>
#include <utility>

namespace bitoscope::gui_capture {

namespace {

bool isCapture(const HistoryEntry& entry) { return entry.capture.has_value(); }

bool isOtherCapture(const HistoryEntry& entry, const bitoscope::capture::RawCaptureBuffer* shown) {
  return entry.capture && entry.capture->buffer && entry.capture->buffer.get() != shown;
}

}

void CaptureHistory::setKeep(std::size_t captures) {
  keep_ = std::max<std::size_t>(captures, 1);
  trim();
}

void CaptureHistory::add(HistoryEntry entry) {
  if (earlierEntries_ && isCapture(entry)) {
    entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(*earlierEntries_));
    forgetChoice();
    shown_.reset();
    earlierEntries_.reset();
  }
  entries_.push_back(std::move(entry));
  trim();
}

bool CaptureHistory::saving() const {
  return std::ranges::any_of(entries_, [](const HistoryEntry& e) { return isCapture(e) && e.capture->saving->underWay(); });
}

std::string CaptureHistory::fileBeingWritten() const {
  for (const HistoryEntry& entry : entries_) {
    if (isCapture(entry) && !entry.capture->saving->fileBeingWritten().empty()) return entry.capture->saving->fileBeingWritten();
  }
  return {};
}

void CaptureHistory::dropCapture(std::size_t at) {
  const auto capture = entries_.begin() + static_cast<std::ptrdiff_t>(at);
  const auto next = std::find_if(capture + 1, entries_.end(), isCapture);
  const bool oldest = std::none_of(entries_.begin(), capture, isCapture);
  eraseEntries(oldest ? 0 : at, static_cast<std::size_t>(next - entries_.begin()));
}

void CaptureHistory::eraseEntries(std::size_t first, std::size_t last) {
  entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(first),
                 entries_.begin() + static_cast<std::ptrdiff_t>(last));
  if (earlierEntries_ && first < *earlierEntries_) *earlierEntries_ -= (std::min)(last, *earlierEntries_) - first;
  if (selected_ && !holdsCapture(selected_)) selected_.reset();
  if (wished_ && !holdsCapture(wished_)) wished_.reset();
  if (shown_ && !holdsCapture(shown_)) {
    shown_.reset();
    shownWasChosen_ = false;
  }
}

HistoryChoice CaptureHistory::choose(uint64_t number) {
  if (!holdsCapture(number) || (number == shown_ && number == selected_ && !wished_)) return HistoryChoice::Nothing;
  const bool newestOne = number == newest();
  if ((newestOne && !selected_) || wished_ == number) return HistoryChoice::Nothing;
  if (newestOne) {
    selected_.reset();
  } else {
    selected_ = number;
  }
  if (shown_ == number) {
    wished_.reset();
    shownWasChosen_ = true;
    trim();
    return HistoryChoice::DropPending;
  }
  wished_ = number;
  trim();
  return HistoryChoice::Request;
}

void CaptureHistory::showing(std::optional<uint64_t> number) {
  shown_ = number;
  wished_.reset();
  shownWasChosen_ = number && selected_ == number;
  trim();
}

std::optional<uint64_t> CaptureHistory::newest() const {
  const auto found = std::find_if(entries_.rbegin(), entries_.rend(), isCapture);
  return found == entries_.rend() ? std::nullopt : std::optional(found->number);
}

std::optional<uint64_t> CaptureHistory::older() const {
  const std::optional<uint64_t> from = wished_ ? wished_ : shown_ ? shown_ : newest();
  const auto found = std::find_if(entries_.rbegin(), entries_.rend(),
                                  [&](const HistoryEntry& e) { return isCapture(e) && e.number < from; });
  return found == entries_.rend() ? std::nullopt : std::optional(found->number);
}

std::optional<uint64_t> CaptureHistory::newer() const {
  const std::optional<uint64_t> from = wished_ ? wished_ : shown_ ? shown_ : newest();
  const auto found =
      std::ranges::find_if(entries_, [&](const HistoryEntry& e) { return isCapture(e) && e.number > from; });
  return found == entries_.end() ? std::nullopt : std::optional(found->number);
}

HistoryMark CaptureHistory::markOf(const HistoryEntry& entry) const {
  if (!isCapture(entry)) return HistoryMark::None;
  if (shown_ == entry.number) return HistoryMark::Shown;
  return wished_ == entry.number ? HistoryMark::Wished : HistoryMark::None;
}

std::optional<uint64_t> CaptureHistory::shownNotFollowed() const {
  if (!selected_) return std::nullopt;
  return shown_ ? shown_ : selected_;
}

bool CaptureHistory::stripShown(bool repeating, bool wasShown) const {
  return entries_.size() >= 2 || (repeating && wasShown && !entries_.empty());
}

bool CaptureHistory::holdsCapture(std::optional<uint64_t> number) const {
  return std::ranges::any_of(entries_, [&](const HistoryEntry& e) { return isCapture(e) && e.number == number; });
}

bool CaptureHistory::isPinned(uint64_t number) const {
  return held_ == number || wished_ == number || (shownWasChosen_ && shown_ == number);
}

void CaptureHistory::forgetChoice() {
  selected_.reset();
  wished_.reset();
  shownWasChosen_ = false;
}

void CaptureHistory::hold(std::optional<uint64_t> number) {
  held_ = number;
  trim();
}

const HistoryEntry* CaptureHistory::find(uint64_t number) const {
  const auto found = std::ranges::find(entries_, number, &HistoryEntry::number);
  return found == entries_.end() ? nullptr : &*found;
}

void CaptureHistory::clear() {
  entries_.clear();
  forgetChoice();
  shown_.reset();
  earlierEntries_.reset();
}

void CaptureHistory::beginSeries() {
  forgetChoice();
  earlierEntries_ = entries_.size();
}

std::vector<uint64_t> CaptureHistory::heldBytes(const bitoscope::capture::RawCaptureBuffer* shown) const {
  std::vector<uint64_t> held;
  for (const HistoryEntry& entry : entries_) {
    if (isOtherCapture(entry, shown)) held.push_back(entry.capture->buffer->memoryBytes());
  }
  if (shown != nullptr) held.push_back(shown->memoryBytes());
  return held;
}

bool CaptureHistory::letGo(std::size_t count, const bitoscope::capture::RawCaptureBuffer* shown) {
  for (; count > 0; --count) {
    const auto oldest = std::ranges::find_if(
        entries_, [shown](const HistoryEntry& e) { return isOtherCapture(e, shown); });
    if (oldest == entries_.end()) {
      clear();
      return true;
    }
    const auto at = static_cast<std::size_t>(oldest - entries_.begin());
    eraseEntries(at, at + 1);
    const auto first = std::ranges::find_if(entries_, isCapture);
    if (first != entries_.end()) eraseEntries(0, static_cast<std::size_t>(first - entries_.begin()));
  }
  return false;
}

std::optional<std::size_t> CaptureHistory::captureBeyondKeep() const {
  std::size_t newer = 0;
  for (std::size_t at = entries_.size(); at-- > 0;) {
    if (isCapture(entries_[at]) && newer++ >= keep_ && !isPinned(entries_[at].number)) return at;
  }
  return std::nullopt;
}

void CaptureHistory::trim() {
  while (const auto at = captureBeyondKeep()) dropCapture(*at);
}

}
