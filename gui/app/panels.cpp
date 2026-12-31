/*
 * SPDX-License-Identifier: MIT
 */

#include <imgui.h>

#include <imgui_internal.h>

#include <channel_colors.h>
#include <channel_names.h>
#include <capture_settings.h>
#include <channel_selection.h>
#include <count_text.h>
#include <default_channel_colors.h>
#include <device_label.h>
#include <dock_focus.h>
#include <device_status.h>
#include <driver_version.h>
#include <generator_facet.h>
#include <lane_name_fit.h>
#include <numbers_as_text.h>
#include <popup.h>
#include <properties_layout.h>
#include <property_editor_model.h>
#include <property_tree_layout.h>
#include <toolbar_layout.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <limits>
#include <string>
#include <vector>

#include "device_texts.h"
#include "drawn_parts.h"
#include "gui_app.h"
#include "platform_services.h"
#include "property_rows.h"
#include "session_waveform.h"
#include "tr.h"
#include "widgets.h"

namespace bitoscope::gui {

namespace gp = gui_properties;

namespace {

constexpr const char* kDockSpace = "bitoscope.dockspace";
constexpr const char* kLogId = "log";
constexpr const char* kWizardId = "new_session_wizard";

constexpr float kPropertiesWidthDefault = 320.0f;
constexpr float kPropertiesWidthMin = 160.0f;
constexpr float kSignalsWidthMin = 120.0f;
constexpr float kTimingHeightDefault = 340.0f;
constexpr float kSplitterWidth = 6.0f;

constexpr float kChannelHeaderEm = 7.0f;
constexpr float kTriggerNameEm = 11.0f;
constexpr float kTriggerNameShareOfToolbar = 0.15f;

std::string sessionWindowTitle(const gui_session::Session& session) {
  return std::format("{}###{}{}", session.tabTitle(), kSessionWindows, session.name);
}

void preTriggerSlider(gui_capture::CaptureSettings& settings, const char* id, const char* format) {
  int percent = static_cast<int>(settings.preTriggerPercent);
  if (ImGui::SliderInt(id, &percent, 0, 100, format)) {
    settings.preTriggerPercent = static_cast<std::uint32_t>(std::clamp(percent, 0, 100));
  }
}

std::string sliderFormatWithLabel(const char* label) {
  std::string format;
  for (const char* c = label; *c != '\0'; ++c) {
    format += *c == '%' ? std::string("%%") : std::string(1, *c);
  }
  return std::format("{} %d %%", format);
}

constexpr std::size_t kToolbarChannelsPerRow = 16;
constexpr std::size_t kToolbarChannelGroup = 8;

void drawToolbarDeviceText(const std::string& text, float width, bool disabled) {
  if (disabled) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  }
  ImGui::AlignTextToFramePadding();
  const ImVec2 size = ImGui::CalcTextSize(text.c_str());
  if (size.x <= width) {
    ImGui::TextUnformatted(text.c_str());
  } else {
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const float top = position.y + ImGui::GetStyle().FramePadding.y;
    ImGui::Dummy(ImVec2(width, ImGui::GetFrameHeight()));
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(position.x, top),
                              ImVec2(position.x + width, top + size.y), position.x + width, text.c_str(),
                              text.c_str() + text.size(), &size);
  }
  if (disabled) {
    ImGui::PopStyleColor();
  }
}

}

static bool beginTopLevelMenu(const std::string& label) {
  ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
  const bool open = ImGui::BeginMenu(label.c_str());
  ImGui::PopStyleColor(2);
  return open;
}

