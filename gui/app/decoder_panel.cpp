/*
 * SPDX-License-Identifier: MIT
 */

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <channel_choices.h>
#include <channel_names.h>
#include <decode_budget.h>
#include <default_channel_colors.h>
#include <decoder_chain_config.h>
#include <decoder_labels.h>
#include <decoder_pairing.h>
#include <decoder_picker.h>
#include <decoder_settings.h>
#include <derivation_context.h>
#include <display_text.h>
#include <option_widget.h>
#include <picker_height.h>
#include <plugin_stderr_line.h>
#include <option_text_buffers.h>
#include <text_field.h>

#include "drawn_parts.h"
#include "gui_app.h"
#include "platform_services.h"
#include "theme.h"
#include "tr.h"

namespace bitoscope::gui {

namespace {

namespace gd = gui_decode;

bool comboOf(const char* label, int& index, const std::vector<std::string>& items) {
  if (items.empty()) return false;
  bool changed = false;
  index = std::clamp(index, 0, static_cast<int>(items.size()) - 1);
  if (ImGui::BeginCombo(label, items[static_cast<std::size_t>(index)].c_str())) {
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
      const bool selected = i == index;
      ImGui::PushID(i);
      const bool clicked = ImGui::Selectable(items[static_cast<std::size_t>(i)].c_str(), selected);
      ImGui::PopID();
      if (clicked) {
        index = i;
        changed = true;
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  return changed;
}

bool channelComboOf(const char* label, int& index, std::span<const gd::CapturedChannel> captured,
                    std::span<const std::string> names, std::span<const waveform_view::ColorChoice> colors, bool dark) {
  const int count = static_cast<int>(captured.size()) + 1;
  index = std::clamp(index, 0, count - 1);
  const char* noneText = tr("(none)");
  float widestNumber = 0.0f;
  for (const gd::CapturedChannel& c : captured) {
    widestNumber = (std::max)(widestNumber, ImGui::CalcTextSize(std::to_string(c.deviceChannel).c_str()).x);
  }
  const float height = ImGui::GetTextLineHeight();
  const float chipWidth = (std::max)(height, std::round(widestNumber + height * 0.5f));
  const auto drawChoice = [&](int i, ImVec2 at) {
    if (i == 0) {
      ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), noneText);
      return;
    }
    const std::size_t c = static_cast<std::size_t>(i) - 1;
    drawChannelChoice(at, chipWidth, captured[c].deviceChannel, names[c], colors[c], dark);
  };
  bool changed = false;
  if (ImGui::BeginCombo(label, "")) {
    for (int i = 0; i < count; ++i) {
      const bool selected = i == index;
      ImGui::PushID(i);
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const bool clicked = ImGui::Selectable("##choice", selected);
      drawChoice(i, at);
      ImGui::PopID();
      if (clicked) {
        index = i;
        changed = true;
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  if (ImGui::BeginComboPreview()) {
    drawChoice(index, ImGui::GetCursorScreenPos());
    ImGui::EndComboPreview();
  }
  return changed;
}

void showFieldError(const std::optional<std::string>& error, bool dark) {
  if (error) fieldRefusal(*error, dark);
}

std::string literalFormat(std::string_view text) {
  std::string out;
  for (const char c : text) {
    out += c;
    if (c == '%') out += '%';
  }
  return out;
}

log::LogLevel logLevelOf(gd::DecoderLogLine::Kind kind) {
  switch (kind) {
  case gd::DecoderLogLine::Kind::Error:
    return log::LogLevel::error;
  case gd::DecoderLogLine::Kind::Warning:
    return log::LogLevel::warning;
  case gd::DecoderLogLine::Kind::Info:
    return log::LogLevel::info;
  }
  return log::LogLevel::info;
}

}

void GuiApp::startDecoders() {
  gd::ProgramWatch watch;
  watch.ended = [this](std::string_view program) {
    logger_.logf(log::LogLevel::warning, "decoders", "{} did not answer: its program was ended", program);
  };
  watch.said = [this](std::string_view line) {
    const log::PluginStderrLine parsed = log::parsePluginStderrLine(line);
    logger_.log(parsed.level, "decoders", parsed.message);
  };
  decoderWorker_ = std::make_unique<gd::DecoderWorker>(
    [directory = platform_.executableDirectory(), settings = platform_.configDirectory(), watch = std::move(watch)] {
      return gd::findDecodersBesideGui(directory, settings, watch);
    },
    eventQueue_);
}

void GuiApp::decodersReady(std::shared_ptr<const gd::DecoderCatalog> catalog) {
  decoders_ = std::move(catalog);
  ++decodersArrived_;
  pickerEntries_ = gd::decoderPickerEntries(decoderRegistry());
  for (const gd::DecoderLogLine& line : decoders_->logLines) {
    logger_.log(logLevelOf(line.kind), "decoders", line.text);
  }
  for (auto& [id, ui] : sessionUi_) {
    if (ui.decodersWait) {
      bringBackDecoders(id, ui);
    }
  }
}

void GuiApp::endDecoders() {
  for (auto& [id, ui] : sessionUi_) {
    ui.nextShown.drop();
    ui.lanes.decodes.cancel();
  }
  if (decoderWorker_ && decoderWorker_->ended()) {
    decoderWorker_.reset();
  }
}

const decode::DecoderRegistry& GuiApp::decoderRegistry() const { return decoders_->registry; }

std::vector<gd::CapturedChannel> GuiApp::capturedChannelsFor(const SessionUi& ui,
                                                             std::span<const std::uint32_t> devices) {
  constexpr std::size_t noDeviceChannels = 0;
  return gd::bindableChannels(devices, noDeviceChannels, ui.channelNames);
}

std::optional<GuiApp::DecodeRunOwner> GuiApp::decodeRunOwner(std::uint64_t run) {
  if (run == 0) return std::nullopt;
  for (auto& [id, ui] : sessionUi_) {
    for (gd::CaptureLanes* lanes : {&ui.lanes, &ui.nextShown.lanes()}) {
      if (lanes->annotations.run() == run) return DecodeRunOwner{id, &ui, lanes};
    }
  }
  return std::nullopt;
}

void GuiApp::letGoDecodes(SessionUi& ui) {
  ui.lanes.letGo();
  ui.laneView.reset();
  ++ui.laneViewSerial;
}

void GuiApp::runDecodersForSession(gui_session::SessionId id, SessionUi& ui) {
  letGoDecodes(ui);
  startDecodeRun(id, ui);
}

void GuiApp::decodeSessionAgain(gui_session::SessionId id, SessionUi& ui) {
  ui.lanes.decodes.cancel();
  ui.laneView.reset();
  ++ui.laneViewSerial;
  ui.lanes.annotations.setAsideForRecompute();
  startDecodeRun(id, ui);
  ui.lanes.annotations.dropSetAside();
}

void GuiApp::showCapturedLanes(SessionUi& ui) {
  if (auto laneView = gd::signalViewForOutcome(*ui.capture.kept())) {
    ui.laneView = std::move(*laneView);
    ++ui.laneViewSerial;
  }
}

void GuiApp::startDecodeRun(gui_session::SessionId id, SessionUi& ui) {
  if (!ui.capture.kept() || shownRun(ui) || !decoderWorker_) {
    return;
  }
  showCapturedLanes(ui);
  decodeCapture(id, ui, ui.lanes, *ui.capture.kept(), ui.keptDeviceChannels);
}

std::uint64_t GuiApp::memoryComingBack() const {
  return freeWorker_.bytesLeft() + (decoderWorker_ ? decoderWorker_->leavingBytes() : 0);
}

std::uint64_t GuiApp::decoderBudget() const {
  return gd::endedCaptureRunBudget(*memory_, gd::budgetMibFromEnvironment(), prefs_.decoderMemoryBudgetMib,
                                   memoryComingBack());
}

void GuiApp::decodeCapture(gui_session::SessionId id, SessionUi& ui, gd::CaptureLanes& lanes,
                           const gui_capture::CaptureOutcome& capture, std::span<const std::uint32_t> devices) {
  using MadeView = std::expected<std::shared_ptr<const decode::SignalView>, std::string>;
  auto views = gd::signalViewSourceForOutcome(capture);
  const MadeView view = views ? (*views)() : MadeView(std::unexpected(views.error()));
  if (!view) {
    const gui_session::Session* session = sessions_.find(id);
    logger_.logf(log::LogLevel::error, "decode", "{}: cannot decode this capture: {}",
                session != nullptr ? session->name : std::to_string(id), view.error());
    return;
  }
  const decode::CaptureFacts facts{(*view)->sampleRateMilliHz(), (*view)->channelCount(), (*view)->sampleCount()};
  std::optional<PreparedRun> prepared = prepareDecodeRun(id, ui, lanes, devices, facts, [this] { return decoderBudget(); });
  if (!prepared) return;
  lanes.decodes.run(decoderWorker_->start(
    {prepared->id, std::move(prepared->plan), std::move(*views), std::move(prepared->memory)}));
}

void GuiApp::decodeOutOfSight(gui_session::SessionId id, SessionUi& ui, std::uint64_t capture) {
  const gui_capture::HistoryEntry* entry = ui.history.find(capture);
  if (entry == nullptr || !entry->capture || !decoderWorker_) return;
  decodeCapture(id, ui, ui.nextShown.lanes(), *entry->capture, entry->deviceChannels);
}

bool GuiApp::pumpNextShown() {
  bool changed = false;
  for (auto& [id, ui] : sessionUi_) {
    for (;;) {
      if (const auto start = ui.nextShown.takeStart()) {
        ui.history.hold(start);
        decodeOutOfSight(id, ui, *start);
      }
      auto change = ui.nextShown.takeReady();
      if (!change) break;
      showCapture(id, ui, std::move(*change));
      changed = true;
    }
  }
  return changed;
}

void GuiApp::showNewestNow(gui_session::SessionId id, SessionUi& ui) {
  auto change = ui.nextShown.takeNewest();
  if (!change) return;
  const bool decodeStarted = change->decodeStarted;
  showCapture(id, ui, std::move(*change));
  if (!decodeStarted) startDecodeRun(id, ui);
}

void GuiApp::showCapture(gui_session::SessionId id, SessionUi& ui, gd::NextShown::Change change) {
  const gui_capture::HistoryEntry* entry = ui.history.find(change.capture);
  if (entry != nullptr && entry->capture) {
    ui.laneView.reset();
    ui.lanes = std::move(change.lanes);
    takeCaptureFacts(ui, *entry);
    if (const auto& file = entry->capture->saving->file()) {
      sessions_.savedTo(id, file->path);
    }
    ui.capture.show(*entry->capture);
    dropWaveformCapture(ui);
    showCapturedLanes(ui);
    ui.history.showing(change.capture);
  }
  ui.history.hold(std::nullopt);
}

std::optional<GuiApp::PreparedRun> GuiApp::prepareDecodeRun(gui_session::SessionId id, SessionUi& ui,
                                                            gd::CaptureLanes& lanes,
                                                            std::span<const std::uint32_t> devices,
                                                            const decode::CaptureFacts& facts, const RunBudget& budget) {
  if (ui.decoders.empty() || !decoderWorker_) return std::nullopt;
  const std::vector<gd::CapturedChannel> captured = capturedChannelsFor(ui, devices);
  gd::ValidatedChain chain = gd::validateForRun(ui.decoders, decoderRegistry(), captured, facts);
  if (chain.plan.instances.empty()) return std::nullopt;
  const gui_session::Session* session = sessions_.find(id);
  const std::string name = session != nullptr ? session->name : std::to_string(id);
  const std::expected<std::uint64_t, std::string> budgetBytes = budget();
  if (!budgetBytes) {
    logger_.logf(log::LogLevel::info, "decode", "{}: {}", name, budgetBytes.error());
    return std::nullopt;
  }

  PreparedRun prepared;
  prepared.id = nextRun_++;
  std::vector<gd::DecoderConfig::AnnotationFormatContext> formats;
  std::vector<gd::DerivationContext> derivations;
  formats.reserve(chain.configIndices.size());
  derivations.reserve(chain.configIndices.size());
  for (const std::size_t index : chain.configIndices) {
    formats.push_back(ui.decoders[index].annotationFormatContext(decoderRegistry()));
    derivations.push_back(
      gd::runDerivationContext(ui.decoders[index], decoderRegistry(), captured, facts.sample_rate_milli_hz));
  }
  lanes.annotations.beginRun(prepared.id, std::move(chain.configIndices), std::move(formats), std::move(derivations));
  prepared.memory.budgetBytes = *budgetBytes;
  prepared.memory.heldBytes = ui.lanes.annotations.heldBytes();
  logger_.logf(log::LogLevel::info, "decode", "{}: {}", name, gd::decodedResultsMayHoldText(prepared.memory.budgetBytes));
  prepared.plan = std::move(chain.plan);
  return prepared;
}

gd::DecodeRun GuiApp::startLiveRun(gui_session::SessionId id, SessionUi& ui,
                                   std::shared_ptr<const gd::LiveRunCapture> capture) {
  if (!ui.running) return {};
  const capture::CapturePlan& plan = capture->growing()->plan();
  const decode::CaptureFacts facts{plan.sampleRateMilliHz(), plan.channels(), capture->boundSamples()};
  std::optional<PreparedRun> prepared = prepareDecodeRun(id, ui, ui.lanes, ui.running->deviceChannels, facts, [this] {
    return gd::liveRunBudget(*memory_, gd::budgetMibFromEnvironment(), prefs_.decoderMemoryBudgetMib,
                             memoryComingBack());
  });
  if (!prepared) return {};
  return decoderWorker_->start(
    {prepared->id, std::move(prepared->plan), std::move(capture), std::move(prepared->memory)});
}

const std::optional<gui_capture::CaptureRequest>& GuiApp::shownRun(const SessionUi& ui) {
  static const std::optional<gui_capture::CaptureRequest> none;
  return ui.takeover.taken() || !ui.capture.kept() ? ui.running : none;
}

std::optional<gui_waveform_frame::LiveSource> GuiApp::followTakeover(gui_session::SessionId id, SessionUi& ui) {
  if (!ui.slot || !ui.running || closeFlow_.ending()) return std::nullopt;
  gui_waveform_frame::LiveSource live;
  {
    const auto view = ui.slot->view();
    live.session = view.session();
    live.generation = view.generation();
  }
  live.requestedSamples = ui.running->requestedSamples;
  live.deviceChannels = ui.running->deviceChannels;
  live.sampleRateMilliHz = ui.running->request.sample_rate_milli_hz;
  if (ui.runBehindShown) {
    live.waits = true;
    return live;
  }
  switch (ui.takeover.follow(live)) {
    case gui_waveform_frame::TakeoverStep::TakesOver:
      letGoDecodes(ui);
      break;
    case gui_waveform_frame::TakeoverStep::GoesBack:
      runDecodersForSession(id, ui);
      break;
    case gui_waveform_frame::TakeoverStep::None:
      break;
  }
  live.waits = !ui.takeover.taken();
  return live;
}

void GuiApp::followLiveDecodes() {
  for (auto& [id, ui] : sessionUi_) {
    const std::optional<gui_waveform_frame::LiveSource> live = followTakeover(id, ui);
    if (!live || live->waits || !ui.run) continue;
    const gd::LiveAttempt attempt{live->session, live->generation, live->requestedSamples};
    const gui_session::SessionId sessionId = id;
    SessionUi& panel = ui;
    const gd::LiveStep step =
      ui.lanes.decodes.follow(attempt, gd::liveDecodingAllowed(*ui.running),
                              [this, sessionId, &panel](std::shared_ptr<const gd::LiveRunCapture> capture) {
                                return startLiveRun(sessionId, panel, std::move(capture));
                              });
    if (step == gd::LiveStep::Cancelled) ui.lanes.annotations.captureLetGo();
  }
}

void GuiApp::decoderResultReceived(std::uint64_t run, std::size_t decoderIndex,
                                   const std::expected<std::shared_ptr<const gd::DecodedAnnotations>, std::string>& result) {
  const std::optional<DecodeRunOwner> owner = decodeRunOwner(run);
  if (!owner) return;
  if (!result.has_value() && owner->lanes->decodes.decodeAgainAfterCapture(run, decoderIndex)) {
    const gui_session::Session* session = sessions_.find(owner->id);
    logger_.logf(log::LogLevel::info, "decode",
                 "{}: decoding again after capture, live decoder could not finish beside capture",
                 session != nullptr ? session->name : std::to_string(owner->id));
    decodeSessionAgain(owner->id, *owner->ui);
    return;
  }
  if (!owner->lanes->annotations.resultArrived(run, decoderIndex, result)) return;
  if (!result.has_value()) {
    decoderChecked(run, decoderIndex, std::nullopt);
    logger_.logf(log::LogLevel::error, "decode", "decoder failed: {}", result.error());
  }
}

void GuiApp::decoderChecked(std::uint64_t run, std::size_t decoderIndex, const std::optional<std::string>& refusal) {
  const std::optional<DecodeRunOwner> owner = decodeRunOwner(run);
  if (!owner) return;
  if (owner->lanes->decoderChecked(run, decoderIndex, refusal, owner->ui->decoders, decoderRegistry())) {
    decodeSessionAgain(owner->id, *owner->ui);
  }
}

void GuiApp::decoderProgressReceived(std::uint64_t run, std::size_t decoderIndex, const gd::DecodeProgress& progress) {
  if (const auto owner = decodeRunOwner(run)) owner->lanes->annotations.progressArrived(run, decoderIndex, progress);
}

bool GuiApp::drawDecoderPicker(SessionUi& ui) {
  const ImGuiStyle& style = ImGui::GetStyle();
  const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
  const float em = ImGui::GetFontSize();
  bool added = false;

  const auto addPicked = [&](const std::string& id) {
    gd::addDecoder(ui.decoders, id, decoderRegistry(), &ui.nextDecoderColor);
    added = true;
  };

  ImGui::SetNextItemWidth(-1);
  if (std::exchange(ui.decoderFilterFocus, false)) ImGui::SetKeyboardFocusHere();
  const bool filterEntered = ImGui::InputTextWithHint("##decoderFilter", tr("Filter decoders"), ui.decoderFilter.data(),
                                                      ui.decoderFilter.size(), ImGuiInputTextFlags_EnterReturnsTrue);
  const std::vector<gd::PickerRow> rows = gd::pickerRows(pickerEntries_, ui.decoderFilter.data());

  const float roomForList = ImGui::GetContentRegionAvail().y - 3.0f * rowHeight;
  const float listHeight = gd::clampPickerHeight(
    roomForList, gui_prefs::pickerHeightPixels(prefs_.decoderPickerHeightCentiEm, em), rowHeight);

  bool listEntered = false;
  if (ImGui::BeginChild("##decoderList", ImVec2(0, listHeight + 2.0f * style.WindowPadding.y), ImGuiChildFlags_Borders)) {
    int pushId = 0;
    for (const gd::PickerRow& row : rows) {
      if (row.separator) {
        ImGui::Separator();
        continue;
      }
      ImGui::PushID(pushId++);
      const bool picked = row.entry.id == ui.addDecoderPick;
      if (ImGui::Selectable(row.entry.display.c_str(), picked, ImGuiSelectableFlags_AllowDoubleClick)) {
        ui.addDecoderPick = row.entry.id;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) addPicked(row.entry.id);
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        const std::string decoderLine = row.entry.version.empty() ? std::string(tr("Decoder gives no version"))
                                                                  : trf("Decoder version {}", row.entry.version);
        if (row.entry.plugin.empty()) {
          ImGui::SetTooltip("%s", decoderLine.c_str());
        } else {
          const std::string pluginLine =
            row.entry.pluginVersion.empty()
              ? trf("Decoder plugin {}, no version given", row.entry.plugin)
              : trf("Decoder plugin {}, version {}", row.entry.plugin, row.entry.pluginVersion);
          ImGui::SetTooltip("%s\n%s", decoderLine.c_str(), pluginLine.c_str());
        }
      }
      ImGui::PopID();
    }
    listEntered = ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter);
  }
  ImGui::EndChild();

  if (filterEntered || listEntered) {
    const auto shown = [&](const std::string& id) {
      return std::any_of(rows.begin(), rows.end(), [&](const gd::PickerRow& r) { return !r.separator && r.entry.id == id; });
    };
    if (shown(ui.addDecoderPick)) {
      addPicked(ui.addDecoderPick);
    } else {
      const auto first = std::find_if(rows.begin(), rows.end(), [](const gd::PickerRow& r) { return !r.separator; });
      if (first != rows.end()) addPicked(first->entry.id);
    }
    if (filterEntered) ImGui::SetKeyboardFocusHere(-1);
  }

  const bool canAdd = !ui.addDecoderPick.empty() && std::any_of(rows.begin(), rows.end(), [&](const gd::PickerRow& r) {
    return !r.separator && r.entry.id == ui.addDecoderPick;
  });
  ImGui::BeginDisabled(!canAdd);
  if (ImGui::Button(tr("Add decoder"))) addPicked(ui.addDecoderPick);
  ImGui::EndDisabled();

  ImGui::InvisibleButton("##decoderSplitter", ImVec2(-1, (std::max)(4.0f, em * 0.4f)));
  if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  const ImVec2 lineMin = ImGui::GetItemRectMin();
  const ImVec2 lineMax = ImGui::GetItemRectMax();
  const float lineThickness = (std::max)(1.0f, std::round(em / kFontSizeBase));
  const float lineTop = std::floor((lineMin.y + lineMax.y) * 0.5f - lineThickness * 0.5f);
  const SplitterState splitterState = ImGui::IsItemActive()    ? SplitterState::Dragged
                                      : ImGui::IsItemHovered() ? SplitterState::Hovered
                                                               : SplitterState::Rest;
  ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(lineMin.x, lineTop), ImVec2(lineMax.x, lineTop + lineThickness),
                                      ImGui::GetColorU32(splitterLineColor(ImGui::GetStyle(), splitterState)));
  if (ImGui::IsItemActive() && ImGui::IsMousePosValid()) {
    const float dragged = gd::clampPickerHeight(roomForList, listHeight + ImGui::GetIO().MouseDelta.y, rowHeight);
    prefs_.decoderPickerHeightCentiEm = gui_prefs::pickerHeightFromPixels(dragged, em);
  }
  return added;
}

GuiApp::DecoderChannelChoices GuiApp::decoderChannelChoices(const SessionUi& ui) {
  DecoderChannelChoices choices;
  const std::size_t deviceChannels = ui.openedFrom.empty() && ui.settings ? ui.settings->channels.size() : 0;
  choices.captured =
    gd::bindableChannels(gd::settingsChannels(shownRun(ui), ui.keptDeviceChannels), deviceChannels, ui.channelNames);
  for (const gd::CapturedChannel& c : choices.captured) {
    choices.names.push_back(gui_capture::shownChannelName(ui.channelUserNames, ui.channelNames, c.deviceChannel));
    choices.colors.push_back(gui_capture::channelColorOrPalette(ui.channelColors, c.deviceChannel));
  }
  return choices;
}

GuiApp::DecoderSettingsChange GuiApp::drawDecoderSettings(SessionUi& ui, std::size_t index,
                                                          const DecoderChannelChoices& channels) {
  DecoderSettingsChange change;
  if (index >= ui.decoders.size()) return change;
  const decode::DecoderRegistry& registry = decoderRegistry();
  const bool dark = darkInUse();
  const ImGuiStyle& style = ImGui::GetStyle();
  gd::DecoderConfig& config = ui.decoders[index];
  auto decoder = registry.create(config.decoderName());
  const float rowLeft = ImGui::GetCursorScreenPos().x;
  const float rowWidth = ImGui::GetContentRegionAvail().x;
  const float fieldX = std::floor(rowWidth * 0.45f);

  const auto label = [&](const std::string& text, bool bold, const std::string& tooltip) {
    ImGui::AlignTextToFramePadding();
    if (bold) {
      boldText(text);
    } else {
      ImGui::TextUnformatted(text.c_str());
    }
    if (!tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
      ImGui::BeginTooltip();
      ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
      ImGui::TextUnformatted(tooltip.c_str());
      ImGui::PopTextWrapPos();
      ImGui::EndTooltip();
    }
    if (ImGui::CalcTextSize(text.c_str()).x + style.ItemSpacing.x <= fieldX) {
      ImGui::SameLine();
      ImGui::SetCursorScreenPos(ImVec2(rowLeft + fieldX, ImGui::GetCursorScreenPos().y));
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
  };

  showFieldError(config.errorFor(""), dark);
  showFieldError(config.errorFor(gd::idFieldKey()), dark);
  if (!decoder.has_value()) return change;

  const std::vector<decode::ChannelSpec> channelSpecs = (*decoder)->channels();
  if (!channelSpecs.empty()) ImGui::Separator();
  for (const decode::ChannelSpec& spec : channelSpecs) {
    ImGui::PushID(spec.name.c_str());
    const gd::FieldLine line = gd::channelLine(spec);
    label(line.bold ? std::format("{} *", line.label) : line.label, line.bold, line.tooltip);
    const std::optional<std::uint32_t> bound = config.channelBinding(spec.name);
    int choice = 0;
    if (bound) {
      for (std::size_t c = 0; c < channels.captured.size(); ++c) {
        if (channels.captured[c].deviceChannel == *bound) choice = static_cast<int>(c) + 1;
      }
    }
    ImGui::BeginDisabled(shownRun(ui) && ui.lanes.decodes.runsLive());
    const bool channelChosen = channelComboOf("##ch", choice, channels.captured, channels.names, channels.colors, dark);
    ImGui::EndDisabled();
    if (channelChosen) {
      const std::optional<std::uint32_t> picked =
        choice == 0 ? std::nullopt
                    : std::optional<std::uint32_t>(channels.captured[static_cast<std::size_t>(choice) - 1].deviceChannel);
      config.setChannelBinding(spec.name, picked);
      if (picked && ui.openedFrom.empty() && ui.settings && !runsOrRepeats(ui)) {
        gd::selectForNextCapture(ui.settings->channels, *picked);
      }
      change.setup = true;
    }
    showFieldError(config.errorFor(gd::channelFieldKey(spec.name)), dark);
    ImGui::PopID();
  }
  if (gd::anyRequiredChannel(channelSpecs)) {
    ImGui::TextDisabled("%s", tr("* Required channels"));
  }

  const std::vector<decode::InputSpec> inputSpecs = (*decoder)->inputs();
  if (!inputSpecs.empty()) ImGui::Separator();
  for (const decode::InputSpec& spec : inputSpecs) {
    ImGui::PushID(spec.name.c_str());
    const std::optional<std::string> bound = config.inputBinding(spec.name);
    std::vector<std::string> bindings;
    std::vector<std::optional<std::string>> notDesignedFor;
    for (const gd::BindingCandidate& c : gd::dropdownCandidates(ui.decoders, index, spec.name, registry)) {
      bindings.push_back(c.binding);
      notDesignedFor.push_back(c.notDesignedFor);
    }
    if (bound && std::find(bindings.begin(), bindings.end(), *bound) == bindings.end()) {
      bindings.push_back(*bound);
      notDesignedFor.emplace_back();
    }
    std::vector<std::string> items{tr("(none)")};
    for (std::size_t b = 0; b < bindings.size(); ++b) {
      std::string text = gd::bindingLabel(bindings[b], ui.decoders, registry);
      if (notDesignedFor[b]) text += std::format(" {}", tr("(not designed for)"));
      items.push_back(std::move(text));
    }
    int choice = 0;
    if (bound) {
      choice = static_cast<int>(std::find(bindings.begin(), bindings.end(), *bound) - bindings.begin()) + 1;
    }
    label(gd::inputLabel(spec), false, gd::inputTooltip(spec));
    if (comboOf("##in", choice, items)) {
      config.setInputBinding(spec.name, choice == 0 ? std::nullopt
                                                    : std::optional<std::string>(
                                                        bindings[static_cast<std::size_t>(choice) - 1]));
      change.setup = true;
    }
    std::optional<std::string> inputError = config.errorFor(gd::inputFieldKey(spec.name));
    if (!inputError && choice > 0) inputError = notDesignedFor[static_cast<std::size_t>(choice) - 1];
    showFieldError(inputError, dark);
    ImGui::PopID();
  }

  const std::vector<decode::OptionSpec> optionSpecs = (*decoder)->options();
  if (!optionSpecs.empty()) ImGui::Separator();
  for (const decode::OptionSpec& spec : optionSpecs) {
    if (gd::isDerivedRowEnableOption(registry, config.decoderName(), spec.name)) continue;
    ImGui::PushID(spec.name.c_str());
    const gd::OptionWidget widget = gd::widgetFor(spec);
    const std::string value = config.optionValue(spec.name, spec);
    const auto setValue = [&](const std::string& text) {
      if (text == value) return;
      config.setOptionValue(spec.name, text);
      change.setup = true;
    };
    label(gd::optionLine(spec).label, false, gd::optionLine(spec).tooltip);
    switch (widget.kind) {
    case gd::WidgetKind::Checkbox: {
      bool checked = gd::checkboxState(value).value_or(false);
      if (ImGui::Checkbox("##opt", &checked)) setValue(gd::checkboxText(checked));
      break;
    }
    case gd::WidgetKind::Radio: {
      const std::optional<std::size_t> picked = gd::choiceIndex(widget, value);
      const float rowLeftX = ImGui::GetCursorScreenPos().x;
      const float rowRightX = rowLeftX + ImGui::GetContentRegionAvail().x;
      for (std::size_t c = 0; c < widget.choices.size(); ++c) {
        const std::string text = gd::optionValueText(spec, widget.choices[c]);
        const float width = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(text.c_str()).x;
        if (c > 0) {
          if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= rowRightX) {
            ImGui::SameLine();
          } else {
            ImGui::SetCursorScreenPos(ImVec2(rowLeftX, ImGui::GetCursorScreenPos().y));
          }
        }
        ImGui::PushID(static_cast<int>(c));
        if (ImGui::RadioButton(text.c_str(), picked == c)) setValue(widget.choices[c]);
        ImGui::PopID();
      }
      if (!picked) ImGui::TextDisabled("%s", value.c_str());
      break;
    }
    case gd::WidgetKind::Dropdown:
      if (ImGui::BeginCombo("##opt",gd::optionValueText(spec, value).c_str())) {
        for (const std::string& c : widget.choices) {
          const bool selected = c == value;
          if (ImGui::Selectable(gd::optionValueText(spec, c).c_str(), selected)) setValue(c);
          if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
      }
      break;
    case gd::WidgetKind::Slider: {
      const std::size_t steps = gd::sliderStepCount(widget);
      const std::optional<std::size_t> position = gd::sliderPosition(widget, value);
      int at = static_cast<int>(position.value_or(0));
      const std::string format = literalFormat(position ? gd::sliderText(widget, *position) : value);
      if (ImGui::SliderInt("##opt", &at, 0, static_cast<int>(steps) - 1, format.c_str(), ImGuiSliderFlags_NoInput)) {
        setValue(gd::sliderText(widget, static_cast<std::size_t>((std::max)(at, 0))));
      }
      break;
    }
    case gd::WidgetKind::NumberBox: {
      gui_text_field::CheckedField& field = ui.decoderNumbers[gd::optionFieldName(config, spec.name)];
      const float arrow = ImGui::GetFrameHeight();
      ImGui::SetNextItemWidth((std::max)(arrow, ImGui::GetContentRegionAvail().x - 2.0f * (arrow + style.ItemInnerSpacing.x)));
      const auto take = [&](std::string_view typed) {
        return gd::clampedIntegerText(spec, typed).transform([&](const std::string& clamped) { setValue(clamped); });
      };
      field.draw("##opt", gd::groupedIntegerText(value), errorTextColor(dark), take);
      for (const auto& [text, delta] : {std::pair{"-", std::int64_t{-1}}, std::pair{"+", std::int64_t{1}}}) {
        ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
        if (ImGui::Button(text, ImVec2(arrow, arrow))) {
          setValue(gd::steppedIntegerText(spec, value, delta));
          field.forgetRefusal();
        }
      }
      fieldRefusal(field.refusal(), dark);
      break;
    }
    case gd::WidgetKind::Text: {
      gd::OptionTextBuffer& buffer = gd::optionTextBuffer(ui.decoderOptionBuffers, ui.decoders, index, spec.name, value);
      const gui_text_field::RefusedLook look(config.errorFor(gd::optionFieldKey(spec.name)).has_value(),
                                             errorTextColor(dark));
      if (gui_text_field::committedInputText("##opt", buffer.data(), buffer.size()) != gui_text_field::Commit::None) {
        config.setOptionValue(spec.name, buffer.data());
        change.setup = true;
      }
      break;
    }
    }
    showFieldError(config.errorFor(gd::optionFieldKey(spec.name)), dark);
    ImGui::PopID();
  }
  return change;
}

void GuiApp::applyDecoderSettingsChange(gui_session::SessionId id, SessionUi& ui, const DecoderSettingsChange& change) {
  if (change.setup) {
    followTriggerAndLanes(ui);
    gd::pruneOptionTexts(ui.decoderOptionBuffers, ui.decoders);
    gd::pruneOptionTexts(ui.decoderNumbers, ui.decoders);
    ui.capture.markDecodersEdited();
    decodeSessionAgain(id, ui);
    if (const auto capture = ui.nextShown.decoding()) {
      ui.nextShown.lanes().letGo();
      decodeOutOfSight(id, ui, *capture);
    }
  } else if (change.presentation) {
    ui.capture.markDecodersEdited();
  }
}

void GuiApp::drawDecodersProperties(SessionUi& ui) {
  ImGui::SeparatorText(tr("Decoders"));
  const std::vector<std::string> names = decoderRegistry().names();
  const DecoderChannelChoices channels = decoderChannelChoices(ui);

  bool added = false;
  int removeIndex = -1;
  DecoderSettingsChange change;

  const auto disabledText = [](const std::string& text) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", text.c_str());
    ImGui::PopStyleColor();
  };
  if (!decoders_->complete) {
    disabledText(tr("Decoders are starting"));
  } else if (names.empty()) {
    disabledText(tr("No decoders yet"));
  }
  if (ui.decodersWait) {
    for (const auto& [name, settings] : ui.loadedDecoderSetup) {
      std::string shown = display_text::displayName(name);
      std::ranges::replace(shown, '_', ' ');
      disabledText(std::format("{}: {}", shown, tr("waiting for decoders")));
    }
  } else if (!names.empty()) {
    added = drawDecoderPicker(ui);
  }

  for (std::size_t i = 0; i < ui.decoders.size(); ++i) {
    const std::string idBefore = ui.decoders[i].id();
    ImGui::PushID(idBefore.c_str());
    const std::string header = std::format("{}###decoder", gd::decoderBarName(ui.decoders, i, decoderRegistry()));
    const ImGuiID headerId = ImGui::GetID("###decoder");
    ImGuiWindow* const window = ImGui::GetCurrentWindow();
    const float removeWidth = ImGui::CalcTextSize(tr("Remove")).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    const float rightEdge = window->WorkRect.Max.x;
    window->WorkRect.Max.x = rightEdge - removeWidth - ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SetNextItemOpen(false, ImGuiCond_Once);
    const bool open = ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_AllowOverlap);
    window->WorkRect.Max.x = rightEdge;
    const float headerY = ImGui::GetItemRectMin().y;
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorScreenPos(ImVec2(rightEdge - removeWidth, headerY));
    if (ImGui::Button(tr("Remove"))) {
      removeIndex = static_cast<int>(i);
      ImGui::GetStateStorage()->SetInt(headerId, -1);
    }
    if (open) {
      const DecoderSettingsChange one = drawDecoderSettings(ui, i, channels);
      change.setup = change.setup || one.setup;
      change.presentation = change.presentation || one.presentation;
    }
    ImGui::PopID();
    if (ui.decoders[i].id() != idBefore) {
      ImGui::PushID(ui.decoders[i].id().c_str());
      ImGui::GetStateStorage()->SetInt(ImGui::GetID("###decoder"), open ? 1 : 0);
      ImGui::PopID();
    }
  }
  if (removeIndex >= 0) {
    ui.decoders.erase(ui.decoders.begin() + removeIndex);
    ui.laneOrder.removeDecoder(static_cast<std::size_t>(removeIndex));
    ui.lanes.annotations.removeDecoder(static_cast<std::size_t>(removeIndex));
    change.setup = true;
  }

  change.setup = change.setup || added;
  if (!change.setup && !change.presentation) return;
  for (auto& [sessionId, candidate] : sessionUi_) {
    if (&candidate == &ui) {
      applyDecoderSettingsChange(sessionId, ui, change);
      break;
    }
  }
}

}
