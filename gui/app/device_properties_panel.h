/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <checked_field.h>
#include <generator_switch_off.h>
#include <logger.h>
#include <property_editor_model.h>
#include <property_tree_layout.h>
#include <session_list.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "devices.h"

namespace bitoscope::gui {

class DevicePropertiesPanel {
 public:
  struct Parts {
    Devices& devices;
    log::Logger& logger;
    std::function<bool()> dark;
    std::function<void(std::string message)> status;
  };
  using Values = std::map<std::string, std::vector<gui_properties::PropertyValue>>;

  DevicePropertiesPanel(Parts parts, gui_session::SessionId session);

  void useDevice(std::string driverDeviceId) { driverDeviceId_ = std::move(driverDeviceId); }
  bool isOf(std::string_view driverDeviceId) const { return driverDeviceId_ == driverDeviceId; }
  void takeOver(const ipc::DeviceInfo& opened);
  Values valuesToSend() const { return model_ ? model_->valuesToSend() : Values{}; }

  void refused(const std::string& facet, std::string_view what, const std::string& reason);
  void outputsStopped(const gui_properties::StopOutputs& answer, std::string_view sessionName);
  void leaveOutputsOff();

  struct Busy {
    bool capturing = false;
    bool deviceCaptures = false;
  };
  void draw(Busy busy);

 private:
  using FacetModel = gui_properties::FacetPropertiesModel;

  struct Facet {
    const std::string& name;
    FacetModel& model;
    bool capturing = false;
    bool generator = false;
  };

  struct OpenedDevice {
    gui_devices::DeviceQueue& queue;
    std::uint64_t opening = 0;
  };

  std::optional<OpenedDevice> device() const;
  void send(const std::string& facet, const std::vector<gui_properties::PropertyValue>& values);
  void stopOutputsThenSend(const std::string& facet, const std::string& label, gui_properties::StopOutputs stops,
                           std::vector<gui_properties::PropertyValue> values);
  gui_properties::GeneratorSwitchOff* switchOffOf(std::string_view facet);

  void drawSection(const char* title, const std::vector<std::string>& facets, bool capturing);
  void drawFacetSection(const Facet& facet, bool withNode);
  void drawFacet(const Facet& facet);
  void drawChildren(const Facet& facet, const std::vector<gui_properties::PropertyTreeNode>& children);
  void drawRow(const Facet& facet, const gui_properties::PropertyDisplay& property, gui_format::PropertyTreeColumns columns);
  void drawValue(const Facet& facet, const gui_properties::PropertyDisplay& property, const std::string& numberKey,
                 bool sendAtOnce);
  void drawNumber(const Facet& facet, const gui_properties::PropertyDisplay& property, const std::string& numberKey,
                  bool sendAtOnce);
  void drawSwitch(const Facet& facet, const gui_properties::PropertyDisplay& property, bool sendAtOnce);
  void drawChoice(const Facet& facet, const gui_properties::PropertyDisplay& property, bool sendAtOnce);
  void sendValueOf(const Facet& facet, const std::string& property);
  void switchOutputOff(const Facet& facet, const gui_properties::PropertyDisplay& property,
                       gui_properties::GeneratorSwitchOff& generator);
  void reset(const Facet& facet, const gui_properties::PropertyDisplay& property, const std::string& numberKey,
             bool sendAtOnce);
  void resetAll(const Facet& facet);
  void drawResetAll(const Facet& facet);
  void drawOutputsLeftUnknown() const;

  Parts parts_;
  gui_session::SessionId session_;
  std::string driverDeviceId_;
  std::optional<gui_properties::DevicePropertiesModel> model_;
  std::vector<gui_properties::GeneratorSwitchOff> switchOff_;
  std::map<std::string, gui_text_field::CheckedField> numbers_;
  std::map<std::string, std::string, std::less<>> refusals_;
};

}
