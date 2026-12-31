/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <utility>

#include <capture_line_source.h>
#include <capture_outcome.h>
#include <decode_placement.h>
#include <numbers_as_text.h>
#include <save_name.h>
#include <match_box.h>
#include <match_table.h>
#include <saved_triggers.h>
#include <work_placement.h>

#include "path_text.h"
#include "platform_services.h"
#include "session_waveform.h"
#include "tr.h"
#include "typed_path.h"
#include "window_style.h"

namespace bitoscope::gui {

using typed_text::pathOf;
using display_text::pathText;

namespace gt = gui_trigger;
using Then = gui_file_work::FileWorker::Then;

namespace {

constexpr float kLeastTickGapPixels = 2.0f;
constexpr float kTickHeightFraction = 0.35f;

}

gt::OpenLines GuiApp::linesOfBuffer() {
  return [](const gt::SearchedCapture& searched)
             -> std::expected<std::unique_ptr<trigger_row::LineSource>, std::string> {
    const auto buffer = std::static_pointer_cast<const capture::RawCaptureBuffer>(searched.data);
    auto source = capture::CaptureLineSource::create(*buffer, {searched.firstSample, searched.samples});
    if (!source) return std::unexpected(std::move(source.error()));
    return std::make_unique<capture::CaptureLineSource>(std::move(*source));
  };
}

std::function<void(std::uint64_t)> GuiApp::captureWorkReleased() {
  return [this](std::uint64_t work) {
    eventQueue_.post([this, work] {
      if (closeFlow_.ending()) return;
      goOnWithStarts([work](gui_capture::StartFlow& flow) { return flow.searchReleased(work); });
    });
  };
}

void GuiApp::lowerThisThread() {
  if (const auto placement = gui_decode::decodePlacementOfThisMachine()) {
    (void)cpu::applyToThisThread(placement->work);
  }
}

std::optional<gt::SearchedCapture> GuiApp::searchedCaptureOf(const SessionUi& ui) {
  const auto& kept = ui.capture.kept();
  if (!kept || !kept->buffer) return std::nullopt;
  gt::SearchedCapture searched;
  searched.data = kept->buffer;
  searched.firstSample = kept->extent.first_sample;
  searched.samples = kept->extent.count;
  searched.channels = ui.keptDeviceChannels;
  searched.rateMilliHz = kept->buffer->plan().sampleRateMilliHz();
  searched.zeroSample = gui_capture::timeZeroSample(*kept);
  if (kept->originSampleIndex && kept->triggerSampleIndex) searched.triggerText = kept->triggerText;
  return searched;
}

bool GuiApp::pumpMatches() {
  bool changed = false;
  const auto now = std::chrono::steady_clock::now();
  for (const gui_session::Session& session : sessions_.sessions()) {
    const auto found = sessionUi_.find(session.id);
    if (found == sessionUi_.end()) continue;
    SessionUi& ui = found->second;
    followTrigger(ui);
    const bool viewShown = ui.propertiesPanel.shownView() == gui_session::PropertiesView::Trigger;
    if (!ui.matches) {
      if (!viewShown) continue;
      ui.matches = free_worker::sharedFreedElsewhere(
        std::make_unique<gt::MatchSearch>(linesOfBuffer(), captureWorkReleased(), lowerThisThread));
    }
    const gt::MatchShown before = ui.matches->shown(now);
    const std::optional<gt::SearchedCapture> searched = viewShown ? searchedCaptureOf(ui) : std::nullopt;
    gt::MatchInput input;
    input.row = &ui.edited.trigger.row;
    input.capture = searched ? &*searched : nullptr;
    input.blocked = runsOrRepeats(ui) || ui.startFlow.step() != gui_capture::StartFlow::Step::Idle ||
                    closeFlow_.leaving();
    if (ui.waveform && ui.waveform->viewport) {
      input.viewFirst = static_cast<std::uint64_t>((std::max)(0.0, ui.waveform->viewport->firstVisibleSample()));
    }
    input.now = now;
    if (decoders_ && decoders_->complete) {
      ui.edited.view.words.follow(ui.edited.trigger.row, knownDecoders(), currentTranslator());
      input.words = &ui.edited.view.words;
      input.items = itemSupplyOf(ui);
    }
    ui.matches->update(input);
    const gt::MatchShown after = ui.matches->shown(now);
    changed = changed || before.state != after.state || before.percent != after.percent;
  }
  return changed;
}

bool GuiApp::matchesNeedPolling() const {
  return std::ranges::any_of(sessionUi_, [](const auto& entry) {
    const SessionUi& ui = entry.second;
    return (ui.matches && ui.matches->needsPolling()) || (ui.placeTake && ui.placeTake->needsPolling()) ||
           (ui.pieceTake && ui.pieceTake->needsPolling());
  });
}

gt::MatchBoxText GuiApp::matchBoxTextOf(const SessionUi& ui) const {
  if (!ui.matches || runsOrRepeats(ui)) return {};
  const std::optional<gt::SearchedCapture> searched = searchedCaptureOf(ui);
  return gt::matchBoxText(ui.matches->shown(std::chrono::steady_clock::now()), searched ? &*searched : nullptr,
                          language_.translator());
}

void GuiApp::stepMatch(SessionUi& ui, bool forward) {
  if (!ui.matches || runsOrRepeats(ui) || !ui.waveform || !ui.waveform->viewport) return;
  const waveform_view::Viewport& viewport = *ui.waveform->viewport;
  const double first = viewport.firstVisibleSample();
  const double end = viewport.pixelToSample(static_cast<double>(viewport.widthPixels()));
  ui.waveform->matchReveal = ui.matches->step(forward, static_cast<std::uint64_t>((std::max)(0.0, std::ceil(first))),
                                              static_cast<std::uint64_t>((std::max)(0.0, std::ceil(end))));
}

void GuiApp::handleMatchShortcuts() {
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl || io.KeyAlt || !ImGui::IsKeyPressed(ImGuiKey_F4, true) ||
      ImGui::GetTopMostPopupModal() != nullptr) {
    return;
  }
  const std::optional<gui_session::SessionId> active = sessions_.active();
  if (!active) return;
  if (const auto ui = sessionUi_.find(*active); ui != sessionUi_.end()) stepMatch(ui->second, !io.KeyShift);
}

