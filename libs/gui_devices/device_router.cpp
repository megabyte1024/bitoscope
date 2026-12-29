/*
 * SPDX-License-Identifier: MIT
 */

#include "device_router.h"

#include <algorithm>
#include <chrono>
#include <format>

#include "path_text.h"

namespace bitoscope::gui_devices {

using display_text::pathText;

namespace gs = bitoscope::gui_session;

namespace {

gs::DeviceUnavailable unavailableKind(bitoscope::ipc::UnavailableReason why) {
  switch (why) {
    case bitoscope::ipc::UnavailableReason::none:
      return gs::DeviceUnavailable::None;
    case bitoscope::ipc::UnavailableReason::busy:
      return gs::DeviceUnavailable::Busy;
    case bitoscope::ipc::UnavailableReason::noPermission:
      return gs::DeviceUnavailable::NoPermission;
    case bitoscope::ipc::UnavailableReason::firmwareLoading:
      return gs::DeviceUnavailable::FirmwareLoading;
    case bitoscope::ipc::UnavailableReason::other:
    case bitoscope::ipc::UnavailableReason::noAnswerYet:
      return gs::DeviceUnavailable::Other;
  }
  return gs::DeviceUnavailable::Other;
}

std::string unavailableWords(const bitoscope::ipc::DeviceInfo& device) {
  switch (device.unavailable) {
    case bitoscope::ipc::UnavailableReason::none:
      return {};
    case bitoscope::ipc::UnavailableReason::busy:
      return "in use by another program";
    case bitoscope::ipc::UnavailableReason::noPermission:
      return "no permission";
    case bitoscope::ipc::UnavailableReason::firmwareLoading:
      return "firmware loading";
    case bitoscope::ipc::UnavailableReason::other:
      return device.unavailableDetail.empty() ? std::string("driver gave no reason") : device.unavailableDetail;
    case bitoscope::ipc::UnavailableReason::noAnswerYet:
      return "no answer yet";
  }
  return std::format("unknown reason (code {})", static_cast<unsigned>(device.unavailable));
}

std::string progressWords(const bitoscope::ipc::OpenProgress& progress) {
  std::string words;
  switch (progress.code) {
    case bitoscope::ipc::OpenProgressCode::firmwareLoading:
      words = "firmware loading";
      break;
    case bitoscope::ipc::OpenProgressCode::waitingForDevice:
      words = "waiting for device to come back";
      break;
    case bitoscope::ipc::OpenProgressCode::other:
      break;
  }
  if (words.empty()) {
    return progress.detail.empty() ? std::string("in progress") : progress.detail;
  }
  return progress.detail.empty() ? words : std::format("{} ({})", words, progress.detail);
}

bool waitedFor(gs::DeviceUnavailable kind) {
  return kind == gs::DeviceUnavailable::Busy || kind == gs::DeviceUnavailable::FirmwareLoading;
}

}

gs::DeviceIdentity identityOf(std::string_view driver, const bitoscope::ipc::DeviceInfo& device) {
  return gs::DeviceIdentity{
      .driver = std::string(driver), .id = device.id, .serialNumber = device.serialNumber};
}

std::optional<std::pair<std::string, std::string>> splitDriverDeviceId(std::string_view driverDeviceId) {
  const std::size_t slash = driverDeviceId.find('/');
  if (slash == std::string_view::npos || slash == 0 || slash + 1 == driverDeviceId.size()) {
    return std::nullopt;
  }
  return std::pair<std::string, std::string>{std::string(driverDeviceId.substr(0, slash)),
                                             std::string(driverDeviceId.substr(slash + 1))};
}

std::uint64_t steadyMs() {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

DeviceRouter::DeviceRouter(gs::SessionList& sessions, std::function<std::uint64_t()> nowMs)
    : sessions_(sessions), nowMs_(std::move(nowMs)) {}

const DeviceRouter::Device* DeviceRouter::known(std::string_view driver, std::string_view deviceId) const {
  const auto it = devices_.find(Key{std::string(driver), std::string(deviceId)});
  return it == devices_.end() ? nullptr : &it->second;
}

bool DeviceRouter::heldHere(std::string_view driver, std::string_view deviceId) const {
  const Device* const device = known(driver, deviceId);
  return device != nullptr && device->heldHere();
}

void DeviceRouter::requestOpen(const Key& key, bool replug, RouterOutput& out) {
  Device& device = devices_[key];
  if (device.asked) {
    device.asked->replug = device.asked->replug || replug;
    return;
  }
  device.asked = Asked{.replug = replug};
  out.open.push_back(DeviceRequest{key.first, key.second});
  out.log.push_back(std::format("Opening {}/{}", key.first, key.second));
}

bool DeviceRouter::watching(std::string_view driver) const {
  const DriverEntry* entry = catalog_.driver(driver);
  return entry != nullptr && entry->watching;
}

bool DeviceRouter::pendingFor(const gs::Session& session) const {
  if (!session.device.has_value()) {
    return false;
  }
  const Device* const device = known(session.device->driver, session.device->id);
  return device != nullptr && device->asked.has_value();
}

RouterOutput DeviceRouter::bindSession(gs::SessionId session, std::string_view driver,
                                       const bitoscope::ipc::DeviceInfo& device) {
  RouterOutput out;
  sessions_.setDevice(session, identityOf(driver, device));
  const Key key{std::string(driver), device.id};
  Device& record = devices_[key];
  if (record.isOpen()) {
    return out;
  }
  record.ends = {};
  if (device.unavailable != bitoscope::ipc::UnavailableReason::none && !record.heldHere() && watching(driver)) {
    markUnavailable(identityOf(driver, device), device);
    return out;
  }
  sessions_.deviceConnecting(driver, device.id);
  requestOpen(key, false, out);
  return out;
}

RouterOutput DeviceRouter::restoreSession(gs::SessionId session, const gs::DeviceIdentity& identity) {
  RouterOutput out;
  sessions_.setDevice(session, identity);
  sessions_.deviceConnecting(identity.driver, identity.id);
  if (!catalog_.driversKnown()) {
    return out;
  }
  const DriverEntry* entry = catalog_.driver(identity.driver);
  if (entry == nullptr) {
    sessions_.deviceLost(identity.driver, identity.id,
                         std::format("no driver \"{}\" in {}", identity.driver,
                                     pathText(catalog_.directory())));
  } else if (entry->state != ListingState::Listing) {
    settleDriver(identity.driver, out);
  }
  return out;
}

const bitoscope::ipc::DeviceInfo* DeviceRouter::listedFor(const gs::DeviceIdentity& identity) const {
  const std::vector<gs::DeviceIdentity> now = present();
  const auto found = gs::findReplugged(identity, now);
  return found ? catalog_.find(now[*found].driver, now[*found].id) : nullptr;
}

bool DeviceRouter::canConnectAgain(const gs::Session& session) const {
  return session.device.has_value() && session.deviceState == gs::DeviceState::Lost && !session.waitsForDevice() &&
         listedFor(*session.device) != nullptr;
}

RouterOutput DeviceRouter::connectAgain(gs::SessionId session) {
  const gs::Session* known = sessions_.find(session);
  if (known == nullptr || !canConnectAgain(*known)) {
    return {};
  }
  const std::string driver = known->device->driver;
  const bitoscope::ipc::DeviceInfo device = *listedFor(*known->device);
  return bindSession(session, driver, device);
}

RouterOutput DeviceRouter::driversFound(const std::filesystem::path& directory,
                                        const std::vector<std::string>& drivers) {
  RouterOutput out;
  catalog_.driversFound(directory, drivers);
  if (drivers.empty()) {
    out.log.push_back(std::format("No driver found in {}", pathText(directory)));
  } else {
    std::string names;
    for (const std::string& name : drivers) {
      names += std::format("{}{}", names.empty() ? "" : ", ", name);
    }
    out.log.push_back(std::format("Drivers in {}: {}", pathText(directory), names));
  }
  for (const gs::Session& session : std::vector<gs::Session>(sessions_.sessions())) {
    if (session.device.has_value() && session.deviceState == gs::DeviceState::Connecting &&
        !pendingFor(session) && std::ranges::find(drivers, session.device->driver) == drivers.end()) {
      sessions_.deviceLost(session.device->driver, session.device->id,
                           std::format("no driver \"{}\" in {}", session.device->driver,
                                       pathText(directory)));
    }
  }
  return out;
}

RouterOutput DeviceRouter::devicesListed(
    std::string_view driver, const std::expected<bitoscope::ipc::DeviceList, std::string>& list) {
  RouterOutput out;
  if (list) {
    for (const auto& device : list->devices) {
      noteNew(driver, device.id);
    }
  }
  catalog_.listed(driver, list);
  if (!list) {
    out.log.push_back(std::format("{}: could not list its devices: {}", driver, list.error()));
  } else {
    out.log.push_back(std::format("{}: {} device(s){}", driver, list->devices.size(),
                                  list->supportsWatch ? ", plug-and-play" : ""));
  }
  settleDriver(driver, out);
  return out;
}

std::vector<gs::DeviceIdentity> DeviceRouter::present() const {
  std::vector<gs::DeviceIdentity> out;
  for (const DriverEntry& entry : catalog_.drivers()) {
    for (const auto& device : entry.devices) {
      out.push_back(identityOf(entry.name, device));
    }
  }
  return out;
}

bool DeviceRouter::isFor(const gs::Session& session, const gs::DeviceIdentity& identity,
                         std::span<const gs::DeviceIdentity> present) {
  if (!session.device.has_value()) {
    return false;
  }
  const auto found = gs::findReplugged(*session.device, present);
  return found.has_value() && present[*found] == identity;
}

void DeviceRouter::markUnavailable(const gs::DeviceIdentity& own, const bitoscope::ipc::DeviceInfo& device) {
  if (device.unavailable == bitoscope::ipc::UnavailableReason::noAnswerYet) {
    sessions_.deviceConnecting(own.driver, own.id);
    return;
  }
  sessions_.deviceUnavailable(own.driver, own.id, unavailableKind(device.unavailable), unavailableWords(device));
}

void DeviceRouter::offerDevice(std::string_view driver, const bitoscope::ipc::DeviceInfo& device,
                               RouterOutput& out, std::set<gs::SessionId>* matched) {
  const gs::DeviceIdentity identity = identityOf(driver, device);
  const Key key{std::string(driver), device.id};
  std::vector<gs::DeviceIdentity> now = present();
  if (std::ranges::find(now, identity) == now.end()) {
    now.push_back(identity);
  }
  bool wanted = false;
  bool replug = false;
  std::vector<gs::DeviceIdentity> waiting;
  for (const gs::Session& session : sessions_.sessions()) {
    if (session.deviceState == gs::DeviceState::Connected || !isFor(session, identity, now)) {
      continue;
    }
    if (matched != nullptr) {
      matched->insert(session.id);
    }
    if (session.deviceState == gs::DeviceState::Lost) {
      wanted = true;
      replug = true;
    } else if (!pendingFor(session)) {
      wanted = true;
    }
    waiting.push_back(*session.device);
  }
  Device& record = devices_[key];
  if (!wanted || record.asked || record.ends.heldOff()) {
    return;
  }
  if (record.driver == Driver::OpenedWhileGone) {
    record.driver = Driver::HasDevice;
  }
  if (record.isOpen()) {
    sessions_.deviceReappeared(identity, now);
    out.log.push_back(std::format("{}/{} reconnected", driver, device.id));
    return;
  }
  if (device.unavailable != bitoscope::ipc::UnavailableReason::none && !record.heldHere() && watching(driver)) {
    for (const gs::DeviceIdentity& own : waiting) {
      markUnavailable(own, device);
    }
    if (device.unavailable != bitoscope::ipc::UnavailableReason::noAnswerYet) {
      out.log.push_back(std::format("{}/{} unavailable: {}", driver, device.id, unavailableWords(device)));
    }
    return;
  }
  for (const gs::DeviceIdentity& own : waiting) {
    sessions_.deviceConnecting(own.driver, own.id);
  }
  requestOpen(key, replug, out);
}

void DeviceRouter::settleDriver(std::string_view driver, RouterOutput& out) {
  const DriverEntry* entry = catalog_.driver(driver);
  if (entry == nullptr || entry->state == ListingState::Listing) {
    return;
  }
  std::set<gs::SessionId> matched;
  if (entry->state == ListingState::Listed) {
    const std::vector<bitoscope::ipc::DeviceInfo> devices = entry->devices;
    for (const auto& device : devices) {
      offerDevice(driver, device, out, &matched);
    }
  }
  const std::string why = entry->state == ListingState::Failed
                              ? std::format("could not list devices: {}", entry->problem)
                              : std::string("not connected");
  for (const gs::Session& session : std::vector<gs::Session>(sessions_.sessions())) {
    if (session.device.has_value() && session.device->driver == driver &&
        session.deviceState == gs::DeviceState::Connecting && !matched.contains(session.id) &&
        !pendingFor(session)) {
      sessions_.deviceLost(session.device->driver, session.device->id, why);
    }
  }
}

void DeviceRouter::noteNew(std::string_view driver, std::string_view deviceId) {
  const auto it = devices_.find(Key{std::string(driver), std::string(deviceId)});
  if (it == devices_.end() || catalog_.find(driver, deviceId) != nullptr) {
    return;
  }
  it->second.ends.pauseOver();
  if (it->second.asked && std::exchange(it->second.asked->driverWaitsForDevice, false)) {
    it->second.asked->goneMeanwhile.reset();
  }
}

RouterOutput DeviceRouter::deviceAppeared(std::string_view driver,
                                          const bitoscope::ipc::DeviceInfo& device) {
  RouterOutput out;
  noteNew(driver, device.id);
  catalog_.deviceAppeared(driver, device);
  offerDevice(driver, device, out, nullptr);
  return out;
}

void DeviceRouter::markLost(const Key& key, std::string_view reason, RouterOutput& out) {
  Device& device = devices_[key];
  if (device.driver != Driver::None) {
    device.driver = Driver::WithoutDevice;
  }
  sessions_.deviceLost(key.first, key.second, reason);
  out.log.push_back(std::format("{}/{} lost: {}", key.first, key.second, reason));
}

void DeviceRouter::keepNewest(std::optional<ToldOfDriver>& told, std::uint64_t opening, std::string_view reason) {
  if (!told || opening > told->opening) {
    told = ToldOfDriver{opening, std::string(reason)};
  }
}

RouterOutput DeviceRouter::deviceLost(std::string_view driver, std::string_view deviceId,
                                      std::string_view reason) {
  RouterOutput out;
  catalog_.deviceLost(driver, deviceId);
  const Key key{std::string(driver), std::string(deviceId)};
  Device& device = devices_[key];
  if (device.driver == Driver::HeldOpen) {
    out.log.push_back(std::format("{}/{} left while held open: {}", driver, deviceId, reason));
    return out;
  }
  if (device.asked) {
    device.asked->goneMeanwhile = std::string(reason);
  }
  markLost(key, reason, out);
  return out;
}

RouterOutput DeviceRouter::hostDeviceLost(std::string_view driverDeviceId, std::uint64_t opening,
                                          std::string_view reason) {
  RouterOutput out;
  const auto split = splitDriverDeviceId(driverDeviceId);
  if (!split) {
    out.log.push_back(std::format("Driver that is not \"<driver>/<device>\" ({}) reported its "
                                  "device lost: {}",
                                  driverDeviceId, reason));
    return out;
  }
  const Key key{split->first, split->second};
  Device& device = devices_[key];
  if (device.runsDriverOf(opening)) {
    markLost(key, reason, out);
  } else if (device.asked) {
    keepNewest(device.asked->lostEarly, opening, reason);
  }
  return out;
}

RouterOutput DeviceRouter::watchEnded(std::string_view driver, std::string_view reason) {
  RouterOutput out;
  catalog_.watchEnded(driver, reason);
  out.log.push_back(std::format("{}: no longer watched for devices: {}", driver, reason));
  const std::vector<gs::DeviceIdentity> now = present();
  for (const gs::Session& session : std::vector<gs::Session>(sessions_.sessions())) {
    const bool waits =
      session.waitsForDevice() || (session.deviceState == gs::DeviceState::Connecting && !pendingFor(session));
    if (!session.device.has_value() || !waits || session.device->driver != driver) {
      continue;
    }
    const auto found = gs::findReplugged(*session.device, now);
    if (!found) {
      continue;
    }
    const Key key{std::string(driver), now[*found].id};
    if (devices_[key].ends.heldOff()) {
      continue;
    }
    sessions_.deviceConnecting(session.device->driver, session.device->id);
    requestOpen(key, true, out);
  }
  return out;
}

RouterOutput DeviceRouter::deviceOpened(
    std::string_view driver, std::string_view deviceId,
    const std::expected<bitoscope::host::OpenedDevice, bitoscope::host::OpenRefusal>& opened) {
  RouterOutput out;
  const Key key{std::string(driver), std::string(deviceId)};
  Device& device = devices_[key];
  const Asked asked = std::exchange(device.asked, std::nullopt).value_or(Asked{});
  if (opened) {
    device.driver = Driver::HasDevice;
    device.lastOpened = *opened;
    device.ends.opened(nowMs_());
  } else {
    device.driver = Driver::None;
  }
  const bitoscope::ipc::DeviceInfo* listed = catalog_.find(driver, deviceId);
  gs::DeviceIdentity identity =
    listed != nullptr ? identityOf(driver, *listed)
                      : gs::DeviceIdentity{.driver = std::string(driver), .id = std::string(deviceId),
                                           .serialNumber = {}};
  if (opened && !opened->device.serialNumber.empty()) {
    identity.serialNumber = opened->device.serialNumber;
  }
  std::vector<gs::DeviceIdentity> now = present();
  if (const auto it = std::ranges::find_if(now, [&](const gs::DeviceIdentity& d) {
        return d.driver == identity.driver && d.id == identity.id;
      });
      it != now.end()) {
    *it = identity;
  } else {
    now.push_back(identity);
  }
  if (!opened) {
    std::string why = std::format("could not be opened: {}", opened.error().message);
    gs::DeviceUnavailable kind = unavailableKind(opened.error().unavailable);
    if (opened.error().driverEnded) {
      AfterDriverEnd after = afterDriverEnd(key, std::move(why), out);
      kind = after.kind;
      why = std::move(after.reason);
    } else {
      device.ends.pauseOver();
      out.log.push_back(std::format("{}/{} {}", driver, deviceId, why));
    }
    if (waitedFor(kind) && !watching(driver)) {
      kind = gs::DeviceUnavailable::None;
    }
    for (const gs::Session& session : std::vector<gs::Session>(sessions_.sessions())) {
      if (session.deviceState != gs::DeviceState::Connecting) {
        continue;
      }
      if ((session.device.has_value() && session.device->driver == driver &&
           session.device->id == deviceId) ||
          isFor(session, identity, now)) {
        if (kind == gs::DeviceUnavailable::None) {
          sessions_.deviceLost(session.device->driver, session.device->id, why);
        } else {
          sessions_.deviceUnavailable(session.device->driver, session.device->id, kind, why);
        }
      }
    }
    return out;
  }
  sessions_.deviceReappeared(identity, now);
  out.log.push_back(asked.replug ? std::format("{}/{} reconnected: {}", driver, deviceId, opened->device.name)
                                 : std::format("{}/{} opened: {}", driver, deviceId, opened->device.name));
  if (asked.lostEarly && asked.lostEarly->opening == opened->opening) {
    markLost(key, asked.lostEarly->reason, out);
  } else if (asked.goneMeanwhile) {
    markLost(key, *asked.goneMeanwhile, out);
    if (asked.driverWaitsForDevice) {
      device.driver = Driver::OpenedWhileGone;
    }
  }
  if (asked.endedEarly && asked.endedEarly->opening == opened->opening) {
    markDriverEnded(key, asked.endedEarly->reason, out);
  }
  if (asked.goneMeanwhile && listed != nullptr) {
    offerDevice(driver, *listed, out, nullptr);
  }
  return out;
}

DeviceRouter::AfterDriverEnd DeviceRouter::afterDriverEnd(const Key& key, std::string why, RouterOutput& out) {
  if (catalog_.find(key.first, key.second) == nullptr) {
    out.log.push_back(std::format("{}/{}: {}", key.first, key.second, why));
    return {gs::DeviceUnavailable::None, std::move(why)};
  }
  if (devices_[key].ends.endedAndMayStartAgain(nowMs_())) {
    out.log.push_back(std::format("{}/{}: {}; it is started again", key.first, key.second, why));
    return {gs::DeviceUnavailable::DriverEnded, std::move(why)};
  }
  why += std::format(", {} times in succession", kDriverEndsInARow);
  out.log.push_back(std::format("{}/{}: {}; it is not started again by itself", key.first, key.second, why));
  return {gs::DeviceUnavailable::None, std::move(why)};
}

RouterOutput DeviceRouter::driverClosed(std::string_view driverDeviceId, std::uint64_t opening,
                                        std::string_view reason) {
  RouterOutput out;
  const auto split = splitDriverDeviceId(driverDeviceId);
  if (!split) {
    return out;
  }
  const Key key{split->first, split->second};
  Device& device = devices_[key];
  if (!device.runsDriverOf(opening)) {
    if (device.asked) {
      keepNewest(device.asked->endedEarly, opening, reason);
    }
    return out;
  }
  if (device.asked) {
    device.driver = Driver::None;
    out.log.push_back(std::format("{}/{}: its driver was closed to open device afresh", key.first, key.second));
    return out;
  }
  markDriverEnded(key, reason, out);
  return out;
}

void DeviceRouter::markDriverEnded(const Key& key, std::string_view reason, RouterOutput& out) {
  devices_[key].driver = Driver::None;
  std::string why(reason);
  const bool lostBefore = std::ranges::any_of(sessions_.sessions(), [&](const gs::Session& session) {
    return session.device.has_value() && session.device->driver == key.first && session.device->id == key.second &&
           session.deviceState == gs::DeviceState::Lost;
  });
  if (lostBefore) {
    out.log.push_back(std::format("{}/{}: {}", key.first, key.second, why));
    return;
  }
  const AfterDriverEnd after = afterDriverEnd(key, std::move(why), out);
  sessions_.deviceUnavailable(key.first, key.second, after.kind, after.reason);
}

RouterOutput DeviceRouter::retryWaiting(std::string_view driver) {
  RouterOutput out;
  const std::vector<gs::DeviceIdentity> now = present();
  for (const gs::Session& session : std::vector<gs::Session>(sessions_.sessions())) {
    if (!session.waitsForDevice() || session.device->driver != driver) {
      continue;
    }
    const auto found = gs::findReplugged(*session.device, now);
    if (!found) {
      continue;
    }
    const bitoscope::ipc::DeviceInfo* listed = catalog_.find(driver, now[*found].id);
    if (listed == nullptr) {
      continue;
    }
    const Key key{std::string(driver), listed->id};
    devices_[key].ends.pauseOver();
    if (listed->unavailable != bitoscope::ipc::UnavailableReason::none && watching(driver)) {
      markUnavailable(*session.device, *listed);
      continue;
    }
    sessions_.deviceConnecting(session.device->driver, session.device->id);
    requestOpen(key, true, out);
  }
  return out;
}

RouterOutput DeviceRouter::holdOpen(std::string_view driver, std::string_view deviceId) {
  RouterOutput out;
  const Key key{std::string(driver), std::string(deviceId)};
  Device& device = devices_[key];
  if (!device.isOpen()) {
    out.log.push_back(std::format("{}/{} is not open, so it is not held", key.first, key.second));
    return out;
  }
  device.driver = Driver::HeldOpen;
  out.log.push_back(std::format("{}/{} held open while device restarts", key.first, key.second));
  return out;
}

RouterOutput DeviceRouter::releaseHold(std::string_view driver, std::string_view deviceId) {
  RouterOutput out;
  const Key key{std::string(driver), std::string(deviceId)};
  Device& device = devices_[key];
  if (device.driver != Driver::HeldOpen) {
    return out;
  }
  device.driver = Driver::WithoutDevice;
  sessions_.deviceConnecting(key.first, key.second);
  out.log.push_back(std::format("{}/{} released: opening it afresh", key.first, key.second));
  requestOpen(key, true, out);
  return out;
}

RouterOutput DeviceRouter::progressReported(std::string_view driverDeviceId, const bitoscope::ipc::OpenProgress& progress) {
  RouterOutput out;
  const auto split = splitDriverDeviceId(driverDeviceId);
  if (!split) {
    return out;
  }
  const Key key{split->first, split->second};
  Device& device = devices_[key];
  if (!device.asked) {
    return out;
  }
  device.asked->progress = progress;
  device.asked->driverWaitsForDevice =
      device.asked->driverWaitsForDevice || progress.code != bitoscope::ipc::OpenProgressCode::other;
  out.log.push_back(std::format("{}/{} opening: {}", key.first, key.second, progressWords(progress)));
  return out;
}

const bitoscope::ipc::OpenProgress* DeviceRouter::openingProgress(std::string_view driver,
                                                                  std::string_view deviceId) const {
  const Device* const device = known(driver, deviceId);
  return device == nullptr || !device->asked || !device->asked->progress ? nullptr : &*device->asked->progress;
}

const bitoscope::ipc::OpenProgress* DeviceRouter::openingProgressFor(const gs::DeviceIdentity& identity) const {
  if (const bitoscope::ipc::OpenProgress* exact = openingProgress(identity.driver, identity.id)) {
    return exact;
  }
  const std::vector<gs::DeviceIdentity> now = present();
  const auto found = gs::findReplugged(identity, now);
  return found ? openingProgress(now[*found].driver, now[*found].id) : nullptr;
}

bool DeviceRouter::pickable(std::string_view driver, const bitoscope::ipc::DeviceInfo& listed) const {
  return listed.unavailable == bitoscope::ipc::UnavailableReason::none ||
         heldHere(driver, listed.id);
}

std::vector<DeviceRouter::FacetDevice> DeviceRouter::devicesOffering(std::string_view facetName) const {
  std::vector<FacetDevice> out;
  for (const DriverEntry& entry : catalog_.drivers()) {
    for (const bitoscope::ipc::DeviceInfo& listed : entry.devices) {
      const bitoscope::ipc::DeviceInfo* info = &listed;
      if (listed.unavailable != bitoscope::ipc::UnavailableReason::none) {
        if (!heldHere(entry.name, listed.id)) {
          continue;
        }
        if (const bitoscope::host::OpenedDevice* here = opened(entry.name, listed.id)) {
          info = &here->device;
        }
      }
      const bool offers = std::ranges::any_of(info->facets, [&](const bitoscope::ipc::FacetInfo& facet) { return facet.name == facetName; });
      if (offers) {
        out.push_back(FacetDevice{entry.name, listed.id, info->name.empty() ? listed.name : info->name});
      }
    }
  }
  return out;
}

std::vector<bitoscope::gui_wizard::WizardDriver> DeviceRouter::wizardDrivers() const {
  std::vector<bitoscope::gui_wizard::WizardDriver> out = catalog_.wizardDrivers();
  const std::vector<DriverEntry>& drivers = catalog_.drivers();
  for (std::size_t i = 0; i < out.size() && i < drivers.size(); ++i) {
    std::erase_if(out[i].unavailable,
                  [&](const std::string& id) { return heldHere(drivers[i].name, id); });
  }
  return out;
}

const bitoscope::host::OpenedDevice* DeviceRouter::opened(std::string_view driver, std::string_view deviceId) const {
  const Device* const device = known(driver, deviceId);
  return device == nullptr || !device->lastOpened ? nullptr : &*device->lastOpened;
}

const bitoscope::host::OpenedDevice* DeviceRouter::openedNow(std::string_view driver, std::string_view deviceId) const {
  return isOpen(driver, deviceId) ? opened(driver, deviceId) : nullptr;
}

const bitoscope::host::OpenedDevice* DeviceRouter::openedFor(const gs::DeviceIdentity& identity) const {
  if (!identity.serialNumber.empty()) {
    const bitoscope::host::OpenedDevice* lost = nullptr;
    for (const auto& [key, device] : devices_) {
      if (key.first != identity.driver || !device.lastOpened ||
          device.lastOpened->device.serialNumber != identity.serialNumber) {
        continue;
      }
      if (device.isOpen()) {
        return &*device.lastOpened;
      }
      if (lost == nullptr || key.second == identity.id) {
        lost = &*device.lastOpened;
      }
    }
    if (lost != nullptr) {
      return lost;
    }
  }
  return opened(identity.driver, identity.id);
}

const bitoscope::ipc::DeviceInfo* DeviceRouter::openedDevice(std::string_view driver, std::string_view deviceId) const {
  const bitoscope::host::OpenedDevice* found = opened(driver, deviceId);
  return found == nullptr ? nullptr : &found->device;
}

const bitoscope::ipc::DeviceInfo* DeviceRouter::openedDeviceFor(const gs::DeviceIdentity& identity) const {
  const bitoscope::host::OpenedDevice* found = openedFor(identity);
  return found == nullptr ? nullptr : &found->device;
}

bool DeviceRouter::isOpen(std::string_view driver, std::string_view deviceId) const {
  const Device* const device = known(driver, deviceId);
  return device != nullptr && device->isOpen();
}

}
