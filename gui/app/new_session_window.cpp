/*
 * SPDX-License-Identifier: MIT
 */

#include "new_session_window.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <device_status.h>
#include <driver_version.h>
#include <driver_watch_mark.h>
#include <numbers_as_text.h>

#include <cstddef>
#include <cstdint>
#include <format>
#include <utility>
#include <vector>

#include "device_texts.h"
#include "path_text.h"
#include "tr.h"
#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace {

constexpr const char* kWizardId = "new_session_wizard";
constexpr float kLabelColumnEm = 7.0f;
constexpr float kFieldWidthEm = 12.0f;

std::string driverStatus(const gui_devices::DriverEntry& entry) {
  switch (entry.state) {
  case gui_devices::ListingState::Listing:
    return tr("Looking for devices...");
  case gui_devices::ListingState::Failed:
    return trf("Could not list devices: {}", entry.problem);
  case gui_devices::ListingState::Listed:
    break;
  }
  const auto n = entry.devices.size();
  const std::string count = trfn("{} device found", "{} devices found", n, n);
  return gui_devices::driverWatchMark(entry).mark == gui_devices::WatchMark::Watched
           ? trf("{}; plug-and-play: follows devices plugged in and out", count)
           : count;
}

std::string baudRateText(std::uint32_t baudRate) { return trf("{} baud", display_text::withThousands(baudRate)); }

void fieldLabel(const char* label) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(label);
  ImGui::SameLine(ImGui::GetFontSize() * kLabelColumnEm);
}

void nextFieldWidth() { ImGui::SetNextItemWidth(ImGui::GetFontSize() * kFieldWidthEm); }

void problemBesideField(const char* text, bool dark) {
  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
}

void drawWatchMark(const gui_devices::DriverEntry& driver, bool dark) {
  const gui_devices::DriverWatchMark watch = gui_devices::driverWatchMark(driver);
  if (watch.mark != gui_devices::WatchMark::NotWatched) {
    return;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
  ImGui::TextWrapped("%s", tr("Not watched: devices plugged in or out go unnoticed"));
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    const std::string again = tr("Devices are looked for again each time this wizard opens");
    ImGui::SetTooltip("%s", watch.reason.empty()
                              ? again.c_str()
                              : std::format("{}\n{}", trf("Device watch stopped: {}", watch.reason), again).c_str());
  }
}

}

NewSessionWindow::NewSessionWindow(PlatformServices& platform, log::Logger& logger, Devices& devices, Create create,
                                   Tell tell)
    : platform_(platform), logger_(logger), devices_(devices), create_(std::move(create)), tell_(std::move(tell)) {}

void NewSessionWindow::open() {
  devices_.listUnwatched();
  std::vector<std::string> ports = platform_.serialPorts();
  logger_.logf(log::LogLevel::info, "gui", "New-session wizard opened; {} driver(s) found",
               devices_.catalog().drivers().size());
  state_.emplace(State{gui_wizard::NewSessionWizard(devices_.router().wizardDrivers(), std::move(ports)),
                       {},
                       {},
                       false,
                       devices_.catalog().driversKnown()});
}

void NewSessionWindow::create(const gui_wizard::NewDevice& device) {
  const auto& drivers = devices_.catalog().drivers();
  if (device.search != gui_wizard::DeviceSearch::DeviceList || device.driver >= drivers.size()) {
    return;
  }
  const std::string driver = drivers[device.driver].name;
  const ipc::DeviceInfo* info = devices_.catalog().find(driver, device.deviceId);
  if (info == nullptr) {
    tell_(tr("New session"), trf("Device {} is gone: it was unplugged", device.deviceId));
    return;
  }
  create_(driver, *info);
}

void NewSessionWindow::followCatalog() {
  if (!state_->driversKnown && devices_.catalog().driversKnown()) {
    state_->wizard = gui_wizard::NewSessionWizard(devices_.router().wizardDrivers(), platform_.serialPorts());
    state_->driversKnown = true;
  }
  const std::vector<gui_wizard::WizardDriver> now = devices_.router().wizardDrivers();
  for (std::size_t i = 0; i < now.size(); ++i) {
    if (state_->wizard.devices(i) != now[i].devices || state_->wizard.unavailable(i) != now[i].unavailable) {
      state_->wizard.setDevices(i, now[i].devices, now[i].unavailable);
    }
  }
}

