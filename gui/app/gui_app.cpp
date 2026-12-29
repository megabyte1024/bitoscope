/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <device_label.h>
#include <docking_layout.h>
#include <display_text_file.h>
#include <frame_render.h>
#include <host_device_lost_adapter.h>
#include <language_choice.h>
#include <pipe_device_host.h>
#include <plugin_stderr_line.h>
#include <trigger_sentence.h>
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

using Then = gui_file_work::FileWorker::Then;

constexpr std::size_t kLogCapacity = 2000;

constexpr float kIconSizeBase = 20.0f;

constexpr std::chrono::milliseconds kEndPauseWithoutWindow{50};

std::vector<std::string> iconNames() {
  std::vector<std::string> names;
  for (std::size_t i = 0; i < kIconCount; ++i) {
    names.emplace_back(iconFileName(static_cast<Icon>(i)));
  }
  return names;
}

}

GuiApp::GuiApp(PlatformServices& platform, gui_prefs::StartupPreferences startup)
    : platform_(platform),
      logger_(kLogCapacity),
      logView_(kLogCapacity),
      icons_(iconNames(),
             gui_icons::TextureCallbacks{
               [&platform](const svg_raster::RgbaImage& image)
                 -> std::expected<gui_icons::TextureHandle, std::string> {
                 auto texture = platform.createTexture(image.width, image.height, image.pixels);
                 if (!texture) {
                   return std::unexpected(texture.error());
                 }
                 return static_cast<gui_icons::TextureHandle>(*texture);
               },
               [&platform](gui_icons::TextureHandle texture) {
                 platform.destroyTexture(static_cast<ImTextureID>(texture));
               }}) {
#ifdef NDEBUG
  noWaitThread_.emplace([this](std::string_view call) {
    logger_.logf(log::LogLevel::error, "gui", "Window's thread may wait for another program: {}", call);
  });
#else
  noWaitThread_.emplace();
#endif
  setTranslator(&translator_);

  if (!startup.fileFound) {
    logger_.log(log::LogLevel::info, "gui", "No preferences file yet: starting with defaults");
  } else if (startup.problem) {
    logger_.logf(log::LogLevel::warning, "gui",
                 "Preferences file could not be used, starting with defaults: {}",
                 *startup.problem);
  }
  for (const std::string& warning : startup.warnings) {
    logger_.logf(log::LogLevel::warning, "gui", "Preferences: {}", warning);
  }
  preferencesUnreadable_ = startup.problem.has_value();
  if (!startup.file.empty()) {
    preferencesStore_ = std::make_shared<gui_prefs::PreferencesStore>(startup);
  }
  prefs_ = std::move(startup.preferences);
  if (startup.fileFound && !startup.problem) {
    preferencesInFile_ = prefs_;
  }
  sessions_ = gui_session::SessionList::fromNames(prefs_.sessionPanels);
  restoreRemaining_ = prefs_.openSessionFiles.files;
  restoreSelect_ = gui_prefs::selectedOpenSessionFile(prefs_.openSessionFiles);
  restoreRunning_ = !restoreRemaining_.empty();
  for (const auto& session : sessions_.sessions()) {
    SessionUi& ui = sessionUi_[session.id];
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
          ui.trigger = std::move(*kept);
        } else {
          logger_.logf(log::LogLevel::warning, "gui", "{}: saved trigger could not be read: {}", session.name,
                       trigger_file::problemText(kept.error()));
        }
      }
      ui.triggerHome.path = saved->second.triggerPath;
      ui.triggerHome.fromFile = saved->second.triggerFromFile;
      const auto kept = [this, &session](const std::string& text) -> std::optional<trigger_file::TriggerFile> {
        if (text.empty()) return std::nullopt;
        auto read = trigger_file::parseDraftTrigger(text);
        if (read) return std::move(*read);
        logger_.logf(log::LogLevel::warning, "gui", "{}: saved trigger could not be read: {}", session.name,
                     trigger_file::problemText(read.error()));
        return std::nullopt;
      };
      ui.triggerHome.file = kept(saved->second.triggerFile);
      ui.triggerHome.loaded =
        saved->second.triggerLoaded.empty() ? ui.triggerHome.file : kept(saved->second.triggerLoaded);
      ui.storedTrigger = StoredTrigger{saved->second, ui.trigger, ui.triggerHome};
      if (saved->second.deviceIdentity) {
        router_.restoreSession(session.id, *saved->second.deviceIdentity);
      }
    }
  }

  eventHandlers_.onDriversFound = [this](const std::filesystem::path& directory,
                                         const std::vector<std::string>& drivers) {
    applyRouterOutput(router_.driversFound(directory, drivers));
  };
  eventHandlers_.onDevicesListed =
    [this](std::string_view driver, const std::expected<ipc::DeviceList, std::string>& list) {
      applyRouterOutput(router_.devicesListed(driver, list));
    };
  eventHandlers_.onDeviceAppeared = [this](std::string_view driver, const ipc::DeviceInfo& device) {
    applyRouterOutput(router_.deviceAppeared(driver, device));
  };
  eventHandlers_.onDeviceLost = [this](std::string_view driver, std::string_view deviceId,
                                       std::string_view reason) {
    applyRouterOutput(router_.deviceLost(driver, deviceId, reason));
  };
  eventHandlers_.onWatchEnded = [this](std::string_view driver, std::string_view reason) {
    applyRouterOutput(router_.watchEnded(driver, reason));
  };
  eventHandlers_.onDeviceOpened =
    [this](std::string_view driver, std::string_view deviceId,
           const std::expected<host::OpenedDevice, host::OpenRefusal>& opened) {
      applyRouterOutput(router_.deviceOpened(driver, deviceId, opened));
    };
  eventHandlers_.onPropertiesRefused = [this](std::string_view driverDeviceId, std::string_view facet,
                                              const std::string& reason) {
    for (auto& [id, ui] : sessionUi_) {
      if (ui.abilities.driverDeviceId() == driverDeviceId) propertyRefused(ui, std::string(facet), facet, reason);
    }
  };
  eventHandlers_.onOutputsStopped = [this](std::string_view driverDeviceId, const gui_properties::StopOutputs& answer) {
    outputsStopped(driverDeviceId, answer);
  };
  eventHandlers_.onFirmwareDeviceOpened =
    [this](std::string_view driverDeviceId, const std::expected<host::OpenedDevice, host::OpenRefusal>& opened) {
      firmwareDeviceOpened(driverDeviceId, opened);
    };
  eventHandlers_.onHostDeviceLost = [this](std::string_view driverDeviceId, std::uint64_t opening,
                                           std::string_view reason) {
    applyRouterOutput(router_.hostDeviceLost(driverDeviceId, opening, reason));
  };
  eventHandlers_.onDriverClosed = [this](std::string_view driverDeviceId, std::uint64_t opening,
                                         std::string_view reason) {
    applyRouterOutput(router_.driverClosed(driverDeviceId, opening, reason));
  };
  eventHandlers_.onOpenProgress = [this](std::string_view driverDeviceId, const ipc::OpenProgress& progress) {
    applyRouterOutput(router_.progressReported(driverDeviceId, progress));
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
  eventHandlers_.onStarted = [this](std::uint64_t run, std::uint32_t, std::string_view driverDeviceId, std::uint64_t id) {
    gui_session::SessionId session = 0;
    if (runOwner(run, &session) != nullptr) {
      const gui_session::Session* s = sessions_.find(session);
      logger_.logf(log::LogLevel::info, "capture", "{}: started on {} (capture id {:#018x})",
                   s != nullptr ? s->name : std::to_string(session), driverDeviceId, id);
    }
  };
  eventHandlers_.onWarning = [this](std::uint64_t run, std::uint32_t, const acquisition::AcquireWarning& warning) {
    gui_session::SessionId session = 0;
    if (runOwner(run, &session) != nullptr) {
      const gui_session::Session* s = sessions_.find(session);
      logger_.logf(log::LogLevel::warning, "capture", "{}: {}", s != nullptr ? s->name : std::to_string(session),
                   warning.text);
      if (warning.kind == acquisition::AcquireWarning::Kind::NotStopped) {
        tell(tr("Capture"), warning.text);
      }
    }
  };
  eventHandlers_.onProgress = [this](std::uint64_t run, std::uint32_t, std::uint64_t,
                                     const acquisition::Progress& progress) {
    if (SessionUi* ui = runOwner(run)) {
      ui->capture.progress(run, progress);
      if (ui->capture.run() == run) ui->armedCounts.counted(progress.counts);
    }
  };
  eventHandlers_.onStepCounts = [this](std::uint64_t run, std::uint32_t, const trigger_row::StepCounts& counts) {
    SessionUi* ui = runOwner(run);
    if (ui != nullptr && ui->capture.run() == run) ui->armedCounts.counted(counts);
  };
  eventHandlers_.onRetrying = [this](std::uint64_t run, std::uint32_t, const acquisition::AcquireRetry& retry) {
    gui_session::SessionId session = 0;
    if (SessionUi* ui = runOwner(run, &session)) {
      ui->capture.retrying(run, retry);
      const gui_session::Session* s = sessions_.find(session);
      logger_.logf(log::LogLevel::warning, "capture", "{}: start was lost ({}); starting again, attempt {} of {}",
                   s != nullptr ? s->name : std::to_string(session), retry.lost, retry.attempt,
                   retry.attempts_allowed);
    }
  };
  eventHandlers_.onStoppedEmpty = [this](std::uint64_t run) {
    gui_session::SessionId session = 0;
    if (SessionUi* ui = runOwner(run, &session)) {
      ui->capture.stoppedEmpty(run);
    }
  };
  eventHandlers_.onCaptureFinished =
    [this](std::uint64_t run, const std::expected<acquisition::SessionResult, std::string>& result) {
      captureFinished(run, result);
    };
  eventHandlers_.onDecoderResult =
    [this](std::uint64_t run, std::size_t decoderIndex,
           const std::expected<std::shared_ptr<const gui_decode::DecodedAnnotations>, std::string>& result) {
      decoderResultReceived(run, decoderIndex, result);
    };
  eventHandlers_.onDecoderChecked = [this](std::uint64_t run, std::size_t decoderIndex,
                                           const std::optional<std::string>& refusal) {
    decoderChecked(run, decoderIndex, refusal);
  };
  eventHandlers_.onDecoderOverBudget = [this](std::uint64_t run, std::size_t decoderIndex) {
    if (const auto owner = decodeRunOwner(run)) owner->lanes->decodes.overBudget(run, decoderIndex);
  };
  eventHandlers_.onDecodersReady = [this](const std::shared_ptr<const gui_decode::DecoderCatalog>& catalog) {
    decodersReady(catalog);
  };
  eventHandlers_.onDecodeRunEnded = [this](std::uint64_t run) {
    goOnWithStarts([run](gui_capture::StartFlow& flow) { return flow.runEnded(run); });
  };
  eventHandlers_.onMemoryFreed = [this](std::uint64_t number) {
    goOnWithStarts([number](gui_capture::StartFlow& flow) { return flow.freed(number); });
  };
  eventHandlers_.onDecoderProgress = [this](std::uint64_t run, std::size_t decoderIndex,
                                            const gui_decode::DecodeProgress& progress) {
    decoderProgressReceived(run, decoderIndex, progress);
  };
}

