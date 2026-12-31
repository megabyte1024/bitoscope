/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cfloat>
#include <cstdio>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include <capture_span.h>
#include <channel_names.h>
#include <default_channel_colors.h>
#include <channel_selection.h>
#include <decoder_labels.h>
#include <derivation_context.h>
#include <simple_trigger.h>
#include <trigger_edit.h>
#include <trigger_sentence.h>
#include <trigger_use.h>

#include "drawn_parts.h"
#include "tr.h"
#include "trigger_card.h"
#include "waveform_shapes.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gt = gui_trigger;

namespace {

constexpr float kBeforeTriggerAlpha = 0.6f;

void refreshTexts(const trigger_file::TriggerFile& trigger, TriggerViewState& state, const gt::Capturing& capturing) {
  const bool textThatGrowsWouldLoseClick = ImGui::IsAnyMouseDown() || ImGui::IsMouseReleased(ImGuiMouseButton_Left);
  if (textThatGrowsWouldLoseClick && state.texts.problems().size() == trigger.row.steps.size()) return;
  state.texts.follow(trigger.row, capturing, state.words.version(), currentTranslator());
}

std::vector<std::uint32_t> capturedChannels(std::span<const TriggerLane> lanes) {
  std::vector<std::uint32_t> captured;
  for (const TriggerLane& lane : lanes) {
    if (lane.captured) captured.push_back(lane.channel);
  }
  return captured;
}

}

std::vector<std::string> GuiApp::givenLaneNames(const SessionUi& ui) {
  std::vector<std::string> names;
  for (std::uint32_t channel = 0; channel <= trigger_row::kMostDeviceChannel; ++channel) {
    names.push_back(gui_capture::shownChannelName(ui.channelUserNames, ui.channelNames, channel));
  }
  return names;
}

std::vector<std::string> GuiApp::triggerLaneNames(const SessionUi& ui) {
  std::vector<std::string> names;
  for (const TriggerLane& lane : triggerLanes(ui)) names.push_back(lane.name);
  return names;
}

void GuiApp::followTrigger(SessionUi& ui) {
  ui.edited.history.follow(ui.edited.trigger, ui.edited.home, ui.edited.view.marks.selected());
}

std::vector<gt::SessionDecoder> GuiApp::sessionDecoders(const SessionUi& ui) const {
  const std::vector<std::string> lanes = triggerLaneNames(ui);
  std::vector<gt::SessionDecoder> decoders;
  for (std::size_t i = 0; i < ui.decoders.size(); ++i) {
    const gui_decode::DecoderConfig& config = ui.decoders[i];
    gt::SessionDecoder decoder;
    decoder.id = config.id();
    decoder.decoder = config.decoderName();
    decoder.shown = gui_decode::decoderBarName(ui.decoders, i, decoderRegistry());
    if (const auto made = decoderRegistry().create(config.decoderName())) {
      for (const decode::ChannelSpec& spec : (*made)->channels()) {
        const auto bound = config.channelBinding(spec.name);
        if (bound && *bound < lanes.size()) decoder.channels.push_back({spec.name, *bound, lanes[*bound]});
      }
      const std::vector<std::string> derivedOnly = gui_decode::derivedRowEnableOptions(**made);
      for (const decode::OptionSpec& spec : (*made)->options()) {
        if (!std::ranges::contains(derivedOnly, spec.name)) {
          decoder.options[spec.name] = config.optionValue(spec.name, spec);
        }
      }
    }
    for (const auto& [input, binding] : config.inputBindings()) {
      const std::size_t dot = binding.find('.');
      if (dot != std::string::npos) decoder.reads[input] = {binding.substr(0, dot), binding.substr(dot + 1)};
    }
    gt::describe(decoder, decoderRegistry());
    decoders.push_back(std::move(decoder));
  }
  return decoders;
}

void GuiApp::takeAwaitedDecoder(SessionUi& ui, std::span<const gt::SessionDecoder> decoders) {
  const auto& awaited = ui.edited.view.awaitedDecoder;
  if (!awaited) return;
  const auto added = std::ranges::find_if(decoders, [&](const gt::SessionDecoder& decoder) {
    return !std::ranges::contains(awaited->known, decoder.id);
  });
  if (added == decoders.end()) return;
  followTrigger(ui);
  gt::takeDecoder(ui.edited.trigger, awaited->place, decoders, static_cast<std::size_t>(added - decoders.begin()),
                  ui.edited.view.decoderLinks);
  ui.edited.view.itemsToType = awaited->place;
  ui.edited.view.awaitedDecoder.reset();
}

