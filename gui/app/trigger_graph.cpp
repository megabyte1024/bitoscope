/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_graph.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>

#include "drawn_parts.h"
#include "tr.h"
#include "trigger_diagram.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gt = gui_trigger;

namespace {

constexpr float kTooltipEm = 26.0f;
constexpr float kHeadEm = 0.55f;
constexpr float kDashEm = 0.45f;
constexpr const char* kAddList = "graph_add_step";

float em() { return ImGui::GetFontSize(); }

void showTip(const std::string& text) {
  if (text.empty() || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(em() * kTooltipEm);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

class GraphPane {
 public:
  GraphPane(TriggerDiagramContext& context, bool& graphShown, TriggerGraphState& state)
      : context_(context), graphShown_(graphShown), state_(state) {}

  void draw() {
    refresh();
    title();
    state_.tip.clear();
    if (state_.graph.steps.empty()) {
      empty();
      return;
    }
    canvas();
  }

 private:
  void refresh() {
    const auto& source = state_.source;
    const std::string& language = currentTranslator().language();
    if (source && source->row == context_.trigger.row && source->language == language &&
        source->words == context_.wordsVersion) {
      return;
    }
    state_.graph = gt::graphOf(context_.trigger.row, currentTranslator(), context_.vocabularies);
    state_.source = TriggerGraphState::Source{context_.trigger.row, language, context_.wordsVersion};
    state_.frame.reset();
  }

  void title() {
    const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
    const std::string waiting = gt::graphWaitingText(context_.waitsAt, currentTranslator());
    const ImGuiStyle& style = ImGui::GetStyle();
    const float dot = em() * 1.3f;
    const float waitingWidth = waiting.empty() ? 0.0f : ImGui::CalcTextSize(waiting.c_str()).x + dot;
    float tabs = 2 * em();
    for (const char* name : {tr("Timing"), tr("Graph")}) tabs += ImGui::CalcTextSize(name).x + 2 * style.FramePadding.x;
    const float heading = ImGui::CalcTextSize(tr("Trigger pattern")).x + style.ItemSpacing.x;
    if (ImGui::GetCursorPosX() + heading + tabs + waitingWidth <= right) {
      ImGui::AlignTextToFramePadding();
      boldText(tr("Trigger pattern"));
      ImGui::SameLine();
    }
    if (drawPatternTabs(graphShown_)) context_.tabChanged = true;
    if (waiting.empty()) return;
    ImGui::SameLine();
    const bool marked = ImGui::GetCursorPosX() + waitingWidth <= right;
    ImGui::SetCursorPosX((std::max)(ImGui::GetCursorPosX(), right - waitingWidth));
    if (marked) {
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const ImVec2 middle(at.x + em() * 0.45f, at.y + ImGui::GetFrameHeight() / 2);
      ImDrawList* draw = ImGui::GetWindowDrawList();
      draw->AddCircle(middle, em() * 0.45f, ImGui::GetColorU32(ImGuiCol_Text), 0, line(1.0f));
      draw->AddCircleFilled(middle, em() * 0.22f, ImGui::GetColorU32(triggerPointColor(context_.dark)));
      ImGui::SetCursorScreenPos(ImVec2(at.x + dot, at.y));
    }
    ImGui::AlignTextToFramePadding();
    boldText(waiting);
  }

  void empty() {
    const char* none = tr("No steps yet");
    const char* add = tr("+ Add step");
    const float button = ImGui::CalcTextSize(add).x + 2 * ImGui::GetStyle().FramePadding.x;
    const float height = ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y + ImGui::GetFrameHeight();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float top = ImGui::GetCursorPosY() + (std::max)(0.0f, (room.y - height) / 2);
    ImGui::SetCursorPos(ImVec2((std::max)(0.0f, (ImGui::GetWindowWidth() - ImGui::CalcTextSize(none).x) / 2), top));
    ImGui::TextDisabled("%s", none);
    ImGui::SetCursorPosX((std::max)(0.0f, (ImGui::GetWindowWidth() - button) / 2));
    ImGui::BeginDisabled(context_.readOnly);
    if (ImGui::Button(withId(add, "graph_add").c_str())) openList(context_.view, kAddList);
    ImGui::EndDisabled();
    if (!beginList(context_.view, kAddList)) return;
    constexpr bool withAnyOf = true;
    if (const auto kind = stepKindList(std::nullopt, withAnyOf)) context_.addKind = kind;
    endList();
  }

  float pixels() const {
    const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
    return scale > 0.0f ? scale : 1.0f;
  }

  float line(float widths) const {
    return (std::max)(1.0f, std::round(widths * em() / kFontSizeBase * pixels())) / pixels();
  }

  void refreshLayout() {
    TriggerGraphState::Frame frame{em(), ImGui::GetContentRegionAvail().x, context_.counts};
    if (state_.frame == frame) return;
    gt::GraphMeasures measures;
    measures.em = frame.em;
    measures.width = frame.width;
    measures.textWidth = [](std::string_view text) {
      return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x + 1.0f;
    };
    measures.counts = frame.counts;
    measures.start = tr("start");
    measures.trigger = tr("Trigger");
    state_.layout = gt::graphLayout(state_.graph, measures);
    state_.frame = std::move(frame);
  }

  ImVec2 at(const gt::GraphPoint& point) const {
    return ImVec2(std::round(origin_.x + point.x), std::round(origin_.y + point.y));
  }

  void write(const gt::GraphText& text, ImU32 color, bool bold = false) const {
    const ImVec2 size = ImGui::CalcTextSize(text.text.c_str());
    const ImVec2 where = at({text.x - size.x / 2, text.y - size.y / 2});
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddText(where, color, text.text.c_str());
    if (bold) draw->AddText(ImVec2(where.x + 1.0f / pixels(), where.y), color, text.text.c_str());
  }

  void head(ImVec2 from, ImVec2 to, ImU32 color) const {
    const float length = std::hypot(to.x - from.x, to.y - from.y);
    if (length <= 0.0f) return;
    const ImVec2 way((to.x - from.x) / length, (to.y - from.y) / length);
    const float reach = em() * kHeadEm;
    const ImVec2 back(to.x - way.x * reach, to.y - way.y * reach);
    ImGui::GetWindowDrawList()->AddTriangleFilled(
      to, ImVec2(back.x - way.y * reach * 0.55f, back.y + way.x * reach * 0.55f),
      ImVec2(back.x + way.y * reach * 0.55f, back.y - way.x * reach * 0.55f), color);
  }

  void dashes(ImVec2 from, ImVec2 to, ImU32 color) const {
    const float length = std::hypot(to.x - from.x, to.y - from.y);
    const float dash = std::round(em() * kDashEm);
    const ImVec2 way((to.x - from.x) / length, (to.y - from.y) / length);
    for (float done = 0.0f; done < length; done += dash * 1.6f) {
      const float end = (std::min)(done + dash, length);
      ImGui::GetWindowDrawList()->AddLine(ImVec2(from.x + way.x * done, from.y + way.y * done),
                                          ImVec2(from.x + way.x * end, from.y + way.y * end), color, line(1.2f));
    }
  }

  void arrow(const std::vector<gt::GraphPoint>& path, ImU32 color, bool dashed) const {
    if (path.size() < 2) return;
    for (std::size_t i = 1; i < path.size(); ++i) {
      const ImVec2 from = at(path[i - 1]);
      ImVec2 to = at(path[i]);
      if (i + 1 == path.size()) {
        const float length = std::hypot(to.x - from.x, to.y - from.y);
        const float cut = (std::min)(em() * kHeadEm * 0.8f, length);
        if (length > 0.0f) to = ImVec2(to.x - (to.x - from.x) / length * cut, to.y - (to.y - from.y) / length * cut);
      }
      if (dashed) {
        dashes(from, to, color);
      } else {
        ImGui::GetWindowDrawList()->AddLine(from, to, color, line(1.8f));
      }
    }
    head(at(path[path.size() - 2]), at(path.back()), color);
  }

  bool pointerIn(float left, float top, float right, float bottom) const {
    return ImGui::IsWindowHovered() &&
           ImGui::IsMouseHoveringRect(at({left, top}), at({right, bottom}));
  }

  bool pointed(const std::vector<gt::GraphPoint>& path, const std::vector<gt::GraphText>& labels) const {
    const float reach = em() * 0.4f;
    for (std::size_t i = 1; i < path.size(); ++i) {
      const gt::GraphPoint& a = path[i - 1];
      const gt::GraphPoint& b = path[i];
      if (pointerIn((std::min)(a.x, b.x) - reach, (std::min)(a.y, b.y) - reach, (std::max)(a.x, b.x) + reach,
                    (std::max)(a.y, b.y) + reach)) {
        return true;
      }
    }
    return std::ranges::any_of(labels, [&](const gt::GraphText& text) {
      return pointerIn(text.x - text.width / 2, text.y - em() / 2, text.x + text.width / 2, text.y + em() / 2);
    });
  }

  void arrows() {
    const ImU32 strong = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const ImU32 limit = ImGui::GetColorU32(ImGuiCol_TextLink);
    const gt::GraphLayout& layout = state_.layout;
    for (std::size_t i = 0; i < layout.nodes.size(); ++i) {
      if (const auto& into = layout.into[i]) {
        arrow(into->path, strong, false);
        for (const gt::GraphText& label : into->labels) write(label, limit, true);
        if (pointed(into->path, into->labels)) state_.tip = state_.graph.steps[i].tip;
      }
      if (const auto& back = layout.back[i]) {
        arrow(back->path, muted, true);
        for (const gt::GraphText& label : back->labels) write(label, muted);
        if (pointed(back->path, back->labels)) state_.tip = state_.graph.steps[i].backTip;
      }
    }
    arrow(layout.last.path, strong, false);
    if (layout.start) {
      ImGui::GetWindowDrawList()->AddCircleFilled(at(*layout.start), em() * 0.3f, strong);
      write(*layout.startText, muted);
    }
  }

  void flag() const {
    const gt::GraphBox& box = state_.layout.flag;
    drawTriggerFlag(at({box.left, box.top}), at({box.left, box.bottom}).y, tr("Trigger"), context_.dark);
  }

  void node(std::size_t index) {
    const gt::GraphNodePlace& node = state_.layout.nodes[index];
    const ImVec2 min = at({node.x - node.halfWidth, node.y - node.halfHeight});
    const ImVec2 max = at({node.x + node.halfWidth, node.y + node.halfHeight});
    ImGui::SetCursorScreenPos(min);
    const std::string id = std::format("node{}", index);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    if (ImGui::InvisibleButton(id.c_str(), ImVec2(max.x - min.x, max.y - min.y), ImGuiButtonFlags_EnableNav)) {
      context_.view.marks.show(index);
    }
    ImGui::PopStyleColor();
    const bool over = ImGui::IsItemHovered();
    const bool focused = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
    if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (over || focused) state_.tip = state_.graph.steps[index].tip;
    if (focused) focused_ = index;
    const bool waits = context_.waitsAt == index;
    const bool selected = context_.view.marks.selected() == index;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float rounding = node.round ? node.halfHeight : ImGui::GetStyle().FrameRounding * 2;
    const ImU32 fill = ImGui::GetColorU32(waits ? ImGuiCol_Header : ImGuiCol_PopupBg);
    const ImU32 outline = ImGui::GetColorU32(waits || selected ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled);
    const float thick = waits ? line(3.2f) : line(1.4f);
    const ImVec2 middle = at({node.x, node.y});
    if (selected) {
      const float grow = em() * 0.35f;
      ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
      accent.w *= 0.3f;
      const ImU32 halo = ImGui::GetColorU32(accent);
      draw->AddRectFilled(ImVec2(min.x - grow, min.y - grow), ImVec2(max.x + grow, max.y + grow), halo,
                          node.round ? rounding + grow : rounding);
    }
    if (node.round) {
      draw->AddCircleFilled(middle, node.halfHeight, fill);
      draw->AddCircle(middle, node.halfHeight - thick / 2, outline, 0, thick);
    } else {
      draw->AddRectFilled(min, max, fill, rounding);
      addEdgeCentredOutline(draw, min, max, outline, rounding, thick);
    }
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    for (std::size_t i = 0; i < node.words.size(); ++i) write(node.words[i], text, node.named && i == 0);
    const gt::GraphPoint badge = gt::graphBadge(node);
    const float radius = state_.layout.badgeRadius;
    draw->AddCircleFilled(at(badge), radius, ImGui::GetColorU32(ImGuiCol_CheckMark));
    write({std::to_string(index + 1), badge.x, badge.y, 0.0f}, ImGui::GetColorU32(ImGuiCol_WindowBg), true);
    if (focused) {
      const float grow = em() * 0.3f;
      const ImU32 ring = ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_NavCursor]);
      addEdgeCentredOutline(draw, ImVec2(min.x - grow, min.y - grow), ImVec2(max.x + grow, max.y + grow), ring,
                            node.round ? rounding + grow : rounding, line(1.6f));
    }
  }

  void counts() const {
    for (std::size_t i = 0; i < state_.layout.counts.size(); ++i) {
      const bool never = i < context_.counts.size() && context_.counts[i] == tr("never seen");
      const ImU32 color =
        never ? ImGui::GetColorU32(triggerPointColor(context_.dark)) : ImGui::GetColorU32(ImGuiCol_Text);
      write(state_.layout.counts[i], color, true);
    }
  }

  void follow(float viewWidth) {
    if (!context_.waitsAt) {
      state_.followed.reset();
      return;
    }
    if (state_.followed == context_.waitsAt) return;
    const ImRect pane = ImGui::GetCurrentWindow()->ParentWindow->Rect();
    if (ImGui::IsMouseHoveringRect(pane.Min, pane.Max, false) || ImGui::IsAnyItemActive()) return;
    const gt::GraphNodePlace& node = state_.layout.nodes[*context_.waitsAt];
    const float left = node.x - node.halfWidth - em();
    const bool last = *context_.waitsAt + 1 == state_.layout.nodes.size();
    const float right = last ? state_.layout.width : node.x + node.halfWidth + em();
    const float scrolled = ImGui::GetScrollX();
    if (left < scrolled) {
      ImGui::SetScrollX((std::max)(0.0f, left));
    } else if (right > scrolled + viewWidth) {
      ImGui::SetScrollX(right - viewWidth);
    }
    state_.followed = context_.waitsAt;
  }

  void centerNodes(float height) {
    if (state_.centeredFor == std::pair(height, state_.layout.height)) return;
    state_.centeredFor = {height, state_.layout.height};
    if (state_.layout.height > height) ImGui::SetScrollY((std::max)(0.0f, state_.layout.nodes[0].y - height / 2));
  }

  void canvas() {
    const ImGuiWindowFlags flags = ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings;
    if (!ImGui::BeginChild("graph", ImVec2(0, 0), ImGuiChildFlags_None, flags)) {
      ImGui::EndChild();
      return;
    }
    refreshLayout();
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float viewWidth = ImGui::GetContentRegionAvail().x;
    const float below = (std::max)(0.0f, (window->InnerRect.GetHeight() - state_.layout.height) / 2);
    origin_ = ImVec2(start.x, start.y + std::floor(below));
    centerNodes(window->InnerRect.GetHeight());
    arrows();
    for (std::size_t i = 0; i < state_.layout.nodes.size(); ++i) node(i);
    flag();
    counts();
    ImGui::SetCursorScreenPos(start);
    ImGui::Dummy(ImVec2(state_.layout.width, state_.layout.height));
    follow(viewWidth);
    if (focused_ && !ImGui::IsWindowHovered()) {
      const gt::GraphNodePlace& node = state_.layout.nodes[*focused_];
      ImGui::SetNextWindowPos(at({node.x, node.y + node.halfHeight + em()}));
    }
    if (!state_.tip.empty() && (ImGui::IsWindowHovered() || focused_)) showTip(state_.tip);
    ImGui::EndChild();
  }

  TriggerDiagramContext& context_;
  bool& graphShown_;
  TriggerGraphState& state_;
  ImVec2 origin_;
  std::optional<std::size_t> focused_;
};

}

