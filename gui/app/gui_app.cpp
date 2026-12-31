/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <device_label.h>
#include <docking_layout.h>
#include <frame_render.h>
#include <trigger_sentence.h>
#include <unsaved_mark.h>
#include <whole_file.h>
#include <zoom_level.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <format>
#include <thread>
#include <utility>

#include "path_text.h"
#include "platform_services.h"
#include "session_waveform.h"
#include "system_resources.h"
#include "tr.h"

namespace bitoscope::gui {

using display_text::pathText;

namespace {

constexpr std::size_t kLogCapacity = 2000;

constexpr std::chrono::milliseconds kEndPauseWithoutWindow{50};

}

GuiApp::GuiApp(PlatformServices& platform, const gui_prefs::StartupPreferences& startup)
    : platform_(platform),
      logger_(kLogCapacity),
      prefs_(startup.preferences),
      settings_(startup, logger_, *fileWorker_, [this](std::string text) { return tell(std::move(text)); }),
      language_(platform, logger_, *fileWorker_, prefs_),
      look_(platform, logger_, *fileWorker_, prefs_),
      logPanel_(kLogCapacity),
      newSession_(
        platform, logger_, devices_,
        [this](const std::string& driver, const ipc::DeviceInfo& device) { createSessionFor(driver, device); },
        [this](std::string title, std::string text) { messages_.tell(std::move(title), std::move(text)); }),
      firmware_({platform, logger_, eventQueue_, *fileWorker_, sessions_, devices_}),
      fileDialogs_(*fileWorker_, logger_),
      replaceQuestions_(sessions_, logger_),
      savedTriggers_(partsOfSavedTriggers()) {
#ifdef NDEBUG
  noWaitThread_.emplace([this](std::string_view call) {
    logger_.logf(log::LogLevel::error, "gui", "Window's thread may wait for another program: {}", call);
  });
#else
  noWaitThread_.emplace();
#endif
  sessions_ = gui_session::SessionList::fromNames(prefs_.sessionPanels);
  restoreRemaining_ = prefs_.openSessionFiles.files;
  restoreSelect_ = gui_prefs::selectedOpenSessionFile(prefs_.openSessionFiles);
  restoreRunning_ = !restoreRemaining_.empty();
  for (const auto& session : sessions_.sessions()) {
    SessionUi& ui = uiOf(session.id);
    const auto saved = prefs_.sessionPanelStates.find(session.name);
    if (saved != prefs_.sessionPanelStates.end()) {
      ui.device = saved->second.device;
      ui.propertiesPanel =
        gui_session::PropertiesPanel(saved->second.propertiesOpen, saved->second.propertiesView);
      ui.propertiesWidth = static_cast<float>(saved->second.propertiesWidth.value_or(0));
      ui.lanePinSide = saved->second.lanePinSide;
      ui.triggerDiagram.open = saved->second.timingOpen;
      ui.triggerDiagram.graphShown = saved->second.patternGraph;
      ui.triggerDiagram.height = static_cast<float>(saved->second.timingHeight.value_or(0));
      if (!saved->second.trigger.empty()) {
        if (auto kept = trigger_file::parseDraftTrigger(saved->second.trigger)) {
          ui.edited.trigger = std::move(*kept);
        } else {
          logger_.logf(log::LogLevel::warning, "gui", "{}: saved trigger could not be read: {}", session.name,
                       trigger_file::problemText(kept.error()));
        }
      }
      ui.edited.home.path = saved->second.triggerPath;
      ui.edited.home.fromFile = saved->second.triggerFromFile;
      const auto kept = [this, &session](const std::string& text) -> std::optional<trigger_file::TriggerFile> {
        if (text.empty()) return std::nullopt;
        auto read = trigger_file::parseDraftTrigger(text);
        if (read) return std::move(*read);
        logger_.logf(log::LogLevel::warning, "gui", "{}: saved trigger could not be read: {}", session.name,
                     trigger_file::problemText(read.error()));
        return std::nullopt;
      };
      ui.edited.home.file = kept(saved->second.triggerFile);
      ui.edited.home.loaded =
        saved->second.triggerLoaded.empty() ? ui.edited.home.file : kept(saved->second.triggerLoaded);
      ui.storedTrigger = StoredTrigger{saved->second, ui.edited.trigger, ui.edited.home};
      if (saved->second.deviceIdentity) {
        devices_.restore(session.id, *saved->second.deviceIdentity);
      }
    }
  }

  deviceEvents_.onPropertiesRefused = [this](std::string_view driverDeviceId, std::string_view facet,
                                              const std::string& reason) {
    for (auto& [id, ui] : sessionUi_) {
      if (ui.deviceProperties.isOf(driverDeviceId)) ui.deviceProperties.refused(std::string(facet), facet, reason);
    }
  };
  deviceEvents_.onOutputsStopped = [this](std::string_view driverDeviceId, const gui_properties::StopOutputs& answer) {
    const auto panel = sessionUi_.find(answer.panel);
    const gui_session::Session* session = sessions_.find(answer.panel);
    if (panel != sessionUi_.end() && session != nullptr && panel->second.deviceProperties.isOf(driverDeviceId)) {
      panel->second.deviceProperties.outputsStopped(answer, session->name);
    }
  };
  memory_ = std::make_shared<capture::MemoryLedger>(makeSystemMemoryProbe());
  blockSource_ = makeSystemBlockSource();

  const std::uint32_t hardwareThreads = std::thread::hardware_concurrency();
  const std::uint32_t renderLanes = gui_waveform_frame::renderLanes(hardwareThreads);
  if (renderLanes > 1) {
    auto pool = gui_task_pool::TaskPool::create(renderLanes - 1);
    if (pool) {
      renderPool_ = std::move(*pool);
      logger_.logf(log::LogLevel::info, "gui",
                   "Waveform draws its channels on {} threads ({} hardware threads reported)",
                   renderLanes, hardwareThreads);
    } else {
      logger_.logf(log::LogLevel::warning, "gui",
                   "Waveform draws its channels on one thread: {}", pool.error());
    }
  }
  captureEvents_.onStarted = [this](std::uint64_t run, std::uint32_t, std::string_view driverDeviceId, std::uint64_t id) {
    gui_session::SessionId session = 0;
    if (runOwner(run, &session) != nullptr) {
      const gui_session::Session* s = sessions_.find(session);
      logger_.logf(log::LogLevel::info, "capture", "{}: started on {} (capture id {:#018x})",
                   s != nullptr ? s->name : std::to_string(session), driverDeviceId, id);
    }
  };
  captureEvents_.onWarning = [this](std::uint64_t run, std::uint32_t, const acquisition::AcquireWarning& warning) {
    gui_session::SessionId session = 0;
    if (runOwner(run, &session) != nullptr) {
      const gui_session::Session* s = sessions_.find(session);
      logger_.logf(log::LogLevel::warning, "capture", "{}: {}", s != nullptr ? s->name : std::to_string(session),
                   warning.text);
      if (warning.kind == acquisition::AcquireWarning::Kind::NotStopped) {
        messages_.tell(tr("Capture"), warning.text);
      }
    }
  };
  captureEvents_.onProgress = [this](std::uint64_t run, std::uint32_t, std::uint64_t,
                                     const acquisition::Progress& progress) {
    if (SessionUi* ui = runOwner(run)) {
      ui->capture.progress(run, progress);
      if (ui->capture.run() == run) ui->armedCounts.counted(progress.counts);
    }
  };
  captureEvents_.onStepCounts = [this](std::uint64_t run, std::uint32_t, const trigger_row::StepCounts& counts) {
    SessionUi* ui = runOwner(run);
    if (ui != nullptr && ui->capture.run() == run) ui->armedCounts.counted(counts);
  };
  captureEvents_.onRetrying = [this](std::uint64_t run, std::uint32_t, const acquisition::AcquireRetry& retry) {
    gui_session::SessionId session = 0;
    if (SessionUi* ui = runOwner(run, &session)) {
      ui->capture.retrying(run, retry);
      const gui_session::Session* s = sessions_.find(session);
      logger_.logf(log::LogLevel::warning, "capture", "{}: start was lost ({}); starting again, attempt {} of {}",
                   s != nullptr ? s->name : std::to_string(session), retry.lost, retry.attempt,
                   retry.attempts_allowed);
    }
  };
  captureEvents_.onStoppedEmpty = [this](std::uint64_t run) {
    gui_session::SessionId session = 0;
    if (SessionUi* ui = runOwner(run, &session)) {
      ui->capture.stoppedEmpty(run);
    }
  };
  captureEvents_.onCaptureFinished =
    [this](std::uint64_t run, const std::expected<acquisition::SessionResult, std::string>& result) {
      captureFinished(run, result);
    };
  decodeEvents_.onDecoderResult =
    [this](std::uint64_t run, std::size_t decoderIndex,
           const std::expected<std::shared_ptr<const gui_decode::DecodedAnnotations>, std::string>& result) {
      decoderResultReceived(run, decoderIndex, result);
    };
  decodeEvents_.onDecoderChecked = [this](std::uint64_t run, std::size_t decoderIndex,
                                           const std::optional<std::string>& refusal) {
    decoderChecked(run, decoderIndex, refusal);
  };
  decodeEvents_.onDecoderOverBudget = [this](std::uint64_t run, std::size_t decoderIndex) {
    if (const auto owner = decodeRunOwner(run)) owner->lanes->decodes.overBudget(run, decoderIndex);
  };
  decodeEvents_.onDecodersReady = [this](const std::shared_ptr<const gui_decode::DecoderCatalog>& catalog) {
    decodersReady(catalog);
  };
  decodeEvents_.onDecodeRunEnded = [this](std::uint64_t run) {
    goOnWithStarts([run](gui_capture::StartFlow& flow) { return flow.runEnded(run); });
  };
  memoryEvents_.onFreed = [this](std::uint64_t number) {
    goOnWithStarts([number](gui_capture::StartFlow& flow) { return flow.freed(number); });
  };
  decodeEvents_.onDecoderProgress = [this](std::uint64_t run, std::size_t decoderIndex,
                                            const gui_decode::DecodeProgress& progress) {
    decoderProgressReceived(run, decoderIndex, progress);
  };
}

SavedTriggerPanel::Parts GuiApp::partsOfSavedTriggers() {
  return {.platform = platform_,
          .logger = logger_,
          .files = *fileWorker_,
          .dialogs = fileDialogs_,
          .sessions = sessions_,
          .triggerOf = [this](gui_session::SessionId id) -> EditedTrigger* {
            const auto ui = sessionUi_.find(id);
            return ui == sessionUi_.end() ? nullptr : &ui->second.edited;
          },
          .locked = [this](gui_session::SessionId id) { return runsOrRepeats(uiOf(id)); },
          .laneNames = [this](gui_session::SessionId id) { return givenLaneNames(uiOf(id)); },
          .takenFromSignal = [this](gui_session::SessionId id) {
            SessionUi& ui = uiOf(id);
            if (ui.pieceTake) ui.pieceTake->close();
            showTriggerView(ui);
          },
          .storeSettings = [this] { savePreferencesNow(); },
          .failed = [this](const std::string& text) { triggerFailed(text); }};
}

void GuiApp::triggerFailed(const std::string& text) {
  logger_.log(log::LogLevel::error, "trigger", text);
  tell(text);
}

void GuiApp::startDevices() {
  devices_.start(hostOfDrivers(platform_.executableDirectory() / "drivers", eventQueue_, logger_,
                               [this](std::string_view driverDeviceId, const ipc::FacetEvent& event) {
                                 captureEnds_.onFacetEvent(driverDeviceId, event);
                                 firmware_.onFacetEvent(driverDeviceId, event);
                               }));
}

void GuiApp::followNamesOfDevices() {
  for (const gui_session::Session& session : sessions_.sessions()) {
    if (!session.device) {
      continue;
    }
    const auto ui = sessionUi_.find(session.id);
    if (ui == sessionUi_.end() || !ui->second.openedFrom.empty()) {
      continue;
    }
    if (std::optional<std::string> label = gui_devices::openedDeviceLabel(devices_.router(), *session.device)) {
      ui->second.device = std::move(*label);
    }
  }
}

std::string GuiApp::disabledReasonText(const gui_session::DeviceDisabledReason& reason) {
  switch (reason.kind) {
  case gui_session::DeviceReasonKind::Busy:
    return trf("Device in use by {} until its capture ends", reason.detail);
  case gui_session::DeviceReasonKind::Lost:
    return trf("Device lost: {}", reason.detail);
  case gui_session::DeviceReasonKind::Waiting:
    return trf("Waiting for device: {}", reason.detail);
  case gui_session::DeviceReasonKind::NoDevice:
    return tr("No device: make new session to choose one");
  case gui_session::DeviceReasonKind::Connecting:
    return tr("Connecting to device...");
  case gui_session::DeviceReasonKind::OpenedFromFile:
    return trf("Opened from file, with no device: {}", reason.detail);
  case gui_session::DeviceReasonKind::Updating:
    return tr("Firmware update runs on device");
  }
  return {};
}

GuiApp::SessionUi& GuiApp::uiOf(gui_session::SessionId id) {
  if (const auto found = sessionUi_.find(id); found != sessionUi_.end()) {
    return found->second;
  }
  const DevicePropertiesPanel::Parts parts{devices_, logger_, [this] { return look_.dark(); },
                                           [this](std::string message) { status(std::move(message)); }};
  return sessionUi_.try_emplace(id, parts, id).first->second;
}

GuiApp::~GuiApp() {
  shutdown();
  noWaitThread_.reset();
  devices_.letGo();
}

void GuiApp::configure(float dpiScale) {
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.ConfigWindowsMoveFromTitleBarOnly = true;
#ifdef NDEBUG
  io.ConfigDebugHighlightIdConflicts = false;
#endif
  io.IniFilename = nullptr;
  if (!prefs_.dockingLayout.empty()) {
    ImGui::LoadIniSettingsFromMemory(prefs_.dockingLayout.data(), prefs_.dockingLayout.size());
    layoutFromPreferences_ = true;
  }

  io.Fonts->AddFontDefaultVector();

  look_.start(dpiScale);
  logger_.logf(log::LogLevel::info, "gui", "Theme: {}, docking layout: {}",
               prefs_.themeMode == gui_prefs::ThemeMode::System  ? "System"
               : prefs_.themeMode == gui_prefs::ThemeMode::Light ? "Light"
                                                                 : "Dark",
               layoutFromPreferences_ ? "from preferences" : "default");

  const std::filesystem::path assets = platform_.executableDirectory() / "assets";
  logger_.logf(log::LogLevel::info, "gui", "Assets: {}", pathText(assets));
  look_.loadIcons(assets);
  language_.start(assets);
  savedTriggers_.start(assets);

  look_.loadFont();

  startDecoders();
  startDevices();
  continueRestore();
  if (settings_.fileWasUnreadable()) {
    savePreferencesNow();
  }
}

void GuiApp::setThemeMode(gui_prefs::ThemeMode mode) {
  if (changePreference(&gui_prefs::Preferences::themeMode, mode)) {
    look_.preferencesChanged();
  }
}

void GuiApp::toggleFullScreen() {
  const bool entering = !platform_.isFullScreen();
  platform_.setFullScreen(entering);
  logger_.log(log::LogLevel::info, "gui",
             entering ? "Entered full screen" : "Left full screen");
  savePreferencesNow();
}

void GuiApp::chooseFontChoice(gui_prefs::FontChoice choice) {
  if (changePreference(&gui_prefs::Preferences::fontChoice, choice)) {
    look_.loadFont();
  }
}

void GuiApp::setZoomPercent(std::int32_t percent) {
  if (changePreference(&gui_prefs::Preferences::zoomPercent, gui_prefs::clampZoomPercent(percent))) {
    look_.preferencesChanged();
  }
}

void GuiApp::zoomIn() {
  setZoomPercent(gui_prefs::zoomIn(prefs_.zoomPercent));
}

void GuiApp::zoomOut() {
  setZoomPercent(gui_prefs::zoomOut(prefs_.zoomPercent));
}

void GuiApp::resetZoom() {
  setZoomPercent(gui_prefs::kZoomDefaultPercent);
}

void GuiApp::beginFrame() {
  look_.refresh();
  pumpBackground();
  logPanel_.beginFrame();
}

void GuiApp::setWakeCallback(std::function<void()> wake) {
  eventQueue_.setWakeCallback(std::move(wake));
}

bool GuiApp::captureRunning() const {
  for (const auto& [id, ui] : sessionUi_) {
    if (ui.run) {
      return true;
    }
  }
  return false;
}

std::string GuiApp::windowTitle(std::string_view base) const {
  return gui_capture::windowTitleText(base, gui_capture::windowUnsavedMark(closingPanels()));
}

bool GuiApp::captureAdvanced() {
  bool advanced = false;
  for (auto& [id, ui] : sessionUi_) {
    if (!ui.run) {
      continue;
    }
    if (!ui.waveform || ui.waveform->sources.snapshotAdvanced()) {
      advanced = true;
    }
  }
  return advanced;
}

std::vector<GuiApp::PanelCaptureStatus> GuiApp::panelCaptureStatuses() const {
  std::vector<PanelCaptureStatus> out;
  for (const auto& session : sessions_.sessions()) {
    const auto ui = sessionUi_.find(session.id);
    if (ui != sessionUi_.end()) {
      out.push_back(PanelCaptureStatus{session.name, gui_capture::captureStatusOf(ui->second.capture)});
    }
  }
  return out;
}

std::vector<gui_trigger::ShownTrigger> GuiApp::panelTriggers() const {
  std::vector<gui_trigger::ShownTrigger> out;
  for (const auto& session : sessions_.sessions()) {
    const auto ui = sessionUi_.find(session.id);
    if (ui == sessionUi_.end()) continue;
    const trigger_file::TriggerFile& trigger = ui->second.edited.trigger;
    out.push_back({session.name, trigger_file::writeTrigger(trigger),
                   shownSentence(ui->second),
                   ui->second.edited.hasUnsavedChanges(), savedTriggers_.listedTexts(), {}, {},
                   std::nullopt, {}, {}, std::nullopt, std::nullopt, placeText(ui->second)});
    for (const auto& problem : ui->second.edited.view.texts.problems()) {
      out.back().problems.push_back(problem ? problem->text : std::string());
    }
    out.back().items = ui->second.edited.view.itemsShown;
    const gui_trigger::MatchBoxText box = matchBoxTextOf(ui->second);
    for (const std::string* line : {&box.title, &box.detail, &box.hint}) {
      if (!line->empty()) out.back().matches.push_back(*line);
    }
    out.back().status = captureStatusText(session.id);
    out.back().counts = ui->second.armedCounts.cardTexts(language_.translator());
    if (const auto at = waitsAtStep(ui->second)) out.back().waitsAt = static_cast<std::uint32_t>(*at);
    if (const std::string& lines = ui->second.edited.view.linesNote; !lines.empty()) out.back().note.push_back(lines);
    if (const auto note = keepNoteOf(ui->second, language_.translator())) {
      out.back().note.push_back(note->text);
      if (!note->button.empty()) out.back().note.push_back(note->button);
    }
    const TriggerDiagramState& diagram = ui->second.triggerDiagram;
    if (!diagram.open) continue;
    if (const auto& take = ui->second.pieceTake; take && take->isOpen()) {
      gui_trigger::ShownTrigger::Take& taken = out.back().take.emplace();
      const gui_trigger::PieceShown shown = take->shown(std::chrono::steady_clock::now());
      for (std::size_t line = 0; shown.piece != nullptr && line < take->lines().size(); ++line) {
        taken.lines.push_back(std::format("{} {}: {}", take->isChosen(line) ? '+' : '-', take->lines()[line].name,
                                          edgeCountText(shown.piece->lines[line].edgeCount)));
      }
      taken.text = pieceTakeText(ui->second);
      taken.ready = shown.canUse;
    }
    gui_trigger::ShownTrigger::Diagram& shown = out.back().diagram.emplace();
    if (diagram.graphShown) {
      shown.graph = triggerGraphReport(diagram.graph, waitsAtStep(ui->second), ui->second.edited.view.marks.selected());
      shown.tip = diagram.graph.tip;
      continue;
    }
    for (const gui_trigger::DiagramRow& row : diagram.diagram.rows) shown.rows.push_back(row.name);
    shown.help = diagram.help;
    shown.tip = diagram.tip;
    shown.problem = diagram.typing ? diagram.typing->problem : diagram.refusal;
    shown.ghost = ghostShown(diagram);
  }
  return out;
}

bool GuiApp::asyncWorkInFlight() const {
  for (const auto& [id, ui] : sessionUi_) {
    if (ui.repeat.on() && !ui.run) {
      return true;
    }
  }
  if (matchesNeedPolling()) {
    return true;
  }
  const bool timeLimitComesDueWithoutEvent = closeFlow_.leaving();
  return fileDialogs_.waiting() || timeLimitComesDueWithoutEvent;
}

bool GuiApp::wantsMoreFrames() const {
  if (ImGui::GetCurrentContext() == nullptr) {
    return false;
  }
  const ImGuiIO& io = ImGui::GetIO();
  for (const bool down : io.MouseDown) {
    if (down) {
      return true;
    }
  }
  const double nowMs = ImGui::GetTime() * 1000.0;
  for (const auto& [id, ui] : sessionUi_) {
    if (ui.waveform && (ui.waveform->laneGlide.wantsFrames(nowMs) || ui.waveform->sources.summaryGoesOn())) {
      return true;
    }
  }
  return ImGui::IsAnyItemActive();
}

bool GuiApp::pumpBackground() {
  bool changed = false;
  look_.logProblems();
  if (WaveformRenderer* renderer = platform_.waveformRenderer()) {
    for (const std::string& problem : renderer->takeProblems()) {
      logger_.log(log::LogLevel::error, "gui", problem);
    }
  }
  const std::size_t events = closeFlow_.ending()
                               ? eventQueue_.drain()
                               : eventQueue_.drain(devices_.listener(), firmware_.listener(), deviceEvents_,
                                                   captureEvents_, decodeEvents_, memoryEvents_);
  if (events != 0) {
    followNamesOfDevices();
    changed = true;
  }
  followLiveDecodes();
  if (pumpNextShown()) {
    changed = true;
  }
  if (pumpRepeat()) {
    changed = true;
  }
  if (!closeFlow_.ending() && devices_.listAgain(newSession_.isOpen())) {
    changed = true;
  }
  if (pumpMatches()) {
    changed = true;
  }
  if (pumpSignalTakes()) {
    changed = true;
  }
  if (fileDialogs_.showNext()) {
    changed = true;
  }
  if (saveBeforeStart()) {
    changed = true;
  }
  if (firmware_.update(closeFlow_.leaving())) {
    changed = true;
  }
  if (closeFlow_.active() && advanceCloseFlow()) {
    changed = true;
  }
  if (logPanel_.take(logger_.ring())) {
    changed = true;
  }
  return changed;
}

void GuiApp::chooseLanguage(std::string preference) {
  prefs_.language = std::move(preference);
  savePreferencesNow();
  language_.preferenceChanged();
}

void GuiApp::storeTrigger(const SessionUi& ui, gui_prefs::SessionPanelState& state) {
  const gui_trigger::TriggerHome& home = ui.edited.home;
  if (const auto& untouched = ui.storedTrigger;
      untouched && untouched->trigger == ui.edited.trigger && untouched->home == home) {
    state.trigger = untouched->asStored.trigger;
    state.triggerPath = untouched->asStored.triggerPath;
    state.triggerFromFile = untouched->asStored.triggerFromFile;
    state.triggerFile = untouched->asStored.triggerFile;
    state.triggerLoaded = untouched->asStored.triggerLoaded;
    return;
  }
  if (ui.edited.trigger != trigger_file::TriggerFile{}) state.trigger = trigger_file::writeTrigger(ui.edited.trigger);
  state.triggerPath = home.path;
  state.triggerFromFile = home.fromFile;
  if (home.file) state.triggerFile = trigger_file::writeTrigger(*home.file);
  if (home.loaded && home.loaded != home.file) state.triggerLoaded = trigger_file::writeTrigger(*home.loaded);
}

gui_prefs::Preferences GuiApp::currentPreferences() {
  gui_prefs::Preferences prefs = prefs_;
  prefs.formatVersion = (std::max)(prefs_.formatVersion, gui_prefs::kCurrentFormatVersion);
  prefs.fullScreen = platform_.isFullScreen();
  prefs.systemThemeDark = look_.systemIsDark();
  if (const auto cursor = platform_.systemCursor()) {
    prefs.systemCursorTheme = cursor->theme;
    prefs.systemCursorSize = cursor->size;
  }
  if (auto placement = platform_.windowPlacement()) {
    prefs.windowPlacements[platform_.windowSystem()] = *placement;
  }
  prefs.sessionPanels = sessions_.persistentNames();
  prefs.sessionPanelStates.clear();
  std::vector<std::string> tabFiles;
  for (const auto& session : sessions_.sessions()) {
    tabFiles.push_back(sessionFileOf(session.id));
  }
  const std::optional<gui_session::SessionId> activeTab = sessions_.active();
  const std::string selectedFile = restoreRunning_ && restoreSelect_ ? *restoreSelect_
                                   : activeTab                      ? sessionFileOf(*activeTab)
                                                                    : std::string();
  std::vector<std::string> pendingFiles = restoreRemaining_;
  for (const std::filesystem::path& file : filesBeingOpened_) {
    pendingFiles.push_back(pathText(file));
  }
  for (std::string& file : filesNotOpened_.keptForNextStart()) {
    pendingFiles.push_back(std::move(file));
  }
  prefs.openSessionFiles = gui_prefs::openSessionFilesFor(tabFiles, pendingFiles, selectedFile);
  for (const auto& session : sessions_.sessions()) {
    const auto ui = sessionUi_.find(session.id);
    if (ui == sessionUi_.end() || !session.openedFrom.empty()) {
      continue;
    }
    gui_prefs::SessionPanelState state;
    state.device = ui->second.device;
    if (const gui_session::DeviceIdentity* device = sessions_.device(session.id)) {
      state.deviceIdentity = *device;
    }
    state.propertiesOpen = ui->second.propertiesPanel.isShown();
    state.propertiesView = ui->second.propertiesPanel.selectedView();
    if (ui->second.propertiesWidth >= 1.0f) {
      state.propertiesWidth = static_cast<std::int32_t>(std::lround(ui->second.propertiesWidth));
    }
    state.lanePinSide = ui->second.lanePinSide;
    state.timingOpen = ui->second.triggerDiagram.open;
    state.patternGraph = ui->second.triggerDiagram.graphShown;
    if (ui->second.triggerDiagram.height >= 1.0f) {
      state.timingHeight = static_cast<std::int32_t>(std::lround(ui->second.triggerDiagram.height));
    }
    storeTrigger(ui->second, state);
    prefs.sessionPanelStates.emplace(session.name, std::move(state));
  }
  std::size_t size = 0;
  const char* ini = ImGui::SaveIniSettingsToMemory(&size);
  prefs.dockingLayout.assign(ini, size);
  const bool everyOpenFileHasItsTab = !restoreRunning_;
  if (everyOpenFileHasItsTab) {
    prefs.dockingLayout = gui_prefs::layoutWithoutWindows(prefs.dockingLayout, [this](std::string_view window) {
      return window.starts_with(kSessionWindows) &&
             std::ranges::none_of(sessions_.sessions(), [window](const gui_session::Session& session) {
               return window.substr(kSessionWindows.size()) == session.name;
             });
    });
  }
  return prefs;
}

void GuiApp::savePreferencesNow() {
  if (settings_.haveFile()) {
    prefs_ = currentPreferences();
  }
  settings_.store(prefs_);
}

void GuiApp::fileWorkFailed(std::string_view name, const std::string& why) {
  logger_.logf(log::LogLevel::error, "file", "{}: {}", name.empty() ? "work on file failed" : name, why);
  tell(name.empty() ? trf("File could not be read: {}", why) : trf("{} was not written: {}", name, why));
}

void GuiApp::status(std::string message) {
  logger_.logf(log::LogLevel::info, "gui", "{}", message);
}

std::array<float, 4> GuiApp::clearColor() const {
  const ImVec4& c = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
  return {c.x, c.y, c.z, 1.0f};
}

void GuiApp::shutdown() {
  if (!closeConfirmed_) {
    requestAppEnd();
  }
  while (!closeConfirmed_) {
    eventQueue_.waitForEvent(kEndPauseWithoutWindow);
    pumpBackground();
  }
  endDecoders();
  devices_.letGoUnlessStillEnding();
  fileWorker_.reset();
  for (auto& [id, ui] : sessionUi_) {
    retireWaveform(ui);
  }
  look_.forgetTextures();
}

}
