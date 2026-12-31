/*
 * SPDX-License-Identifier: MIT
 */

#include "property_rows.h"

#include <imgui.h>

#include "widgets.h"

namespace bitoscope::gui {

namespace {

float propertyControlWidthMin() { return ImGui::GetFontSize() * 6.0f; }

}

gui_format::PropertyTreeColumns propertyColumnsFor(const std::vector<std::string>& labels) {
  std::vector<float> widths;
  widths.reserve(labels.size());
  for (const std::string& label : labels) {
    widths.push_back(ImGui::CalcTextSize(label.c_str()).x);
  }
  return gui_format::propertyTreeColumns(widths, ImGui::GetStyle().ItemSpacing.x,
                                         ImGui::GetContentRegionAvail().x, propertyControlWidthMin());
}

void propertyRowLabel(const char* label, gui_format::PropertyTreeColumns columns, const char* help) {
  const float rowStartX = ImGui::GetCursorPosX();
  ImGui::AlignTextToFramePadding();
  const bool wrapLabel = columns.labelText > 0.0f;
  if (wrapLabel) {
    ImGui::PushTextWrapPos(rowStartX + columns.labelText);
  }
  ImGui::TextUnformatted(label);
  if (wrapLabel) {
    ImGui::PopTextWrapPos();
  }
  if (help != nullptr && help[0] != '\0') {
    tooltip(help);
  }
  ImGui::SameLine(rowStartX + columns.label);
  ImGui::SetNextItemWidth(columns.control);
}

}
