/*
 * SPDX-License-Identifier: MIT
 */

#include "driver_runs.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <format>
#include <iterator>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>
#include <variant>

#include "host_messages.h"
#include "ipc_frame.h"
#include "ipc_protocol_version.h"

namespace bitoscope::driver_conformance {

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t kMaxInterfaceBytes = 256;
constexpr uint64_t kHandshakeRequest = 1;

class RunTimer {
 public:
  enum class Phase { awaitingReply, ending };

  struct Outcome {
    bool replyTimedOut = false;
    bool killed = false;
  };

  RunTimer(host::PluginProcess& process, Phase phase, const ConformanceOptions& options)
      : process_(process),
        end_(options.end),
        phase_(phase),
        wait_(options.timeout),
        exitWait_(options.exitWait),
        deadline_(Clock::now() + wait_) {
    thread_ = std::thread([this] { run(); });
  }

  ~RunTimer() { (void)finish(); }
  RunTimer(const RunTimer&) = delete;
  RunTimer& operator=(const RunTimer&) = delete;

  void restartWait() {
    {
      std::lock_guard lock(mutex_);
      if (phase_ == Phase::awaitingReply) deadline_ = Clock::now() + wait_;
    }
    cv_.notify_all();
  }

  void replied() {
    {
      std::lock_guard lock(mutex_);
      if (phase_ != Phase::awaitingReply) return;
      phase_ = Phase::ending;
      deadline_ = Clock::now() + exitWait_;
    }
    cv_.notify_all();
  }