bool drawPatternTabs(bool& graphShown) {
  const ImGuiStyle& style = ImGui::GetStyle();
  const char* const names[2] = {tr("Timing"), tr("Graph")};
  const char* const ids[2] = {"tab_timing", "tab_graph"};
  const ImVec2 at = ImGui::GetCursorScreenPos();
  float width = 0.0f;
  for (const char* name : names) width += ImGui::CalcTextSize(name).x + 2 * style.FramePadding.x;
  const float pad = std::round(em() * 0.15f);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(at, ImVec2(at.x + width + 2 * pad, at.y + ImGui::GetFrameHeight()),
                      ImGui::GetColorU32(ImGuiCol_FrameBg), style.FrameRounding);
  bool changed = false;
  ImGui::SetCursorScreenPos(ImVec2(at.x + pad, at.y));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, style.ItemSpacing.y));
  for (int tab = 0; tab < 2; ++tab) {
    const bool chosen = graphShown == (tab == 1);
    if (tab > 0) ImGui::SameLine();
    if (chosen) {
      ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_WindowBg));
    } else {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
    }
    if (ImGui::Button(withId(names[tab], ids[tab]).c_str()) && !chosen) {
      graphShown = tab == 1;
      changed = true;
    }
    ImGui::PopStyleColor(4);
  }
  ImGui::PopStyleVar();
  return changed;
}

