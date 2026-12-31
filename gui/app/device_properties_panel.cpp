/*
 * SPDX-License-Identifier: MIT
 */

#include "device_properties_panel.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <device_router.h>
#include <generator_facet.h>
#include <properties_layout.h>

#include <algorithm>
#include <format>
#include <variant>

#include "drawn_parts.h"
#include "property_rows.h"
#include "tr.h"
#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gp = gui_properties;

namespace {

void noPropertiesLine() {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextUnformatted(tr("(no properties)"));
  ImGui::PopStyleColor();
}

void addLine(std::string& text, const char* line) {
  if (!text.empty()) {
    text += "\n";
  }
  text += line;
}

}

DevicePropertiesPanel::DevicePropertiesPanel(Parts parts, gui_session::SessionId session)
    : parts_(std::move(parts)), session_(session) {}

std::optional<DevicePropertiesPanel::OpenedDevice> DevicePropertiesPanel::device() const {
  const auto key = gui_devices::splitDriverDeviceId(driverDeviceId_);
  const host::OpenedDevice* opened = key ? parts_.devices.router().opened(key->first, key->second) : nullptr;
  if (opened == nullptr || parts_.devices.worker() == nullptr) {
    return std::nullopt;
  }
  return OpenedDevice{parts_.devices.worker()->device(key->first, key->second), opened->opening};
}

void DevicePropertiesPanel::takeOver(const ipc::DeviceInfo& opened) {
  switchOff_.clear();
  gp::DevicePropertiesModel properties(opened);
  if (model_) {
    properties.keepValuesOf(*model_);
  }
  model_ = std::move(properties);
  numbers_.clear();
  refusals_.clear();
  gp::StopOutputs stops = gp::everyOutputOf(opened);
  const auto at = device();
  if (!at || stops.generators.empty()) {
    return;
  }
  stops.panel = session_;
  std::vector<std::string> facets;
  for (const gp::GeneratorSwitchOff& generator : stops.generators) {
    facets.push_back(generator.facet);
  }
  at->queue.stopOutputs(at->opening, std::move(stops));
  for (const std::string& facet : facets) {
    send(facet, model_->facet(facet)->valuesToSend());
  }
}

void DevicePropertiesPanel::send(const std::string& facet, const std::vector<gp::PropertyValue>& values) {
  refusals_.erase(facet);
  if (const auto at = device(); at && !values.empty()) {
    at->queue.change(at->opening, facet, values);
  }
}

void DevicePropertiesPanel::stopOutputsThenSend(const std::string& facet, const std::string& label, gp::StopOutputs stops,
                                                std::vector<gp::PropertyValue> values) {
  const auto at = device();
  if (!at) {
    return;
  }
  if (stops.generators.empty()) {
    send(facet, values);
    return;
  }
  stops.panel = session_;
  stops.what = label;
  stops.then = std::move(values);
  at->queue.stopOutputs(at->opening, std::move(stops));
}

void DevicePropertiesPanel::refused(const std::string& facet, std::string_view what, const std::string& reason) {
  const std::string text = trf("Could not change '{}': {}", what, reason);
  refusals_[facet] = text;
  parts_.status(text);
}

void DevicePropertiesPanel::outputsStopped(const gp::StopOutputs& answer, std::string_view sessionName) {
  if (!model_) {
    return;
  }
  if (!answer.what.empty() && !answer.allOff()) {
    refused(answer.generators.empty() ? answer.what : answer.generators.front().facet, answer.what, gp::refusalText(answer));
  }
  const bool whenDeviceWasOpened = answer.what.empty();
  for (const gp::GeneratorSwitchOff& generator : answer.generators) {
    if (!whenDeviceWasOpened) {
      break;
    }
    if (!generator.unreadable.empty()) {
      parts_.logger.logf(log::LogLevel::warning, "capture",
                         "{}: generator outputs could not be switched off, state unknown: {}", sessionName,
                         generator.unreadable);
    }
    for (const gp::OutputLeftUnknown& output : generator.leftUnknown) {
      parts_.logger.logf(log::LogLevel::warning, "capture",
                         "{}: generator output {} could not be switched off, state unknown: {}", sessionName,
                         output.output, output.reason);
    }
    if (generator.allOff()) {
      parts_.logger.logf(log::LogLevel::info, "capture", "{}: every generator output switched off ({})", sessionName,
                         generator.outputs);
    }
  }
  if (!answer.allOff()) {
    numbers_.clear();
  }
  gp::takeAnswer(answer, *model_, switchOff_);
}