  Outcome finish() {
    {
      std::lock_guard lock(mutex_);
      done_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    std::lock_guard lock(mutex_);
    return outcome_;
  }

 private:
  void waitForChange(std::unique_lock<std::mutex>& lock, const std::stop_token& end) {
    const Clock::time_point until = deadline_;
    cv_.wait_until(lock, end, until, [this, until] { return done_ || deadline_ != until; });
  }

  void run() {
    std::unique_lock lock(mutex_);
    bool endSeen = false;
    while (!done_) {
      const bool endsNow = !endSeen && end_.stop_requested();
      if (!endsNow && Clock::now() < deadline_) {
        waitForChange(lock, endSeen ? std::stop_token() : end_);
        continue;
      }
      if (endsNow || phase_ == Phase::awaitingReply) {
        endSeen = endSeen || endsNow;
        outcome_.replyTimedOut = !endsNow;
        phase_ = Phase::ending;
        deadline_ = Clock::now() + exitWait_;
        lock.unlock();
        process_.closeInput();
        lock.lock();
        continue;
      }
      outcome_.killed = true;
      lock.unlock();
      process_.kill();
      return;
    }
  }

  host::PluginProcess& process_;
  const std::stop_token end_;
  std::mutex mutex_;
  std::condition_variable_any cv_;
  Phase phase_;
  std::chrono::milliseconds wait_;
  std::chrono::milliseconds exitWait_;
  Clock::time_point deadline_;
  bool done_ = false;
  Outcome outcome_;
  std::thread thread_;
};

std::expected<std::unique_ptr<host::PluginProcess>, std::string> startDriver(const ConformanceOptions& options,
                                                                            std::vector<std::string> arguments,
                                                                            std::string who) {
  return host::PluginProcess::start(
      host::PluginProcessOptions{options.driver, std::move(arguments), std::move(who), options.onDriverStderr});
}

std::string trimmed(std::string text) {
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
  return text;
}

}

std::vector<std::string> modeArguments(std::string_view mode, const host::DriverConnection& connection) {
  std::vector<std::string> arguments = host::watchArguments(connection);
  arguments.front() = std::string(mode);
  return arguments;
}

InterfaceRun runInterface(const ConformanceOptions& options) {
  InterfaceRun run;
  const std::string who = "--interface";
  auto started = startDriver(options, {who}, who);
  if (!started) {
    run.problems.push_back(std::format("{} could not start: {}", who, started.error()));
    return run;
  }
  host::PluginProcess& process = **started;
  RunTimer timer(process, RunTimer::Phase::ending, options);
  std::array<uint8_t, 64> buffer{};
  for (;;) {
    auto got = process.fromPlugin().read(buffer);
    if (!got) {
      run.problems.push_back(std::format("{} output broke off: {}", who, got.error()));
      break;
    }
    if (*got == 0) break;
    run.output.append(reinterpret_cast<const char*>(buffer.data()), *got);
    if (run.output.size() > kMaxInterfaceBytes) {
      run.problems.push_back(std::format("{} wrote more than {} bytes", who, kMaxInterfaceBytes));
      process.kill();
      break;
    }
  }
  run.exitCode = process.waitForExit(options.exitWait);
  const RunTimer::Outcome outcome = timer.finish();
  if (outcome.killed) {
    run.problems.push_back(std::format("{} did not finish within {}; it was ended", who,
                                       host::waitedText(options.timeout)));
  } else if (!run.exitCode) {
    run.problems.push_back(std::format("{} wrote its answer but did not exit", who));
  }
  run.output = trimmed(std::move(run.output));
  return run;
}

ListRun runList(const ConformanceOptions& options, const std::string& label) {
  ListRun run;
  auto started = startDriver(options, modeArguments("--list", options.connection), label);
  if (!started) {
    run.problems.push_back(std::format("{} could not start: {}", label, started.error()));
    return run;
  }
  host::PluginProcess& process = **started;
  RunTimer timer(process, RunTimer::Phase::ending, options);
  ipc::FrameReader reader(process.fromPlugin());
  auto first = reader.next();
  if (!first) {
    run.problems.push_back(std::format("{} output broke off: {}", label, first.error().message));
  } else if (!first->has_value()) {
    run.problems.push_back(std::format("{} wrote no device list", label));
  } else if (auto envelope = ipc::decodePluginMessage(**first); !envelope) {
    run.problems.push_back(std::format("{} wrote message that does not decode: {}", label, envelope.error().message));
  } else if (auto* list = std::get_if<ipc::DeviceList>(&envelope->body); list == nullptr) {
    run.problems.push_back(std::format("{} wrote something other than device list", label));
  } else {
    run.list = std::move(*list);
  }
  if (first && first->has_value()) {
    auto second = reader.next();
    if (second && second->has_value()) run.problems.push_back(std::format("{} wrote more than its one device list",
                                                                          label));
  }
  const std::optional<int> code = process.waitForExit(options.exitWait);
  const RunTimer::Outcome outcome = timer.finish();
  if (outcome.killed) {
    run.problems.push_back(std::format("{} did not finish within {}; it was ended", label,
                                       host::waitedText(options.timeout)));
  } else if (!code) {
    run.problems.push_back(std::format("{} wrote its device list but did not exit", label));
  } else if (*code != 0) {
    run.problems.push_back(std::format("{} {}", label, host::exitText(*code)));
  }
  return run;
}

DeviceRun runDevice(const ConformanceOptions& options, const std::string& deviceId) {
  DeviceRun run;
  const std::string who = std::format("--device {}", deviceId);
  std::vector<std::string> mode = modeArguments("--device", options.connection);
  std::vector<std::string> arguments;
  arguments.push_back(std::move(mode.front()));
  arguments.push_back(deviceId);
  std::move(mode.begin() + 1, mode.end(), std::back_inserter(arguments));
  auto started = startDriver(options, std::move(arguments), who);
  if (!started) {
    run.problems.push_back(std::format("{} could not start: {}", who, started.error()));
    return run;
  }
  host::PluginProcess& process = **started;
  RunTimer timer(process, RunTimer::Phase::awaitingReply, options);
  bool answered = false;
  const auto endHandshake = [&] {
    answered = true;
    timer.replied();
    process.closeInput();
  };

  const ipc::Handshake offer{ipc::kProtocolMajor, ipc::kProtocolMajor, ipc::kProtocolMinor, {}};
  auto offerFrame = ipc::encodeFrame(ipc::HostMessage{kHandshakeRequest, offer});
  if (!offerFrame) {
    run.problems.push_back(std::format("{}: handshake could not be encoded: {}", who, offerFrame.error()));
    endHandshake();
  } else if (auto wrote = host::writeFrame(process, *offerFrame, Clock::now() + options.timeout); !wrote) {
    run.problems.push_back(std::format("{}: handshake could not be sent: {}", who, wrote.error().message));
    endHandshake();
  }

  ipc::FrameReader reader(process.fromPlugin());
  for (;;) {
    auto frame = reader.next();
    if (!frame) {
      run.problems.push_back(std::format("{} output broke off: {}", who, frame.error().message));
      break;
    }
    if (!frame->has_value()) break;
    auto envelope = ipc::decodePluginMessage(**frame);
    if (!envelope) {
      run.problems.push_back(std::format("{} wrote message that does not decode: {}", who, envelope.error().message));
      continue;
    }
    if (auto* progress = std::get_if<ipc::OpenProgress>(&envelope->body)) {
      if (run.reply) {
        run.progressAfterReply.push_back(*progress);
      } else {
        run.progressBeforeReply.push_back(*progress);
        timer.restartWait();
      }
    } else if (auto* reply = std::get_if<ipc::HandshakeReply>(&envelope->body)) {
      if (envelope->requestId != kHandshakeRequest) {
        run.problems.push_back(std::format("{} answered request {}, which host never sent", who, envelope->requestId));
      } else if (run.reply) {
        run.problems.push_back(std::format("{} answered handshake twice", who));
      } else {
        run.reply = std::move(*reply);
        if (!answered) endHandshake();
      }
    } else if (auto* refusal = std::get_if<ipc::Refusal>(&envelope->body);
               refusal != nullptr && envelope->requestId == kHandshakeRequest && !run.reply) {
      run.problems.push_back(std::format("{} refused handshake message: {}", who, refusal->message));
      if (!answered) endHandshake();
    }
  }

  run.exitCode = process.waitForExit(options.exitWait);
  const RunTimer::Outcome outcome = timer.finish();
  if (outcome.replyTimedOut) {
    run.problems.push_back(std::format("{} gave no handshake reply within {}", who, host::waitedText(options.timeout)));
  } else if (!run.reply && !answered) {
    run.problems.push_back(std::format(
        "{} ended its output without handshake reply{}", who,
        run.exitCode ? std::format("; it {}", host::exitText(*run.exitCode)) : std::string()));
  }
  if (outcome.killed) {
    run.exitProblem = std::format("{} did not end within {} after its input closed; it was ended", who,
                                  host::waitedText(options.exitWait));
  } else if (!run.exitCode) {
    run.exitProblem = std::format("{} did not end within {} after its output ended", who,
                                  host::waitedText(options.exitWait));
    process.kill();
  } else if (*run.exitCode != 0 && run.reply && run.reply->accepted) {
    run.exitProblem = std::format("{} {} after its input closed", who, host::exitText(*run.exitCode));
  }
  return run;
}

}