bool NewSessionWindow::draw(bool dark, const std::function<void()>& drawQuestions) {
  if (!state_) {
    return false;
  }
  const std::string title = withId(tr("New session"), kWizardId);
  if (!ImGui::IsPopupOpen(title.c_str())) {
    ImGui::OpenPopup(title.c_str());
  }
  const float em = ImGui::GetFontSize();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(em * 36.0f, em * 24.0f), ImGuiCond_Appearing);
  const ImGuiWindowFlags flags =
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  if (!ImGui::BeginPopupModal(title.c_str(), nullptr, flags)) {
    return true;
  }
  followCatalog();
  const bool onDriverPage = state_->wizard.page() == gui_wizard::WizardPage::Driver;
  if (onDriverPage) {
    ImGui::TextUnformatted(tr("Step 1 of 2: Choose driver"));
  } else {
    const auto& drivers = devices_.catalog().drivers();
    const std::size_t driver = state_->wizard.driver().value_or(0);
    ImGui::TextUnformatted(
      trf("Step 2 of 2: Choose device - {}", driver < drivers.size() ? drivers[driver].shownName() : "").c_str());
  }
  ImGui::Separator();

  const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
  Done done = Done::No;
  if (ImGui::BeginChild("page", ImVec2(0, -footer))) {
    if (onDriverPage) {
      drawDrivers(dark);
    } else {
      done = drawSearch(dark);
    }
  }
  ImGui::EndChild();
  ImGui::Separator();

  if (drawButtons() == Done::Yes) {
    done = Done::Yes;
  }
  drawQuestions();
  state_->popupAbove = ImGui::GetCurrentContext()->OpenPopupStack.Size > 1;
  if (done == Done::Yes) {
    ImGui::CloseCurrentPopup();
    state_.reset();
  }
  ImGui::EndPopup();
  return true;
}

void NewSessionWindow::drawDrivers(bool dark) {
  const gui_devices::DeviceCatalog& catalog = devices_.catalog();
  const auto& drivers = catalog.drivers();
  if (!catalog.driversKnown()) {
    ImGui::TextDisabled("%s", tr("Looking for drivers..."));
  } else if (drivers.empty()) {
    ImGui::TextWrapped("%s", trf("No driver found in {}. Drivers are plugins in "
                                 "drivers folder beside bitoscope_gui.",
                                 display_text::pathText(catalog.directory()))
                               .c_str());
  }
  const std::size_t offered = devices_.router().wizardDrivers().size();
  gui_wizard::NewSessionWizard& wizard = state_->wizard;
  for (std::size_t i = 0; i < drivers.size() && i < offered; ++i) {
    ImGui::PushID(static_cast<int>(i));
    if (ImGui::Selectable(drivers[i].shownName().c_str(), wizard.driver() == i, ImGuiSelectableFlags_AllowDoubleClick)) {
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        wizard.activateListItem(i);
      } else {
        wizard.selectDriver(i);
      }
    }
    ImGui::Indent();
    disabledText(driverStatus(drivers[i]));
    drawWatchMark(drivers[i], dark);
    ImGui::Unindent();
    ImGui::Spacing();
    ImGui::PopID();
  }
}

NewSessionWindow::Done NewSessionWindow::drawSearch(bool dark) {
  switch (*state_->wizard.search()) {
  case gui_wizard::DeviceSearch::DeviceList:
    return drawDeviceList();
  case gui_wizard::DeviceSearch::SerialPort:
    drawSerialPort();
    break;
  case gui_wizard::DeviceSearch::Network:
    drawNetwork(dark);
    break;
  case gui_wizard::DeviceSearch::SingleDevice:
    ImGui::TextWrapped("%s", tr("This driver has one virtual device. Nothing to set up: "
                                "Create makes session."));
    ImGui::BulletText("%s", tr("Demo device"));
    break;
  }
  return Done::No;
}