void DevicePropertiesPanel::leaveOutputsOff() {
  const auto at = device();
  if (!at || !model_) {
    return;
  }
  for (const std::string& facet : model_->facetNames()) {
    if (!gp::isGeneratorFacet(facet)) {
      continue;
    }
    FacetModel* model = model_->facet(facet);
    model->resetAllToDefault();
    if (std::vector<gp::PropertyValue> off = model->valuesToSend(); !off.empty()) {
      at->queue.leaveOutputsOff(at->opening, facet, std::move(off));
    }
  }
}

gp::GeneratorSwitchOff* DevicePropertiesPanel::switchOffOf(std::string_view facet) {
  const auto found = std::ranges::find(switchOff_, facet, &gp::GeneratorSwitchOff::facet);
  return found == switchOff_.end() ? nullptr : &*found;
}

void DevicePropertiesPanel::draw(Busy busy) {
  if (!model_) {
    ImGui::SeparatorText(tr("Properties"));
    disabledText(tr("Properties of this device are not known yet"));
    return;
  }
  std::vector<std::string> properties;
  std::vector<std::string> generators;
  for (const std::string& facet : model_->facetNamesWithProperties()) {
    (gp::isGeneratorFacet(facet) ? generators : properties).push_back(facet);
  }
  if (properties.empty()) {
    ImGui::SeparatorText(tr("Properties"));
    noPropertiesLine();
  } else {
    drawSection(tr("Properties"), properties, busy.capturing);
  }
  if (!generators.empty()) {
    drawSection(tr("Generator"), generators, busy.deviceCaptures);
    drawOutputsLeftUnknown();
  }
}

void DevicePropertiesPanel::drawOutputsLeftUnknown() const {
  for (const gp::GeneratorSwitchOff& generator : switchOff_) {
    const FacetModel* model = model_->facet(generator.facet);
    if (model == nullptr || !model->anyStateUnknown()) {
      continue;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(parts_.dark()));
    if (!generator.unreadable.empty()) {
      ImGui::TextWrapped("%s", trf("Outputs could not be switched off, so their state is unknown: {}",
                                   generator.unreadable).c_str());
    }
    for (const gp::OutputLeftUnknown& output : generator.leftUnknown) {
      ImGui::TextWrapped("%s", trf("Output {} could not be switched off, so its state is unknown: {}", output.output,
                                   output.reason).c_str());
    }
    ImGui::PopStyleColor();
  }
}

void DevicePropertiesPanel::drawResetAll(const Facet& facet) {
  ImGui::BeginDisabled(facet.capturing && facet.generator);
  if (ImGui::SmallButton(tr("Reset all"))) {
    resetAll(facet);
  }
  ImGui::EndDisabled();
}

void DevicePropertiesPanel::drawSection(const char* title, const std::vector<std::string>& facets, bool capturing) {
  const bool withNodes = gp::facetNodesShown(facets.size());
  const float headingRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
  ImGui::SeparatorText(title);
  if (FacetModel* lone = withNodes ? nullptr : model_->facet(facets.front()); lone != nullptr && lone->anyChangedFromDefault()) {
    const std::string& name = facets.front();
    ImGui::SameLine(headingRight - ImGui::CalcTextSize(tr("Reset all")).x - ImGui::GetStyle().FramePadding.x * 2.0f);
    ImGui::PushID(name.c_str());
    drawResetAll({name, *lone, capturing, gp::isGeneratorFacet(name)});
    ImGui::PopID();
  }
  for (const std::string& name : facets) {
    if (FacetModel* model = model_->facet(name)) {
      drawFacetSection({name, *model, capturing, gp::isGeneratorFacet(name)}, withNodes);
    }
  }
}

void DevicePropertiesPanel::drawFacetSection(const Facet& facet, bool withNode) {
  ImGui::PushID(facet.name.c_str());
  if (facet.model.displayTree().empty()) {
    if (withNode) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(facet.name.c_str());
      ImGui::SameLine();
    }
    noPropertiesLine();
  } else if (!withNode) {
    drawFacet(facet);
  } else {
    ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
    if (ImGui::TreeNodeEx(facet.name.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
      if (facet.model.anyChangedFromDefault()) {
        ImGui::SameLine();
        drawResetAll(facet);
      }
      drawFacet(facet);
      ImGui::TreePop();
    }
  }
  ImGui::PopID();
}

