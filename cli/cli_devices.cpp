/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_devices.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <expected>
#include <format>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <syncstream>
#include <utility>
#include <vector>

#include "cli_decoder_plugins.h"
#include "cli_drivers.h"
#include "cli_exit_codes.h"
#include "cli_print.h"
#include "each_on_own_thread.h"
#include "joined_text.h"
#include "path_text.h"
#include "thrown_text.h"

namespace bitoscope::cli {

using display_text::pathText;
using joined_text::joined;

namespace {

using namespace std::chrono_literals;

int failed(std::ostream& err, std::string_view why) {
  printLine(err, std::format("bitoscope_cli: {}", why));
  return kExitFailed;
}

std::string couldNotListDevices(std::string_view driver, std::string_view why) {
  return std::format("driver \"{}\" could not list its devices: {}", driver, why);
}

std::expected<std::vector<std::string>, std::string> wantedDrivers(const host::PipeDriverHost& host, const DevicesRun& run) {
  if (!run.opts.driver.empty()) {
    auto driver = selectDriver(host.drivers(), run.opts.driver, run.driver_directory);
    if (!driver) return std::unexpected(driver.error());
    return std::vector<std::string>{*driver};
  }
  std::vector<std::string> drivers = host.drivers();
  if (drivers.empty()) {
    return std::unexpected(std::format("no drivers in {} (give driver directory with --driver-dir)",
                                       pathText(run.driver_directory)));
  }
  return drivers;
}

int listDecoders(const DevicesRun& run, const std::filesystem::path& directory, const decoder_host::ClientOptions& client) {
  int code = kExitComplete;
  const std::vector<decoder_host::ListedDecoderPlugin> plugins =
      decoder_host::listDecoderPlugins(directory, client, run.stop.token());
  if (run.stop.requested()) return code;
  if (std::ranges::any_of(plugins, [](const auto& plugin) { return plugin.info.has_value(); })) {
    printLine(run.out, std::format("decoder plugins in {}:", pathText(directory)));
  }
  for (const auto& [name, info] : plugins) {
    if (info) {
      std::osyncstream(run.out) << describeDecoderPlugin(name, *info, plugins) << std::flush;
      continue;
    }
    code = failed(run.err, std::format("decoder plugin \"{}\" in {} could not list its decoders: {}", name, pathText(directory),
                                       info.error()));
  }
  return code;
}

class DeviceWatch {
 public:
  explicit DeviceWatch(const DevicesRun& run) : run_(run) {}

  void add(host::PipeDriverHost& host, const std::string& driver) {
    auto watcher = host.watch(driver, eventsOf(driver), {}, run_.stop.token());
    if (watcher) {
      const std::lock_guard lock(mutex_);
      watchers_.push_back(std::move(*watcher));
      return;
    }
    if (run_.stop.requested()) return;
    const auto list = host.listDevices(driver, {}, run_.stop.token());
    if (run_.stop.requested()) return;
    if (!list) {
      (void)failed(run_.err, couldNotListDevices(driver, list.error()));
    } else if (list->supportsWatch) {
      (void)failed(run_.err, watcher.error());
    } else {
      std::vector<std::string> ids;
      for (const ipc::DeviceInfo& device : list->devices) ids.push_back(device.id);
      printLine(run_.out, std::format("{}: does not watch for devices; found now: {}", driver,
                                      ids.empty() ? std::string("none") : joined(ids)));
    }
  }

  bool empty() const { return watchers_.empty(); }
  bool ended() const { return ended_->load(); }

  void listAgain() {
    for (auto& watcher : watchers_) (void)watcher->listAgain();
  }

  void stop() {
    for (auto& watcher : watchers_) watcher->stop();
  }

 private:
  host::DeviceWatcherEvents eventsOf(const std::string& driver) const {
    std::ostream& out = run_.out;
    std::ostream& err = run_.err;
    host::DeviceWatcherEvents events;
    events.onDeviceAppeared = [&out, driver](const ipc::DeviceInfo& device) {
      if (device.unavailable != ipc::UnavailableReason::noAnswerYet) printLine(out, describeListedDevice(driver, device));
    };
    events.onDeviceChanged = events.onDeviceAppeared;
    events.onListed = [told = events.onDeviceAppeared](const ipc::DeviceList& list) {
      for (const ipc::DeviceInfo& device : list.devices) told(device);
    };
    events.onDeviceLost = [&out, driver](std::string_view id, std::string_view reason) {
      printLine(out, std::format("{}/{} lost: {}", driver, id, reason));
    };
    events.onLog = [&out, &err, driver](const ipc::LogEvent& event) {
      printLine(isErrorLog(event) ? err : out, formatLogLine(driver, event));
    };
    events.onEnded = [&err, ended = ended_](const host::WatchEnd& end) {
      (void)failed(err, end.message);
      ended->store(true);
    };
    return events;
  }