void GuiApp::drawMenuBar() {
  if (!ImGui::BeginMainMenuBar()) {
    return;
  }
  if (beginTopLevelMenu(withId(tr("File"), "menu/file"))) {
    if (ImGui::MenuItem(tr("New session..."))) {
      newSession_.open();
    }
    if (ImGui::MenuItem(tr("Open..."))) {
      requestOpen();
    }
    if (ImGui::BeginMenu(withId(tr("Open recent"), "menu/open_recent").c_str())) {
      drawOpenRecentMenu();
      ImGui::EndMenu();
    }
    const auto activeSession = sessions_.active();
    const auto saveBlocked = activeSession ? saveBlockedOf(uiOf(*activeSession))
                                           : std::optional(gui_capture::PanelCapture::SaveBlocked::NoCapture);
    if (ImGui::MenuItem(tr("Save"), nullptr, false, !saveBlocked)) {
      requestSave(*activeSession, gui_session_file::SaveCommand::Save);
    }
    if (saveBlocked) {
      tooltip(saveBlockedText(*saveBlocked).c_str());
    }
    if (ImGui::MenuItem(tr("Save as..."), nullptr, false, !saveBlocked)) {
      requestSave(*activeSession, gui_session_file::SaveCommand::SaveAs);
    }
    if (saveBlocked) {
      tooltip(saveBlockedText(*saveBlocked).c_str());
    }
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Update firmware..."))) {
      firmware_.open();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Exit"))) {
      platform_.requestClose();
    }
    ImGui::EndMenu();
  }
  if (beginTopLevelMenu(withId(tr("Edit"), "menu/edit"))) {
    SessionWaveform* waveform = activeWaveform();
    const bool matches = waveform != nullptr && waveform->find.search && !waveform->find.search->matches().empty();
    if (ImGui::MenuItem(tr("Find..."), tr("Ctrl+F"), false, waveform != nullptr)) {
      openFind(*waveform);
    }
    if (ImGui::MenuItem(tr("Next"), "F3", false, matches)) {
      stepFind(*waveform, true);
    }
    if (ImGui::MenuItem(tr("Prev"), tr("Shift+F3"), false, matches)) {
      stepFind(*waveform, false);
    }
    ImGui::EndMenu();
  }
  if (beginTopLevelMenu(withId(tr("View"), "menu/view"))) {
    using gui_prefs::Preferences;
    if (ImGui::MenuItem(tr("Full screen"), "F11", platform_.isFullScreen())) {
      toggleFullScreen();
    }
    if (ImGui::MenuItem(tr("Save CPU when idle"), nullptr, prefs_.reduceIdleFrameRate)) {
      changePreference(&Preferences::reduceIdleFrameRate, !prefs_.reduceIdleFrameRate);
    }
    tooltip(tr("Draws fewer frames while nothing moves; turn off for smoothest response"));
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Log"), nullptr, &prefs_.toolPanels.logOpen) && prefs_.toolPanels.logOpen) {
      dockLogAtBottom_ = true;
    }
    {
      const auto active = sessions_.active();
      const auto activeUi = active ? sessionUi_.find(*active) : sessionUi_.end();
      const bool session = activeUi != sessionUi_.end();
      const bool shown = session && activeUi->second.triggerDiagram.open;
      if (ImGui::MenuItem(tr("Trigger timing"), nullptr, shown, session)) {
        openTriggerDiagram(activeUi->second, !shown);
      }
    }
    ImGui::Separator();
    if (ImGui::BeginMenu(withId(tr("Theme"), "menu/theme").c_str())) {
      using gui_prefs::ThemeMode;
      if (ImGui::MenuItem(trc("theme", "System"), nullptr, prefs_.themeMode == ThemeMode::System)) {
        setThemeMode(ThemeMode::System);
      }
      if (ImGui::MenuItem(tr("Light"), nullptr, prefs_.themeMode == ThemeMode::Light)) {
        setThemeMode(ThemeMode::Light);
      }
      if (ImGui::MenuItem(tr("Dark"), nullptr, prefs_.themeMode == ThemeMode::Dark)) {
        setThemeMode(ThemeMode::Dark);
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(withId(tr("Font"), "menu/font").c_str())) {
      using gui_prefs::FontChoice;
      if (ImGui::MenuItem(trc("font", "System"), nullptr, prefs_.fontChoice == FontChoice::System)) {
        chooseFontChoice(FontChoice::System);
      }
      if (ImGui::MenuItem("Google Sans Flex", nullptr,
                          prefs_.fontChoice == FontChoice::GoogleSansFlex)) {
        chooseFontChoice(FontChoice::GoogleSansFlex);
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(withId(tr("Signal style"), "menu/signal_style").c_str())) {
      using gui_prefs::SignalStyle;
      if (ImGui::MenuItem(tr("Level colors"), nullptr, prefs_.signalStyle == SignalStyle::LevelColors)) {
        changePreference(&Preferences::signalStyle, SignalStyle::LevelColors);
      }
      if (ImGui::MenuItem(tr("Channel colors"), nullptr, prefs_.signalStyle == SignalStyle::ChannelColors)) {
        changePreference(&Preferences::signalStyle, SignalStyle::ChannelColors);
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(withId(tr("Hex number format"), "menu/hex_number_format").c_str())) {
      using decode::HexStyle;
      if (ImGui::MenuItem("FF", nullptr, prefs_.hexStyle == HexStyle::Bare)) {
        changePreference(&Preferences::hexStyle, HexStyle::Bare);
      }
      if (ImGui::MenuItem("0xFF", nullptr, prefs_.hexStyle == HexStyle::Prefixed)) {
        changePreference(&Preferences::hexStyle, HexStyle::Prefixed);
      }
      if (ImGui::MenuItem("FFh", nullptr, prefs_.hexStyle == HexStyle::Suffixed)) {
        changePreference(&Preferences::hexStyle, HexStyle::Suffixed);
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(tr("Show bits"), nullptr, prefs_.showBits)) {
      changePreference(&Preferences::showBits, !prefs_.showBits);
    }
    if (ImGui::MenuItem(tr("Show byte values"), nullptr, prefs_.showByteValues)) {
      changePreference(&Preferences::showByteValues, !prefs_.showByteValues);
    }
    tooltip(tr("16-bit, 32-bit and float values in tooltips of byte rows"));
    if (ImGui::MenuItem(tr("Show pointer line"), nullptr, prefs_.showPointerLine)) {
      changePreference(&Preferences::showPointerLine, !prefs_.showPointerLine);
    }
    if (ImGui::MenuItem(tr("Swap wheel zoom and scroll"), nullptr, prefs_.swapWheelZoomAndScroll)) {
      changePreference(&Preferences::swapWheelZoomAndScroll, !prefs_.swapWheelZoomAndScroll);
    }
    tooltip(tr("Wheel scrolls lanes and Ctrl+wheel zooms; suits touchpads, where pinch sends Ctrl+wheel"));
    if (ImGui::BeginMenu(withId(tr("Properties position"), "menu/properties_position").c_str())) {
      using gui_prefs::PropertiesSide;
      if (ImGui::MenuItem(trc("properties_position", "Left"), nullptr,
                          prefs_.propertiesSide == PropertiesSide::Left)) {
        changePreference(&Preferences::propertiesSide, PropertiesSide::Left);
      }
      if (ImGui::MenuItem(trc("properties_position", "Right"), nullptr,
                          prefs_.propertiesSide == PropertiesSide::Right)) {
        changePreference(&Preferences::propertiesSide, PropertiesSide::Right);
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(withId(tr("Language"), "menu/language").c_str())) {
      if (ImGui::MenuItem(trc("language", "System"), nullptr, prefs_.language.empty())) {
        chooseLanguage("");
      }
      if (ImGui::MenuItem("English", nullptr, prefs_.language == "en")) {
        chooseLanguage("en");
      }
      for (const std::string& catalog : language_.catalogs()) {
        if (ImGui::MenuItem(catalog.c_str(), nullptr, prefs_.language == catalog)) {
          chooseLanguage(catalog);
        }
      }
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Zoom In"), tr("Ctrl+="))) {
      zoomIn();
    }
    if (ImGui::MenuItem(tr("Zoom Out"), tr("Ctrl+-"))) {
      zoomOut();
    }
    if (ImGui::MenuItem(tr("Reset Zoom"), tr("Ctrl+NumPad0"))) {
      resetZoom();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Reset layout"))) {
      resetLayout_ = true;
      prefs_.toolPanels = {};
      logger_.log(log::LogLevel::info, "gui", "Layout reset to default");
    }
    ImGui::EndMenu();
  }
  if (beginTopLevelMenu(withId(tr("Session"), "menu/session"))) {
    const auto active = sessions_.active();
    const bool stop = active && sessions_.startStopAction(*active) == gui_session::StartStop::Stop;
    const auto startBlocked = active && !stop ? startBlockedText(*active, uiOf(*active)) : std::nullopt;
    const bool enabled = active && (stop ? canStop(*active) : sessions_.canStart(*active) && !startBlocked);
    if (ImGui::MenuItem(stop ? tr("Stop") : tr("Start"), nullptr, false, enabled)) {
      if (stop) {
        pressStop(*active);
      } else {
        pressStart(*active, false);
      }
    }
    if (startBlocked) {
      tooltip(startBlocked->c_str());
    }
    {
      const auto activeUi = active ? sessionUi_.find(*active) : sessionUi_.end();
      const bool lanes = activeUi != sessionUi_.end() && hasLanes(activeUi->second);
      if (ImGui::MenuItem(tr("Reset lane order"), nullptr, false, lanes)) {
        resetLaneOrder(activeUi->second);
      }
    }
    ImGui::Separator();
    bool ask = prefs_.unsavedCapture == gui_prefs::UnsavedCapturePolicy::Ask;
    if (ImGui::MenuItem(tr("Ask before replacing or closing unsaved capture"), nullptr, &ask)) {
      prefs_.unsavedCapture = ask ? gui_prefs::UnsavedCapturePolicy::Ask : gui_prefs::UnsavedCapturePolicy::DontSave;
      savePreferencesNow();
    }
    ImGui::EndMenu();
  }
  if (beginTopLevelMenu(withId(tr("Help"), "menu/help"))) {
    if (ImGui::MenuItem(tr("Keyboard shortcuts"))) {
      help_.openKeyboardShortcuts();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(tr("About bitoscope"))) {
      help_.openAbout();
    }
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}

void GuiApp::drawStatusBar() {
  const ImGuiWindowFlags flags =
    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
  if (ImGui::BeginViewportSideBar("##statusbar", ImGui::GetMainViewport(), ImGuiDir_Down,
                                  ImGui::GetFrameHeight(), flags)) {
    if (ImGui::BeginMenuBar()) {
      const auto active = sessions_.active();
      const gui_session::Session* session = active ? sessions_.find(*active) : nullptr;
      if (session == nullptr) {
        ImGui::TextUnformatted(tr("No session"));
      } else {
        const std::string capture = captureStatusText(session->id);
        ImGui::TextUnformatted((capture.empty() ? trf("{}: idle", session->name)
                                                : trf("{}: {}", session->name, capture))
                                 .c_str());
      }
      const std::string right = trf("{} - {} - {}%", language_.translator().language(),
                                    look_.dark() ? tr("dark") : tr("light"), prefs_.zoomPercent);
      const float width = ImGui::CalcTextSize(right.c_str()).x;
      ImGui::SameLine(ImGui::GetWindowWidth() - width - ImGui::GetStyle().WindowPadding.x * 2);
      ImGui::TextDisabled("%s", right.c_str());
      ImGui::EndMenuBar();
    }
  }
  ImGui::End();
}

void GuiApp::buildDefaultLayout(ImGuiID dockspace) {
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::DockBuilderRemoveNode(dockspace);
  ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspace, viewport->WorkSize);
  for (const auto& session : sessions_.sessions()) {
    ImGui::DockBuilderDockWindow(sessionWindowTitle(session).c_str(), dockspace);
  }
  ImGui::DockBuilderFinish(dockspace);
}

void GuiApp::drawNoSessionHint() {
  const std::string hint = trf("No session yet. {} to start one.", tr("File > New session..."));
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const ImVec2 center(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f,
                      viewport->WorkPos.y + viewport->WorkSize.y * 0.5f);
  const ImVec2 textSize = ImGui::CalcTextSize(hint.c_str());
  const ImGuiDockNode* root = ImGui::DockBuilderGetNode(ImGui::GetID(kDockSpace));
  ImDrawList* draw = root != nullptr && root->HostWindow != nullptr ? root->HostWindow->DrawList
                                                                    : ImGui::GetBackgroundDrawList();
  draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f),
               ImGui::GetColorU32(ImGuiCol_TextDisabled), hint.c_str());
}

void GuiApp::handleZoomShortcuts() {
  const ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput) {
    return;
  }
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Equal, false)) {
    zoomIn();
  }
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Minus, false)) {
    zoomOut();
  }
  if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Keypad0, false)) {
    resetZoom();
  }
}

