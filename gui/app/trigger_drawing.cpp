/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_drawing.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

#include "window_style.h"

namespace bitoscope::gui {

using gui_trigger::StepKind;

namespace {

constexpr float kWidthEm = 2.4f;
constexpr float kHeightEm = 1.1f;

class Pen {
 public:
  Pen(ImDrawList* draw, ImVec2 at, bool upsideDown) : draw_(draw), at_(at), upsideDown_(upsideDown) {}

  void box(float left, float right, ImU32 color) const {
    line({{left, 0.15f}, {right, 0.15f}, {right, 0.85f}, {left, 0.85f}, {left, 0.15f}}, color);
  }

  void line(std::initializer_list<ImVec2> points, ImU32 color) const {
    std::vector<ImVec2> path;
    for (const ImVec2& point : points) path.push_back(placed(point));
    draw_->AddPolyline(path.data(), static_cast<int>(path.size()), color, thickness_, ImDrawFlags_None);
  }

 private:
  ImVec2 placed(ImVec2 point) const {
    const float y = upsideDown_ ? 1.0f - point.y : point.y;
    return ImVec2(std::floor(at_.x + point.x * size_.x) + 0.5f, std::floor(at_.y + y * size_.y) + 0.5f);
  }

  ImDrawList* draw_;
  ImVec2 at_;
  ImVec2 size_ = stepDrawingSize();
  float thickness_ = (std::max)(1.0f, 1.5f * ImGui::GetFontSize() / kFontSizeBase);
  bool upsideDown_;
};

}

ImVec2 stepDrawingSize() {
  const float em = ImGui::GetFontSize();
  return ImVec2(std::round(em * kWidthEm), std::round(em * kHeightEm));
}

void drawStepKind(ImDrawList* draw, ImVec2 at, StepKind kind, bool upsideDown, const StepDrawingColors& colors) {
  const Pen pen(draw, at, upsideDown);
  const ImU32 line = colors.line;
  const ImU32 accent = colors.accent;
  switch (kind) {
    case StepKind::Edge:
      pen.line({{0, 1}, {0.5f, 1}, {0.5f, 0}, {1, 0}}, line);
      break;
    case StepKind::Pulse:
      pen.line({{0, 1}, {0.35f, 1}, {0.35f, 0}, {0.65f, 0}, {0.65f, 1}, {1, 1}}, line);
      break;
    case StepKind::Interval:
      pen.line({{0, 0.7f}, {0.15f, 0.7f}, {0.15f, 0}, {0.3f, 0}, {0.3f, 0.7f}, {0.7f, 0.7f}, {0.7f, 0}, {0.85f, 0},
                {0.85f, 0.7f}, {1, 0.7f}}, line);
      pen.line({{0.15f, 1}, {0.7f, 1}}, accent);
      break;
    case StepKind::Quiet:
      pen.line({{0, 0.7f}, {0.08f, 0.7f}, {0.08f, 0}, {0.18f, 0}, {0.18f, 0.7f}, {0.28f, 0.7f}, {0.28f, 0},
                {0.38f, 0}, {0.38f, 0.7f}, {1, 0.7f}}, line);
      pen.line({{0.38f, 1}, {1, 1}}, accent);
      break;
    case StepKind::Pattern:
      pen.line({{0, 0}, {0.3f, 0}, {0.3f, 0.35f}, {0.7f, 0.35f}, {0.7f, 0}, {1, 0}}, line);
      pen.line({{0, 1}, {0.3f, 1}, {0.3f, 0.65f}, {0.7f, 0.65f}, {0.7f, 1}, {1, 1}}, line);
      break;
    case StepKind::EdgeCount:
      pen.line({{0, 1}, {0.1f, 1}, {0.1f, 0}, {0.23f, 0}, {0.23f, 1}, {0.36f, 1}, {0.36f, 0}, {0.49f, 0}, {0.49f, 1},
                {0.62f, 1}, {0.62f, 0}, {0.75f, 0}, {0.75f, 1}, {1, 1}}, line);
      pen.line({{0.62f, 1}, {0.62f, 0}}, accent);
      break;
    case StepKind::SetupHold:
      pen.line({{0, 0.4f}, {0.45f, 0.4f}, {0.45f, 0}, {1, 0}}, line);
      pen.line({{0, 1}, {0.7f, 1}, {0.7f, 0.6f}, {1, 0.6f}}, line);
      pen.line({{0.45f, 0.55f}, {0.7f, 0.55f}}, accent);
      break;
    case StepKind::Wait:
      pen.line({{0, 0.7f}, {0.2f, 0.7f}, {0.2f, 0}, {1, 0}}, line);
      pen.line({{0.2f, 1}, {0.85f, 1}}, accent);
      pen.line({{0.85f, -0.05f}, {0.85f, 1.05f}}, accent);
      break;
    case StepKind::Decoded:
      pen.box(0.0f, 0.3f, accent);
      pen.box(0.36f, 0.64f, line);
      pen.box(0.7f, 1.0f, accent);
      break;
    case StepKind::AnyOf:
      pen.line({{0, 0.35f}, {0.2f, 0.35f}, {0.2f, 0}, {0.45f, 0}}, line);
      pen.line({{0, 0.65f}, {0.2f, 0.65f}, {0.2f, 1}, {0.45f, 1}}, line);
      pen.line({{0.6f, 0.1f}, {0.78f, 0.1f}, {0.78f, 0.9f}, {0.6f, 0.9f}}, accent);
      pen.line({{0.78f, 0.5f}, {1, 0.5f}}, accent);
      break;
  }
}

}