void DevicePropertiesPanel::drawFacet(const Facet& facet) {
  drawChildren(facet, facet.model.displayTree());
  if (const auto why = refusals_.find(facet.name); why != refusals_.end()) {
    fieldRefusal(why->second, parts_.dark());
  }
}

void DevicePropertiesPanel::drawChildren(const Facet& facet, const std::vector<gp::PropertyTreeNode>& children) {
  std::vector<std::string> labels;
  for (const gp::PropertyTreeNode& child : children) {
    if (const auto* property = std::get_if<gp::PropertyDisplay>(&child.node)) {
      labels.push_back(property->label);
    }
  }
  const gui_format::PropertyTreeColumns columns = propertyColumnsFor(labels);
  for (const gp::PropertyTreeNode& child : children) {
    if (const auto* group = std::get_if<gp::PropertyGroupDisplay>(&child.node)) {
      ImGui::PushID(group->name.c_str());
      ImGui::SetNextItemOpen(true, ImGuiCond_FirstUseEver);
      if (ImGui::TreeNodeEx(group->name.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
        drawChildren(facet, group->children);
        ImGui::TreePop();
      }
      ImGui::PopID();
      continue;
    }
    const auto& property = std::get<gp::PropertyDisplay>(child.node);
    ImGui::PushID(property.id.empty() ? "(unknown)" : property.id.c_str());
    drawRow(facet, property, columns);
    ImGui::PopID();
  }
}

void DevicePropertiesPanel::drawRow(const Facet& facet, const gp::PropertyDisplay& property,
                                    gui_format::PropertyTreeColumns columns) {
  const bool lockedByCapture = facet.capturing && !property.changeableDuringCapture && !property.id.empty();
  const bool sendAtOnce = facet.generator || (facet.capturing && property.changeableDuringCapture);
  std::string help = property.help;
  if (lockedByCapture) {
    addLine(help, tr("Fixed while device captures"));
  }
  if (facet.model.isStateUnknown(property.id)) {
    addLine(help, tr("State unknown: switching off failed when device was opened. Click switches it off."));
  }
  propertyRowLabel(property.label.c_str(), columns, help.empty() ? nullptr : help.c_str());
  if (property.id.empty()) {
    ImGui::BeginDisabled();
    ImGui::TextUnformatted("-");
    ImGui::EndDisabled();
    return;
  }

  const std::string numberKey = std::format("{}/{}", facet.name, property.id);
  ImGui::BeginDisabled(lockedByCapture);
  drawValue(facet, property, numberKey, sendAtOnce);
  ImGui::EndDisabled();
  const bool isNumber = property.kind == gp::PropertyKind::Integer || property.kind == gp::PropertyKind::Decimal;
  fieldRefusal(isNumber ? numbers_[numberKey].refusal() : facet.model.errorFor(property.id).value_or(std::string()),
               parts_.dark());

  if (property.kind == gp::PropertyKind::Unknown || !facet.model.isChangedFromDefault(property.id)) {
    return;
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(lockedByCapture);
  const bool resetClicked = ImGui::SmallButton(tr("Reset"));
  ImGui::EndDisabled();
  if (resetClicked) {
    reset(facet, property, numberKey, sendAtOnce);
  }
}

void DevicePropertiesPanel::drawValue(const Facet& facet, const gp::PropertyDisplay& property, const std::string& numberKey,
                                      bool sendAtOnce) {
  switch (property.kind) {
  case gp::PropertyKind::Integer:
  case gp::PropertyKind::Decimal:
    return drawNumber(facet, property, numberKey, sendAtOnce);
  case gp::PropertyKind::Boolean:
    return drawSwitch(facet, property, sendAtOnce);
  case gp::PropertyKind::Enumeration:
    return drawChoice(facet, property, sendAtOnce);
  case gp::PropertyKind::Unknown:
    ImGui::TextUnformatted(tr("(unsupported type)"));
    break;
  }
}

void DevicePropertiesPanel::sendValueOf(const Facet& facet, const std::string& property) {
  if (const gp::PropertyValue* value = facet.model.valueOf(property)) {
    send(facet.name, {*value});
  }
}

void DevicePropertiesPanel::drawNumber(const Facet& facet, const gp::PropertyDisplay& property, const std::string& numberKey,
                                       bool sendAtOnce) {
  const auto take = [&](std::string_view typed) {
    return facet.model.setText(property.id, typed, facet.capturing).transform([&] {
      if (sendAtOnce) {
        sendValueOf(facet, property.id);
      }
    });
  };
  numbers_[numberKey].draw("##val", facet.model.textOf(property.id), errorTextColor(parts_.dark()), take,
                           ImGuiInputTextFlags_None);
}

void DevicePropertiesPanel::drawSwitch(const Facet& facet, const gp::PropertyDisplay& property, bool sendAtOnce) {
  const bool stateUnknown = facet.model.isStateUnknown(property.id);
  const gp::PropertyValue* value = facet.model.valueOf(property.id);
  const bool* on = value != nullptr ? std::get_if<bool>(&value->value) : nullptr;
  bool checked = stateUnknown || (on != nullptr && *on);
  ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, stateUnknown);
  const bool clicked = ImGui::Checkbox("##val", &checked);
  ImGui::PopItemFlag();
  if (!clicked) {
    return;
  }
  if (gp::GeneratorSwitchOff* generator = switchOffOf(facet.name); generator != nullptr && !checked) {
    switchOutputOff(facet, property, *generator);
  } else if (facet.model.setBoolean(property.id, checked, facet.capturing).has_value() && sendAtOnce) {
    sendValueOf(facet, property.id);
  }
}

void DevicePropertiesPanel::switchOutputOff(const Facet& facet, const gp::PropertyDisplay& property,
                                            gp::GeneratorSwitchOff& generator) {
  auto stops = gp::switchOutputOff(generator, facet.model, property.id, facet.capturing);
  if (!stops) {
    refused(facet.name, property.label, stops.error());
  } else if (const gp::PropertyValue* sent = facet.model.valueOf(property.id)) {
    stopOutputsThenSend(facet.name, property.label, std::move(*stops), {*sent});
  }
}

void DevicePropertiesPanel::drawChoice(const Facet& facet, const gp::PropertyDisplay& property, bool sendAtOnce) {
  std::vector<std::string> texts;
  texts.reserve(property.choices.size());
  for (const gp::EnumerationChoice& choice : property.choices) {
    texts.push_back(choice.text);
  }
  const gp::PropertyValue* value = facet.model.valueOf(property.id);
  const auto* chosen = value != nullptr ? std::get_if<ipc::props::EnumIndex>(&value->value) : nullptr;
  int index = chosen != nullptr ? static_cast<int>(chosen->index) : 0;
  if (!comboOf("##val", index, texts)) {
    return;
  }
  if (facet.model.setChoice(property.id, static_cast<std::uint32_t>(index), facet.capturing).has_value() && sendAtOnce) {
    sendValueOf(facet, property.id);
  }
}

void DevicePropertiesPanel::reset(const Facet& facet, const gp::PropertyDisplay& property, const std::string& numberKey,
                                  bool sendAtOnce) {
  gp::StopOutputs stops;
  if (gp::GeneratorSwitchOff* generator = switchOffOf(facet.name)) {
    auto byGenerator = gp::resetOutput(*generator, facet.model, property.id, facet.capturing);
    if (!byGenerator) {
      refused(facet.name, property.label, byGenerator.error());
      return;
    }
    stops = std::move(*byGenerator);
  } else {
    facet.model.resetToDefault(property.id);
  }
  numbers_.erase(numberKey);
  if (const gp::PropertyValue* value = facet.model.valueOf(property.id); value != nullptr && sendAtOnce) {
    stopOutputsThenSend(facet.name, property.label, std::move(stops), {*value});
  }
}

void DevicePropertiesPanel::resetAll(const Facet& facet) {
  gp::StopOutputs stops;
  if (gp::GeneratorSwitchOff* generator = switchOffOf(facet.name)) {
    auto byGenerator = gp::resetGenerator(*generator, facet.model, facet.capturing);
    if (!byGenerator) {
      refused(facet.name, facet.name, byGenerator.error());
      return;
    }
    stops = std::move(*byGenerator);
  } else {
    facet.model.resetAllToDefault();
  }
  numbers_.clear();
  if (facet.generator) {
    stopOutputsThenSend(facet.name, facet.name, std::move(stops), facet.model.valuesToSend());
  }
}

}