void drawTriggerGraph(TriggerDiagramContext& context, bool& graphShown, TriggerGraphState& state) {
  GraphPane(context, graphShown, state).draw();
}

std::vector<std::string> triggerGraphReport(const TriggerGraphState& state, std::optional<std::size_t> waitsAt,
                                            std::optional<std::size_t> selected) {
  std::vector<std::string> made;
  const gt::GraphLayout& layout = state.layout;
  for (std::size_t i = 0; i < state.graph.steps.size() && i < layout.nodes.size(); ++i) {
    std::string text = std::format("node {}:", i + 1);
    for (const gt::GraphText& word : layout.nodes[i].words) text += std::format(" [{}]", word.text);
    if (i < layout.counts.size()) text += std::format(" {}", layout.counts[i].text);
    if (waitsAt == i) text += " waits";
    if (selected == i) text += " marked";
    made.push_back(std::move(text));
    if (layout.into[i] && !layout.into[i]->labels.empty()) {
      made.push_back(std::format("into {}: {}", i + 1, layout.into[i]->labels[0].text));
    }
    if (layout.back[i]) {
      std::string back = std::format("back {}:", i + 1);
      for (const gt::GraphText& label : layout.back[i]->labels) back += std::format(" [{}]", label.text);
      made.push_back(std::move(back));
    }
  }
  if (waitsAt) made.push_back(gt::graphWaitingText(waitsAt, currentTranslator()));
  return made;
}

}