void GuiApp::drawMatchesBox(gui_session::SessionId id, SessionUi& ui) {
  const gt::MatchBoxText text = matchBoxTextOf(ui);
  if (text.title.empty()) return;
  const gt::MatchShown shown = ui.matches->shown(std::chrono::steady_clock::now());
  const bool listed = shown.state == gt::MatchState::Ready && !shown.matches->samples.empty();

  const ImGuiStyle& style = ImGui::GetStyle();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 pad(style.WindowPadding.x, std::round(style.WindowPadding.y * 0.8f));
  const float button = ImGui::GetFrameHeight();
  const float buttons = listed ? button * 3 + style.ItemInnerSpacing.x * 2 : 0.0f;
  const float gap = style.ItemSpacing.x;
  const bool beside = width - 2 * pad.x - buttons - gap > ImGui::GetFontSize() * 11.0f;
  const float left = ImGui::GetCursorPosX() + pad.x;
  const float textWidth = width - 2 * pad.x - (beside ? buttons + gap : 0.0f);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->ChannelsSplit(2);
  draw->ChannelsSetCurrent(1);
  ImGui::BeginGroup();
  ImGui::SetCursorScreenPos(ImVec2(at.x + pad.x, at.y + pad.y));
  ImGui::PushTextWrapPos(left + textWidth);
  if (text.problem) ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(look_.dark()));
  ImGui::TextUnformatted(text.title.c_str());
  if (text.problem) ImGui::PopStyleColor();
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  for (const std::string* line : {&text.detail, &text.hint}) {
    if (line->empty()) continue;
    ImGui::SetCursorPosX(left);
    ImGui::TextUnformatted(line->c_str());
  }
  ImGui::PopStyleColor();
  ImGui::PopTextWrapPos();
  ImGui::EndGroup();
  float bottom = ImGui::GetItemRectMax().y;
  if (listed) {
    const ImVec2 corner(at.x + width - pad.x - buttons, at.y + pad.y);
    ImGui::SetCursorScreenPos(beside ? corner : ImVec2(at.x + pad.x, bottom + style.ItemSpacing.y));
    const auto tooltip = [](const char* tip) {
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip);
    };
    if (ImGui::Button("<##match_prev", ImVec2(button, button))) stepMatch(ui, false);
    tooltip(tr("Previous match (Shift+F4)"));
    ImGui::SameLine(0, style.ItemInnerSpacing.x);
    if (ImGui::Button(">##match_next", ImVec2(button, button))) stepMatch(ui, true);
    tooltip(tr("Next match (F4)"));
    ImGui::SameLine(0, style.ItemInnerSpacing.x);
    if (ImGui::Button("...##match_more", ImVec2(button, button))) ImGui::OpenPopup("match_menu");
    if (ImGui::BeginPopup("match_menu")) {
      ImGui::BeginDisabled(ui.writingTable);
      if (ImGui::MenuItem(withId(tr("Save as table..."), "match_save").c_str())) {
        askWhereToSaveMatches(id);
      }
      ImGui::EndDisabled();
      ImGui::EndPopup();
    }
    bottom = (std::max)(bottom, at.y + pad.y + button);
    if (!beside) bottom = ImGui::GetItemRectMax().y;
  }
  bottom += pad.y;
  draw->ChannelsSetCurrent(0);
  draw->AddRectFilled(at, ImVec2(at.x + width, bottom), ImGui::GetColorU32(matchesBoxColor(look_.dark())),
                      style.ChildRounding);
  draw->ChannelsMerge();
  ImGui::SetCursorScreenPos(ImVec2(at.x, bottom));
  ImGui::Dummy(ImVec2(width, 0));
}

