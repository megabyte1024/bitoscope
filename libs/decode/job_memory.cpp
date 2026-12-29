/*
 * SPDX-License-Identifier: MIT
 */

#include "job_memory.h"

#include <algorithm>

namespace bitoscope::decode {

JobMemory::JobMemory(AnnotationMemory& budget, const std::stop_token& run)
    : budget_(budget), run_stops_(run, [this] { stop_.request_stop(); }) {}

bool JobMemory::acquire(std::size_t bytes) {
  if (budget_.acquire(bytes)) return true;
  useUp();
  return false;
}

void JobMemory::release(std::size_t bytes) { budget_.release(bytes); }

void JobMemory::useUp() {
  used_up_.store(true);
  stop_.request_stop();
}

JobWatch JobMemory::watch(std::uint64_t budget_bytes) {
  constexpr std::uint64_t kLeastBudgetsForWaiting = 8;
  JobWatch watch;
  watch.cancel = stop_.get_token();
  watch.memory = this;
  watch.most_waiting_bytes = (std::min)(kMostWaitingBytes, budget_bytes / kLeastBudgetsForWaiting);
  return watch;
}

}
