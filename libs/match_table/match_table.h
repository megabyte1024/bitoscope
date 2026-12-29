/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

#include "bound_row.h"
#include "row_search.h"
#include "whole_file.h"

namespace bitoscope::match_table {

struct MatchTime {
  uint64_t rateMilliHz = 1;
  uint64_t zero = 0;

  bool before(uint64_t sample) const { return sample < zero; }
  uint64_t magnitude(uint64_t sample) const { return before(sample) ? zero - sample : sample - zero; }
  std::string shown(uint64_t sample) const;
};

using whole_file::Existing;
using whole_file::NotWritten;

class MatchTable {
 public:
  MatchTable(std::filesystem::path target, MatchTime time);
  MatchTable(const MatchTable&) = delete;
  MatchTable& operator=(const MatchTable&) = delete;

  std::expected<void, std::string> start();
  std::expected<void, std::string> add(uint64_t sample, const trigger_row::BoundRow& row,
                                       const trigger_row::LineSource& widths);
  std::expected<void, NotWritten> finish(Existing existing);

 private:
  std::filesystem::path target_;
  std::optional<whole_file::WholeFile> file_;
  std::string line_;
  MatchTime time_;
  unsigned decimals_;
  uint64_t scale_ = 1;
  uint64_t number_ = 0;
};

std::expected<void, NotWritten> writeMatchTable(const trigger_row::BoundRow& row,
                                                const trigger_row::LineSource& search,
                                                const trigger_row::LineSource& widths,
                                                const std::filesystem::path& target, MatchTime time, Existing existing,
                                                std::stop_token stop,
                                                std::vector<const trigger_row::StoredItems*> items = {});

}