void GuiApp::drawFrame() {
  if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) {
    toggleFullScreen();
  }
  handleFindShortcuts();
  handleMatchShortcuts();

  handleZoomShortcuts();
  drawMenuBar();
  drawStatusBar();

  const ImGuiID dockspace = ImGui::GetID(kDockSpace);
  if (resetLayout_ || (!layoutBuilt_ && ImGui::DockBuilderGetNode(dockspace) == nullptr)) {
    buildDefaultLayout(dockspace);
    resetLayout_ = false;
  }
  layoutBuilt_ = true;
  if (dockLogAtBottom_) {
    logPanel_.dockAtBottom(dockspace);
    dockLogAtBottom_ = false;
  }
  ImGui::DockSpaceOverViewport(dockspace, ImGui::GetMainViewport());
  const ImGuiDockNode* central = ImGui::DockBuilderGetCentralNode(dockspace);
  const ImGuiID centralId = central != nullptr ? central->ID : 0;

  const std::vector<gui_session::Session> sessions = sessions_.sessions();
  if (sessions.empty()) {
    drawNoSessionHint();
  }
  const bool noTabAppearsAndTakesFront = std::ranges::all_of(sessions, [](const gui_session::Session& session) {
    return gui_dock_focus::isLaidOut(sessionWindowTitle(session).c_str());
  });
  for (const auto& session : sessions) {
    syncCaptureSettings(session, uiOf(session.id));
    const bool toFront = noTabAppearsAndTakesFront && focusSession_ == session.id;
    if (toFront) focusSession_.reset();
    drawSession(session, centralId, toFront);
  }
  if (prefs_.toolPanels.logOpen) {
    logPanel_.draw(prefs_.toolPanels.logOpen, look_.dark());
  }
  const auto questions = [this] { drawQuestions(); };
  const bool dialogDrawsQuestionsItself = help_.draw(devices_.catalog(), *decoders_, questions) ||
                                          newSession_.draw(look_.dark(), questions) ||
                                          firmware_.draw(look_.dark(), questions);
  if (!dialogDrawsQuestionsItself) {
    drawQuestions();
  }
  drawClosing();
}

void GuiApp::drawSession(const gui_session::Session& session, ImGuiID centralNode, bool toFront) {
  if (centralNode != 0) {
    ImGui::SetNextWindowDockID(centralNode, ImGuiCond_FirstUseEver);
  }
  bool open = true;
  bool* closeButton = sessions_.canClose(session.id) ? &open : nullptr;
  const std::string title = sessionWindowTitle(session);
  if (toFront) gui_dock_focus::bringToFrontBeforeBegin(title.c_str());
  const auto capture = sessionUi_.find(session.id);
  const bool unsavedMark = capture != sessionUi_.end() && unsavedCount(capture->second) != 0;
  if (ImGui::Begin(title.c_str(), closeButton, unsavedMark ? ImGuiWindowFlags_UnsavedDocument : ImGuiWindowFlags_None)) {
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
      sessions_.setActive(session.id);
    }
    ImGui::PushID(static_cast<int>(session.id));
    SessionUi& ui = uiOf(session.id);
    drawSessionToolbar(session, ui);
    ImGui::Separator();
    drawSessionBody(session, ui);
    ImGui::PopID();
  }
  ImGui::End();
  if (!open) {
    requestPanelClose(session.id);
  }
}

void GuiApp::closeSession(gui_session::SessionId id) {
  const gui_session::Session* session = sessions_.find(id);
  if (session == nullptr) {
    return;
  }
  const std::string name = session->name;
  if (!sessions_.close(id)) {
    return;
  }
  SessionUi& closing = uiOf(id);
  bool sharedElsewhere = false;
  if (!closing.abilities.driverDeviceId().empty()) {
    for (const auto& [otherId, otherUi] : sessionUi_) {
      if (otherId != id && otherUi.abilities.driverDeviceId() == closing.abilities.driverDeviceId()) {
        sharedElsewhere = true;
        break;
      }
    }
  }
  if (!sharedElsewhere) {
    closing.deviceProperties.leaveOutputsOff();
  }
  retireWaveform(closing);
  if (!closing.edited.home.path.empty() && closing.edited.hasUnsavedChanges()) {
    logger_.logf(log::LogLevel::warning, "trigger", "{}: closed with changes of trigger that are not saved in {}",
                 name, closing.edited.home.path);
  }
  sessionUi_.erase(id);
  focusSession_ = sessions_.active();
  logger_.logf(log::LogLevel::info, "gui", "Session closed: {}", name);
  savePreferencesNow();
}

namespace {

void refusalUnderToolbarField(const std::string& why, float rowBottom, bool dark) {
  if (why.empty()) return;
  const ImVec2 at(ImGui::GetCursorScreenPos().x, rowBottom + ImGui::GetStyle().ItemInnerSpacing.y);
  const float room = ImGui::GetContentRegionAvail().x;
  const ImVec2 size = ImGui::CalcTextSize(why.c_str(), nullptr, false, room);
  ImGui::GetWindowDrawList()->AddText(nullptr, 0.0f, at, ImGui::GetColorU32(errorTextColor(dark)), why.c_str(), nullptr,
                                      room);
  ImGui::SetCursorScreenPos(at);
  ImGui::Dummy(ImVec2(1.0f, size.y));
}

}