NewSessionWindow::Done NewSessionWindow::drawDeviceList() {
  gui_wizard::NewSessionWizard& wizard = state_->wizard;
  const auto& drivers = devices_.catalog().drivers();
  const std::size_t index = wizard.driver().value_or(0);
  if (index >= drivers.size()) {
    return Done::No;
  }
  Done done = Done::No;
  const gui_devices::DriverEntry& entry = drivers[index];
  for (std::size_t i = 0; i < entry.devices.size(); ++i) {
    ImGui::PushID(static_cast<int>(i));
    const gui_devices::PickerRow row = gui_devices::pickerRow(devices_.router(), entry.name, entry.devices[i]);
    std::string rowText = row.genericName ? trf("{} (generic name)", row.label) : row.label;
    if (!row.selectable) {
      const std::string why = reasonText(row.reason);
      rowText = why.empty() ? rowText : trf("{} - {}", rowText, why);
    }
    const bool clicked =
      ImGui::Selectable(rowText.c_str(), wizard.listedDevice() == i,
                        ImGuiSelectableFlags_AllowDoubleClick | (row.selectable ? 0 : ImGuiSelectableFlags_Disabled));
    const std::string versionLine =
      driverVersionLine(entry.shownName(), gui_devices::pickerDriverVersion(devices_.router(), entry.name, entry.devices[i]));
    if (row.selectable) {
      tooltip(versionLine.c_str());
    } else {
      const std::string why = reasonWithDetail(row.reason, row.detail);
      tooltip((why.empty() ? versionLine : std::format("{}\n{}", why, versionLine)).c_str());
    }
    if (clicked && !ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      wizard.selectListedDevice(i);
    } else if (clicked) {
      if (const auto device = wizard.activateListItem(i)) {
        create(*device);
        done = Done::Yes;
      }
    }
    ImGui::PopID();
  }
  ImGui::Spacing();
  if (entry.devices.empty()) {
    ImGui::TextDisabled("%s", driverStatus(entry).c_str());
  }
  return done;
}

void NewSessionWindow::drawSerialPort() {
  gui_wizard::NewSessionWizard& wizard = state_->wizard;
  const std::vector<std::string>& ports = wizard.serialPorts();
  fieldLabel(tr("Serial port"));
  if (ports.empty()) {
    ImGui::TextDisabled("%s", tr("No serial port was found on this computer."));
  } else {
    const char* preview = wizard.serialPort() ? ports[*wizard.serialPort()].c_str() : tr("Choose port");
    nextFieldWidth();
    if (ImGui::BeginCombo("##port", preview)) {
      for (std::size_t i = 0; i < ports.size(); ++i) {
        if (ImGui::Selectable(ports[i].c_str(), wizard.serialPort() == i)) {
          wizard.selectSerialPort(i);
        }
      }
      ImGui::EndCombo();
    }
  }
  fieldLabel(tr("Baud rate"));
  nextFieldWidth();
  if (ImGui::BeginCombo("##baud", baudRateText(wizard.baudRate()).c_str())) {
    for (const std::uint32_t rate : gui_wizard::kBaudRates) {
      if (ImGui::Selectable(baudRateText(rate).c_str(), wizard.baudRate() == rate)) {
        wizard.selectBaudRate(rate);
      }
    }
    ImGui::EndCombo();
  }
}

void NewSessionWindow::drawNetwork(bool dark) {
  gui_wizard::NewSessionWizard& wizard = state_->wizard;
  fieldLabel(tr("IP address"));
  nextFieldWidth();
  if (ImGui::InputTextWithHint("##address", "192.168.1.20", state_->address.data(), state_->address.size())) {
    wizard.setAddressText(state_->address.data());
  }
  if (wizard.addressProblem() == gui_wizard::AddressProblem::Invalid) {
    problemBesideField(tr("Not IPv4 address"), dark);
  }
  fieldLabel(tr("Port"));
  nextFieldWidth();
  if (ImGui::InputTextWithHint("##port", "5555", state_->port.data(), state_->port.size())) {
    wizard.setPortText(state_->port.data());
  }
  if (const auto problem = wizard.portProblem(); problem && *problem != gui_wizard::PortProblem::Empty) {
    problemBesideField(*problem == gui_wizard::PortProblem::OutOfRange ? tr("Port is 1 to 65535")
                                                                       : tr("Digits only, without leading zero"),
                       dark);
  }
}

NewSessionWindow::Done NewSessionWindow::drawButtons() {
  gui_wizard::NewSessionWizard& wizard = state_->wizard;
  const char* const back = tr("< Back");
  const char* const next = tr("Next >");
  const char* const create = tr("Create");
  const char* const cancel = tr("Cancel");
  alignButtonsRight({back, next, create, cancel});
  if (buttonIf(wizard.canGoBack(), back)) {
    wizard.back();
  }
  ImGui::SameLine();
  const bool advance = buttonIf(wizard.canGoNext(), next);
  ImGui::SameLine();
  Done done = Done::No;
  if (buttonIf(wizard.canCreate(), create)) {
    if (const auto device = wizard.create()) {
      this->create(*device);
      done = Done::Yes;
    }
  }
  ImGui::SameLine();
  const bool escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !state_->popupAbove && !ImGui::IsAnyItemActive() &&
                      ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
  if (ImGui::Button(cancel) || escape) {
    logger_.log(log::LogLevel::info, "gui", "New-session wizard cancelled");
    done = Done::Yes;
  }
  if (advance) {
    wizard.next();
  }
  return done;
}

}
