/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <item_take.h>
#include <lane_decoding.h>
#include <lane_items.h>
#include <numbers_as_text.h>
#include <row_vocabularies.h>
#include <stored_decode.h>
#include <trigger_edit.h>
#include <trigger_sentence.h>

#include "drawn_parts.h"
#include "session_waveform.h"
#include "tr.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gt = gui_trigger;
namespace gd = gui_decode;
namespace ag = annotation_groups;

namespace {

constexpr float kMenuTextEm = 20.0f;
constexpr double kLookingShownAfterSeconds = 0.3;
constexpr float kLinesEm = 17.0f;
constexpr float kMostLinesShare = 0.4f;
constexpr float kLeastPreviewEm = 9.0f;
constexpr std::size_t kMostLookedAtForItems = 100'000;

std::string inOneLine(const trigger_row::RowSpec& row,
                      std::span<const trigger_items::Vocabulary> vocabularies = {}) {
  std::string text;
  for (const std::string& line : trigger_sentence::triggerSentence(row, currentTranslator(), vocabularies)) {
    if (!text.empty()) text += ' ';
    text += line;
  }
  return trigger_sentence::withUnitsKept(text);
}

std::string textOf(const gt::Taken& taken) {
  return taken ? inOneLine(taken->row) : gt::takeRefusalText(taken.error(), currentTranslator());
}

void wrapped(const std::string& text, ImVec4 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

}

std::vector<gt::SignalLine> GuiApp::takenLines(const SessionUi& ui) {
  const std::vector<TriggerLane> lanes = triggerLanes(ui);
  std::vector<gt::SignalLine> lines;
  for (std::size_t place = 0; place < ui.keptDeviceChannels.size(); ++place) {
    const std::uint32_t channel = ui.keptDeviceChannels[place];
    if (channel >= lanes.size() || !lanes[channel].captured) continue;
    lines.push_back({static_cast<std::uint32_t>(place), channel, lanes[channel].name});
  }
  return lines;
}

bool GuiApp::pumpSignalTakes() {
  bool changed = false;
  const auto now = std::chrono::steady_clock::now();
  for (const gui_session::Session& session : sessions_.sessions()) {
    const auto found = sessionUi_.find(session.id);
    if (found == sessionUi_.end()) continue;
    SessionUi& ui = found->second;
    if (!ui.placeTake) {
      ui.placeTake = free_worker::sharedFreedElsewhere(
        std::make_unique<gt::PlaceTake>(linesOfBuffer(), captureWorkReleased(), lowerThisThread));
      ui.pieceTake = free_worker::sharedFreedElsewhere(
        std::make_unique<gt::PieceTake>(linesOfBuffer(), captureWorkReleased(), lowerThisThread));
    }
    if (runsOrRepeats(ui) || closeFlow_.leaving()) {
      forgetSignalTakes(ui);
      ui.pieceTake->close();
      continue;
    }
    if (!ui.placeTake->looking() && ui.placeTake->found() == nullptr && !ui.pieceTake->isOpen()) continue;
    const std::optional<gt::SearchedCapture> capture = searchedCaptureOf(ui);
    const gt::SearchedCapture* const shown = capture ? &*capture : nullptr;
    const bool wasLooking = ui.placeTake->looking();
    ui.placeTake->update(shown);
    changed = changed || wasLooking != ui.placeTake->looking();
    if (auto due = ui.placeTake->due()) takePlace(session.id, ui, std::move(*due));
    if (!ui.pieceTake->isOpen()) continue;

    gt::PieceInput input;
    input.capture = shown;
    if (ui.waveform && ui.waveform->showCursors && ui.waveform->cursors) {
      input.selected = gt::SelectedPiece{ui.waveform->cursors->first(), ui.waveform->cursors->second()};
    }
    const std::vector<gt::SignalLine> lines = takenLines(ui);
    input.lines = lines;
    input.now = now;
    const bool worked = ui.pieceTake->needsPolling();
    ui.pieceTake->update(input);
    changed = changed || worked != ui.pieceTake->needsPolling();
    if (auto due = ui.pieceTake->due()) takePlace(session.id, ui, {std::move(*due), gt::PlaceWish::Replace});
  }
  return changed;
}

void GuiApp::forgetSignalTakes(SessionUi& ui) {
  if (ui.placeTake) ui.placeTake->forget();
  if (ui.pieceTake) ui.pieceTake->update({});
}

void GuiApp::takePlace(gui_session::SessionId id, SessionUi& ui, gt::PlaceTake::Due due) {
  if (!due.taken) {
    if (!due.taken.error().detail.empty()) {
      logger_.logf(log::LogLevel::error, "trigger", "trigger from signal: {}", due.taken.error().detail);
    }
    triggerFailed(gt::takeRefusalText(due.taken.error(), currentTranslator()));
    return;
  }
  takeRow(id, ui, std::move(due.taken->row), due.wish);
}

void GuiApp::takeRow(gui_session::SessionId id, SessionUi& ui, trigger_row::RowSpec row, gt::PlaceWish wish) {
  if (wish == gt::PlaceWish::Replace) {
    savedTriggers_.offer(id, gt::takenFromSignal(std::move(row)));
    return;
  }
  const std::size_t step = ui.edited.trigger.row.steps.size();
  followTrigger(ui);
  if (!gt::addTakenSteps(ui.edited.trigger, row)) return;
  forgetTriggerFields(ui.edited.view);
  ui.edited.view.marks.added(step);
  showTriggerView(ui);
  savePreferencesNow();
}

void GuiApp::lookAtPlace(SessionUi& ui, const gt::SignalPlace& place) {
  const std::optional<gt::SearchedCapture> capture = searchedCaptureOf(ui);
  if (!ui.placeTake || !capture || runsOrRepeats(ui)) return;
  const std::vector<gt::SignalLine> lines = takenLines(ui);
  const auto line = std::ranges::find(lines, place.line.channel, &gt::SignalLine::channel);
  if (line == lines.end()) return;
  gt::SignalPlace there = place;
  there.line = *line;
  ui.placeTake->look(*capture, there);
}

std::string GuiApp::placeText(const SessionUi& ui) const {
  if (!ui.placeTake) return {};
  if (ui.placeTake->looking()) return tr("Looking at signal...");
  const gt::Taken* const found = ui.placeTake->found();
  return found != nullptr ? textOf(*found) : std::string();
}

void GuiApp::takeMenuItems(SessionUi& ui, bool canTake, const std::function<void(gt::PlaceWish)>& choose) {
  const std::size_t steps = ui.edited.trigger.row.steps.size();
  const bool canAdd = canTake && steps < trigger_row::kMaxSteps;
  if (ImGui::MenuItem(withId(tr("Trigger on this"), "trigger_on_this").c_str(), nullptr, false, canTake)) {
    choose(ImGui::GetIO().KeyShift && steps > 0 && canAdd ? gt::PlaceWish::AddStep : gt::PlaceWish::Replace);
  }
  if (steps > 0) {
    const std::string add = canAdd || !canTake ? trf("Add to trigger as step {}", steps + 1)
                                               : trf("Trigger has at most {} steps", trigger_row::kMaxSteps);
    if (ImGui::MenuItem(withId(add.c_str(), "add_to_trigger").c_str(), nullptr, false, canAdd)) {
      choose(gt::PlaceWish::AddStep);
    }
  }
  ImGui::Separator();
}

namespace {

void menuSentence(const std::string& text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * kMenuTextEm);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

}

void GuiApp::triggerMenuItems(SessionUi& ui, bool openedByKey) {
  const std::string text = placeText(ui);
  if (text.empty()) return;
  const gt::Taken* const found = ui.placeTake->found();
  const bool foundSoon =
    found == nullptr && ImGui::GetTime() - ui.waveform->menuOpenedAt < kLookingShownAfterSeconds;
  menuSentence(foundSoon ? "" : text);
  if (openedByKey) {
    ImGui::SetKeyboardFocusHere();
    ImGui::SetNavCursorVisible(true);
  }
  takeMenuItems(ui, found == nullptr || found->has_value(),
                [&](gt::PlaceWish wish) { ui.placeTake->choose(wish); });
}

void GuiApp::pickItems(SessionUi& ui, std::size_t decoder, std::uint32_t row,
                       const ag::AnnotationGroups& groups, const std::optional<decode::Annotation>& under,
                       std::uint64_t pointer) {
  ui.waveform->itemTake.reset();
  if (decoder >= ui.decoders.size()) return;
  std::vector<decode::Annotation> picked;
  if (ui.waveform->showCursors && ui.waveform->cursors) {
    const auto [first, second] = std::minmax({ui.waveform->cursors->first(), ui.waveform->cursors->second()});
    if (pointer >= first && pointer <= second) {
      const ag::AnnotationRange range = groups.range(first, second + 1);
      if (range.count() > kMostLookedAtForItems) {
        ui.waveform->itemTake = SessionWaveform::ItemTake{
          std::unexpected(trf("Select fewer items: trigger step takes at most {}", trigger_items::kMostItems)), {}};
        return;
      }
      for (const decode::Annotation& a : groups.collect(range)) {
        if (a.row == row && a.begin >= first && a.end <= second) picked.push_back(a);
      }
      std::ranges::stable_sort(picked, {}, &decode::Annotation::begin);
    }
  }
  if (picked.empty() && under && under->row == row) picked.push_back(*under);
  if (picked.empty()) return;

  gt::PickedItems items{gt::rowOfSession(sessionDecoders(ui)), static_cast<trigger_row::DecoderId>(decoder), row,
                        std::move(picked)};
  const auto stack = trigger_row::chainOf(items.shown, items.decoder, ui.keptDeviceChannels, decoderRegistry());
  if (!stack) {
    ui.waveform->itemTake = SessionWaveform::ItemTake{std::unexpected(stack.error()), {}};
    return;
  }
  const trigger_items::Vocabulary vocabulary = trigger_items::vocabularyOf(*stack->back().decoder);
  SessionWaveform::ItemTake take{gt::triggerOnItems(items, vocabulary), {}};
  if (take.row) {
    std::vector<trigger_items::Vocabulary> vocabularies(take.row->decoders.size());
    vocabularies.back() = vocabulary;
    take.sentence = inOneLine(*take.row, vocabularies);
  }
  ui.waveform->itemTake = std::move(take);
}

void GuiApp::itemMenuItems(gui_session::SessionId id, SessionUi& ui) {
  const std::optional<SessionWaveform::ItemTake>& take = ui.waveform->itemTake;
  if (!take) return;
  menuSentence(take->row ? take->sentence : take->row.error());
  takeMenuItems(ui, take->row.has_value() && !runsOrRepeats(ui), [&](gt::PlaceWish wish) {
    takeRow(id, ui, *take->row, wish);
    if (wish == gt::PlaceWish::Replace) showTriggerView(ui);
  });
}

gt::ItemSupply GuiApp::itemSupplyOf(SessionUi& ui) {
  return [this, &ui](const trigger_row::RowSpec& row, const trigger_row::BoundSource& source,
                     std::span<const std::uint32_t> rows) {
    gt::ItemAnswer answer;
    auto stack = trigger_row::chainOf(row, source.decoder, ui.keptDeviceChannels, decoderRegistry());
    if (!stack) {
      answer.refusal = stack.error();
      return answer;
    }
    if (ui.decodersWait) {
      answer.from = gt::ItemAnswer::From::Waiting;
      return answer;
    }
    const std::vector<gd::CapturedChannel> captured = capturedChannelsFor(ui, ui.keptDeviceChannels);
    const auto lane = gd::laneDecodingAs(ui.decoders, *stack, decoderRegistry(), captured);
    std::vector<std::uint32_t> wanted(rows.begin(), rows.end());
    if (lane && ui.lanes.annotations.state(*lane) == gd::DecoderLaneState::Decoding) {
      const gd::LaneProgress* progress = ui.lanes.annotations.progress(*lane);
      answer.from = gt::ItemAnswer::From::Waiting;
      answer.percent = progress != nullptr ? progress->percent : 0;
      return answer;
    }
    const gd::ShownResult* shown = lane ? ui.lanes.annotations.drawn(*lane) : nullptr;
    if (shown != nullptr && ui.lanes.annotations.state(*lane) == gd::DecoderLaneState::Ready) {
      answer.from = gt::ItemAnswer::From::Lane;
      answer.items = std::make_shared<const gd::LaneItems>(shown->annotations, wanted);
      answer.keep = shown->annotations;
      return answer;
    }
    const std::optional<gt::SearchedCapture> searched = searchedCaptureOf(ui);
    if (!searched) return answer;
    answer.from = gt::ItemAnswer::From::Decoder;
    if (!decoderWorker_) return answer;
    decoderWorker_->lendPrograms(*stack);
    const auto made = std::make_shared<std::vector<decode::ChainInstance>>(std::move(*stack));
    answer.load = [made, data = searched->data, extent = capture::CaptureExtent{searched->firstSample,
                                                                                searched->samples},
                   wanted, mostBytes = decoderBudget()](const std::stop_token& stop,
                                                        const std::function<void(std::uint64_t)>& progress) {
      const auto buffer = std::static_pointer_cast<const capture::RawCaptureBuffer>(data);
      return decoder_host::decodeStored(*made, {.buffer = *buffer, .extent = extent, .rows = wanted,
                                                .mostBytes = mostBytes, .stop = stop, .progress = progress});
    };
    return answer;
  };
}

std::string GuiApp::pieceTakeRefusal(const SessionUi& ui) const {
  if (runsOrRepeats(ui)) return tr("Trigger can be changed again when capture is over.");
  if (!ui.pieceTake || !searchedCaptureOf(ui)) return tr("Capture signal first, then select piece of it with cursors");
  if (!ui.waveform || !ui.waveform->showCursors || !ui.waveform->cursors) {
    return tr("Select piece of signal first: show cursors (C) and put one on each side of it");
  }
  return {};
}

std::string GuiApp::pieceTakeText(const SessionUi& ui) const {
  const std::string refusal = pieceTakeRefusal(ui);
  if (!refusal.empty()) return refusal;
  const gt::PieceShown shown = ui.pieceTake->shown(std::chrono::steady_clock::now());
  if (shown.percent) return trf("Looking at signal: {} %", *shown.percent);
  if (shown.failure) return gt::takeRefusalText(*shown.failure, currentTranslator());
  return shown.taken != nullptr ? textOf(*shown.taken) : std::string();
}

std::string GuiApp::edgeCountText(std::uint64_t edges) {
  if (edges == 0) return tr("no edge");
  if (edges > gt::kMostCountedEdges) {
    return trf("over {} edges", display_text::withThousands(gt::kMostCountedEdges));
  }
  return trfn("{} edge", "{} edges", edges, display_text::withThousands(edges));
}

void GuiApp::drawPieceTakeLines(SessionUi& ui, std::span<const TriggerLane> lanes, float width) {
  gt::PieceTake& take = *ui.pieceTake;
  const gt::PieceShown shown = take.shown(std::chrono::steady_clock::now());
  const ImGuiStyle& style = ImGui::GetStyle();
  const float edge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
  bool levels = take.withLevels();
  if (ImGui::Checkbox(withId(tr("With levels"), "with_levels").c_str(), &levels)) take.setWithLevels(levels);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    ImGui::SetTooltip("%s", tr("Chosen lines have to keep their level between steps as well"));
  }
  const float none = ImGui::CalcTextSize(tr("None")).x + 2 * style.FramePadding.x;
  ImGui::SameLine();
  ImGui::SetCursorPosX((std::max)(ImGui::GetCursorPosX(), edge - none));
  if (ImGui::Button(withId(tr("None"), "take_none").c_str())) take.chooseNone();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    ImGui::SetTooltip("%s", tr("Takes choice of every line away"));
  }
  ImGui::Separator();
  if (!ImGui::BeginChild("lines", ImVec2(width, 0), ImGuiChildFlags_NavFlattened)) {
    ImGui::EndChild();
    return;
  }
  const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
  for (std::size_t line = 0; shown.piece != nullptr && line < take.lines().size(); ++line) {
    const gt::SignalLine& there = take.lines()[line];
    const std::string edges = edgeCountText(shown.piece->lines[line].edgeCount);
    const float edgesWidth = ImGui::CalcTextSize(edges.c_str()).x;
    ImGui::PushID(static_cast<int>(there.channel));
    bool chosen = take.isChosen(line);
    if (ImGui::Checkbox("##take_line", &chosen)) take.choose(line, chosen);
    ImGui::SameLine(0, style.ItemInnerSpacing.x);
    ImGui::AlignTextToFramePadding();
    const ImVec2 at(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + style.FramePadding.y);
    const float nameRight = ImGui::GetWindowPos().x + right - edgesWidth - style.ItemSpacing.x;
    drawChannelChoice(at, channelChipWidth(), there.channel, there.name, lanes[there.channel].color, look_.dark(),
                      nameRight);
    ImGui::SetCursorPosX((std::max)(ImGui::GetCursorPosX(), right - edgesWidth));
    ImGui::TextDisabled("%s", edges.c_str());
    ImGui::PopID();
  }
  ImGui::EndChild();
}