gt::KnownDecoders GuiApp::knownDecoders() const { return {decoderRegistry(), decoders_->complete, decodersArrived_}; }

std::vector<gt::SessionDecoder> GuiApp::followTriggerAndLanes(SessionUi& ui) {
  std::vector<gt::SessionDecoder> decoders = sessionDecoders(ui);
  takeAwaitedDecoder(ui, decoders);
  followTrigger(ui);
  const bool changed = ui.edited.view.follower.follow(ui.edited.trigger, ui.edited.home, ui.edited.view.decoderLinks, decoders,
                                                      triggerLaneNames(ui));
  ui.edited.view.words.follow(ui.edited.trigger.row, knownDecoders(), currentTranslator());
  if (changed) ui.edited.history.settle(ui.edited.trigger, ui.edited.home, ui.edited.view.marks.selected());
  return decoders;
}

void GuiApp::stepTriggerHistory(SessionUi& ui, bool forward) {
  followTrigger(ui);
  auto there = forward ? ui.edited.history.redo() : ui.edited.history.undo();
  if (!there) return;
  ui.edited.trigger = std::move(there->trigger);
  ui.edited.home = std::move(there->home);
  ui.edited.view.marks.restored(there->selected);
  forgetTriggerFields(ui.edited.view);
  savePreferencesNow();
}

bool GuiApp::startRefusedByTrigger(gui_session::SessionId id, SessionUi& ui) {
  followTriggerAndLanes(ui);
  const std::vector<std::uint32_t> captured = capturedChannels(triggerLanes(ui));
  const gt::RowWords& words = ui.edited.view.words.words();
  const auto problem =
    gt::triggerProblem(ui.edited.trigger.row, {captured, ui.settings->sampleRateMilliHz, &words});
  if (!problem) return false;
  cannotStart(id, ui, problem->step ? trf("Step {0}: {1}", *problem->step + 1, problem->text) : problem->text);
  showTriggerView(ui);
  if (problem->step) ui.edited.view.marks.show(*problem->step);
  return true;
}

std::vector<trigger_items::Vocabulary> GuiApp::triggerWords(const SessionUi& ui) const {
  return ui.edited.view.words.words().vocabularies;
}

std::vector<TriggerLane> GuiApp::triggerLanes(const SessionUi& ui) {
  std::vector<std::string> names = givenLaneNames(ui);
  std::vector<TriggerLane> lanes;
  for (std::uint32_t channel = 0; channel < names.size(); ++channel) {
    TriggerLane lane;
    lane.channel = channel;
    lane.name = names[channel].empty() ? std::format("D{}", channel) : std::move(names[channel]);
    lane.color = gui_capture::channelColorOrPalette(ui.channelColors, channel);
    lane.captured = ui.settings ? channel < ui.settings->channels.size() && ui.settings->channels[channel]
                                : std::ranges::find(ui.keptDeviceChannels, channel) != ui.keptDeviceChannels.end();
    lanes.push_back(std::move(lane));
  }
  return lanes;
}

std::vector<std::string> GuiApp::shownSentence(const SessionUi& ui) const {
  if (!ui.edited.trigger.row.steps.empty()) {
    gt::RowWordsCache words = ui.edited.view.words;
    return trigger_sentence::triggerSentence(ui.edited.trigger.row, currentTranslator(),
                               words.follow(ui.edited.trigger.row, knownDecoders(), currentTranslator()).vocabularies);
  }
  if (ui.keptTriggerProblem.empty()) return {};
  return {trf("Trigger kept in capture cannot be read: {}", ui.keptTriggerProblem)};
}

void GuiApp::drawTriggerSentence(const SessionUi& ui) {
  const ImGuiStyle& style = ImGui::GetStyle();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 pad(style.WindowPadding.x, std::round(style.WindowPadding.y * 0.8f));
  const float textWidth = width - 2 * pad.x;
  const float left = ImGui::GetCursorPosX() + pad.x;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->ChannelsSplit(2);
  draw->ChannelsSetCurrent(1);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, std::round(ImGui::GetFontSize() * 0.15f)));
  ImGui::BeginGroup();
  ImGui::SetCursorScreenPos(ImVec2(at.x + pad.x, at.y + pad.y));
  const bool unread = ui.edited.trigger.row.steps.empty() && !ui.keptTriggerProblem.empty();
  if (!unread) {
    ImVec4 soft = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    soft.w = 0.72f;
    ImGui::PushStyleColor(ImGuiCol_Text, soft);
    ImGui::PushTextWrapPos(left + textWidth);
    ImGui::TextUnformatted(tr("Capture starts when"));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
  }
  const std::vector<std::string> empty = unread ? shownSentence(ui) : std::vector<std::string>{tr("Start is pressed.")};
  for (const std::string& line : ui.edited.trigger.row.steps.empty() ? empty : ui.edited.view.texts.sentence()) {
    ImGui::SetCursorPosX(left);
    boldText(trigger_sentence::withUnitsKept(line), textWidth);
  }
  ImGui::EndGroup();
  ImGui::PopStyleVar();
  const float bottom = ImGui::GetItemRectMax().y + pad.y;
  draw->ChannelsSetCurrent(0);
  draw->AddRectFilled(at, ImVec2(at.x + width, bottom), ImGui::GetColorU32(ImGuiCol_Header), style.ChildRounding);
  draw->ChannelsMerge();
  ImGui::SetCursorScreenPos(ImVec2(at.x, bottom));
  ImGui::Dummy(ImVec2(width, 0));
}