void GuiApp::startDevices() {
  const std::filesystem::path directory = platform_.executableDirectory() / "drivers";
  host::PipeDriverHostOptions options;
  options.driverDirectory = directory;
  options.onStderrLine = [this](std::string_view line) {
    const log::PluginStderrLine parsed = log::parsePluginStderrLine(line);
    logger_.log(parsed.level, "drivers", parsed.message);
  };
  options.onLog = [this](std::string_view driverDeviceId, const ipc::LogEvent& event) {
    const log::LogLevel level = event.level == ipc::LogLevel::error     ? log::LogLevel::error
                                : event.level == ipc::LogLevel::warning ? log::LogLevel::warning
                                : event.level == ipc::LogLevel::info    ? log::LogLevel::info
                                                                        : log::LogLevel::debug;
    logger_.logf(level, "drivers", "[{}] {}", driverDeviceId, event.message);
  };
  options.onNotice = [this](std::string_view, std::string_view notice) {
    logger_.logf(log::LogLevel::info, "drivers", "{}", notice);
  };
  options.onEndedByHost = [this](std::string_view driver) {
    logger_.logf(log::LogLevel::warning, "drivers", "{} did not answer: its program was ended", driver);
  };
  options.onDeviceLost = gui_events::makePostingHostDeviceLost(eventQueue_);
  options.onClosed = gui_events::makePostingDriverClosed(eventQueue_);
  options.onOpenProgress = gui_events::makePostingOpenProgress(eventQueue_);
  options.onFacetEvent = [this](std::string_view driverDeviceId, const ipc::FacetEvent& event) {
    captureEnds_.onFacetEvent(driverDeviceId, event);
    firmwareEvents_.onFacetEvent(driverDeviceId, event);
  };
  deviceWorker_ = std::make_unique<gui_devices::DeviceWorker>(
    std::make_unique<gui_devices::PipeDeviceHost>(std::move(options)), eventQueue_);
  deviceWorker_->discover();
  logger_.logf(log::LogLevel::info, "devices", "Looking for drivers in {}", pathText(directory));
}

