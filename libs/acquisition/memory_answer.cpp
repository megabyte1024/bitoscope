/*
 * SPDX-License-Identifier: MIT
 */

#include "memory_answer.h"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

#include "numbers_as_text.h"
#include "ring_config.h"
#include "triggered_window.h"

namespace bitoscope::acquisition {

using capture::plan_detail::formatDuration;
using display_text::withThousands;

namespace {

std::string countOf(uint64_t n, std::string_view what) {
  return std::format("{} {}{}", withThousands(n), what, n == 1 ? " sample" : " samples");
}

std::expected<std::optional<AcquireWarning>, std::string> answerTriggered(uint64_t samples_floor,
                                                                          const trigger::TriggerRequest& spec,
                                                                          uint64_t trigger_lag, const capture::CapturePlan& plan,
                                                                          const capture::ProgramWords& words) {
  using capture::TriggeredMemoryAnswer;
  const uint64_t pre = spec.pre_trigger_samples;
  const uint64_t post = spec.post_trigger_samples;
  const uint64_t rate = plan.sampleRateMilliHz();
  const capture::TriggeredMemoryFit fit = capture::triggeredMemoryFit(
      samples_floor, pre, post, plan.samplesPerWindow(), capture::oldestHitSamples(trigger_lag, plan.samplesPerWindow()));
  const std::string late = trigger_lag == 0 ? std::string()
                                            : std::format(" and {} samples ({}) that arrive before decoder has answered",
                                                          withThousands(trigger_lag), formatDuration(trigger_lag, rate));
  switch (fit.answer) {
    case TriggeredMemoryAnswer::kRun:
      return std::nullopt;
    case TriggeredMemoryAnswer::kRefuse:
      return std::unexpected(std::format(
          "could not reserve memory for triggered capture - nothing was started: "
          "memory for capture cannot hold pre-trigger history and trigger sample "
          "even if nothing packs: while trigger is awaited history is kept as whole raw "
          "windows, and with {} ({}){} it can need up to {} samples per channel ({}), depending on where "
          "trigger falls in its {}-sample window, and {} samples ({}) fit; {}",
          countOf(pre, "pre-trigger"), formatDuration(pre, rate), late, withThousands(fit.needed_samples),
          formatDuration(fit.needed_samples, rate), withThousands(plan.samplesPerWindow()), withThousands(fit.usable_samples),
          formatDuration(fit.usable_samples, rate),
          capture::useOneOrFreeMemory({words.shorter_pre_trigger, words.lower_rate, words.fewer_channels, words.larger_budget})));
    case TriggeredMemoryAnswer::kWarn:
      break;
  }
  const std::string floor = std::format("{} ({})", countOf(fit.post_floor, "post-trigger"), formatDuration(fit.post_floor, rate));
  const std::string held = pre == 0 ? std::format("at least {}", floor)
                                    : std::format("all {} ({}) and at least {}", countOf(pre, "pre-trigger"),
                                                  formatDuration(pre, rate), floor);
  return AcquireWarning{AcquireWarning::Kind::Floor,
                        std::format("possibly not all data will be acquired: {} fit even if nothing packs; more will fit as "
                                    "data compresses ({}, {} requested)",
                                    held, countOf(post, "post-trigger"), formatDuration(post, rate)),
                        fit.post_floor};
}

uint64_t samplesThatSurelyFit(const std::expected<CapturePlanning, std::string>& planning, const AcquireRequest& request,
                              const AcquisitionSeams& seams) {
  if (!planning) return 0;
  const auto counted = countedReservation(*planning);
  if (!counted) return 0;
  const auto answer =
      answerFromFloor(*counted, request.trigger, planning->decoders.historySamples, planning->taken_as_it_grows, seams.words);
  if (!answer) return 0;
  if (*answer) return (*answer)->floor_samples.value_or(0);
  return request.trigger ? request.trigger->post_trigger_samples : request.total_samples;
}

}

std::optional<std::string> describeUntriggeredMemory(uint64_t samples_floor, const capture::CapturePlan& plan,
                                                     bool taken_as_it_grows) {
  if (samples_floor >= plan.totalSamples()) return std::nullopt;
  return std::format(
      "possibly not all data will be acquired: at least {} samples ({}) fit even if nothing packs{}; more "
      "will fit as data compresses ({} samples, {} requested)",
      withThousands(samples_floor), formatDuration(samples_floor, plan.sampleRateMilliHz()),
      taken_as_it_grows ? ", unless memory is taken meanwhile" : "", withThousands(plan.totalSamples()),
      formatDuration(plan.totalSamples(), plan.sampleRateMilliHz()));
}

std::expected<std::optional<AcquireWarning>, std::string> answerFromFloor(
    const capture::Reservation& reservation, const std::optional<trigger::TriggerRequest>& trigger, uint64_t trigger_lag,
    bool taken_as_it_grows, const capture::ProgramWords& words) {
  if (trigger) {
    return answerTriggered(capture::historyRingSamples(reservation), *trigger, trigger_lag, reservation.plan, words);
  }
  auto floor = describeUntriggeredMemory(reservation.samplesFloor, reservation.plan, taken_as_it_grows);
  if (!floor) return std::nullopt;
  return AcquireWarning{AcquireWarning::Kind::Floor, std::move(*floor), reservation.samplesFloor};
}

std::expected<CapturePlanning, std::string> planWithPackersThatFit(const AcquireRequest& request, const SessionRequest& session,
                                                                   const AcquisitionSeams& seams,
                                                                   const trigger_items::SourceNeeds& decoders) {
  const auto planWith = [&](uint32_t pack_workers) {
    AcquireRequest with = request;
    with.pack_workers = pack_workers;
    return planSingleDevice(with, session, seams, decoders);
  };
  const uint32_t most = session.promised ? session.promised->pack_workers : request.pack_workers;
  auto with_most = planWith(most);
  if (most <= kMinPackWorkers) return with_most;
  auto with_fewest = planWith(kMinPackWorkers);
  const auto keepsPromise = [](const auto& planning) {
    return planning && planning->settings.budget.promised == planning->shape.arena_target;
  };
  if (keepsPromise(with_fewest) && !keepsPromise(with_most)) return with_fewest;
  const uint64_t fewest_leave = samplesThatSurelyFit(with_fewest, request, seams);
  const uint64_t enough = (std::max)(uint64_t{1}, fewest_leave - fewest_leave / 4);
  return samplesThatSurelyFit(with_most, request, seams) >= enough ? with_most : with_fewest;
}

}