void GuiApp::drawSessionToolbar(const gui_session::Session& session, SessionUi& ui) {
  followTriggerInUse(ui);
  const float toolbarLineWidth = ImGui::GetContentRegionAvail().x;
  const bool stop = sessions_.startStopAction(session.id) == gui_session::StartStop::Stop;
  const std::optional<std::string> startBlocked = startBlockedText(session.id, ui);
  const bool startEnabled = sessions_.canStart(session.id) && !startBlocked;
  const bool enabled = stop ? canStop(session.id) : startEnabled;
  ImGui::BeginDisabled(!enabled);
  if (look_.iconTextButton("startstop", stop ? Icon::Stop : Icon::Start, stop ? tr("Stop") : tr("Start"))) {
    sessions_.setActive(session.id);
    if (stop) {
      pressStop(session.id);
    } else {
      pressStart(session.id, false);
    }
  }
  ImGui::EndDisabled();
  if (!stop && startBlocked) {
    tooltip(startBlocked->c_str());
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(!startEnabled);
  if (look_.iconTextButton("repeat", Icon::Repeat, tr("Repeat"))) {
    sessions_.setActive(session.id);
    pressStart(session.id, true);
  }
  ImGui::EndDisabled();
  if (startBlocked) {
    tooltip(startBlocked->c_str());
  } else {
    tooltip(tr("Capture again and again until Stop. Nothing is recorded between two captures."));
  }
  ImGui::SameLine();
  const auto saveBlocked = saveBlockedOf(ui);
  ImGui::BeginDisabled(saveBlocked.has_value());
  if (look_.iconButton("save", Icon::Save,
                 saveBlocked ? saveBlockedText(*saveBlocked).c_str() : tr("Save capture..."))) {
    sessions_.setActive(session.id);
    requestSave(session.id, gui_session_file::SaveCommand::Save);
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (look_.iconButton("load", Icon::Open, tr("Open saved session..."))) {
    requestOpen();
  }

  const ImGuiStyle& style = ImGui::GetStyle();
  const float em = ImGui::GetFontSize();
  drawTriggerInUse(session.id, ui, std::floor((std::min)(em * kTriggerNameEm, toolbarLineWidth * kTriggerNameShareOfToolbar)));
  ImGui::SameLine(0, style.ItemSpacing.x * 3);

  const bool captureControls = ui.settings && ui.capabilities;
  const std::size_t channelCount = captureControls      ? ui.settings->channels.size()
                                   : !ui.openedFrom.empty() ? ui.fileLanesShown.size()
                                                            : 0;
  const std::vector<std::size_t> rowLengths =
    gui_format::toolbarRowLengthChoices(channelCount, kToolbarChannelsPerRow);
  std::vector<float> channelWidths;
  if (captureControls || !ui.openedFrom.empty()) {
    for (const std::size_t perRow : rowLengths) {
      channelWidths.push_back(toolbarChannelGroupWidth(channelCount, perRow));
    }
  }
  const float rateLengthWidth = em * 20.0f + style.ItemSpacing.x;
  const std::string preTriggerFormat = sliderFormatWithLabel(tr("Pre-trigger"));
  const float preTriggerWidth =
    ImGui::CalcTextSize(std::format("{} 100 %", tr("Pre-trigger")).c_str()).x + style.FramePadding.x * 2 + em;
  std::vector<float> groupsBefore;
  std::vector<float> groupsAfter;
  if (captureControls) {
    groupsBefore.push_back(rateLengthWidth);
    groupsAfter.push_back(preTriggerWidth);
  }
  groupsAfter.push_back(waveformToolbarWidth());

  const bool deviceShown = session.openedFrom.empty() && session.device != std::nullopt;
  const std::string deviceText = session.openedFrom.empty() && !deviceShown ? std::string(tr("No device")) : ui.device;
  const bool deviceConnected = deviceShown && session.deviceState == gui_session::DeviceState::Connected;
  gui_devices::HeaderStatus status{};
  std::string suffix;
  if (deviceShown && !deviceConnected) {
    status = gui_devices::sessionHeaderStatus(devices_.router(), session);
    if (status.kind == gui_devices::HeaderKind::Lost) {
      suffix = tr("(disconnected)");
    } else if (status.kind == gui_devices::HeaderKind::Waiting) {
      suffix = tr("(waiting)");
    } else {
      const std::string progress = reasonWithDetail(status.reason, status.detail);
      suffix = progress.empty() ? std::string(tr("(connecting...)")) : trf("(connecting: {})", progress);
    }
  }
  float suffixWidth = suffix.empty() ? 0.0f : style.ItemSpacing.x + ImGui::CalcTextSize(suffix.c_str()).x;
  if (status.canConnectAgain) {
    suffixWidth += style.ItemSpacing.x + ImGui::CalcTextSize(tr("Connect again")).x + style.FramePadding.x * 2;
  }
  const float deviceTextWidth = ImGui::CalcTextSize(deviceText.c_str()).x;
  const gui_format::ToolbarFit fit = gui_format::fitToolbar(gui_format::ToolbarFitInput{
    .availableOnLine = ImGui::GetContentRegionAvail().x - suffixWidth,
    .lineWidth = toolbarLineWidth,
    .groupGap = style.ItemSpacing.x * 3,
    .labelWidth = deviceTextWidth,
    .labelMinimum = em * 6.0f,
    .groupsBefore = groupsBefore,
    .channelChoices = channelWidths,
    .groupsAfter = groupsAfter});
  const std::string fullName = fit.labelWidth < deviceTextWidth ? std::format("{}\n", deviceText) : std::string();

  const bool deviceDisabled = session.openedFrom.empty() && !deviceConnected;
  drawToolbarDeviceText(deviceText, fit.labelWidth, deviceDisabled);
  if (!session.openedFrom.empty()) {
    tooltip((fullName + ui.openedInfo).c_str());
  } else if (!deviceShown) {
    tooltip(tr("Device"));
  } else {
    const std::string driverLine =
      driverVersionLine(gui_devices::shownDriverName(devices_.catalog(), session.device->driver),
                        gui_devices::sessionDriverVersion(devices_.router(), *session.device));
    if (deviceConnected) {
      tooltip(std::format("{}{}\n{}", fullName, tr("Device"), driverLine).c_str());
    } else {
      tooltip((fullName + driverLine).c_str());
      ImGui::SameLine();
      if (status.kind == gui_devices::HeaderKind::Lost) {
        ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(look_.dark()));
        ImGui::TextUnformatted(suffix.c_str());
        ImGui::PopStyleColor();
        tooltip(std::format("{}\n{}", trf("Device lost: {}", status.detail), driverLine).c_str());
        if (status.canConnectAgain) {
          ImGui::SameLine();
          const float height =
            style.FramePadding.y * 2 + (std::max)(static_cast<float>(look_.iconPixels()), ImGui::GetTextLineHeight());
          if (ImGui::Button(withId(tr("Connect again"), "connect_again").c_str(), ImVec2(0, height))) {
            devices_.connectAgain(session.id);
          }
          tooltip(trf("Device lost: {}", status.detail).c_str());
        }
      } else if (status.kind == gui_devices::HeaderKind::Waiting) {
        ImGui::TextDisabled("%s", suffix.c_str());
        tooltip((std::format("{}\n{}", trf("Waiting for device: {}", reasonWithDetail(status.reason, status.detail)),
                             driverLine))
                  .c_str());
      } else {
        ImGui::TextDisabled("%s", suffix.c_str());
        tooltip(std::format("{}\n{}", tr("Connecting to device..."), driverLine).c_str());
      }
    }
  }

  const std::size_t channelsPerRow = rowLengths[fit.channelChoice];
  if (captureControls) {
    ImGui::BeginDisabled(session.running);
    nextToolbarGroup(rateLengthWidth);
    ImGui::SetNextItemWidth(em * 7.0f);
    rateCombo(ui, withId("", "rate").c_str());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(em * 13.0f);
    const float toolbarRowTop = ImGui::GetCursorScreenPos().y;
    ImGui::BeginGroup();
    lengthCombo(ui, withId("", "length").c_str());
    refusalUnderToolbarField(ui.lengthField.refusal(),
                             toolbarRowTop + style.FramePadding.y * 2.0f + static_cast<float>(look_.iconPixels()),
                             look_.dark());
    ImGui::EndGroup();
    drawToolbarChannels(ui, ui.settings->channels, {}, channelsPerRow);
    nextToolbarGroup(preTriggerWidth);
    ImGui::SetNextItemWidth(preTriggerWidth);
    preTriggerSlider(*ui.settings, "##toolbar_pretrigger", preTriggerFormat.c_str());
    tooltip(tr("Share of length before trigger, when channel has one"));
    ImGui::EndDisabled();
  } else if (!ui.openedFrom.empty()) {
    drawToolbarChannels(ui, ui.fileLanesShown, ui.keptDeviceChannels, channelsPerRow);
  }
  drawWaveformToolbar(ui);

  drawCaptureStatus(ui);

}

void GuiApp::drawSessionBody(const gui_session::Session& session, SessionUi& ui) {
  const bool onLeft = prefs_.propertiesSide == gui_prefs::PropertiesSide::Left;
  const bool open = ui.propertiesPanel.isShown();
  const float scale = look_.scale();
  const float available = ImGui::GetContentRegionAvail().x;
  const float height = ImGui::GetContentRegionAvail().y;
  const float left = ImGui::GetCursorScreenPos().x;
  const float right = left + available;
  const float splitter = kSplitterWidth * scale;
  const float activityBar =
    static_cast<float>(look_.iconPixels()) + ImGui::GetStyle().FramePadding.x * 2 +
    ImGui::GetStyle().WindowPadding.x * 2;
  const float narrowest = kPropertiesWidthMin * scale;
  static_assert(kChannelHeaderEm * 100.0f == static_cast<float>(gui_prefs::kLaneNameWidthDefaultCentiEm));
  const float fontSize = ImGui::GetFontSize();
  const float laneNarrowest = gui_prefs::laneNameWidthPixels(gui_prefs::kLaneNameWidthMinCentiEm, fontSize, 0.0f);
  const float widest = (std::max)(
    narrowest, available - laneNarrowest - splitter - activityBar - kSignalsWidthMin * scale);
  float propertiesWidth = 0;
  if (open) {
    const float wanted = ui.propertiesWidth >= 1.0f ? ui.propertiesWidth : kPropertiesWidthDefault;
    propertiesWidth = std::clamp(wanted * scale, narrowest, widest);
  }
  waveform_view::LaneNameFitInput nameFit;
  nameFit.available = available;
  nameFit.activityBar = activityBar;
  nameFit.properties = open ? splitter + propertiesWidth : 0.0f;
  nameFit.wanted =
    gui_prefs::laneNameWidthPixels(prefs_.laneNameWidthCentiEm, fontSize, (std::numeric_limits<float>::max)());
  nameFit.laneMinimum = laneNarrowest;
  nameFit.tracesMinimum = kSignalsWidthMin * scale;
  const waveform_view::LaneNameFit laneFit = waveform_view::fitLaneNameWidth(nameFit);
  const float laneWidth = std::floor(static_cast<float>(laneFit.laneNameWidth));
  const float signalsWidth = (std::max)(
    1.0f, available - laneWidth - activityBar - (open ? splitter + propertiesWidth : 0));

  const auto drawLanesAndSignals = [&] {
    const std::optional<gui_waveform_frame::LiveSource> live = followTakeover(session.id, ui);
    {
      BITOSCOPE_DRAW_PART(syncPart, frameProbe_, Prologue);
      syncWaveform(session.id, ui, live);
    }
    ui.stripShown = ui.history.stripShown(ui.repeat.on(), ui.stripShown);
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float splitterHeight = kSplitterWidth * scale;
    const float wantedHeight = ui.triggerDiagram.height >= 1.0f ? ui.triggerDiagram.height : kTimingHeightDefault;
    const float timingHeight =
      ui.triggerDiagram.open
        ? std::floor(gui_session::paneBelowHeight(wantedHeight * scale, height, leastTriggerDiagramHeight()))
        : 0.0f;
    const float strip = ui.stripShown ? repeatStripHeight() + spacing : 0.0f;
    const float below = strip + (ui.triggerDiagram.open ? timingHeight + splitterHeight : 0.0f);
    const float bodyBottom = ImGui::GetCursorScreenPos().y + height;
    ImGui::BeginGroup();
    drawWaveform(session.id, ui, laneWidth, laneWidth + signalsWidth, kSignalsWidthMin * scale, below);
    if (ui.stripShown) {
      if (ImGui::BeginChild("strip", ImVec2(laneWidth + signalsWidth, repeatStripHeight()))) {
        drawRepeatStrip(ui);
      }
      ImGui::EndChild();
    }
    if (ui.triggerDiagram.open) {
      ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
      ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, bodyBottom - timingHeight - splitterHeight));
      drawTriggerDiagramSplitter(ui, laneWidth + signalsWidth, bodyBottom, height);
      ImGui::PopStyleVar();
      drawTriggerDiagramPane(ui, ImVec2(laneWidth + signalsWidth, timingHeight), laneWidth);
    }
    ImGui::EndGroup();
  };

  const auto drawSplitter = [&] {
    ImGui::InvisibleButton("splitter", ImVec2(splitter, (std::max)(1.0f, height)));
    const bool dragging = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {
      ui.splitterGrabOffset = ImGui::GetIO().MousePos.x - (ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f;
    }
    if (hovered || dragging) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    }
    if (dragging && ImGui::IsMousePosValid()) {
      const gui_session::SplitterDrag geometry{onLeft,   left,   right,  activityBar,
                                               splitter, narrowest, widest, ui.splitterGrabOffset};
      ui.propertiesWidth =
        gui_session::propertiesWidthAtPointer(geometry, ImGui::GetIO().MousePos.x) / scale;
    }
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float x = std::floor((min.x + max.x) * 0.5f);
    const ImGuiCol color = dragging  ? ImGuiCol_SeparatorActive
                           : hovered ? ImGuiCol_SeparatorHovered
                                     : ImGuiCol_Separator;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x + 0.5f, min.y + 0.5f), ImVec2(x + 0.5f, max.y + 0.5f), ImGui::GetColorU32(color),
                                        (std::max)(1.0f, scale));
  };

  const auto drawProperties = [&] {
    const gui_session::PropertiesView view = ui.propertiesPanel.selectedView();
    const char* const childId = view == gui_session::PropertiesView::Device     ? "properties"
                                : view == gui_session::PropertiesView::Decoders ? "decoderProperties"
                                                                                : "triggerProperties";
    const bool trigger = view == gui_session::PropertiesView::Trigger;
    const bool unused = trigger && !ui.edited.view.paneScrolls;
    if (unused) {
      for (const ImGuiCol color : {ImGuiCol_ScrollbarBg, ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered,
                                   ImGuiCol_ScrollbarGrabActive}) {
        ImGui::PushStyleColor(color, ImVec4(0, 0, 0, 0));
      }
    }
    const bool visible = ImGui::BeginChild(childId, ImVec2(propertiesWidth, 0), ImGuiChildFlags_Borders,
                                           trigger ? ImGuiWindowFlags_AlwaysVerticalScrollbar : 0);
    if (unused) {
      ImGui::PopStyleColor(4);
    }
    if (visible) {
      switch (view) {
      case gui_session::PropertiesView::Device:
        drawDeviceProperties(session.id, ui);
        break;
      case gui_session::PropertiesView::Decoders:
        drawDecodersProperties(ui);
        break;
      case gui_session::PropertiesView::Trigger:
        drawTriggerProperties(session.id, ui);
        ui.edited.view.paneScrolls = ImGui::GetScrollMaxY() > 0;
        break;
      }
    }
    ImGui::EndChild();
  };
  const auto drawBar = [&] { drawPropertiesActivityBar(ui, activityBar); };

  const std::vector<gui_session::PropertiesColumn> order =
    gui_session::propertiesLayout(onLeft, open);
  for (std::size_t i = 0; i < order.size(); ++i) {
    if (i > 0) {
      ImGui::SameLine(0, 0);
    }
    switch (order[i]) {
    case gui_session::PropertiesColumn::Bar:
      drawBar();
      break;
    case gui_session::PropertiesColumn::Pane:
      drawProperties();
      break;
    case gui_session::PropertiesColumn::Splitter:
      drawSplitter();
      break;
    case gui_session::PropertiesColumn::Waveform:
      drawLanesAndSignals();
      break;
    }
  }
}