void GuiApp::applyRouterOutput(gui_devices::RouterOutput out) {
  for (const std::string& line : out.log) {
    logger_.log(log::LogLevel::info, "devices", line);
  }
  for (const gui_devices::DeviceRequest& request : out.open) {
    if (deviceWorker_) {
      deviceWorker_->device(request.driver, request.deviceId).open();
    }
  }
  for (const gui_session::Session& session : sessions_.sessions()) {
    if (!session.device) {
      continue;
    }
    const auto ui = sessionUi_.find(session.id);
    if (ui == sessionUi_.end() || !ui->second.openedFrom.empty()) {
      continue;
    }
    if (std::optional<std::string> label = gui_devices::openedDeviceLabel(router_, *session.device)) {
      ui->second.device = std::move(*label);
    }
  }
}

bool GuiApp::askDriversToListAgain() {
  if (closeFlow_.ending()) {
    return false;
  }
  const auto nowMs = static_cast<std::uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count());
  gui_devices::ListAgainStep step = gui_devices::listAgainStep(
    listAgainMemory_, gui_devices::listAgainInputs(router_.catalog(), sessions_, wizard_.has_value()), nowMs);
  listAgainMemory_ = std::move(step.memory);
  bool changed = false;
  for (const gui_devices::ListAgainRequest& request : step.requests) {
    if (deviceWorker_) {
      deviceWorker_->listAgain(request.driver);
    }
    if (request.periodic) {
      gui_devices::RouterOutput out = router_.retryWaiting(request.driver);
      changed = changed || !out.open.empty();
      applyRouterOutput(std::move(out));
    }
  }
  return changed;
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

