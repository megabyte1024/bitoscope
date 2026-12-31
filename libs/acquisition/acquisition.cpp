/*
 * SPDX-License-Identifier: MIT
 */

#include "acquisition.h"

#include <chrono>
#include <utility>

#include "asked_decoders.h"
#include "capture_planning.h"
#include "heap_trim.h"
#include "memory_answer.h"
#include "session_run.h"

namespace bitoscope::acquisition {

uint64_t steadyMs() {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

std::expected<SessionResult, std::string> acquireSession(std::span<const SessionDevice> devices, const SessionRequest& session,
                                                         const AcquisitionSeams& seams, AcquisitionEvents& events) {
  auto result = SessionRun(devices, session, seams, events).run();
  heap::giveFreeHeapBack();
  return result;
}

std::expected<AcquireResult, std::string> acquire(const SessionDevice& device, const SessionRequest& session,
                                                  const AcquisitionSeams& seams, AcquisitionEvents& events) {
  auto result = acquireSession(std::span<const SessionDevice>(&device, 1), session, seams, events);
  if (!result) return std::unexpected(std::move(result.error()));
  return std::move(result->devices.front());
}

std::expected<MemoryCheck, std::string> checkMemoryBeforeStart(const AcquireRequest& request, const SessionRequest& session,
                                                               const AcquisitionSeams& seams) {
  const auto decoders = leastNeedsOfDecoders(request, seams);
  if (!decoders) return std::unexpected(decoders.error());
  const auto planning = planWithPackersThatFit(request, session, seams, *decoders);
  if (!planning) return std::unexpected(planning.error());
  const auto counted = countedReservation(*planning);
  if (!counted) return std::unexpected(counted.error());
  auto floor = answerFromFloor(*counted, request.trigger, planning->decoders.historySamples, planning->taken_as_it_grows,
                               seams.words);
  if (!floor) return std::unexpected(std::move(floor.error()));

  MemoryCheck check;
  const capture::MemoryBudget& budget = planning->shape.budget;
  check.promise = {budget.bytes, planning->pack_workers};
  check.needed_bytes = budget.reserve + budget.held_back + planning->shape.arena_target;
  if (*floor) {
    check.answer = MemoryCheck::Answer::Warn;
    check.floor_samples = (*floor)->floor_samples;
    check.text = std::move((*floor)->text);
  }
  return check;
}

std::expected<void, std::string> checkDecodersBeforeStart(const AcquireRequest& request, const AcquisitionSeams& seams) {
  auto asked = AskedDecoders::ask(request, seams);
  if (!asked) return std::unexpected(asked.error());
  if (auto checked = asked->waitChecked(seams); !checked) return std::unexpected(checked.error());
  return {};
}

}