void GuiApp::drawAddTriggerStep(TriggerViewContext& context) {
  const std::size_t steps = context.trigger.row.steps.size();
  const bool full = steps >= trigger_row::kMaxSteps;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextLink));
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
  ImGui::BeginDisabled(full);
  if (ImGui::Button(withId(tr("+ Add step"), "add_step").c_str(), ImVec2(-FLT_MIN, 0))) {
    openList(context.state, "add_step_kinds");
  }
  ImGui::EndDisabled();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  if (full && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", trf("Trigger has at most {} steps", trigger_row::kMaxSteps).c_str());
  }
  if (!beginList(context.state, "add_step_kinds")) return;
  constexpr bool withAnyOf = true;
  if (const auto kind = stepKindList(std::nullopt, withAnyOf)) {
    context.edits.emplace_back([kind, steps, decoders = context.decoders](trigger_file::TriggerFile& trigger,
                                                                          TriggerViewState& state) {
      if (!gt::addStep(trigger, *kind)) return false;
      readyNewStep(trigger, state, {steps}, decoders);
      state.marks.added(steps);
      return true;
    });
  }
  endList();
}

void GuiApp::drawBeforeAndAfterTrigger(gui_capture::CaptureSettings& settings, bool dark) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  boldText(tr("Before and after trigger"), ImGui::GetContentRegionAvail().x);
  ImGui::PopStyleColor();
  const ImGuiStyle& style = ImGui::GetStyle();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 max(at.x + width, at.y + ImGui::GetFrameHeight());
  const float split = at.x + std::round(width * static_cast<float>(settings.preTriggerPercent) / 100.0f);
  ImVec4 before = triggerPointColor(dark);
  before.w = kBeforeTriggerAlpha;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(at, max, ImGui::GetColorU32(ImGuiCol_Header), style.FrameRounding);
  draw->PushClipRect(at, ImVec2(split, max.y), true);
  draw->AddRectFilled(at, max, ImGui::GetColorU32(before), style.FrameRounding);
  draw->PopClipRect();
  for (const ImGuiCol color : {ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_SliderGrab,
                               ImGuiCol_SliderGrabActive}) {
    ImGui::PushStyleColor(color, ImVec4(0, 0, 0, 0));
  }
  ImGui::SetNextItemWidth(width);
  int percent = static_cast<int>(settings.preTriggerPercent);
  if (ImGui::SliderInt("##pretrigger", &percent, 0, 100, "%d %%", ImGuiSliderFlags_AlwaysClamp)) {
    settings.preTriggerPercent = static_cast<std::uint32_t>(std::clamp(percent, 0, 100));
  }
  ImGui::PopStyleColor(5);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", tr("Share of length before trigger"));
  }
  const float line = std::round(2.0f * ImGui::GetFontSize() / kFontSizeBase);
  const float lineX = std::clamp(split, at.x + line / 2, max.x - line / 2);
  draw->AddLine(ImVec2(lineX, at.y - line), ImVec2(lineX, max.y + line), ImGui::GetColorU32(ImGuiCol_Text), line);
  const auto range = gui_capture::triggerRange(settings.lengthSamples, settings.preTriggerPercent);
  if (!range) return;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(
    gt::beforeAndAfter(range->pre, range->post, settings.sampleRateMilliHz, currentTranslator()).c_str());
  ImGui::PopTextWrapPos();
}

std::optional<gui_trigger::KeepNote> GuiApp::keepNoteOf(const SessionUi& ui, const i18n::Translator& translator) {
  if (!ui.settings) return std::nullopt;
  const auto range = gui_capture::triggerRange(ui.settings->lengthSamples, ui.settings->preTriggerPercent);
  if (!range) return std::nullopt;
  return gt::keepNote(ui.edited.trigger.row, ui.settings->lengthSamples, range->pre, ui.settings->sampleRateMilliHz,
                      translator);
}