GuiApp::~GuiApp() {
  shutdown();
  noWaitThread_.reset();
  setTranslator(nullptr);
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

  dpiScale_ = dpiScale;
  systemDark_ = platform_.systemUsesDarkTheme();
  applyStyle();
  logger_.logf(log::LogLevel::info, "gui", "Theme: {}, docking layout: {}",
               prefs_.themeMode == gui_prefs::ThemeMode::System  ? "System"
               : prefs_.themeMode == gui_prefs::ThemeMode::Light ? "Light"
                                                                 : "Dark",
               layoutFromPreferences_ ? "from preferences" : "default");

  assetDir_ = platform_.executableDirectory() / "assets";
  logger_.logf(log::LogLevel::info, "gui", "Assets: {}", pathText(assetDir_));
  const display_text_file::ApplyResult abbreviations = display_text_file::applyAbbreviations(
      {platform_.executableDirectory(), platform_.configDirectory(), display_text_file::abbreviationsFromEnvironment()});
  for (const std::string& summary : abbreviations.summaries) logger_.logf(log::LogLevel::info, "gui", "{}", summary);
  for (const std::string& warning : abbreviations.warnings) logger_.logf(log::LogLevel::warning, "gui", "{}", warning);
  loadIconsAndLanguage();

  loadChosenFont();

  startDecoders();
  startDevices();
  continueRestore();
  if (preferencesUnreadable_) {
    savePreferencesNow();
  }
}

