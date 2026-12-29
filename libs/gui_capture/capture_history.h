/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

#include "capture_outcome.h"
#include "capture_writer.h"
#include "raw_capture_buffer.h"

namespace bitoscope::gui_capture {

struct HistoryEntry {
  uint64_t number = 0;
  std::chrono::system_clock::time_point at{};
  std::optional<CaptureOutcome> capture;
  std::string failure;
  std::vector<uint32_t> deviceChannels;
  std::vector<bitoscope::capture::SavedProperty> deviceProperties;
};

enum class HistoryChoice { Nothing, DropPending, Request };

enum class HistoryMark { None, Shown, Wished };

class CaptureHistory {
 public:
  void setKeep(std::size_t captures);
  void hold(std::optional<uint64_t> number);
  const HistoryEntry* find(uint64_t number) const;
  void add(HistoryEntry entry);
  bool saving() const;
  std::string fileBeingWritten() const;
  const std::deque<HistoryEntry>& entries() const { return entries_; }
  HistoryChoice choose(uint64_t number);
  std::optional<uint64_t> selected() const { return selected_; }
  void showing(std::optional<uint64_t> number);
  std::optional<uint64_t> shown() const { return shown_; }
  std::optional<uint64_t> newest() const;
  std::optional<uint64_t> older() const;
  std::optional<uint64_t> newer() const;
  HistoryMark markOf(const HistoryEntry& entry) const;
  std::optional<uint64_t> shownNotFollowed() const;
  bool stripShown(bool repeating, bool wasShown) const;
  void clear();
  void beginSeries();
  std::vector<uint64_t> heldBytes(const bitoscope::capture::RawCaptureBuffer* shown) const;
  bool letGo(std::size_t count, const bitoscope::capture::RawCaptureBuffer* shown);

 private:
  bool holdsCapture(std::optional<uint64_t> number) const;
  bool isPinned(uint64_t number) const;
  void forgetChoice();
  void trim();
  void dropCapture(std::size_t at);
  std::optional<std::size_t> captureBeyondKeep() const;
  void eraseEntries(std::size_t first, std::size_t last);

  std::size_t keep_ = 10;
  std::deque<HistoryEntry> entries_;
  std::optional<uint64_t> selected_;
  std::optional<uint64_t> held_;
  std::optional<uint64_t> shown_;
  std::optional<uint64_t> wished_;
  bool shownWasChosen_ = false;
  std::optional<std::size_t> earlierEntries_;
};

}
