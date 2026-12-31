/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <device_events.h>
#include <device_host.h>
#include <device_router.h>
#include <device_worker.h>
#include <gui_event_queue.h>
#include <list_again.h>
#include <logger.h>
#include <session_list.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>

namespace bitoscope::gui {

using FacetEventHeard = std::function<void(std::string_view driverDeviceId, const ipc::FacetEvent& event)>;

std::unique_ptr<gui_devices::DeviceHost> hostOfDrivers(const std::filesystem::path& directory,
                                                       gui_events::GuiEventQueue& events, log::Logger& logger,
                                                       FacetEventHeard onFacetEvent);

class Devices {
 public:
  Devices(gui_session::SessionList& sessions, gui_events::GuiEventQueue& events, log::Logger& logger);

  void start(std::unique_ptr<gui_devices::DeviceHost> host);
  void letGoUnlessStillEnding();
  void letGo() { worker_.reset(); }

  const gui_devices::DeviceEvents& listener() const { return listener_; }
  const gui_devices::DeviceRouter& router() const { return router_; }
  const gui_devices::DeviceCatalog& catalog() const { return router_.catalog(); }
  gui_devices::DeviceWorker* worker() { return worker_.get(); }
  const gui_devices::DeviceWorker* worker() const { return worker_.get(); }

  void restore(gui_session::SessionId session, const gui_session::DeviceIdentity& identity);
  void bind(gui_session::SessionId session, std::string_view driver, const ipc::DeviceInfo& device);
  void connectAgain(gui_session::SessionId session);
  void holdOpen(std::string_view driver, std::string_view deviceId);
  void releaseHold(std::string_view driver, std::string_view deviceId);

  void listUnwatched();
  bool listAgain(bool pickerOpen);

 private:
  void apply(const gui_devices::RouterOutput& out);

  gui_session::SessionList& sessions_;
  gui_events::GuiEventQueue& events_;
  log::Logger& logger_;
  gui_devices::DeviceRouter router_;
  gui_devices::DeviceEvents listener_;
  std::unique_ptr<gui_devices::DeviceWorker> worker_;
  gui_devices::ListAgainMemory listAgainMemory_;
};

}