void GuiApp::loadIconsAndLanguage() {
  const IconAssets iconAssets = loadIcons(assetDir_, iconPixelSize(), iconColor());
  for (const std::string& problem : iconAssets.problems) {
    logger_.log(log::LogLevel::error, "gui", problem);
  }
  icons_.setSources(std::vector<std::string>(iconAssets.svg.begin(), iconAssets.svg.end()));
  for (std::size_t i = 0; i < kIconCount; ++i) {
    if (iconAssets.images[i]) {
      icons_.adopt(i, iconAssets.pixelSize, iconAssets.color, *iconAssets.images[i]);
    }
  }

  preferredLanguages_ = platform_.preferredUiLanguages();
  catalogs_ = listCatalogs(assetDir_ / kLocaleDir);
  std::string list;
  for (const std::string& tag : preferredLanguages_) {
    list += list.empty() ? tag : std::format(", {}", tag);
  }
  std::string present;
  for (const std::string& name : catalogs_) {
    present += present.empty() ? name : std::format(", {}", name);
  }
  logger_.logf(log::LogLevel::info, "gui", "Preferred UI languages: {}; translations present: {}",
               list.empty() ? "(none reported)" : list, present.empty() ? "none" : present);
  installLanguage(loadLanguage(assetDir_ / kLocaleDir, i18n::resolveLanguage(prefs_.language,
                                                                            preferredLanguages_,
                                                                            catalogs_)));
}

namespace {

FontAsset loadFontChoice(PlatformServices& platform, const std::filesystem::path& assetDir, gui_prefs::FontChoice choice) {
  if (choice == gui_prefs::FontChoice::GoogleSansFlex) {
    return loadFont(assetDir);
  }
  const std::optional<std::filesystem::path> systemFont = platform.systemFontFile();
  if (!systemFont) {
    FontAsset fallback = loadFont(assetDir);
    fallback.problem = "System font: not found; using Google Sans Flex instead";
    return fallback;
  }
  FontAsset asset =
    loadFontFile(*systemFont, std::format("System ({})", pathText(systemFont->filename())));
  if (!asset.bytes.empty()) {
    return asset;
  }
  FontAsset fallback = loadFont(assetDir);
  fallback.problem =
    std::format("{}; using Google Sans Flex instead", asset.problem.value_or("System font: not loaded"));
  return fallback;
}

}

void GuiApp::loadChosenFont() {
  fileWorker_->read([this, asked = ++fontAsked_, &platform = platform_, assetDir = assetDir_,
                     choice = prefs_.fontChoice]() -> Then {
    const auto font = std::make_shared<const FontAsset>(loadFontChoice(platform, assetDir, choice));
    return [this, asked, font] {
      if (asked != fontAsked_) {
        return;
      }
      if (font->problem) {
        logger_.log(font->bytes.empty() ? log::LogLevel::error : log::LogLevel::warning, "gui", *font->problem);
      }
      if (!font->bytes.empty()) {
        installFont(*font);
      }
    };
  });
}

void GuiApp::setDpiScale(float dpiScale) {
  if (dpiScale != dpiScale_) {
    dpiScale_ = dpiScale;
    styleDirty_ = true;
  }
}

void GuiApp::systemThemeChanged() {
  const bool dark = platform_.systemUsesDarkTheme();
  if (dark != systemDark_) {
    systemDark_ = dark;
    logger_.logf(log::LogLevel::info, "gui", "System theme is now {}", dark ? "dark" : "light");
    if (prefs_.themeMode == gui_prefs::ThemeMode::System) {
      styleDirty_ = true;
    }
  }
}

