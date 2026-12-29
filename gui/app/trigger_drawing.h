/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <trigger_places.h>

namespace bitoscope::gui {

struct StepDrawingColors {
  ImU32 line = 0;
  ImU32 accent = 0;
};

ImVec2 stepDrawingSize();

void drawStepKind(ImDrawList* draw, ImVec2 at, gui_trigger::StepKind kind, bool upsideDown,
                  const StepDrawingColors& colors);

}