void GuiApp::drawTriggerDiagramSplitter(SessionUi& ui, float width, float bodyBottom, float bodyHeight) {
  const float scale = look_.scale();
  const float splitter = kSplitterWidth * scale;
  ImGui::InvisibleButton("timingSplitter", ImVec2((std::max)(1.0f, width), splitter));
  const bool dragging = ImGui::IsItemActive();
  const bool hovered = ImGui::IsItemHovered();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  if (ImGui::IsItemActivated()) {
    ui.triggerDiagram.splitterGrabOffset = ImGui::GetIO().MousePos.y - (min.y + max.y) * 0.5f;
  }
  if (hovered || dragging) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  if (dragging && ImGui::IsMousePosValid()) {
    const float height = gui_session::paneBelowHeightAtPointer(
      bodyBottom, splitter, ui.triggerDiagram.splitterGrabOffset, ImGui::GetIO().MousePos.y);
    const float limited = gui_session::paneBelowHeight(height, bodyHeight, leastTriggerDiagramHeight());
    ui.triggerDiagram.height = (std::max)(1.0f, limited / scale);
  }
  const float y = std::floor((min.y + max.y) * 0.5f);
  const ImGuiCol color = dragging  ? ImGuiCol_SeparatorActive
                         : hovered ? ImGuiCol_SeparatorHovered
                                   : ImGuiCol_Separator;
  ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x + 0.5f, y + 0.5f), ImVec2(max.x + 0.5f, y + 0.5f),
                                      ImGui::GetColorU32(color), (std::max)(1.0f, scale));
}