  const DevicesRun& run_;
  std::shared_ptr<std::atomic<bool>> ended_ = std::make_shared<std::atomic<bool>>(false);
  std::mutex mutex_;
  std::vector<std::unique_ptr<host::DeviceWatcher>> watchers_;
};

}

int listDrivers(host::PipeDriverHost& host, const DevicesRun& run, const std::filesystem::path& decoder_directory,
                const decoder_host::ClientOptions& decoder_client) {
  const bool everything = run.opts.driver.empty();
  int code = everything ? listDecoders(run, decoder_directory, decoder_client) : kExitComplete;
  if (run.stop.requested()) return interruptedBeforeStart(run.opts, run.stop, run.err);
  const auto drivers = wantedDrivers(host, run);
  if (!drivers) return failed(run.err, drivers.error());
  if (everything) {
    printLine(run.out, std::format("drivers in {}: {}", pathText(run.driver_directory), joined(*drivers)));
  }
  std::vector<std::future<std::expected<ipc::DeviceList, std::string>>> lists;
  for (const std::string& driver : *drivers) {
    lists.push_back(std::async(std::launch::async, [&] { return host.listDevices(driver, {}, run.stop.token()); }));
  }
  for (size_t i = 0; i < drivers->size(); ++i) {
    const std::string& driver = (*drivers)[i];
    const auto list = lists[i].get();
    if (run.stop.requested()) return interruptedBeforeStart(run.opts, run.stop, run.err);
    if (!list) {
      code = failed(run.err, couldNotListDevices(driver, list.error()));
      continue;
    }
    std::osyncstream(run.out) << describeDevices(driver, *list) << std::flush;
  }
  return code;
}

int listProperties(host::PipeDriverHost& host, const DevicesRun& run) {
  auto driver = selectDriver(host.drivers(), run.opts.driver, run.driver_directory);
  if (!driver) return failed(run.err, driver.error());
  auto list = host.listDevices(*driver, {}, run.stop.token());
  if (run.stop.requested()) return interruptedBeforeStart(run.opts, run.stop, run.err);
  if (!list) return failed(run.err, couldNotListDevices(*driver, list.error()));
  auto device = selectDevice(*list, *driver, run.opts.device);
  if (!device) return failed(run.err, device.error());
  std::osyncstream(run.out) << describeDeviceProperties(*driver, *device) << std::flush;
  return kExitComplete;
}

int watchDevices(host::PipeDriverHost& host, const DevicesRun& run, std::chrono::milliseconds lists_again_every) {
  const auto drivers = wantedDrivers(host, run);
  if (!drivers) return failed(run.err, drivers.error());
  DeviceWatch watch(run);
  host::eachOnOwnThread(*drivers, [&](const std::string& driver) {
    try {
      watch.add(host, driver);
    } catch (const std::exception& e) {
      (void)failed(run.err, std::format("driver \"{}\" cannot be watched: {}", driver, decoder_host::thrownText(e)));
    }
  });
  if (watch.empty() && !run.stop.requested()) return failed(run.err, "no driver can watch for devices");
  using Clock = std::chrono::steady_clock;
  const bool limited = run.opts.duration.count() > 0;
  if (!run.stop.requested()) {
    printLine(run.out, limited ? std::format("watching for devices for {} s (Ctrl+C to stop)", run.opts.duration.count())
                               : std::string("watching for devices (Ctrl+C to stop)"));
  }
  const Clock::time_point until = limited ? Clock::now() + run.opts.duration : Clock::time_point::max();
  Clock::time_point list_again_at = Clock::now() + lists_again_every;
  while (!run.stop.requested() && Clock::now() < until && !watch.ended()) {
    if (Clock::now() >= list_again_at) {
      watch.listAgain();
      list_again_at = Clock::now() + lists_again_every;
    }
    (void)run.stop.waitFor(50ms);
  }
  watch.stop();
  printLine(run.out, "stopped watching");
  return watch.ended() ? kExitFailed : kExitComplete;
}

}
