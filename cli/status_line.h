/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "progress.h"
#include "terminal_line.h"

namespace bitoscope::cli {

inline constexpr uint64_t kStatusLineIntervalMs = 250;

using StatusFigures = bitoscope::acquisition::Progress;

std::string formatStatusLine(const StatusFigures& figures);

class StatusLine {
 public:
  StatusLine(TerminalLine* terminal, std::optional<uint32_t> columns,
             uint64_t interval_ms = kStatusLineIntervalMs);
  ~StatusLine();

  StatusLine(const StatusLine&) = delete;
  StatusLine& operator=(const StatusLine&) = delete;

  bool enabled() const { return terminal_ != nullptr; }
  bool due(uint64_t now_ms) const;
  void draw(uint64_t now_ms, std::string_view text);
  void clear();

 private:
  TerminalLine* terminal_ = nullptr;
  uint32_t columns_ = 0;
  uint64_t interval_ms_ = 0;
  bool drawn_ = false;
  uint64_t last_draw_ms_ = 0;
};

std::optional<uint32_t> stderrTerminalColumns();

}
