/*
 * SPDX-License-Identifier: MIT
 */

#include "devices.h"

#include <host_device_lost_adapter.h>
#include <pipe_device_host.h>
#include <plugin_stderr_line.h>

#include <cstdint>
#include <expected>
#include <string>
#include <utility>
#include <vector>

#include "path_text.h"

namespace bitoscope::gui {

namespace {

log::LogLevel shownLevel(ipc::LogLevel level) {
  const bool known = level == ipc::LogLevel::error || level == ipc::LogLevel::warning || level == ipc::LogLevel::info;
  return known ? level : log::LogLevel::debug;
}

}

std::unique_ptr<gui_devices::DeviceHost> hostOfDrivers(const std::filesystem::path& directory,
                                                       gui_events::GuiEventQueue& events, log::Logger& logger,
                                                       FacetEventHeard onFacetEvent) {
  host::PipeDriverHostOptions options;
  options.driverDirectory = directory;
  options.onStderrLine = [&logger](std::string_view line) {
    const log::PluginStderrLine parsed = log::parsePluginStderrLine(line);
    logger.log(parsed.level, "drivers", parsed.message);
  };
  options.onLog = [&logger](std::string_view driverDeviceId, const ipc::LogEvent& event) {
    logger.logf(shownLevel(event.level), "drivers", "[{}] {}", driverDeviceId, event.message);
  };
  options.onNotice = [&logger](std::string_view, std::string_view notice) {
    logger.logf(log::LogLevel::info, "drivers", "{}", notice);
  };
  options.onEndedByHost = [&logger](std::string_view driver) {
    logger.logf(log::LogLevel::warning, "drivers", "{} did not answer: its program was ended", driver);
  };
  options.onDeviceLost = gui_devices::makePostingHostDeviceLost(events);
  options.onClosed = gui_devices::makePostingDriverClosed(events);
  options.onOpenProgress = gui_devices::makePostingOpenProgress(events);
  options.onFacetEvent = std::move(onFacetEvent);
  return std::make_unique<gui_devices::PipeDeviceHost>(std::move(options));
}

Devices::Devices(gui_session::SessionList& sessions, gui_events::GuiEventQueue& events, log::Logger& logger)
    : sessions_(sessions), events_(events), logger_(logger), router_(sessions) {
  using Opened = gui_devices::DeviceEvents::Opened;
  listener_.onDriversFound = [this](const std::filesystem::path& directory, const std::vector<std::string>& drivers) {
    apply(router_.driversFound(directory, drivers));
  };
  listener_.onDevicesListed = [this](std::string_view driver, const std::expected<ipc::DeviceList, std::string>& list) {
    apply(router_.devicesListed(driver, list));
  };
  listener_.onDeviceAppeared = [this](std::string_view driver, const ipc::DeviceInfo& device) {
    apply(router_.deviceAppeared(driver, device));
  };
  listener_.onDeviceLost = [this](std::string_view driver, std::string_view deviceId, std::string_view reason) {
    apply(router_.deviceLost(driver, deviceId, reason));
  };
  listener_.onWatchEnded = [this](std::string_view driver, std::string_view reason) {
    apply(router_.watchEnded(driver, reason));
  };
  listener_.onDeviceOpened = [this](std::string_view driver, std::string_view deviceId, const Opened& opened) {
    apply(router_.deviceOpened(driver, deviceId, opened));
  };
  listener_.onOpenProgress = [this](std::string_view driverDeviceId, const ipc::OpenProgress& progress) {
    apply(router_.progressReported(driverDeviceId, progress));
  };
  listener_.onHostDeviceLost = [this](std::string_view driverDeviceId, std::uint64_t opening, std::string_view reason) {
    apply(router_.hostDeviceLost(driverDeviceId, opening, reason));
  };
  listener_.onDriverClosed = [this](std::string_view driverDeviceId, std::uint64_t opening, std::string_view reason) {
    apply(router_.driverClosed(driverDeviceId, opening, reason));
  };
}

void Devices::start(std::unique_ptr<gui_devices::DeviceHost> host) {
  const std::filesystem::path directory = host->driverDirectory();
  worker_ = std::make_unique<gui_devices::DeviceWorker>(std::move(host), events_);
  worker_->discover();
  logger_.logf(log::LogLevel::info, "devices", "Looking for drivers in {}", display_text::pathText(directory));
}

void Devices::letGoUnlessStillEnding() {
  if (worker_ && worker_->stillEnding().empty()) {
    worker_.reset();
  }
}

void Devices::apply(const gui_devices::RouterOutput& out) {
  for (const std::string& line : out.log) {
    logger_.log(log::LogLevel::info, "devices", line);
  }
  for (const gui_devices::DeviceRequest& request : out.open) {
    if (worker_) {
      worker_->device(request.driver, request.deviceId).open();
    }
  }
}

void Devices::restore(gui_session::SessionId session, const gui_session::DeviceIdentity& identity) {
  apply(router_.restoreSession(session, identity));
}

void Devices::bind(gui_session::SessionId session, std::string_view driver, const ipc::DeviceInfo& device) {
  apply(router_.bindSession(session, driver, device));
}

void Devices::connectAgain(gui_session::SessionId session) { apply(router_.connectAgain(session)); }

void Devices::holdOpen(std::string_view driver, std::string_view deviceId) {
  apply(router_.holdOpen(driver, deviceId));
}

void Devices::releaseHold(std::string_view driver, std::string_view deviceId) {
  apply(router_.releaseHold(driver, deviceId));
}

void Devices::listUnwatched() {
  for (const std::string& driver : router_.catalog().driversToRelist()) {
    router_.relisting(driver);
    if (worker_) {
      worker_->relist(driver);
    }
  }
}

bool Devices::listAgain(bool pickerOpen) {
  gui_devices::ListAgainStep step = gui_devices::listAgainStep(
    listAgainMemory_, gui_devices::listAgainInputs(router_.catalog(), sessions_, pickerOpen), gui_devices::steadyMs());
  listAgainMemory_ = std::move(step.memory);
  bool changed = false;
  for (const gui_devices::ListAgainRequest& request : step.requests) {
    if (worker_) {
      worker_->listAgain(request.driver);
    }
    if (request.periodic) {
      const gui_devices::RouterOutput out = router_.retryWaiting(request.driver);
      changed = changed || !out.open.empty();
      apply(out);
    }
  }
  return changed;
}

}
