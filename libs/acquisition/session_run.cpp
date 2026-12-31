/*
 * SPDX-License-Identifier: MIT
 */

#include "session_run.h"

#include <algorithm>
#include <exception>
#include <format>
#include <utility>

#include "arena_memory.h"
#include "device_memory.h"
#include "mul_div.h"
#include "outcome_texts.h"
#include "start_messages.h"

namespace bitoscope::acquisition {

namespace {

class GiveUpOnThrow {
 public:
  explicit GiveUpOnThrow(std::deque<DeviceRun>& runs) : runs_(runs) {}
  GiveUpOnThrow(const GiveUpOnThrow&) = delete;
  GiveUpOnThrow& operator=(const GiveUpOnThrow&) = delete;
  ~GiveUpOnThrow() {
    if (std::uncaught_exceptions() == thrown_before_) return;
    for (DeviceRun& run : runs_) run.giveUp();
  }

 private:
  std::deque<DeviceRun>& runs_;
  const int thrown_before_ = std::uncaught_exceptions();
};

}

SessionRun::SessionRun(std::span<const SessionDevice> devices, const SessionRequest& session, const AcquisitionSeams& seams,
                       AcquisitionEvents& events)
    : session_(session), seams_(seams), events_(events), attempts_allowed_(uint64_t{session.start_retries} + 1) {
  for (const SessionDevice& device : devices) {
    runs_.emplace_back(device, static_cast<uint32_t>(runs_.size()), session, seams, events);
  }
}

std::expected<SessionResult, std::string> SessionRun::run() {
  if (runs_.empty()) return std::unexpected("session needs at least one device");
  const GiveUpOnThrow give_up_on_throw(runs_);
  if (auto ready = prepare(); !ready) return std::unexpected(std::move(ready.error()));
  auto result = runUntilEnd();
  if (result) return result;
  std::string message = std::move(result.error());
  for (DeviceRun& run : runs_) message += run.discard(several());
  return std::unexpected(std::move(message));
}

std::expected<SessionResult, std::string> SessionRun::runUntilEnd() {
  if (auto started = startDevices(); !started) return std::unexpected(std::move(started.error()));
  while (anyRunning()) {
    const std::vector<DeviceRun*> ended = look();
    const auto lost = finish(ended);
    if (!lost) return std::unexpected(lost.error());
    if (!lost->empty()) {
      if (auto restarted = restart(*lost); !restarted) return std::unexpected(std::move(restarted.error()));
    }
    if (anyRunning() && ended.empty()) seams_.sleep_ms(kPollMs);
  }
  if (seams_.abandon.stop_requested()) {
    return std::unexpected("interrupted while analyzer was being stopped; nothing was saved");
  }
  return keep();
}

SessionRun::Done SessionRun::prepare() {
  if (auto checked = checkDecoders(); !checked) return checked;
  for (DeviceRun& run : runs_) {
    if (auto prepared = run.prepare(); !prepared) return refused(run, prepared.error());
  }
  for (const DeviceRun& run : runs_) events_.planned(run.index(), run.plan(), run.trigger());
  const auto reserved = reserveMemory();
  if (auto ended = endedByUser()) return std::unexpected(std::move(*ended));
  if (!reserved) return reserved;
  for (DeviceRun& run : runs_) {
    for (const AcquireWarning& warning : run.memory().warnings()) events_.warning(run.index(), warning);
  }
  if (auto set = setProperties(); !set) return set;
  if (auto started = startDecoders(); !started) return started;
  if (auto ended = endedByUser()) return std::unexpected(std::move(*ended));
  return {};
}

SessionRun::Done SessionRun::checkDecoders() {
  for (DeviceRun& run : runs_) {
    if (auto asked = run.askDecoders(); !asked) return refused(run, asked.error());
  }
  for (DeviceRun& run : runs_) {
    if (auto checked = run.waitUntilDecodersChecked(); !checked) return refusedByDecoders(run, checked.error());
  }
  return {};
}

SessionRun::Done SessionRun::reserveMemory() { return several() ? reserveShares() : runs_.front().memory().reserveAlone(); }

SessionRun::Done SessionRun::reserveShares() {
  std::vector<const DeviceMemory*> devices;
  uint64_t total_rate = 0;
  for (DeviceRun& run : runs_) {
    if (auto sized = run.memory().sizeHeldBack(); !sized) return refused(run, sized.error());
    devices.push_back(&run.memory());
    total_rate += run.memory().channelMilliHz();
  }
  auto budget = budgetForAll(devices, session_, seams_);
  if (!budget) {
    return std::unexpected(std::format("could not reserve memory for session - nothing was started: {}", budget.error()));
  }
  capture::ArenaMemory account(*budget, budget->bytes);
  for (DeviceRun& run : runs_) {
    const uint64_t share = fixed_math::mulDivFloor(budget->bytes, run.memory().channelMilliHz(), total_rate);
    if (auto reserved = run.memory().reserveShare(share, budget->bytes, account); !reserved) return refused(run, reserved.error());
  }
  return {};
}

SessionRun::Done SessionRun::setProperties() {
  for (DeviceRun& run : runs_) {
    if (auto set = run.setOwnProperties(); !set) return refused(run, set.error());
  }
  for (DeviceRun& run : runs_) {
    if (auto set = run.setOtherProperties(); !set) return refused(run, set.error());
  }
  return {};
}

SessionRun::Done SessionRun::startDecoders() {
  for (DeviceRun& run : runs_) {
    if (auto started = run.startDecoders(); !started) return refusedByDecoders(run, started.error());
  }
  return {};
}

SessionRun::Done SessionRun::startDevices() {
  for (DeviceRun& run : runs_) {
    if (auto started = run.start(); !started) return refused(run, started.error() + inWhichAttempt());
  }
  return {};
}

std::vector<DeviceRun*> SessionRun::look() {
  std::vector<DeviceRun*> ended;
  std::optional<uint64_t> now;
  for (DeviceRun& run : runs_) {
    if (!run.running()) continue;
    run.hearDriverEnd();
    if (memory_full_) run.stopWithSession(runs_[*memory_full_]);
    if (run.captureEnded()) {
      ended.push_back(&run);
      continue;
    }
    if (!events_.wantsProgress()) continue;
    if (!now) now = seams_.now_ms();
    run.tellProgress(*now);
  }
  return ended;
}

std::expected<std::vector<SessionRun::LostStart>, std::string> SessionRun::finish(const std::vector<DeviceRun*>& ended) {
  std::vector<LostStart> lost;
  for (DeviceRun* run : ended) {
    events_.waitEnded(run->index());
    auto finished = run->finish();
    if (finished) {
      const auto& shortfall = run->result()->shortfall;
      const bool filled_memory = shortfall && shortfall->reason == capture::ShortReason::Memory;
      if (filled_memory && !memory_full_) memory_full_ = run->index();
      continue;
    }
    AttemptError error = std::move(finished.error());
    if (!error.isRetryable()) return refused(*run, error.message + inWhichAttempt());
    std::string what = describeLostStart(error, seams_.inactivity_timeout_ms);
    lost.push_back(LostStart{run, std::move(error), std::move(what)});
  }
  return lost;
}

SessionRun::Done SessionRun::restart(const std::vector<LostStart>& lost) {
  const LostStart& first = lost.front();
  lost_starts_ += std::format("{}{}: ", attempt_ > 1 ? "; attempt " : "attempt ", attempt_);
  for (const LostStart& one : lost) {
    if (&one != &first) lost_starts_ += ", and ";
    lost_starts_ += named(*one.run, one.what);
  }
  if (attempts_allowed_ == 1) return refused(*first.run, first.error.message);
  if (attempt_ >= attempts_allowed_) {
    return std::unexpected(std::format("capture failed and nothing was saved - all {} attempts lost their start ({}); last: {}",
                                       attempts_allowed_, lost_starts_, named(*first.run, first.error.message)));
  }
  if (auto stopped = stopAllForRestart(); !stopped) return stopped;
  if (auto may_restart = notRestartedByUser(first); !may_restart) return may_restart;
  if (auto taken = takeNewCaptureIds(lost); !taken) return taken;
  return startNextAttempt();
}

SessionRun::Done SessionRun::stopAllForRestart() {
  for (DeviceRun& run : runs_) {
    Done freed;
    if (run.running()) {
      freed = run.stopForRestart();
    } else if (run.result() && !run.notStopped()) {
      freed = run.reclaimForRestart();
    }
    if (!freed) return refused(run, freed.error() + inWhichAttempt());
  }
  if (std::ranges::any_of(runs_, [](const DeviceRun& run) { return run.notStopped().has_value(); })) {
    return std::unexpected(std::format("capture failed and nothing was saved - {}", lost_starts_));
  }
  return {};
}

SessionRun::Done SessionRun::notRestartedByUser(const LostStart& first) const {
  const bool abandoned = seams_.abandon.stop_requested();
  if (!abandoned && !seams_.stop.stop_requested()) return {};
  return refused(*first.run,
                 std::format("{} before attempt {} of {}; nothing was saved - last {}{}",
                             abandoned ? "interrupted" : "stopped by user", attempt_ + 1, attempts_allowed_,
                             first.error.no_data ? "attempt received no data: " : "attempt lost its start: ",
                             first.error.message));
}

SessionRun::Done SessionRun::takeNewCaptureIds(const std::vector<LostStart>& lost) {
  std::vector<uint64_t> old_ids;
  for (DeviceRun& run : runs_) {
    old_ids.push_back(run.captureId());
    if (!run.takeNewCaptureId()) return refused(run, noCaptureIdMessage());
  }
  for (const LostStart& one : lost) {
    const DeviceRun& run = *one.run;
    events_.retrying(run.index(), AcquireRetry{one.what, old_ids[run.index()], run.captureId(), attempt_ + 1,
                                               attempts_allowed_, run.id()});
  }
  return {};
}

SessionRun::Done SessionRun::startNextAttempt() {
  ++attempt_;
  memory_full_.reset();
  for (DeviceRun& run : runs_) {
    if (auto renewed = run.renewDecoders(); !renewed) return refused(run, renewed.error());
  }
  for (DeviceRun& run : runs_) run.forgetSessionStop();
  return startDevices();
}

SessionResult SessionRun::keep() {
  SessionResult result;
  for (DeviceRun& run : runs_) {
    AcquireResult kept = run.takeResult();
    if (memory_full_ && run.index() != *memory_full_ && !kept.shortfall) {
      capture::Shortfall shortfall;
      shortfall.requested_samples = kept.requested_samples;
      shortfall.stored_samples = kept.summary.stored_samples;
      shortfall.requested_post_trigger_samples = kept.requested_post_trigger_samples;
      shortfall.stored_post_trigger_samples = kept.requested_post_trigger_samples;
      shortfall.reason = capture::ShortReason::StoppedWithSession;
      shortfall.memory_full_device = *memory_full_;
      kept.shortfall = shortfall;
    }
    (void)kept.session->releaseUnusedMemory();
    if (run.notStopped()) {
      events_.warning(run.index(), AcquireWarning{AcquireWarning::Kind::NotStopped, keptAlthough(*run.notStopped()), std::nullopt});
    }
    events_.completed(run.index(), kept.summary, run.plan(), *kept.session, kept.shortfall);
    result.devices.push_back(std::move(kept));
  }
  return result;
}

std::optional<std::string> SessionRun::endedByUser() {
  auto ended = endedBeforeStart(seams_.abandon, seams_.stop);
  if (!ended) return std::nullopt;
  if (ended->by_stop) events_.stoppedEmpty();
  return std::move(ended->text);
}

std::unexpected<std::string> SessionRun::refusedByDecoders(const DeviceRun& run, const std::string& why) {
  if (auto ended = endedByUser()) return std::unexpected(std::move(*ended));
  return refused(run, why);
}

std::string SessionRun::named(const DeviceRun& run, std::string message) const {
  return several() ? std::format("device '{}': {}", run.id(), message) : message;
}

std::unexpected<std::string> SessionRun::refused(const DeviceRun& run, std::string message) const {
  return std::unexpected(named(run, std::move(message)));
}

std::string SessionRun::inWhichAttempt() const {
  return attempt_ > 1 ? std::format(" (attempt {} of {})", attempt_, attempts_allowed_) : std::string();
}

bool SessionRun::anyRunning() const {
  return std::ranges::any_of(runs_, [](const DeviceRun& run) { return run.running(); });
}

}
