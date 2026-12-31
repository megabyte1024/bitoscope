/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <deque>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "acquisition.h"
#include "attempt_error.h"
#include "device_run.h"

namespace bitoscope::acquisition {

class SessionRun {
 public:
  SessionRun(std::span<const SessionDevice> devices, const SessionRequest& session, const AcquisitionSeams& seams,
             AcquisitionEvents& events);
  SessionRun(const SessionRun&) = delete;
  SessionRun& operator=(const SessionRun&) = delete;

  std::expected<SessionResult, std::string> run();

 private:
  using Done = std::expected<void, std::string>;

  struct LostStart {
    DeviceRun* run = nullptr;
    AttemptError error;
    std::string what;
  };

  std::expected<SessionResult, std::string> runUntilEnd();

  Done prepare();
  Done checkDecoders();
  Done reserveMemory();
  Done reserveShares();
  Done setProperties();
  Done startDecoders();
  Done startDevices();

  std::vector<DeviceRun*> look();
  std::expected<std::vector<LostStart>, std::string> finish(const std::vector<DeviceRun*>& ended);
  Done restart(const std::vector<LostStart>& lost);
  Done stopAllForRestart();
  Done notRestartedByUser(const LostStart& first) const;
  Done takeNewCaptureIds(const std::vector<LostStart>& lost);
  Done startNextAttempt();
  SessionResult keep();

  std::optional<std::string> endedByUser();
  std::unexpected<std::string> refusedByDecoders(const DeviceRun& run, const std::string& why);
  std::string named(const DeviceRun& run, std::string message) const;
  std::unexpected<std::string> refused(const DeviceRun& run, std::string message) const;
  std::string inWhichAttempt() const;
  bool several() const { return runs_.size() > 1; }
  bool anyRunning() const;

  const SessionRequest& session_;
  const AcquisitionSeams& seams_;
  AcquisitionEvents& events_;
  std::deque<DeviceRun> runs_;
  const uint64_t attempts_allowed_;
  uint64_t attempt_ = 1;
  std::string lost_starts_;
  std::optional<uint32_t> memory_full_;
};

}
