/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "device_catalog.h"
#include "device_identity.h"
#include "driver_ends.h"
#include "ipc_messages.h"
#include "opened_device.h"
#include "session_list.h"

namespace bitoscope::gui_devices {

struct DeviceRequest {
  std::string driver;
  std::string deviceId;
  bool operator==(const DeviceRequest&) const = default;
};

struct RouterOutput {
  std::vector<DeviceRequest> open;
  std::vector<std::string> log;
};

bitoscope::gui_session::DeviceIdentity identityOf(std::string_view driver,
                                                  const bitoscope::ipc::DeviceInfo& device);

std::optional<std::pair<std::string, std::string>> splitDriverDeviceId(std::string_view driverDeviceId);

std::uint64_t steadyMs();

class DeviceRouter {
 public:
  explicit DeviceRouter(bitoscope::gui_session::SessionList& sessions, std::function<std::uint64_t()> nowMs = steadyMs);

  const DeviceCatalog& catalog() const { return catalog_; }
  void relisting(std::string_view driver) { catalog_.listing(driver); }

  RouterOutput bindSession(bitoscope::gui_session::SessionId session, std::string_view driver,
                           const bitoscope::ipc::DeviceInfo& device);
  RouterOutput restoreSession(bitoscope::gui_session::SessionId session,
                              const bitoscope::gui_session::DeviceIdentity& identity);
  bool canConnectAgain(const bitoscope::gui_session::Session& session) const;
  RouterOutput connectAgain(bitoscope::gui_session::SessionId session);

  RouterOutput driversFound(const std::filesystem::path& directory,
                            const std::vector<std::string>& drivers);
  RouterOutput devicesListed(std::string_view driver,
                             const std::expected<bitoscope::ipc::DeviceList, std::string>& list);
  RouterOutput deviceAppeared(std::string_view driver, const bitoscope::ipc::DeviceInfo& device);
  RouterOutput deviceLost(std::string_view driver, std::string_view deviceId,
                          std::string_view reason);
  RouterOutput watchEnded(std::string_view driver, std::string_view reason);
  RouterOutput deviceOpened(std::string_view driver, std::string_view deviceId,
                            const std::expected<bitoscope::host::OpenedDevice, bitoscope::host::OpenRefusal>& opened);
  RouterOutput hostDeviceLost(std::string_view driverDeviceId, std::uint64_t opening, std::string_view reason);
  RouterOutput driverClosed(std::string_view driverDeviceId, std::uint64_t opening, std::string_view reason);
  RouterOutput retryWaiting(std::string_view driver);
  RouterOutput holdOpen(std::string_view driver, std::string_view deviceId);
  RouterOutput releaseHold(std::string_view driver, std::string_view deviceId);
  RouterOutput progressReported(std::string_view driverDeviceId, const bitoscope::ipc::OpenProgress& progress);

  const bitoscope::ipc::OpenProgress* openingProgress(std::string_view driver, std::string_view deviceId) const;
  const bitoscope::ipc::OpenProgress* openingProgressFor(const bitoscope::gui_session::DeviceIdentity& identity) const;

  bool pickable(std::string_view driver, const bitoscope::ipc::DeviceInfo& listed) const;

  struct FacetDevice {
    std::string driver;
    std::string deviceId;
    std::string name;
  };
  std::vector<FacetDevice> devicesOffering(std::string_view facetName) const;
  std::vector<bitoscope::gui_wizard::WizardDriver> wizardDrivers() const;

  const bitoscope::host::OpenedDevice* opened(std::string_view driver, std::string_view deviceId) const;

  const bitoscope::host::OpenedDevice* openedNow(std::string_view driver, std::string_view deviceId) const;

  const bitoscope::host::OpenedDevice* openedFor(const bitoscope::gui_session::DeviceIdentity& identity) const;

  const bitoscope::ipc::DeviceInfo* openedDevice(std::string_view driver, std::string_view deviceId) const;

  const bitoscope::ipc::DeviceInfo* openedDeviceFor(
      const bitoscope::gui_session::DeviceIdentity& identity) const;

  bool isOpen(std::string_view driver, std::string_view deviceId) const;

 private:
  using Key = std::pair<std::string, std::string>;

  struct ToldOfDriver {
    std::uint64_t opening = 0;
    std::string reason;
  };

  struct Asked {
    bool replug = false;
    std::optional<bitoscope::ipc::OpenProgress> progress{};
    bool driverWaitsForDevice = false;
    std::optional<std::string> goneMeanwhile{};
    std::optional<ToldOfDriver> lostEarly{};
    std::optional<ToldOfDriver> endedEarly{};
  };

  enum class Driver { None, WithoutDevice, OpenedWhileGone, HasDevice, HeldOpen };

  struct Device {
    std::optional<Asked> asked{};
    Driver driver = Driver::None;
    std::optional<bitoscope::host::OpenedDevice> lastOpened{};
    DriverEnds ends{};

    bool isOpen() const { return driver == Driver::HasDevice || driver == Driver::HeldOpen; }
    bool heldHere() const { return asked.has_value() || driver != Driver::None; }
    bool runsDriverOf(std::uint64_t opening) const {
      return driver != Driver::None && lastOpened->opening == opening;
    }
  };

  struct AfterDriverEnd {
    bitoscope::gui_session::DeviceUnavailable kind;
    std::string reason;
  };

  const Device* known(std::string_view driver, std::string_view deviceId) const;
  bool heldHere(std::string_view driver, std::string_view deviceId) const;
  static void keepNewest(std::optional<ToldOfDriver>& told, std::uint64_t opening, std::string_view reason);
  void requestOpen(const Key& key, bool replug, RouterOutput& out);
  bool watching(std::string_view driver) const;
  void offerDevice(std::string_view driver, const bitoscope::ipc::DeviceInfo& device,
                   RouterOutput& out, std::set<bitoscope::gui_session::SessionId>* matched);
  void settleDriver(std::string_view driver, RouterOutput& out);
  void markUnavailable(const bitoscope::gui_session::DeviceIdentity& own, const bitoscope::ipc::DeviceInfo& device);
  void noteNew(std::string_view driver, std::string_view deviceId);
  AfterDriverEnd afterDriverEnd(const Key& key, std::string why, RouterOutput& out);
  void markDriverEnded(const Key& key, std::string_view reason, RouterOutput& out);
  const bitoscope::ipc::DeviceInfo* listedFor(const bitoscope::gui_session::DeviceIdentity& identity) const;
  void markLost(const Key& key, std::string_view reason, RouterOutput& out);
  bool pendingFor(const bitoscope::gui_session::Session& session) const;
  std::vector<bitoscope::gui_session::DeviceIdentity> present() const;
  static bool isFor(const bitoscope::gui_session::Session& session,
                    const bitoscope::gui_session::DeviceIdentity& identity,
                    std::span<const bitoscope::gui_session::DeviceIdentity> present);

  bitoscope::gui_session::SessionList& sessions_;
  DeviceCatalog catalog_;
  std::function<std::uint64_t()> nowMs_;
  std::map<Key, Device> devices_;
};

}