void GuiApp::drawPieceTake(SessionUi& ui, float nameWidth) {
  gt::PieceTake& take = *ui.pieceTake;
  const gt::PieceShown shown = take.shown(std::chrono::steady_clock::now());
  const ImGuiStyle& style = ImGui::GetStyle();
  const float em = ImGui::GetFontSize();
  const std::vector<TriggerLane> lanes = triggerLanes(ui);

  const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
  ImGui::AlignTextToFramePadding();
  boldText(tr("Take from selected signal"));
  const std::array<const char*, 2> labels{tr("Use"), tr("Cancel")};
  float buttons = style.ItemSpacing.x;
  for (const char* label : labels) buttons += ImGui::CalcTextSize(label).x + 2 * style.FramePadding.x;
  ImGui::SameLine();
  ImGui::SetCursorPosX((std::max)(ImGui::GetCursorPosX(), right - buttons));
  ImGui::BeginDisabled(!shown.canUse);
  bool use = ImGui::Button(withId(labels[0], "take_use").c_str());
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", tr("Replaces trigger by this one (Enter)"));
  }
  ImGui::SameLine();
  bool cancel = ImGui::Button(withId(labels[1], "take_cancel").c_str());
  const bool itemHasKeys = ImGui::GetIO().NavVisible && ImGui::GetFocusID() != 0;
  if (!itemHasKeys && ImGui::Shortcut(ImGuiKey_Enter)) use = true;
  if (ImGui::Shortcut(ImGuiKey_Escape)) cancel = true;

  const float width = ImGui::GetContentRegionAvail().x;
  const float linesWidth = std::floor((std::min)(em * kLinesEm, width * kMostLinesShare));
  if (ImGui::BeginChild("take_choice", ImVec2(linesWidth, 0), ImGuiChildFlags_NavFlattened)) {
    drawPieceTakeLines(ui, lanes, 0.0f);
  }
  ImGui::EndChild();
  ImGui::SameLine(0, em);
  if (ImGui::BeginChild("take_result", ImVec2(0, 0), ImGuiChildFlags_NavFlattened)) {
    const bool taken = shown.taken != nullptr && shown.taken->has_value();
    const bool refused = shown.failure || (shown.taken != nullptr && !shown.taken->has_value());
    wrapped(pieceTakeText(ui), refused ? errorTextColor(look_.dark())
                                       : ImGui::GetStyleColorVec4(taken ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    if (taken) {
      const trigger_file::TriggerFile preview{{}, {}, (*shown.taken)->row};
      TriggerDiagramContext context{preview, ui.takeView, lanes, look_.dark(), true, (std::min)(nameWidth, em * 8.0f),
                                    {},      std::nullopt, std::nullopt};
      const float height = (std::max)(ImGui::GetContentRegionAvail().y, em * kLeastPreviewEm);
      if (ImGui::BeginChild("take_preview", ImVec2(0, height))) drawTriggerPreview(context, ui.takeDiagram);
      ImGui::EndChild();
    }
  }
  ImGui::EndChild();
  if (use && shown.canUse) take.use();
  if (cancel) take.close();
}

}