void GuiApp::drawPropertiesActivityBar(SessionUi& ui, float width) {
  if (ImGui::BeginChild("propertiesActivityBar", ImVec2(width, 0))) {
    const auto button = [&](const char* id, Icon icon, gui_session::PropertiesView view,
                            const char* label) {
      const std::optional<gui_session::PropertiesView> shown = ui.propertiesPanel.shownView();
      const bool selected = shown.has_value() && *shown == view;
      const float buttonWidth = static_cast<float>(look_.iconPixels()) + ImGui::GetStyle().FramePadding.x * 2;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gui_session::centredOffset(width, buttonWidth));
      constexpr bool mirrored = false;
      if (look_.iconButton(id, icon, label, mirrored, selected)) {
        ui.propertiesPanel.click(view);
      }
    };
    button("propertiesViewDevice", Icon::Device, gui_session::PropertiesView::Device, tr("Device"));
    button("propertiesViewDecoders", Icon::Decoders, gui_session::PropertiesView::Decoders,
           tr("Decoders"));
    button("propertiesViewTrigger", Icon::Trigger, gui_session::PropertiesView::Trigger, tr("Trigger"));
  }
  ImGui::EndChild();
}

void GuiApp::drawRepeatSettings(SessionUi& ui, gui_format::PropertyTreeColumns columns) {
  const ImVec4 refusedColor = errorTextColor(look_.dark());
  const auto number = [&](const char* label, const char* tip, std::string_view name, gui_text_field::CheckedField& field,
                          std::uint64_t& value, std::uint64_t minimum, std::uint64_t maximum) {
    propertyRowLabel(label, columns, tip);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
    const auto take = [&](std::string_view typed) {
      return gui_capture::parseCount(typed, name, minimum, maximum).transform([&](std::uint64_t count) { value = count; });
    };
    field.draw(withId("", label).c_str(), display_text::withThousands(value), refusedColor, take);
    tooltip(tip);
  };
  number(tr("Wait between"), tr("Pause between two captures of Repeat, 0 to 3'600'000 ms"), "wait between", ui.waitField,
         ui.waitBetweenMs, 0, 3'600'000);
  ImGui::SameLine();
  ImGui::TextUnformatted("ms");
  ImGui::SameLine();
  ImGui::Checkbox(tr("Save each"), &ui.saveEach);
  tooltip(tr("Repeat saves every capture to numbered files in new folder; name is asked when Repeat starts"));
  fieldRefusal(ui.waitField.refusal(), look_.dark());
  number(tr("Keep last"), tr("Number of last captures kept in memory, 1 to 1'000"), "keep last", ui.keepField, ui.keepLast,
         1, 1'000);
  fieldRefusal(ui.keepField.refusal(), look_.dark());
}

void GuiApp::drawDeviceProperties(gui_session::SessionId id, SessionUi& ui) {
  ImGui::SeparatorText(tr("Capture"));
  if (!ui.openedFrom.empty()) {
    const gui_format::PropertyTreeColumns columns = propertyColumnsFor({tr("Channels")});
    propertyRowLabel(tr("Channels"), columns,
                     tr("Channels of file; lane is hidden while its channel is not selected"));
    drawChannelSelector(ui, ui.fileLanesShown, ui.keptDeviceChannels);
  } else if (!ui.settings || !ui.capabilities) {
    disabledText(ui.capabilitiesProblem.empty() ? tr("Capture settings of this device are not known yet.")
                                                : trf("This device cannot capture: {}", ui.capabilitiesProblem));
  } else {
    ImGui::BeginDisabled(runsOrRepeats(ui));
    const gui_format::PropertyTreeColumns columns = propertyColumnsFor(
      {tr("Sample rate"), tr("Length"), tr("Channels"), tr("Pre-trigger"), tr("Wait between"), tr("Keep last")});
    propertyRowLabel(tr("Sample rate"), columns, tr("Fixed while device runs"));
    rateCombo(ui, "##capture_rate");
    propertyRowLabel(tr("Length"), columns);
    lengthCombo(ui, "##capture_length");
    fieldRefusal(ui.lengthField.refusal(), look_.dark());
    propertyRowLabel(tr("Channels"), columns,
                     tr("Channels next capture takes; lane of capture shown is hidden "
                        "while its channel is not selected"));
    drawChannelSelector(ui, ui.settings->channels);
    propertyRowLabel(tr("Pre-trigger"), columns, tr("Share of length before trigger, when channel has one"));
    preTriggerSlider(*ui.settings, "##pretrigger", "%d %%");
    drawRepeatSettings(ui, columns);
    ui.history.setKeep(static_cast<std::size_t>(ui.keepLast));
    ImGui::EndDisabled();
  }

  ui.deviceProperties.draw({runsOrRepeats(ui), sessions_.deviceCaptures(id)});
}

void GuiApp::drawChannelSelector(SessionUi& ui, std::vector<bool>& selected,
                                 const std::vector<std::uint32_t>& entryChannel) {
  const float buttonSize = std::round(ImGui::GetFontSize() * 1.7f);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float controlX = ImGui::GetCursorScreenPos().x;
  gui_format::ChannelGridSpec spec;
  spec.perRow = static_cast<std::size_t>(
    gui_format::buttonsPerRow(ImGui::GetContentRegionAvail().x, buttonSize, style.ItemSpacing.x));
  spec.tileWidth = buttonSize;
  spec.tileHeight = buttonSize;
  spec.gapX = style.ItemSpacing.x;
  spec.gapY = style.ItemSpacing.y;
  drawChannelGrid("##channels", ui, selected, entryChannel, gui_format::channelGrid(selected.size(), spec),
                  ImGui::GetFontSize());
  ImGui::SetCursorScreenPos(ImVec2(controlX, ImGui::GetCursorScreenPos().y));
  drawChannelPresets(ui, selected, entryChannel, ChannelPresetLook::Text);
}

void GuiApp::drawChannelGrid(const char* id, const SessionUi& ui, std::vector<bool>& selected,
                             const std::vector<std::uint32_t>& entryChannel, const gui_format::ChannelGrid& grid,
                             float numberSize) {
  namespace wv = waveform_view;
  namespace gc = gui_capture;
  const bool dark = look_.dark();
  const float rounding = std::round((std::min)(grid.tileWidth, grid.tileHeight) * 0.3f);
  const float outline = (std::max)(1.0f, std::round(look_.scale()));
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(id, ImVec2((std::max)(1.0f, grid.width), (std::max)(1.0f, grid.height)));
  const ImGuiID paintKey = ImGui::GetItemID();
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const std::optional<std::size_t> under =
    gui_format::channelGridCellAt(grid, mouse.x - origin.x, mouse.y - origin.y);
  const bool overChannel = under && *under < selected.size();
  constexpr int kNoPaint = -1;
  ImGuiStorage* storage = ImGui::GetStateStorage();
  if (ImGui::IsItemActivated()) {
    storage->SetInt(paintKey, overChannel ? static_cast<int>(!selected[*under]) : kNoPaint);
  }
  if (ImGui::IsItemActive() && overChannel) {
    const int paint = storage->GetInt(paintKey, kNoPaint);
    if (paint != kNoPaint) {
      wv::setChannelSelected(selected, static_cast<std::uint32_t>(*under), paint == 1);
    }
  }
  const auto channelOf = [&](std::size_t i) {
    return i < entryChannel.size() ? entryChannel[i] : static_cast<std::uint32_t>(i);
  };
  if (overChannel && !ImGui::IsItemActive() && ImGui::IsItemHovered()) {
    const std::uint32_t channel = channelOf(*under);
    const std::string name = gc::shownChannelName(ui.channelUserNames, ui.channelNames, channel);
    std::string tip = name.empty() ? trf("Channel {}", channel) : trf("Channel {}: {}", channel, name);
    tip += "\n";
    tip += selected[*under] && std::count(selected.begin(), selected.end(), true) == 1
             ? tr("At least one channel must stay selected")
             : tr("Click or drag across channels to select or deselect them");
    ImGui::SetTooltip("%s", tip.c_str());
  }

  ImFont* font = ImGui::GetFont();
  for (std::size_t i = 0; i < selected.size() && i < grid.cells.size(); ++i) {
    const std::uint32_t channel = channelOf(i);
    const wv::SelectorButtonColors button = wv::selectorButtonColors(gc::channelColorOrPalette(ui.channelColors, channel), dark);
    const ImU32 color = dimmedWhenDisabled(button.fill);
    const ImU32 outlineColor = dimmedWhenDisabled(button.outline);
    const ImU32 markColor = dimmedWhenDisabled(button.unselectedMark);
    const ImU32 selectedTextColor = dimmedWhenDisabled(button.selectedText);
    const ImVec2 pos(origin.x + grid.cells[i].x, origin.y + grid.cells[i].y);
    const ImVec2 max(pos.x + grid.tileWidth, pos.y + grid.tileHeight);
    if (selected[i]) {
      draw->AddRectFilled(pos, max, color, rounding);
      if (button.outlined) {
        addEdgeCentredOutline(draw, pos, max, outlineColor, rounding, outline);
      }
    } else {
      addEdgeCentredOutline(draw, pos, max, markColor, rounding, outline);
    }
    if (numberSize > 0.0f) {
      const std::string label = std::to_string(channel);
      const ImVec2 textSize = font->CalcTextSizeA(numberSize, FLT_MAX, 0.0f, label.c_str());
      draw->AddText(font, numberSize,
                    ImVec2(pos.x + (grid.tileWidth - textSize.x) * 0.5f, pos.y + (grid.tileHeight - textSize.y) * 0.5f),
                    selected[i] ? selectedTextColor : markColor, label.c_str());
    }
  }
}

void GuiApp::drawChannelPresets(const SessionUi& ui, std::vector<bool>& selected,
                                const std::vector<std::uint32_t>& entryChannel, ChannelPresetLook look) {
  namespace wv = waveform_view;
  constexpr std::size_t kPulses = 0;
  constexpr std::size_t kConnected = 1;
  constexpr std::size_t kOne = 2;
  constexpr std::size_t kAll = 3;
  SessionWaveform* const shown = ui.waveform.get();
  const bool captureShown =
    shown != nullptr && shown->sources.shows() == gui_waveform_frame::WaveformSourceChain::Shows::Kept &&
    shown->sources.source() != nullptr;
  const bool summaryPending = captureShown && shown->sources.source()->summaryPendingBefore() != 0;
  if (captureShown && !summaryPending && !shown->channelsWithPulses) {
    shown->channelsWithPulses = wv::channelsWithPulses(*shown->sources.source(), shown->sources.laneDevice());
  }
  std::vector<std::uint32_t> pulsingEntries;
  if (captureShown && !summaryPending) {
    pulsingEntries = entryChannel.empty() ? *shown->channelsWithPulses
                                          : wv::lanesOfChannels(entryChannel, *shown->channelsWithPulses);
  }
  const auto isEntry = [&](std::uint32_t c) { return c < selected.size(); };
  const bool anyPulsing = std::ranges::any_of(pulsingEntries, isEntry);
  std::vector<std::uint32_t> connected;
  for (const auto& decoder : ui.decoders) {
    const std::vector<std::uint32_t> bound = decoder.boundDeviceChannels();
    connected.insert(connected.end(), bound.begin(), bound.end());
  }
  const std::vector<std::uint32_t> connectedEntries =
    entryChannel.empty() ? connected : wv::lanesOfChannels(entryChannel, connected);
  const bool anyConnected = std::ranges::any_of(connectedEntries, isEntry);
  const std::array<const char*, 4> names{tr("With pulses"), tr("Connected only"), tr("One"), tr("All")};
  const std::array<const char*, 4> details{
    !captureShown    ? tr("No capture is shown")
    : summaryPending ? tr("Samples before trigger are still being summarized")
    : !anyPulsing    ? tr("No channel has pulses: every lane stays high or low")
                     : tr("Hide channels whose lane stays high or low for whole capture"),
    anyConnected ? tr("Select only channels connected to decoder") : tr("No channel is connected to decoder"),
    tr("Select only first channel"), tr("Select every channel")};
  const std::array<bool, 4> enabled{anyPulsing, anyConnected, true, true};
  std::array<bool, 4> pressed{};
  if (look == ChannelPresetLook::Icons) {
    constexpr std::array<Icon, 4> icons{Icon::ChannelsPulses, Icon::ChannelsConnected, Icon::ChannelsOne,
                                        Icon::ChannelsAll};
    constexpr std::array<const char*, 4> ids{"channels_pulses", "channels_connected", "channels_one", "channels_all"};
    for (std::size_t i = 0; i < pressed.size(); ++i) {
      if (i != 0) {
        ImGui::SameLine();
      }
      ImGui::BeginDisabled(!enabled[i]);
      pressed[i] = look_.iconButton(ids[i], icons[i], std::format("{}\n{}", names[i], details[i]).c_str());
      ImGui::EndDisabled();
    }
  } else {
    const std::array<std::string, 4> labels{withId(names[kPulses], "channels/pulses"),
                                            withId(names[kConnected], "channels/connected"),
                                            withId(names[kOne], "channels/one"), withId(names[kAll], "channels/all")};
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float controlX = ImGui::GetCursorScreenPos().x;
    std::array<float, labels.size()> labelWidths{};
    for (std::size_t i = 0; i < labels.size(); ++i) {
      constexpr bool hideTextAfterDoubleHash = true;
      labelWidths[i] = ImGui::CalcTextSize(labels[i].c_str(), nullptr, hideTextAfterDoubleHash).x +
                       ImGui::GetStyle().FramePadding.x * 2.0f;
    }
    const std::vector<int> rows = gui_format::buttonRows(labelWidths, gap, ImGui::GetContentRegionAvail().x);
    for (std::size_t i = 0; i < labels.size(); ++i) {
      if (i != 0 && rows[i] == rows[i - 1]) {
        ImGui::SameLine(0.0f, gap);
      } else if (i != 0) {
        ImGui::SetCursorScreenPos(ImVec2(controlX, ImGui::GetCursorScreenPos().y));
      }
      ImGui::BeginDisabled(!enabled[i]);
      pressed[i] = ImGui::Button(labels[i].c_str());
      ImGui::EndDisabled();
      tooltip(details[i]);
    }
  }
  if (pressed[kPulses]) {
    wv::selectOnlyChannels(selected, pulsingEntries);
  }
  if (pressed[kConnected]) {
    wv::selectOnlyChannels(selected, connectedEntries);
  }
  if (pressed[kOne]) {
    wv::selectOneChannel(selected);
  }
  if (pressed[kAll]) {
    wv::selectAllChannels(selected);
  }
}

void GuiApp::nextToolbarGroup(float width) {
  ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 3);
  if (ImGui::GetContentRegionAvail().x < width) {
    ImGui::NewLine();
  }
}

