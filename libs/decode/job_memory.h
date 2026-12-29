/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stop_token>

#include "annotation_budget.h"
#include "job_watch.h"

namespace bitoscope::decode {

class JobMemory final : public AnnotationMemory {
 public:
  JobMemory(AnnotationMemory& budget, const std::stop_token& run);
  JobMemory(const JobMemory&) = delete;
  JobMemory& operator=(const JobMemory&) = delete;

  bool acquire(std::size_t bytes) override;
  void release(std::size_t bytes) override;

  void useUp();
  bool isUsedUp() const { return used_up_.load(); }

  JobWatch watch(std::uint64_t budget_bytes);

 private:
  AnnotationMemory& budget_;
  std::atomic<bool> used_up_{false};
  std::stop_source stop_;
  std::stop_callback<std::function<void()>> run_stops_;
};

}
