/*
 * SPDX-License-Identifier: MIT
 */

#include "kept_range.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>

namespace bitoscope::capture {

namespace {

std::unexpected<CaptureFailure> shortfall(uint64_t sample, uint64_t missing, std::string message) {
  return std::unexpected(CaptureFailure{FailureKind::TriggerShortfall, sample, missing, std::move(message)});
}

}

CaptureExtent KeptRange::extentOf(uint64_t stored_samples) const {
  const uint64_t in_front = begin - store_origin;
  const uint64_t held = stored_samples > in_front ? stored_samples - in_front : 0;
  return CaptureExtent{in_front, (std::min)(held, end - begin)};
}

std::expected<void, CaptureFailure> checkHistoryReaches(uint64_t trigger, AskedAroundTrigger asked, const LiveHistory& held) {
  const uint64_t pre = asked.before;
  if (trigger < pre) {
    return shortfall(trigger, pre - trigger,
                     std::format("trigger at sample {} asked for {} samples before it, but "
                                 "stream began only {} samples before it",
                                 trigger, pre, trigger));
  }
  const uint64_t begin = trigger - pre;
  if (held.windows == 0 || held.first_sample > begin) {
    const uint64_t held_from = held.windows == 0 ? trigger : held.first_sample;
    return shortfall(begin, held_from - begin,
                     std::format("trigger at sample {} asked for {} samples back to sample "
                                 "{} before it, but pre-trigger history holds only from sample "
                                 "{}: {} samples of it are missing",
                                 trigger, pre, begin, held_from, held_from - begin));
  }
  if (held.end_sample <= trigger) {
    return shortfall(held.end_sample, trigger + 1 - held.end_sample,
                     std::format("trigger at sample {} is not in pre-trigger history, which "
                                 "ends at sample {}",
                                 trigger, held.end_sample));
  }
  return {};
}

std::expected<KeptRange, CaptureFailure> keptAroundTrigger(uint64_t trigger, AskedAroundTrigger asked, uint64_t store_origin,
                                                           const CapturePlan& plan) {
  const uint64_t window = plan.samplesPerWindow();
  const uint64_t begin = trigger - asked.before;
  if (store_origin % window != 0) {
    return shortfall(store_origin, 0,
                     std::format("pre-trigger window begins at sample {}, which is not "
                                 "whole window of {} samples from start of capture",
                                 store_origin, window));
  }
  if (begin < store_origin || begin - store_origin >= window) {
    return shortfall(store_origin, 0,
                     std::format("pre-trigger history kept for trigger at sample {} begins "
                                 "at sample {}, which is not whole window of {} samples "
                                 "holding sample {} (T - pre)",
                                 trigger, store_origin, window, begin));
  }
  const KeptRange kept{store_origin, begin, trigger + asked.after, trigger};
  const uint64_t planned = plan.totalSamples();
  if (kept.endInStore() > planned) {
    const uint64_t missing = kept.endInStore() - planned;
    return shortfall(store_origin + planned, missing,
                     std::format("capture would end at sample {}, but {} samples asked "
                                 "for after trigger at sample {} run to sample {}: last "
                                 "{} post-trigger samples would be missing",
                                 store_origin + planned, asked.after, trigger, kept.end, missing));
  }
  return kept;
}

}