gui_format::ChannelGridSpec GuiApp::toolbarChannelSpec(std::size_t channels, std::size_t perRow) const {
  const float em = ImGui::GetFontSize();
  const float height = static_cast<float>(look_.iconPixels()) + ImGui::GetStyle().FramePadding.y * 2.0f;
  const std::size_t rows = (channels + perRow - 1) / perRow;
  gui_format::ChannelGridSpec spec;
  spec.perRow = perRow;
  spec.groupLength = kToolbarChannelGroup;
  spec.gapX = (std::max)(1.0f, std::round(look_.scale() * 2.0f));
  spec.gapY = spec.gapX;
  spec.groupGap = (std::max)(spec.gapX + 1.0f, std::round(em * 0.25f));
  spec.tileWidth = std::round(em * 1.1f);
  const float rowsGap = spec.gapY * static_cast<float>(rows > 0 ? rows - 1 : 0);
  spec.tileHeight = (std::max)(std::round(em * 0.6f),
                               std::floor((height - rowsGap) / static_cast<float>((std::max)(rows, std::size_t{1}))));
  return spec;
}

float GuiApp::toolbarChannelGroupWidth(std::size_t channels, std::size_t perRow) const {
  const ImGuiStyle& style = ImGui::GetStyle();
  const float presetsWidth = style.ItemSpacing.x + look_.iconButtonWidth() * 4.0f + style.ItemSpacing.x * 3.0f;
  return gui_format::channelGrid(channels, toolbarChannelSpec(channels, perRow)).width + presetsWidth;
}