bool GuiApp::darkInUse() const {
  return gui_prefs::resolveTheme(prefs_.themeMode, systemDark_) == gui_prefs::Theme::Dark;
}

svg_raster::Rgba8 GuiApp::iconColor() const {
  const ImVec4& c = ImGui::GetStyle().Colors[ImGuiCol_Text];
  const auto channel = [](float v) { return static_cast<std::uint8_t>(std::lround(v * 255.0f)); };
  return {channel(c.x), channel(c.y), channel(c.z), channel(c.w)};
}

std::uint32_t GuiApp::iconPixelSize() const {
  return static_cast<std::uint32_t>(std::lround(kIconSizeBase * uiScale()));
}

void GuiApp::applyStyle() {
  ImGui::GetStyle() = makeStyle(darkInUse(), uiScale());
  platform_.setWindowFrameDark(darkInUse());
  icons_.clear();
  styleDirty_ = false;
}

void GuiApp::setThemeMode(gui_prefs::ThemeMode mode) {
  if (changePreference(&gui_prefs::Preferences::themeMode, mode)) {
    styleDirty_ = true;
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
    loadChosenFont();
  }
}

float GuiApp::zoomFactor() const {
  return gui_prefs::zoomFactor(prefs_.zoomPercent);
}

void GuiApp::setZoomPercent(std::int32_t percent) {
  if (changePreference(&gui_prefs::Preferences::zoomPercent, gui_prefs::clampZoomPercent(percent))) {
    styleDirty_ = true;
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
  if (styleDirty_) {
    applyStyle();
  }
  pumpBackground();
  logGrew_ = logGrewSinceFrame_;
  logGrewSinceFrame_ = false;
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

std::vector<GuiApp::PanelTrigger> GuiApp::panelTriggers() const {
  std::vector<PanelTrigger> out;
  for (const auto& session : sessions_.sessions()) {
    const auto ui = sessionUi_.find(session.id);
    if (ui == sessionUi_.end()) continue;
    const trigger_file::TriggerFile& trigger = ui->second.trigger;
    out.push_back({session.name, trigger_file::writeTrigger(trigger),
                   shownSentence(ui->second),
                   gui_trigger::hasUnsavedChanges(trigger, ui->second.triggerHome), listedTriggerTexts(), {}, {},
                   std::nullopt, {}, {}, std::nullopt, std::nullopt, placeText(ui->second)});
    for (const auto& problem : ui->second.triggerView.texts.problems()) {
      out.back().problems.push_back(problem ? problem->text : std::string());
    }
    out.back().items = ui->second.triggerView.itemsShown;
    const gui_trigger::MatchBoxText box = matchBoxTextOf(ui->second);
    for (const std::string* line : {&box.title, &box.detail, &box.hint}) {
      if (!line->empty()) out.back().matches.push_back(*line);
    }
    out.back().status = captureStatusText(session.id);
    out.back().counts = ui->second.armedCounts.cardTexts(translator_);
    if (const auto at = waitsAtStep(ui->second)) out.back().waitsAt = static_cast<std::uint32_t>(*at);
    if (const std::string& lines = ui->second.triggerView.linesNote; !lines.empty()) out.back().note.push_back(lines);
    if (const auto note = keepNoteOf(ui->second, translator_)) {
      out.back().note.push_back(note->text);
      if (!note->button.empty()) out.back().note.push_back(note->button);
    }
    const TriggerDiagramState& diagram = ui->second.triggerDiagram;
    if (!diagram.open) continue;
    if (const auto& take = ui->second.pieceTake; take && take->isOpen()) {
      PanelTrigger::Take& taken = out.back().take.emplace();
      const gui_trigger::PieceShown shown = take->shown(std::chrono::steady_clock::now());
      for (std::size_t line = 0; shown.piece != nullptr && line < take->lines().size(); ++line) {
        taken.lines.push_back(std::format("{} {}: {}", take->isChosen(line) ? '+' : '-', take->lines()[line].name,
                                          edgeCountText(shown.piece->lines[line].edgeCount)));
      }
      taken.text = pieceTakeText(ui->second);
      taken.ready = shown.canUse;
    }
    PanelTrigger::Diagram& shown = out.back().diagram.emplace();
    if (diagram.graphShown) {
      shown.graph = triggerGraphReport(diagram.graph, waitsAtStep(ui->second), ui->second.triggerView.marks.selected());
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
  return !fileRequests_.empty() || timeLimitComesDueWithoutEvent;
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

void GuiApp::graphicsLost() { icons_.clear(); }

bool GuiApp::pumpBackground() {
  bool changed = false;
  for (const std::string& problem : icons_.takeProblems()) {
    logger_.log(log::LogLevel::error, "gui", problem);
  }
  if (WaveformRenderer* renderer = platform_.waveformRenderer()) {
    for (const std::string& problem : renderer->takeProblems()) {
      logger_.log(log::LogLevel::error, "gui", problem);
    }
  }
  static const gui_events::GuiEventHandlers tellNobody;
  if (eventQueue_.drain(closeFlow_.ending() ? tellNobody : eventHandlers_) != 0) {
    changed = true;
  }
  followLiveDecodes();
  if (pumpNextShown()) {
    changed = true;
  }
  if (pumpRepeat()) {
    changed = true;
  }
  if (askDriversToListAgain()) {
    changed = true;
  }
  if (pumpMatches()) {
    changed = true;
  }
  if (pumpSignalTakes()) {
    changed = true;
  }
  if (runFileRequest()) {
    changed = true;
  }
  if (saveBeforeStart()) {
    changed = true;
  }
  if (updateFirmwareWindow()) {
    changed = true;
  }
  if (closeFlow_.active() && advanceCloseFlow()) {
    changed = true;
  }
  if (logView_.update(logger_.ring()) != 0) {
    logGrewSinceFrame_ = true;
    changed = true;
  }
  return changed;
}

void GuiApp::installLanguage(LoadedLanguage loaded) {
  if (loaded.problem) {
    logger_.log(log::LogLevel::warning, "gui", *loaded.problem);
  }
  translator_.install(std::move(loaded.catalog), loaded.language);
  logger_.logf(log::LogLevel::info, "gui", "Language: {}{}", loaded.language,
               prefs_.language.empty() ? " (following system)" : "");
}

void GuiApp::chooseLanguage(std::string preference) {
  prefs_.language = std::move(preference);
  savePreferencesNow();
  followLanguagePreference();
}

void GuiApp::followLanguagePreference() {
  const std::string language =
    i18n::resolveLanguage(prefs_.language, preferredLanguages_, catalogs_);
  fileWorker_->read([this, asked = ++languageAsked_, localeDir = assetDir_ / kLocaleDir, language]() -> Then {
    const auto loaded = std::make_shared<LoadedLanguage>(loadLanguage(localeDir, language));
    return [this, asked, loaded] {
      const bool newestAnswer = asked == languageAsked_;
      if (newestAnswer && loaded->language != translator_.language()) {
        installLanguage(std::move(*loaded));
      }
    };
  });
}

void GuiApp::installFont(const FontAsset& font) {
  ImGuiIO& io = ImGui::GetIO();
  const std::vector<std::uint8_t>& ttf = font.bytes;
  void* data = IM_ALLOC(ttf.size());
  std::memcpy(data, ttf.data(), ttf.size());
  ImFontConfig config;
  config.FontDataOwnedByAtlas = true;
  std::snprintf(config.Name, sizeof(config.Name), "%s", font.label.c_str());
  const bool assertOnError = io.ConfigErrorRecoveryEnableAssert;
  io.ConfigErrorRecoveryEnableAssert = false;
  ImFont* loaded = io.Fonts->AddFontFromMemoryTTF(data, static_cast<int>(ttf.size()), kFontSizeBase,
                                                  &config);
  io.ConfigErrorRecoveryEnableAssert = assertOnError;
  if (loaded == nullptr) {
    logger_.logf(log::LogLevel::error, "gui",
                "Font not loaded: Dear ImGui could not parse {}; keeping current font", font.label);
    return;
  }
  ImFontConfig mergeConfig;
  mergeConfig.MergeMode = true;
  mergeConfig.SizePixels = kFontSizeBase;
  io.Fonts->AddFontDefaultVector(&mergeConfig);
  io.FontDefault = loaded;
  if (installedFont_ != nullptr) {
    io.Fonts->RemoveFont(installedFont_);
  }
  installedFont_ = loaded;
  ++fontSerial_;
  logger_.logf(log::LogLevel::info, "gui", "Font: {}", font.label);
}

std::filesystem::path GuiApp::preferencesPath() { return platform_.preferencesFile(); }

void GuiApp::storeTrigger(const SessionUi& ui, gui_prefs::SessionPanelState& state) {
  const gui_trigger::TriggerHome& home = ui.triggerHome;
  if (const auto& untouched = ui.storedTrigger;
      untouched && untouched->trigger == ui.trigger && untouched->home == home) {
    state.trigger = untouched->asStored.trigger;
    state.triggerPath = untouched->asStored.triggerPath;
    state.triggerFromFile = untouched->asStored.triggerFromFile;
    state.triggerFile = untouched->asStored.triggerFile;
    state.triggerLoaded = untouched->asStored.triggerLoaded;
    return;
  }
  if (ui.trigger != trigger_file::TriggerFile{}) state.trigger = trigger_file::writeTrigger(ui.trigger);
  state.triggerPath = home.path;
  state.triggerFromFile = home.fromFile;
  if (home.file) state.triggerFile = trigger_file::writeTrigger(*home.file);
  if (home.loaded && home.loaded != home.file) state.triggerLoaded = trigger_file::writeTrigger(*home.loaded);
}

gui_prefs::Preferences GuiApp::currentPreferences() {
  gui_prefs::Preferences prefs = prefs_;
  prefs.formatVersion = (std::max)(prefs_.formatVersion, gui_prefs::kCurrentFormatVersion);
  prefs.fullScreen = platform_.isFullScreen();
  prefs.systemThemeDark = systemDark_;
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
  const std::uint64_t asked = ++storesAsked_;
  if (!preferencesStore_) {
    preferencesStored(asked, std::unexpected(std::string("platform named no configuration directory")));
    return;
  }
  prefs_ = currentPreferences();
  fileWorker_->writeNewest(
    pathText(preferencesStore_->path().filename()),
    [this, asked, store = preferencesStore_, prefs = prefs_]() -> Then {
      return [this, asked, stored = store->store(prefs)] { preferencesStored(asked, stored); };
    },
    [this, asked](const std::string& why) { preferencesStored(asked, std::unexpected(why)); });
}

void GuiApp::preferencesStored(std::uint64_t asked,
                               const std::expected<gui_prefs::PreferencesStore::Stored, std::string>& stored) {
  storesAnswered_ = asked;
  if (!stored) {
    logger_.logf(log::LogLevel::error, "gui", "Preferences were not saved: {}", stored.error());
    if (!notStoredMessage_) notStoredMessage_ = tell(trf("Settings are not stored: {}", stored.error()));
    return;
  }
  notStoredMessage_.reset();
  preferencesInFile_ = stored->inFile;
  logger_.logf(log::LogLevel::info, "gui", "Preferences saved to {}", pathText(preferencesStore_->path()));
  if (stored->unreadableKeptAs) {
    const std::string kept = pathText(*stored->unreadableKeptAs);
    logger_.logf(log::LogLevel::warning, "gui", "Stored preferences could not be read and are kept as {}", kept);
    tell(trf("Stored settings could not be read. Their file is kept as {}", kept));
  }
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
  if (deviceWorker_ && deviceWorker_->stillEnding().empty()) {
    deviceWorker_.reset();
  }
  fileWorker_.reset();
  for (auto& [id, ui] : sessionUi_) {
    retireWaveform(ui);
  }
  icons_.clear();
}

}
