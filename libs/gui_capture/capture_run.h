/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>

namespace bitoscope::gui_capture {

enum class RunEnding { Stop, Abandon };

class CaptureRun {
 public:
  using End = std::function<void(uint64_t run, RunEnding ending)>;

  CaptureRun() = default;
  CaptureRun(uint64_t id, End end);
  ~CaptureRun();
  CaptureRun(CaptureRun&& other) noexcept;
  CaptureRun& operator=(CaptureRun&& other) noexcept;
  CaptureRun(const CaptureRun&) = delete;
  CaptureRun& operator=(const CaptureRun&) = delete;

  explicit operator bool() const { return id_ != 0; }
  uint64_t id() const { return id_; }
  void stop() const;

 private:
  void abandon();

  uint64_t id_ = 0;
  End end_;
};

}