void GuiApp::drawToolbarChannels(SessionUi& ui, std::vector<bool>& selected,
                                 const std::vector<std::uint32_t>& entryChannel, std::size_t perRow) {
  const float em = ImGui::GetFontSize();
  const gui_format::ChannelGridSpec spec = toolbarChannelSpec(selected.size(), perRow);
  const gui_format::ChannelGrid grid = gui_format::channelGrid(selected.size(), spec);
  nextToolbarGroup(toolbarChannelGroupWidth(selected.size(), perRow));
  const float numberSize = std::round((std::min)(em * 0.8f, spec.tileHeight * 0.85f));
  drawChannelGrid("##toolbar_channels", ui, selected, entryChannel, grid, numberSize);
  ImGui::SameLine();
  drawChannelPresets(ui, selected, entryChannel, ChannelPresetLook::Icons);
}

void GuiApp::createSessionFor(const std::string& driver, const ipc::DeviceInfo& device) {
  const gui_session::SessionId id =
    sessions_.add([](std::uint64_t n) { return trf("Session {}", n); });
  const std::string label =
    gui_devices::deviceLabel(gui_devices::shownDriverName(devices_.catalog(), driver), device);
  uiOf(id).device = label;
  logger_.logf(log::LogLevel::info, "gui", "New session: {}, device {}", sessions_.find(id)->name,
               label);
  devices_.bind(id, driver, device);
  followNamesOfDevices();
}

}
