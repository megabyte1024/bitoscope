/*
 * SPDX-License-Identifier: MIT
 */

#include "pipe_device_host.h"

#include <algorithm>
#include <format>
#include <utility>

#include "connection_link.h"
#include "each_on_own_thread.h"

namespace bitoscope::gui_devices {

PipeDeviceHost::PipeDeviceHost(bitoscope::host::PipeDriverHostOptions options)
    : directory_(options.driverDirectory), onEndedByHost_(options.onEndedByHost), host_(std::move(options)) {}

PipeDeviceHost::~PipeDeviceHost() {
  stopWatching();
}

std::filesystem::path PipeDeviceHost::driverDirectory() const {
  return directory_;
}

std::vector<std::string> PipeDeviceHost::drivers() {
  return host_.drivers();
}

std::expected<bitoscope::ipc::DeviceList, std::string> PipeDeviceHost::listDevices(
    std::string_view driver) {
  return host_.listDevices(driver, {}, lookingEnds_.get_token());
}

std::expected<void, std::string> PipeDeviceHost::watch(std::string_view driver,
                                                       bitoscope::host::DeviceWatcherEvents events) {
  auto watcher = host_.watch(driver, std::move(events), {}, lookingEnds_.get_token());
  if (!watcher) {
    return std::unexpected(watcher.error());
  }
  std::lock_guard lock(mutex_);
  watchers_.emplace_back(std::string(driver), std::move(*watcher));
  return {};
}

std::shared_ptr<bitoscope::host::DeviceWatcher> PipeDeviceHost::watcherOf(std::string_view driver) {
  std::lock_guard lock(mutex_);
  const auto known = std::ranges::find(watchers_, driver, [](const auto& one) { return one.first; });
  return known != watchers_.end() ? known->second : nullptr;
}

std::expected<void, std::string> PipeDeviceHost::listAgain(std::string_view driver) {
  const auto watcher = watcherOf(driver);
  return watcher ? watcher->listAgain() : std::unexpected(std::format("{}: not watched", driver));
}

std::expected<std::shared_ptr<bitoscope::host::DeviceLink>, bitoscope::host::OpenRefusal> PipeDeviceHost::open(
    std::string_view driver, std::string_view deviceId, std::uint64_t opening, std::stop_token endWait) {
  auto connection = host_.connect(driver, deviceId, {}, std::move(endWait), opening);
  if (!connection) return std::unexpected(std::move(connection.error()));
  auto device = (*connection)->device();
  if (!device) {
    return std::unexpected(bitoscope::host::OpenRefusal{
        .message = std::format("driver \"{}/{}\" made no handshake", driver, deviceId)});
  }
  std::string version = (*connection)->pluginVersion();
  return std::make_shared<bitoscope::host::ConnectionLink>(
      std::move(*connection), bitoscope::host::OpenedDevice{std::move(*device), std::move(version)}, host_.requestTimeout());
}

void PipeDeviceHost::endLooking() { lookingEnds_.request_stop(); }

void PipeDeviceHost::stopWatching() {
  std::vector<std::pair<std::string, std::shared_ptr<bitoscope::host::DeviceWatcher>>> watchers;
  {
    std::lock_guard lock(mutex_);
    watchers.swap(watchers_);
  }
  bitoscope::host::eachOnOwnThread(watchers, [this](const auto& one) {
    const auto& [name, watcher] = one;
    if (watcher->stop() && onEndedByHost_) onEndedByHost_(name);
  });
}

}
