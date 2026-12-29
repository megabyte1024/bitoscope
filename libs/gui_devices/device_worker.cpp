/*
 * SPDX-License-Identifier: MIT
 */

#include "device_worker.h"

#include "wait_guard.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <utility>

#include "device_watcher_adapter.h"
#include "failure_as_error.h"

namespace bitoscope::gui_devices {

namespace ge = bitoscope::gui_events;

DeviceWorker::DeviceWorker(std::unique_ptr<DeviceHost> host, ge::GuiEventQueue& queue,
                           gui_capture::AcquireSessionFn acquire, std::chrono::milliseconds answerLimit)
    : host_(std::move(host)),
      queue_(queue),
      acquire_(std::move(acquire)),
      answerLimit_(answerLimit),
      finder_([this] { endLooking(); }) {}

DeviceWorker::~DeviceWorker() {
  shutdown();
}

void DeviceWorker::post(const std::string& driver, JobThread::Job job) {
  std::lock_guard lock(mutex_);
  if (stopping_) {
    return;
  }
  auto& thread = drivers_[driver];
  if (thread == nullptr) {
    thread = std::make_unique<JobThread>();
  }
  thread->post(std::move(job));
}

void DeviceWorker::endLooking() {
  std::map<std::string, std::unique_ptr<JobThread>, std::less<>> drivers;
  {
    std::lock_guard lock(mutex_);
    drivers.swap(drivers_);
  }
  for (const auto& [name, thread] : drivers) thread->end();
  drivers.clear();
  if (host_) host_->stopWatching();
  {
    std::lock_guard lock(mutex_);
    lookingEnded_ = true;
  }
  queue_.wakeWithNothingToTell();
}

void DeviceWorker::discover() {
  finder_.post([this] {
    const std::filesystem::path directory = host_->driverDirectory();
    const std::vector<std::string> drivers = host_->drivers();
    queue_.post([directory, drivers](const ge::GuiEventHandlers& handlers) {
      if (handlers.onDriversFound) handlers.onDriversFound(directory, drivers);
    });
    for (const std::string& driver : drivers) post(driver, [this, driver] { look(driver); });
  });
}

void DeviceWorker::look(const std::string& driver) {
  const auto watched = ge::failureAsError(
      [&] { return host_->watch(driver, ge::makePostingDeviceWatcherEvents(queue_, driver)); });
  if (watched || stopping()) {
    return;
  }
  const auto listed = ge::failureAsError([&] { return host_->listDevices(driver); });
  queue_.post([driver, listed, why = std::format("could not watch: {}",
                                                 watched.error())](const ge::GuiEventHandlers& handlers) {
    if (handlers.onDevicesListed) handlers.onDevicesListed(driver, listed);
    if (listed && listed->supportsWatch && handlers.onWatchEnded) handlers.onWatchEnded(driver, why);
  });
}

void DeviceWorker::list(const std::string& driver) {
  const auto listed = ge::failureAsError([&] { return host_->listDevices(driver); });
  queue_.post([driver, listed](const ge::GuiEventHandlers& handlers) {
    if (handlers.onDevicesListed) handlers.onDevicesListed(driver, listed);
  });
}

void DeviceWorker::relist(std::string driver) {
  post(driver, [this, driver] { list(driver); });
}

DeviceQueue& DeviceWorker::device(std::string_view driver, std::string_view deviceId) {
  const Key key{std::string(driver), std::string(deviceId)};
  if (const auto known = devices_.find(key); known != devices_.end()) return *known->second;
  const bool ending = stopping();
  if (!ending) letGoUnused();
  auto open = [host = host_.get(), key](uint64_t opening, std::stop_token endWait) {
    return host->open(key.first, key.second, opening, std::move(endWait));
  };
  auto& made = devices_[key];
  made = std::make_unique<DeviceQueue>(key.first, key.second, std::move(open), queue_, acquire_, answerLimit_);
  if (ending) made->end();
  return *made;
}

void DeviceWorker::letGoUnused() {
  for (auto device = devices_.begin(); device != devices_.end();) {
    if (!device->second->unused()) {
      ++device;
      continue;
    }
    finder_.post([destroyedOnThatThread = std::shared_ptr<DeviceQueue>(std::move(device->second))] {});
    device = devices_.erase(device);
  }
}

gui_capture::CaptureRun DeviceWorker::capture(std::string_view driver, std::string_view deviceId, uint64_t opening,
                                              gui_capture::CaptureRunSetup setup,
                                              std::shared_ptr<gui_capture::LiveCaptureSlot> slot) {
  const uint64_t run = setup.run;
  device(driver, deviceId).capture(opening, std::move(setup), std::move(slot));
  return gui_capture::CaptureRun(
      run, [this, key = Key{std::string(driver), std::string(deviceId)}](uint64_t id, gui_capture::RunEnding ending) {
        if (const auto known = devices_.find(key); known != devices_.end()) known->second->endCapture(id, ending);
      });
}

std::optional<DeviceName> DeviceWorker::writesFirmware() const {
  const auto writes = std::ranges::find_if(devices_, [](const auto& device) { return device.second->writesFirmware(); });
  if (writes == devices_.end()) return std::nullopt;
  return DeviceName{writes->first.first, writes->first.second};
}

bool DeviceWorker::stopping() const {
  std::lock_guard lock(mutex_);
  return stopping_;
}

std::vector<DeviceName> DeviceWorker::stillEnding() const {
  std::vector<DeviceName> left;
  for (const auto& [key, device] : devices_) {
    if (!device->ended()) left.push_back({key.first, key.second});
  }
  std::lock_guard lock(mutex_);
  if (!lookingEnded_) left.emplace_back();
  return left;
}

void DeviceWorker::endNow() {
  for (auto& [key, device] : devices_) device->endNow();
}

void DeviceWorker::listAgain(std::string driver) {
  post(driver, [this, driver] { static_cast<void>(host_->listAgain(driver)); });
}

void DeviceWorker::waitIdle() {
  wait_guard::mayWait("DeviceWorker::waitIdle");
  finder_.waitIdle();
  std::vector<JobThread*> drivers;
  {
    std::lock_guard lock(mutex_);
    for (const auto& [name, thread] : drivers_) drivers.push_back(thread.get());
  }
  for (JobThread* const thread : drivers) thread->waitIdle();
}

void DeviceWorker::end() {
  {
    std::lock_guard lock(mutex_);
    if (stopping_) {
      return;
    }
    stopping_ = true;
  }
  for (auto& [key, device] : devices_) device->end();
  if (host_) host_->endLooking();
  finder_.end();
}

void DeviceWorker::shutdown() {
  if (host_ == nullptr) {
    return;
  }
  end();
  if (!stillEnding().empty()) wait_guard::mayWait("DeviceWorker::shutdown");
  finder_.join();
  devices_.clear();
  host_.reset();
}

}
