/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <logger.h>
#include <new_session_wizard.h>

#include <array>
#include <functional>
#include <optional>
#include <string>

#include "devices.h"
#include "platform_services.h"

namespace bitoscope::gui {

class NewSessionWindow {
 public:
  using Create = std::function<void(const std::string& driver, const ipc::DeviceInfo& device)>;
  using Tell = std::function<void(std::string title, std::string text)>;

  NewSessionWindow(PlatformServices& platform, log::Logger& logger, Devices& devices, Create create, Tell tell);

  void open();
  bool isOpen() const { return state_.has_value(); }
  bool draw(bool dark, const std::function<void()>& drawQuestions);

 private:
  struct State {
    gui_wizard::NewSessionWizard wizard;
    std::array<char, 64> address{};
    std::array<char, 16> port{};
    bool popupAbove = false;
    bool driversKnown = false;
  };

  enum class Done { No, Yes };

  void followCatalog();
  void create(const gui_wizard::NewDevice& device);
  void drawDrivers(bool dark);
  Done drawSearch(bool dark);
  Done drawDeviceList();
  void drawSerialPort();
  void drawNetwork(bool dark);
  Done drawButtons();

  PlatformServices& platform_;
  log::Logger& logger_;
  Devices& devices_;
  Create create_;
  Tell tell_;
  std::optional<State> state_;
};

}