void GuiApp::drawMatchTicks(ImDrawList* draw, const SessionUi& ui, const MatchArea& area) const {
  const gt::MatchShown shown = matchesDrawn(ui);
  if (!shown.matches) return;
  const waveform_view::Viewport& viewport = *ui.waveform->viewport;
  const std::vector<std::uint64_t>& samples = shown.matches->samples;
  const ImU32 color = ImGui::GetColorU32(triggerPointColor(look_.dark()));
  const double pixel = viewport.samplesPerPixel();
  for (const double x : gt::matchTickPixels(samples, viewport.firstVisibleSample(), pixel,
                                            static_cast<double>(area.width), kLeastTickGapPixels)) {
    const float at = std::floor(area.left + static_cast<float>(x)) + 0.5f;
    draw->AddLine(ImVec2(at, area.rulerBottom - area.rulerHeight * kTickHeightFraction), ImVec2(at, area.rulerBottom),
                  color, area.lineWidth);
  }
}

gt::MatchShown GuiApp::matchesDrawn(const SessionUi& ui) {
  if (!ui.matches || runsOrRepeats(ui) || !ui.waveform || !ui.waveform->viewport ||
      ui.waveform->sources.shows() != gui_waveform_frame::WaveformSourceChain::Shows::Kept ||
      ui.propertiesPanel.shownView() != gui_session::PropertiesView::Trigger) {
    return {};
  }
  return ui.matches->shown(std::chrono::steady_clock::now());
}

std::optional<std::pair<std::uint64_t, std::string>> GuiApp::currentMatchFlag(const SessionUi& ui) {
  const gt::MatchShown shown = matchesDrawn(ui);
  if (!shown.matches || !shown.current) return std::nullopt;
  return std::pair{shown.matches->samples[*shown.current],
                   trf("Match {}", display_text::withThousands(*shown.current + 1))};
}