void GuiApp::drawKeepNote(SessionUi& ui) {
  const auto note = keepNoteOf(ui, currentTranslator());
  if (!note) return;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(trigger_sentence::withUnitsKept(note->text).c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  if (!note->percent) return;
  if (ImGui::Button(withId(note->button.c_str(), "keep_before").c_str())) {
    ui.settings->preTriggerPercent = *note->percent;
  }
}

void GuiApp::showTriggerView(SessionUi& ui) {
  if (ui.propertiesPanel.shownView() == gui_session::PropertiesView::Trigger) return;
  ui.propertiesPanel.click(gui_session::PropertiesView::Trigger);
}

void GuiApp::showTriggerStep(SessionUi& ui, std::size_t step) {
  showTriggerView(ui);
  ui.edited.view.marks.show(step);
}

void GuiApp::followTriggerInUse(SessionUi& ui) {
  ui.triggerUse = {};
  const trigger_row::RowSpec& row = ui.edited.trigger.row;
  if (row.steps.empty()) return;
  const gt::RowWords& words = ui.edited.view.words.follow(row, knownDecoders(), currentTranslator());
  const std::vector<std::uint32_t> captured = capturedChannels(triggerLanes(ui));
  refreshTexts(ui.edited.trigger, ui.edited.view, {captured, ui.settings ? ui.settings->sampleRateMilliHz : 0, &words});
  if (gt::matchesOf(row)) return;
  ui.triggerUse = row.decoders.empty() || ui.decoders.empty()
                    ? gt::triggerUse(row, {})
                    : gt::triggerUse(gt::withoutDefaultOptions(row, decoderRegistry()), sessionDecoders(ui));
}

void GuiApp::drawTriggerInUse(gui_session::SessionId id, SessionUi& ui, float textWidth) {
  const bool none = ui.edited.trigger.row.steps.empty();
  const std::vector<std::string> sentence =
    none ? std::vector<std::string>{tr("Start is pressed.")} : ui.edited.view.texts.sentence();
  const std::string text = none ? tr("No trigger") : gt::nameOrSentence(ui.edited.trigger.name, sentence);
  ImGui::SameLine();
  if (look_.iconTextButton("trigger_in_use", Icon::Trigger, text,
                     {.widestText = textWidth, .alwaysWidest = true, .dimmed = none})) {
    sessions_.setActive(id);
    showTriggerView(ui);
  }
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
  std::string tip = none || ui.edited.trigger.name.empty() ? std::string() : std::format("{}\n", text);
  tip += tr("Capture starts when");
  for (const std::string& line : sentence) tip += std::format("\n{}", trigger_sentence::withUnitsKept(line));
  wrappedTooltip(std::format("{}\n{}", tip, tr("Click to show Trigger view")), ImGui::GetFontSize());
}

void GuiApp::openTriggerDiagram(SessionUi& ui, bool open) {
  ui.triggerDiagram.open = open;
  ui.triggerDiagram.typing.reset();
  if (open) showTriggerView(ui);
  savePreferencesNow();
}

void GuiApp::drawTriggerDiagramPane(SessionUi& ui, ImVec2 size, float nameWidth) {
  const float em = ImGui::GetFontSize();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(em * 0.55f), std::round(em * 0.4f)));
  const bool visible = ImGui::BeginChild("triggerTiming", size, ImGuiChildFlags_AlwaysUseWindowPadding);
  ImGui::PopStyleVar();
  if (!visible) {
    ImGui::EndChild();
    return;
  }
  const std::vector<gt::SessionDecoder> decoders = followTriggerAndLanes(ui);
  if (ui.pieceTake && ui.pieceTake->isOpen()) {
    drawPieceTake(ui, nameWidth);
    ImGui::EndChild();
    return;
  }
  ui.armedCounts.keepFor(ui.edited.trigger.row);
  const std::vector<TriggerLane> lanes = triggerLanes(ui);
  TriggerDiagramContext context{ui.edited.trigger, ui.edited.view, lanes, look_.dark(), runsOrRepeats(ui), nameWidth,
                                ui.armedCounts.cardTexts(currentTranslator()), waitsAtStep(ui), std::nullopt};
  context.takeRefusal = pieceTakeRefusal(ui);
  context.vocabularies = ui.edited.view.words.words().vocabularies;
  context.wordsVersion = ui.edited.view.words.version();
  drawTriggerDiagram(context, ui.triggerDiagram);
  if (context.tabChanged) savePreferencesNow();
  if (context.addKind && gt::addStep(ui.edited.trigger, *context.addKind)) {
    readyNewStep(ui.edited.trigger, ui.edited.view, {0}, decoders);
    ui.edited.view.marks.added(0);
    forgetTriggerFields(ui.edited.view);
    savePreferencesNow();
  }
  if (context.takeAsked) ui.pieceTake->open();
  if (context.taken) {
    ui.edited.trigger = std::move(context.taken->trigger);
    forgetTriggerFields(ui.edited.view);
    savePreferencesNow();
  }
  if (!runsOrRepeats(ui) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z)) stepTriggerHistory(ui, false);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y)) stepTriggerHistory(ui, true);
  }
  ImGui::EndChild();
}

void GuiApp::drawTriggerProperties(gui_session::SessionId id, SessionUi& ui) {
  TriggerViewState& state = ui.edited.view;
  const std::vector<TriggerLane> lanes = triggerLanes(ui);
  const std::vector<gt::SessionDecoder> decoders = followTriggerAndLanes(ui);
  state.awaitedDecoder.reset();

  const std::vector<std::uint32_t> captured = capturedChannels(lanes);
  const std::uint64_t rate = ui.settings ? ui.settings->sampleRateMilliHz : 0;
  refreshTexts(ui.edited.trigger, state, {captured, rate, &state.words.words()});

  ImGui::SeparatorText(tr("Trigger"));
  ImGui::BeginDisabled(runsOrRepeats(ui));
  savedTriggers_.drawNameRow(id, ui.edited);
  ImGui::EndDisabled();
  drawTriggerSentence(ui);
  const bool diagramOpen = ui.triggerDiagram.open;
  if (diagramOpen) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
  if (ImGui::Button(withId(tr("Timing diagram and graph"), "timing").c_str(), ImVec2(-FLT_MIN, 0))) {
    openTriggerDiagram(ui, !diagramOpen);
  }
  if (diagramOpen) ImGui::PopStyleColor();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    ImGui::SetTooltip("%s", tr("Shows trigger below signals: drawing that mouse changes, and graph that shows where it waits"));
  }
  savedTriggers_.drawLines(ui.edited, lanes, runsOrRepeats(ui), look_.dark());

  ImGui::BeginDisabled(runsOrRepeats(ui));
  ui.armedCounts.keepFor(ui.edited.trigger.row);
  TriggerViewContext context{ui.edited.trigger, state, lanes, rate, look_.dark(), {}, std::nullopt,
                             ui.armedCounts.cardTexts(currentTranslator()), waitsAtStep(ui), decoders};
  state.itemsShown.clear();
  for (std::size_t step = 0; step < ui.edited.trigger.row.steps.size(); ++step) {
    if (step > 0) drawTriggerConnector(context, step);
    drawTriggerCard(context, step);
  }
  forgetHiddenTriggerFields(state);
  drawAddTriggerStep(context);
  if (ui.settings) {
    ImGui::Spacing();
    drawBeforeAndAfterTrigger(*ui.settings, look_.dark());
    drawKeepNote(ui);
  }
  ImGui::EndDisabled();
  ImGui::Spacing();
  drawMatchesBox(id, ui);

  const std::size_t steps = ui.edited.trigger.row.steps.size();
  const std::size_t step = state.marks.selected().value_or(steps);
  if (step < steps && !runsOrRepeats(ui) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::Shortcut(ImGuiKey_Delete)) {
      context.edits.emplace_back([step](auto& t, auto& s) { return removeTriggerStep(t, s, step); });
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_UpArrow) && step > 0) {
      context.edits.emplace_back([step](auto& t, auto& s) { return moveTriggerStep(t, s, step, step - 1); });
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_DownArrow) && step + 1 < steps) {
      context.edits.emplace_back([step](auto& t, auto& s) { return moveTriggerStep(t, s, step, step + 1); });
    }
  }
  bool changed = false;
  for (const TriggerEdit& edit : context.edits) {
    if (edit(ui.edited.trigger, state)) changed = true;
  }
  if (changed) savePreferencesNow();
  if (context.addDecoder) {
    state.awaitedDecoder.emplace(*context.addDecoder);
    for (const gt::SessionDecoder& decoder : decoders) state.awaitedDecoder->known.push_back(decoder.id);
    ui.propertiesPanel.click(gui_session::PropertiesView::Decoders);
    ui.decoderFilterFocus = true;
  }
  if (!runsOrRepeats(ui) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z)) stepTriggerHistory(ui, false);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y)) stepTriggerHistory(ui, true);
  }
  if (context.channelToCapture && ui.settings) {
    waveform_view::setChannelSelected(ui.settings->channels, *context.channelToCapture, true);
  }
}

}