void GuiApp::askWhereToSaveMatches(gui_session::SessionId id) {
  fileDialogs_.ask({.onlyOnceAs = std::format("matches/{}", id),
                    .folder = [this] { return pathOf(prefs_.lastFileFolder); },
                    .show = [this, id](const std::filesystem::path& folder) { showMatchTableDialog(id, folder); }});
}

void GuiApp::showMatchTableDialog(gui_session::SessionId id, const std::filesystem::path& folder) {
  const gui_session::Session* session = sessions_.find(id);
  if (session == nullptr) return;
  PlatformServices::FileDialog dialog;
  dialog.title = tr("Save table of matches");
  dialog.fileTypeName = tr("Table");
  dialog.allFilesName = tr("All files");
  dialog.folder = folder;
  dialog.extension = "csv";
  dialog.fileName = save_name::fileSafeName(std::format("{}_matches.csv", session->name));
  const auto chosen = platform_.askSavePath(dialog);
  if (!chosen) {
    tell(trf("Save dialog could not be shown: {}", chosen.error()));
    return;
  }
  if (!*chosen) return;
  prefs_.lastFileFolder = pathText((*chosen)->path.parent_path());
  constexpr bool replace = false;
  saveMatches(id, **chosen, replace);
}

void GuiApp::saveMatches(gui_session::SessionId id, const gui_file_work::ChosenFile& chosen, bool replace) {
  const auto found = sessionUi_.find(id);
  if (found == sessionUi_.end()) return;
  SessionUi& ui = found->second;
  const std::optional<gt::SearchedCapture> searched = searchedCaptureOf(ui);
  const trigger_row::BoundRow* row = ui.matches ? ui.matches->row() : nullptr;
  if (!searched || !row || ui.matches->shown(std::chrono::steady_clock::now()).state != gt::MatchState::Ready) {
    tell(tr("Table was not written: trigger or capture has changed meanwhile"));
    return;
  }
  ui.writingTable = true;
  fileWorker_->write(pathText(chosen.path.filename()), [this, id, chosen, replace, row = *row, searched = *searched,
                                                        listed = ui.matches->items()]() mutable -> Then {
    const auto existing = replace || gui_file_work::agreedToReplace(chosen) ? match_table::Existing::Replace
                                                                             : match_table::Existing::Keep;
    const gt::OpenLines open = linesOfBuffer();
    std::expected<void, match_table::NotWritten> written;
    auto search = open(searched);
    auto widths = open(searched);
    if (!search || !widths) {
      written = std::unexpected(search ? widths.error() : search.error());
    } else {
      std::vector<const trigger_row::StoredItems*> items;
      for (const auto& each : listed) items.push_back(each.get());
      written = match_table::writeMatchTable(row, **search, **widths, chosen.path,
                                             {searched.rateMilliHz, searched.zeroSample}, existing, {},
                                             std::move(items));
    }
    searched.data.reset();
    return [this, id, path = chosen.path, written] { matchTableWritten(id, path, written); };
  }, [this, id, path = chosen.path](const std::string& why) { matchTableWritten(id, path, std::unexpected(why)); });
}

void GuiApp::matchTableWritten(gui_session::SessionId id, const std::filesystem::path& path,
                               const std::expected<void, match_table::NotWritten>& result) {
  const auto ended = [this, id] {
    if (const auto ui = sessionUi_.find(id); ui != sessionUi_.end()) ui->second.writingTable = false;
  };
  if (!result && result.error().existsAlready) {
    replaceQuestions_.ask(id, path, ReplaceQuestions::Reason::FileExists, [this, id, path, ended](bool replace) {
      ended();
      if (replace) saveMatches(id, {path}, replace);
    });
    return;
  }
  ended();
  if (result) {
    status(trf("Table of matches saved to {}", pathText(path)));
    return;
  }
  logger_.logf(log::LogLevel::error, "file", "Table was not written: {}", result.error().why);
  tell(trf("Table was not written: {}", result.error().why));
}

}
