/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <armed_counts.h>
#include <lookback.h>
#include <match_box.h>
#include <match_search.h>
#include <raw_buffer_signal_view.h>
#include <imgui.h>

#include <capture_end_recorder.h>
#include <capture_events.h>
#include <capture_history.h>
#include <capture_run.h>
#include <capture_settings.h>
#include <capture_status.h>
#include <device_abilities.h>
#include <device_events.h>
#include <checked_field.h>
#include <chosen_file.h>
#include <close_flow.h>
#include <string_view>
#include <color_choice.h>
#include <frame_probe.h>
#include <generator_switch_off.h>
#include <gui_event_queue.h>
#include <interaction.h>
#include <lane_display.h>
#include <lane_order.h>
#include <annotation_store.h>
#include <decode_events.h>
#include <decoder.h>
#include <decoder_config.h>
#include <decoder_lane_model.h>
#include <decoder_picker.h>
#include <file_worker.h>
#include <free_worker.h>
#include <wait_guard.h>
#include <find_matches.h>
#include <lane_picture_cache.h>
#include <decoder_registry.h>
#include <decoder_worker.h>
#include <gui_decoders.h>
#include <loaded_decoders.h>
#include <option_text_buffers.h>
#include <live_capture_slot.h>
#include <next_shown.h>
#include <panel_decodes.h>
#include <source_chain.h>
#include <logger.h>
#include <memory_ledger.h>
#include <panel_capture.h>
#include <repeat_run.h>
#include <preferences.h>
#include <task_pool.h>
#include <files_not_opened.h>
#include <properties_panel.h>
#include <question_queue.h>
#include <save_command.h>
#include <property_editor_model.h>
#include <channel_grid_layout.h>
#include <property_tree_layout.h>
#include <session_list.h>
#include <session_load.h>
#include <session_save.h>
#include <saved_triggers.h>
#include <shown_trigger.h>
#include <signal_take.h>
#include <trigger_use.h>
#include <start_flow.h>
#include <start_memory.h>
#include <whole_file.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "device_properties_panel.h"
#include "devices.h"
#include "edited_trigger.h"
#include "file_dialogs.h"
#include "firmware_window.h"
#include "help_windows.h"
#include "log_panel.h"
#include "look.h"
#include "messages.h"
#include "new_session_window.h"
#include "replace_questions.h"
#include "saved_trigger_panel.h"
#include "stored_settings.h"
#include "trigger_card.h"
#include "trigger_diagram.h"
#include "ui_language.h"
#include "window_style.h"

namespace bitoscope::gui {

class PlatformServices;
struct SessionWaveform;

inline constexpr std::string_view kSessionWindows = "session/";

class GuiApp {
 public:
  GuiApp(PlatformServices& platform, const gui_prefs::StartupPreferences& startup);
  ~GuiApp();
  GuiApp(const GuiApp&) = delete;
  GuiApp& operator=(const GuiApp&) = delete;

  void configure(float dpiScale);

  void setDpiScale(float dpiScale) { look_.setDpiScale(dpiScale); }

  void systemThemeChanged() { look_.systemThemeChanged(); }

  void beginFrame();

  bool pumpBackground();

  void graphicsLost() { look_.forgetTextures(); }

  bool captureRunning() const;
  bool captureAdvanced();
  std::string windowTitle(std::string_view base) const;
  bool asyncWorkInFlight() const;
  bool wantsMoreFrames() const;
  bool reduceIdleFrameRate() const { return prefs_.reduceIdleFrameRate; }

  void setWakeCallback(std::function<void()> wake);

  void drawFrame();

  void setFrameProbe(gui_frame_probe::FrameProbe* probe) { frameProbe_ = probe; }

  std::array<float, 4> clearColor() const;

  void requestAppClose();
  void requestAppEnd();
  bool closeConfirmed() const { return closeConfirmed_; }

  void shutdown();

  log::Logger& logger() { return logger_; }

  struct PanelCaptureStatus {
    std::string name;
    gui_capture::CaptureStatus status;
  };
  std::vector<PanelCaptureStatus> panelCaptureStatuses() const;

  std::vector<gui_trigger::ShownTrigger> panelTriggers() const;

 private:
  struct StripAim {
    std::uint64_t number = 0;
    float left = 0.0f;
    float total = 0.0f;
    float visible = 0.0f;
    bool operator==(const StripAim&) const = default;
  };

  struct NumberedFiles {
    gui_session_file::SaveTarget next;
    std::string newest{};
  };

  struct StoredTrigger {
    gui_prefs::SessionPanelState asStored;
    trigger_file::TriggerFile trigger;
    gui_trigger::TriggerHome home;
  };

  struct SessionUi {
    SessionUi(DevicePropertiesPanel::Parts parts, gui_session::SessionId id) : deviceProperties(std::move(parts), id) {}

    std::string device;
    gui_session::PropertiesPanel propertiesPanel;
    float propertiesWidth = 0;
    float splitterGrabOffset = 0;
    std::shared_ptr<SessionWaveform> waveform;

    gui_capture::DeviceAbilities abilities;
    std::optional<host::pipe::LaCapabilities> capabilities;
    std::string capabilitiesProblem;
    std::optional<gui_capture::CaptureSettings> settings;
    DevicePropertiesPanel deviceProperties;
    std::vector<waveform_view::ColorChoice> channelColors;
    std::vector<waveform_view::ColorChoice> channelDefaultColors;
    std::vector<std::string> channelNames;
    std::vector<std::string> channelUserNames;

    gui_capture::PanelCapture capture;
    gui_capture::StartFlow startFlow;
    gui_text_field::CheckedField lengthField;
    bool rememberUnsavedChoice = false;
    std::optional<gui_capture::CaptureRequest> startRequest;
    std::optional<gui_capture::RoomPlan> startRoom;
    std::optional<gui_capture::Alternatives> alternatives;
    std::optional<std::string> startProblem;
    gui_capture::CaptureRun run;
    gui_capture::RepeatRun repeat;
    gui_capture::CaptureHistory history;
    bool startRepeats = false;
    bool saveEach = false;
    std::optional<std::filesystem::path> pendingSeriesFile;
    std::optional<NumberedFiles> filesOfSeries;
    std::optional<NumberedFiles> filesOfSaveAll;
    std::uint64_t seriesAttempts = 0;
    std::string repeatFailure;
    std::uint64_t shownWaitSeconds = 0;
    std::uint64_t waitBetweenMs = 0;
    std::uint64_t keepLast = 10;
    gui_text_field::CheckedField waitField;
    gui_text_field::CheckedField keepField;
    std::shared_ptr<gui_capture::LiveCaptureSlot> slot;
    std::optional<gui_capture::CaptureRequest> running;
    gui_waveform_frame::LiveTakeover takeover;
    std::vector<std::uint32_t> keptDeviceChannels;
    std::vector<bool> fileLanesShown;

    std::chrono::system_clock::time_point capturedAt{};
    std::vector<capture::SavedProperty> keptDeviceProperties;
    std::string openedFrom;
    std::string openedInfo;

    std::vector<gui_decode::DecoderConfig> decoders;
    gui_decode::DecoderSetup loadedDecoderSetup;
    std::vector<std::size_t> loadedDecoderSkipped;
    std::optional<std::string> loadedLaneOrder;
    bool decodersWait = false;
    gui_decode::CaptureLanes lanes;
    gui_decode::NextShown nextShown;
    bool runBehindShown = false;
    bool stripShown = false;
    float stripScroll = 0.0f;
    StripAim stripAim;
    gui_decode::DecoderLaneLabelCache laneLabels;
    std::vector<gui_decode::LanePictureCache> lanePictures;
    std::uint64_t laneViewSerial = 0;
    std::optional<capture::RawBufferSignalView> laneView;
    std::string addDecoderPick;
    std::uint32_t nextDecoderColor = 0;
    std::array<char, 64> decoderFilter{};
    bool decoderFilterFocus = false;
    gui_decode::OptionTextBuffers decoderOptionBuffers;
    std::vector<std::string> loadedDecoderPresentation;
    std::vector<capture::DecoderVersions> loadedDecoderVersions;
    std::map<std::string, gui_text_field::CheckedField, std::less<>> decoderNumbers;

    EditedTrigger edited;
    std::optional<StoredTrigger> storedTrigger;
    gui_trigger::TriggerUse triggerUse;
    TriggerDiagramState triggerDiagram;
    std::string keptTriggerProblem;
    gui_trigger::ArmedCounts armedCounts;
    std::shared_ptr<gui_trigger::MatchSearch> matches;
    std::shared_ptr<gui_trigger::PlaceTake> placeTake;
    std::shared_ptr<gui_trigger::PieceTake> pieceTake;
    TriggerViewState takeView;
    TriggerDiagramState takeDiagram;
    bool writingTable = false;

    waveform_view::LaneOrder laneOrder;
    std::optional<waveform_view::PinSide> lanePinSide;
  };

  SessionUi& uiOf(gui_session::SessionId id);

  struct WaveformFrame;
  class WaveformDrawing;
  class WaveformInput;
  class LaneHeaders;
  class DecoderLanes;
  class SignalLanes;
  class WaveformOverlays;
  class LaneDragging;
  class WaveformPopups;

  void chooseLanguage(std::string preference);
  template <typename Value>
  bool changePreference(Value gui_prefs::Preferences::*setting, const Value& value) {
    if (prefs_.*setting == value) return false;
    prefs_.*setting = value;
    savePreferencesNow();
    return true;
  }
  void setThemeMode(gui_prefs::ThemeMode mode);
  void toggleFullScreen();
  void chooseFontChoice(gui_prefs::FontChoice choice);

  void zoomIn();
  void zoomOut();
  void resetZoom();
  void setZoomPercent(std::int32_t percent);
  gui_prefs::Preferences currentPreferences();
  static void storeTrigger(const SessionUi& ui, gui_prefs::SessionPanelState& state);
  void savePreferencesNow();
  void fileWorkFailed(std::string_view name, const std::string& why);
  void createSessionFor(const std::string& driver, const ipc::DeviceInfo& device);
  void status(std::string message);

  void startDevices();
  void followNamesOfDevices();
  static std::string disabledReasonText(const gui_session::DeviceDisabledReason& reason);

  void syncCaptureSettings(const gui_session::Session& session, SessionUi& ui);
  void takeOverDevice(const gui_session::Session& session, SessionUi& ui);
  static bool runsOrRepeats(const SessionUi& ui) { return ui.capture.running() || ui.repeat.on(); }
  std::optional<std::string> startBlockedText(gui_session::SessionId id, const SessionUi& ui) const;
  void pressStart(gui_session::SessionId id, bool repeats,
                  std::optional<std::filesystem::path> seriesFile = std::nullopt);
  static std::optional<gui_capture::PanelCapture::SaveBlocked> saveBlockedOf(const SessionUi& ui);
  static bool savesFile(const SessionUi& ui);
  static std::size_t unsavedCount(const SessionUi& ui);
  void saveSeriesCapture(gui_session::SessionId id, const gui_capture::HistoryEntry& entry);
  using SaveResult = std::expected<gui_session_file::SavedFile, whole_file::NotWritten>;
  void seriesSaveEnded(gui_session::SessionId id, const SaveResult& result);
  bool pumpRepeat();
  bool deviceStillThere(const gui_session::Session& session);
  void drawRepeatSettings(SessionUi& ui, gui_format::PropertyTreeColumns columns);
  bool canStop(gui_session::SessionId id) const;
  void pressStop(gui_session::SessionId id);
  void advanceStartFlow(gui_session::SessionId id, SessionUi& ui);
  bool saveBeforeStart();
  void endSaveAll(gui_session::SessionId id, SessionUi& ui);
  std::expected<acquisition::MemoryCheck, std::string> checkMemory(const gui_capture::CaptureRequest& request,
                                                                  std::uint64_t freedBytes);
  std::expected<acquisition::MemoryCheck, std::string> checkMemory(const gui_capture::CaptureRequest& request,
                                                                  capture::MemoryProbe& probe,
                                                                  std::optional<acquisition::MemoryPromise> promised);
  void letGoShownCapture(SessionUi& ui, const std::string& name);
  void cannotStart(gui_session::SessionId id, SessionUi& ui, std::string why);
  std::string deviceNotReadyText(gui_session::SessionId id) const;
  bool makeRoomForCapture(gui_session::SessionId id, SessionUi& ui);
  void launchCapture(gui_session::SessionId id, SessionUi& ui, std::shared_ptr<capture::CaptureMemory> memory,
                     std::optional<acquisition::MemoryPromise> promised);
  void repeatStartTried(gui_session::SessionId id, SessionUi& ui);
  void goOnWithStarts(const std::function<bool(gui_capture::StartFlow& flow)>& roomIsBack);
  gui_capture::StillHolding stillHoldingMemory() const;
  SessionUi* runOwner(std::uint64_t run, gui_session::SessionId* id = nullptr);
  void captureFinished(std::uint64_t run, const std::expected<acquisition::SessionResult, std::string>& result);
  std::string settingsProblemText(const gui_capture::SettingsProblem& problem) const;
  void startAnswered(gui_session::SessionId id, SessionUi& ui);
  void drawUnsavedQuestion(gui_session::SessionId id, SessionUi& ui);
  void drawStartAnywayQuestion(gui_session::SessionId id, SessionUi& ui);
  void drawStartRefusal(gui_session::SessionId id, SessionUi& ui);
  void drawStartProblem(gui_session::SessionId id, SessionUi& ui);
  std::vector<gui_capture::ClosingPanel> closingPanels() const;
  gui_capture::UnsavedPolicy rememberedUnsavedPolicy() const;
  void requestPanelClose(gui_session::SessionId id);
  bool advanceCloseFlow();
  bool tellsSettingsNotStored() const;
  std::vector<gui_capture::StillGoing> stillGoing() const;
  std::string shownNameOf(const gui_devices::DeviceName& device) const;
  void endRunsAndOutputsWhileDevicesAreOpen();
  void endPrograms();
  void drawClosing();
  void drawCloseQuestion();
  std::string closeSaveBlockedText() const;
  void closeSession(gui_session::SessionId id);
  void drawCaptureStatus(SessionUi& ui);
  std::string captureStatusText(gui_session::SessionId id) const;
  static std::string durationText(std::uint64_t samples, std::uint64_t rateMilliHz);
  void rateCombo(SessionUi& ui, const char* id);
  void lengthCombo(SessionUi& ui, const char* id);

  struct SaveJob {
    gui_session::SessionId session = 0;
    gui_capture::HistoryEntry entry;
    gui_capture::CaptureSaving::Save save;
    bool withMarks = false;
  };
  using SaveEnded = std::function<void(const SaveResult& result)>;
  void requestSave(gui_session::SessionId id, gui_session_file::SaveCommand command);
  static std::optional<SaveJob> saveJobOf(gui_session::SessionId id, const SessionUi& ui,
                                          std::optional<std::uint64_t> number = std::nullopt);
  static bool isOnScreen(const SessionUi& ui, const gui_capture::CaptureOutcome& capture);
  void saveNextUnsaved(gui_session::SessionId id);
  void saveAsChosen(SaveJob job, const gui_file_work::ChosenFile& chosen);
  void saveOntoKnownFile(SaveJob job, const std::filesystem::path& path, whole_file::Existing existingEdits);
  void saveWhole(SaveJob job, gui_session_file::SaveTarget target, std::string replacedRecent = {}, SaveEnded ended = {});
  void saveNumbered(SaveJob job, std::optional<NumberedFiles> SessionUi::*files, SaveEnded ended = {});
  gui_session_file::SaveView saveViewOf(const SessionUi& ui, const SaveJob& job) const;
  std::expected<capture::CaptureMetadata, std::string> metadataOf(const SessionUi& ui, const SaveJob& job) const;
  std::optional<gui_session_file::DecoderUpdate> decoderUpdateOf(const SessionUi& ui, const SaveJob& job) const;
  void inPlaceSaveEnded(SaveJob job, const gui_capture::KnownFile& file, const gui_session_file::InPlaceResult& result,
                        const std::optional<gui_session_file::DecoderUpdate>& decoders);
  void tellOtherTabs(const SaveJob& job, const gui_capture::KnownFile& file, gui_session_file::Wrote wrote) const;
  void captureSaved(SaveJob& job, const gui_session_file::SavedFile& file, std::string_view replacedRecent);
  void captureNotSaved(SaveJob& job, const std::string& why, std::string message);
  void askToReplace(SaveJob job, const std::filesystem::path& path, ReplaceQuestions::Reason reason,
                    std::function<void(SaveJob job)> save);
  void requestOpen();
  enum class OpenedBy { Dialog, RecentFiles, Restore, TriedAgain };
  void openFile(const std::filesystem::path& path, OpenedBy by);
  void continueRestore();
  struct FileRead {
    bool exists = true;
    std::expected<std::vector<gui_session_file::LoadedPanel>, std::string> panels;
  };
  void fileOpened(const std::filesystem::path& path, OpenedBy by, FileRead read);
  void recentFileMissing(const std::filesystem::path& path);
  void lookForRecentFiles();
  void finishRestore();
  void opened(const std::filesystem::path& path,
              std::expected<std::vector<gui_session_file::LoadedPanel>, std::string> result, OpenedBy by);
  void noteRecentFile(const std::filesystem::path& path, std::string_view replaced = {});
  void rememberFile(const std::filesystem::path& path, std::string_view replaced = {});
  std::string sessionFileOf(gui_session::SessionId id) const;
  static std::string saveBlockedText(gui_capture::PanelCapture::SaveBlocked why);
  void drawOpenRecentMenu();
  std::uint64_t tell(std::string text);
  void drawQuestions();
  void drawLeaveWithoutWaitingQuestion();
  void drawFilesNotOpened();

  void syncWaveform(gui_session::SessionId id, SessionUi& ui, const std::optional<gui_waveform_frame::LiveSource>& live);
  void dropWaveformCapture(SessionUi& ui);
  void retireWaveform(SessionUi& ui);
  void waveformCommand(SessionUi& ui, waveform_view::ViewCommand command, double anchorPixelX);
  void applyLaneAction(SessionUi& ui, const waveform_view::LaneActionResult& result);
  void resetLaneOrder(SessionUi& ui);
  void trimCapture(gui_session::SessionId id, SessionUi& ui, gui_capture::TrimSide side, std::uint64_t at);
  void trimMenuItems(gui_session::SessionId id, SessionUi& ui);
  static bool hasLanes(const SessionUi& ui);

  void handleZoomShortcuts();
  SessionWaveform* activeWaveform();
  void openFind(SessionWaveform& waveform);
  void stepFind(SessionWaveform& waveform, bool forward);
  void handleFindShortcuts();
  struct MatchArea {
    float left = 0;
    float width = 0;
    float rulerBottom = 0;
    float rulerHeight = 0;
    float lineWidth = 0;
  };
  static std::optional<gui_trigger::SearchedCapture> searchedCaptureOf(const SessionUi& ui);
  static gui_trigger::OpenLines linesOfBuffer();
  std::function<void(std::uint64_t)> captureWorkReleased();
  static void lowerThisThread();
  bool pumpMatches();
  bool matchesNeedPolling() const;
  gui_trigger::MatchBoxText matchBoxTextOf(const SessionUi& ui) const;
  void stepMatch(SessionUi& ui, bool forward);
  void handleMatchShortcuts();
  void drawMatchesBox(gui_session::SessionId id, SessionUi& ui);
  static gui_trigger::MatchShown matchesDrawn(const SessionUi& ui);
  static std::optional<std::pair<std::uint64_t, std::string>> currentMatchFlag(const SessionUi& ui);
  void drawMatchTicks(ImDrawList* draw, const SessionUi& ui, const MatchArea& area) const;
  std::optional<gui_decode::FindMatch> updateFind(SessionUi& ui, const waveform_view::LaneDisplay& lanes,
                                                  std::span<const gui_decode::DecoderLaneModel> decoderLanes,
                                                  std::uint64_t anchor);
  void drawFindBox(SessionWaveform& waveform, float right, float top, bool dark);
  void drawMenuBar();
  void drawStatusBar();
  void buildDefaultLayout(ImGuiID dockspace);
  void drawNoSessionHint();
  void drawSession(const gui_session::Session& session, ImGuiID centralNode, bool toFront);
  void drawSessionToolbar(const gui_session::Session& session, SessionUi& ui);
  void drawSessionBody(const gui_session::Session& session, SessionUi& ui);
  static float repeatStripHeight();
  void chooseCapture(SessionUi& ui, std::uint64_t number);
  void drawRepeatStrip(SessionUi& ui);
  void drawWaveformToolbar(SessionUi& ui);
  static void nextToolbarGroup(float width);
  float waveformToolbarWidth() const;
  gui_format::ChannelGridSpec toolbarChannelSpec(std::size_t channels, std::size_t perRow) const;
  float toolbarChannelGroupWidth(std::size_t channels, std::size_t perRow) const;
  void drawToolbarChannels(SessionUi& ui, std::vector<bool>& selected, const std::vector<std::uint32_t>& entryChannel,
                           std::size_t perRow);
  void drawWaveform(gui_session::SessionId sessionId, SessionUi& ui, float headerWidth, float width,
                    float tracesMinimum, float below);
  void drawPropertiesActivityBar(SessionUi& ui, float width);
  void drawDeviceProperties(gui_session::SessionId id, SessionUi& ui);
  const decode::DecoderRegistry& decoderRegistry() const;
  void startDecoders();
  void decodersReady(std::shared_ptr<const gui_decode::DecoderCatalog> catalog);
  void takeTriggerOfCapture(SessionUi& ui, const std::string& name);
  void bringBackDecoders(gui_session::SessionId id, SessionUi& ui);
  void endDecoders();
  static std::vector<gui_decode::CapturedChannel> capturedChannelsFor(const SessionUi& ui,
                                                                      std::span<const std::uint32_t> devices);
  void runDecodersForSession(gui_session::SessionId id, SessionUi& ui);
  void decodeSessionAgain(gui_session::SessionId id, SessionUi& ui);
  void decodeOutOfSight(gui_session::SessionId id, SessionUi& ui, std::uint64_t capture);
  bool pumpNextShown();
  void showNewestNow(gui_session::SessionId id, SessionUi& ui);
  void showCapture(gui_session::SessionId id, SessionUi& ui, gui_decode::NextShown::Change change);
  void takeCaptureFacts(SessionUi& ui, const gui_capture::HistoryEntry& entry);
  void startDecodeRun(gui_session::SessionId id, SessionUi& ui);
  struct PreparedRun {
    std::uint64_t id = 0;
    decode::ChainPlan plan;
    gui_decode::DecodeMemory memory;
  };
  using RunBudget = std::function<std::expected<std::uint64_t, std::string>()>;
  std::optional<PreparedRun> prepareDecodeRun(gui_session::SessionId id, SessionUi& ui, gui_decode::CaptureLanes& lanes,
                                              std::span<const std::uint32_t> devices, const decode::CaptureFacts& facts,
                                              const RunBudget& budget);
  void decodeCapture(gui_session::SessionId id, SessionUi& ui, gui_decode::CaptureLanes& lanes,
                     const gui_capture::CaptureOutcome& capture, std::span<const std::uint32_t> devices);
  std::uint64_t memoryComingBack() const;
  std::uint64_t decoderBudget() const;
  gui_decode::DecodeRun startLiveRun(gui_session::SessionId id, SessionUi& ui,
                                     std::shared_ptr<const gui_decode::LiveRunCapture> capture);
  void followLiveDecodes();
  std::optional<gui_waveform_frame::LiveSource> followTakeover(gui_session::SessionId id, SessionUi& ui);
  static const std::optional<gui_capture::CaptureRequest>& shownRun(const SessionUi& ui);
  void showCapturedLanes(SessionUi& ui);
  struct DecodeRunOwner {
    gui_session::SessionId id = 0;
    SessionUi* ui = nullptr;
    gui_decode::CaptureLanes* lanes = nullptr;
  };
  std::optional<DecodeRunOwner> decodeRunOwner(std::uint64_t run);
  void letGoDecodes(SessionUi& ui);
  void decoderResultReceived(std::uint64_t run, std::size_t decoderIndex,
                             const std::expected<std::shared_ptr<const gui_decode::DecodedAnnotations>, std::string>& result);
  void decoderChecked(std::uint64_t run, std::size_t decoderIndex, const std::optional<std::string>& refusal);
  void decoderProgressReceived(std::uint64_t run, std::size_t decoderIndex, const gui_decode::DecodeProgress& progress);
  void drawDecodersProperties(SessionUi& ui);
  bool drawDecoderPicker(SessionUi& ui);
  struct DecoderChannelChoices {
    std::vector<gui_decode::CapturedChannel> captured;
    std::vector<std::string> names;
    std::vector<waveform_view::ColorChoice> colors;
  };
  static DecoderChannelChoices decoderChannelChoices(const SessionUi& ui);
  struct DecoderSettingsChange {
    bool setup = false;
    bool presentation = false;
  };
  DecoderSettingsChange drawDecoderSettings(SessionUi& ui, std::size_t index, const DecoderChannelChoices& channels);
  void applyDecoderSettingsChange(gui_session::SessionId id, SessionUi& ui, const DecoderSettingsChange& change);
  static std::vector<std::string> givenLaneNames(const SessionUi& ui);
  static std::vector<TriggerLane> triggerLanes(const SessionUi& ui);
  static std::vector<std::string> triggerLaneNames(const SessionUi& ui);
  static void followTrigger(SessionUi& ui);
  std::vector<gui_trigger::SessionDecoder> followTriggerAndLanes(SessionUi& ui);
  std::vector<gui_trigger::SessionDecoder> sessionDecoders(const SessionUi& ui) const;
  static void takeAwaitedDecoder(SessionUi& ui, std::span<const gui_trigger::SessionDecoder> decoders);
  gui_trigger::KnownDecoders knownDecoders() const;
  void stepTriggerHistory(SessionUi& ui, bool forward);
  bool startRefusedByTrigger(gui_session::SessionId id, SessionUi& ui);
  std::vector<trigger_items::Vocabulary> triggerWords(const SessionUi& ui) const;
  void drawTriggerProperties(gui_session::SessionId id, SessionUi& ui);
  void openTriggerDiagram(SessionUi& ui, bool open);
  void drawTriggerDiagramPane(SessionUi& ui, ImVec2 size, float nameWidth);
  bool pumpSignalTakes();
  static void forgetSignalTakes(SessionUi& ui);
  static std::vector<gui_trigger::SignalLine> takenLines(const SessionUi& ui);
  void lookAtPlace(SessionUi& ui, const gui_trigger::SignalPlace& place);
  void triggerMenuItems(SessionUi& ui, bool openedByKey);
  void takeMenuItems(SessionUi& ui, bool canTake, const std::function<void(gui_trigger::PlaceWish)>& choose);
  void takeRow(gui_session::SessionId id, SessionUi& ui, trigger_row::RowSpec row, gui_trigger::PlaceWish wish);
  void pickItems(SessionUi& ui, std::size_t decoder, std::uint32_t row,
                 const bitoscope::annotation_groups::AnnotationGroups& groups,
                 const std::optional<decode::Annotation>& under, std::uint64_t pointer);
  void itemMenuItems(gui_session::SessionId id, SessionUi& ui);
  gui_trigger::ItemSupply itemSupplyOf(SessionUi& ui);
  std::string placeText(const SessionUi& ui) const;
  void takePlace(gui_session::SessionId id, SessionUi& ui, gui_trigger::PlaceTake::Due due);
  std::string pieceTakeRefusal(const SessionUi& ui) const;
  std::string pieceTakeText(const SessionUi& ui) const;
  static std::string edgeCountText(std::uint64_t edges);
  void drawPieceTake(SessionUi& ui, float nameWidth);
  void drawPieceTakeLines(SessionUi& ui, std::span<const TriggerLane> lanes, float width);
  void showTriggerView(SessionUi& ui);
  void showTriggerStep(SessionUi& ui, std::size_t step);
  void followTriggerInUse(SessionUi& ui);
  void drawTriggerInUse(gui_session::SessionId id, SessionUi& ui, float textWidth);
  void drawTriggerDiagramSplitter(SessionUi& ui, float width, float bodyBottom, float bodyHeight);
  std::vector<std::string> shownSentence(const SessionUi& ui) const;
  static std::optional<std::size_t> waitsAtStep(const SessionUi& ui);
  static std::optional<gui_trigger::KeepNote> keepNoteOf(const SessionUi& ui, const i18n::Translator& translator);
  void drawTriggerSentence(const SessionUi& ui);
  static void drawAddTriggerStep(TriggerViewContext& context);
  static void drawBeforeAndAfterTrigger(gui_capture::CaptureSettings& settings, bool dark);
  void drawKeepNote(SessionUi& ui);
  void drawChannelSelector(SessionUi& ui, std::vector<bool>& selected, const std::vector<std::uint32_t>& entryChannel = {});
  void drawChannelGrid(const char* id, const SessionUi& ui, std::vector<bool>& selected,
                       const std::vector<std::uint32_t>& entryChannel, const gui_format::ChannelGrid& grid,
                       float numberSize);
  enum class ChannelPresetLook { Text, Icons };
  void drawChannelPresets(const SessionUi& ui, std::vector<bool>& selected, const std::vector<std::uint32_t>& entryChannel,
                          ChannelPresetLook look);

  PlatformServices& platform_;
  gui_frame_probe::FrameProbe* frameProbe_ = nullptr;
  log::Logger logger_;
  std::optional<wait_guard::NoWaitThread> noWaitThread_;

  gui_events::GuiEventQueue eventQueue_;
  gui_devices::DeviceEvents deviceEvents_;
  gui_capture::CaptureEvents captureEvents_;
  gui_decode::DecodeEvents decodeEvents_;
  struct MemoryEvents {
    std::function<void(std::uint64_t number)> onFreed;
  };
  MemoryEvents memoryEvents_;
  free_worker::FreeWorker freeWorker_{
    [this](std::uint64_t number) { eventQueue_.tell(&MemoryEvents::onFreed, number); }};
  free_worker::FreesElsewhere freesElsewhere_{freeWorker_};
  std::unique_ptr<gui_file_work::FileWorker> fileWorker_ = std::make_unique<gui_file_work::FileWorker>(
    eventQueue_, [this](std::string_view name, const std::string& why) { fileWorkFailed(name, why); });

  std::shared_ptr<const gui_decode::DecoderCatalog> decoders_ = std::make_shared<const gui_decode::DecoderCatalog>();
  std::uint64_t decodersArrived_ = 0;
  std::vector<gui_decode::PickerEntry> pickerEntries_;
  std::unique_ptr<gui_decode::DecoderWorker> decoderWorker_;

  Messages messages_;
  gui_prefs::Preferences prefs_;
  StoredSettings settings_;
  UiLanguage language_;
  Look look_;
  LogPanel logPanel_;
  HelpWindows help_;
  float laneDividerPressX_ = 0.0f;
  std::int32_t laneDividerPressCentiEm_ = gui_prefs::kLaneNameWidthDefaultCentiEm;

  gui_session::SessionList sessions_;
  Devices devices_{sessions_, eventQueue_, logger_};
  NewSessionWindow newSession_;
  FirmwareWindow firmware_;
  FileDialogs fileDialogs_;
  ReplaceQuestions replaceQuestions_;
  SavedTriggerPanel savedTriggers_;
  std::map<gui_session::SessionId, SessionUi> sessionUi_;
  bool layoutFromPreferences_ = false;
  bool resetLayout_ = false;
  bool dockLogAtBottom_ = false;
  bool layoutBuilt_ = false;

  gui_capture::CaptureEndRecorder captureEnds_;
  std::uint64_t nextRun_ = 1;
  std::shared_ptr<capture::MemoryLedger> memory_;
  std::unique_ptr<capture::BlockSource> blockSource_;

  std::unique_ptr<gui_task_pool::TaskPool> renderPool_;

  SavedTriggerPanel::Parts partsOfSavedTriggers();
  void triggerFailed(const std::string& text);
  void askWhereToSaveMatches(gui_session::SessionId id);
  void showMatchTableDialog(gui_session::SessionId id, const std::filesystem::path& folder);
  void saveMatches(gui_session::SessionId id, const gui_file_work::ChosenFile& chosen, bool replace);
  void matchTableWritten(gui_session::SessionId id, const std::filesystem::path& path,
                         const std::expected<void, whole_file::NotWritten>& result);
  enum class SaveInto { OneFile, NumberedFiles };
  void askWhereToSave(SaveJob job, SaveInto into);
  void askWhereToRepeat(gui_session::SessionId id);
  void showSaveDialog(gui_session::SessionId id, SaveJob* job, SaveInto into, const std::filesystem::path& folder);
  void showOpenDialog(const std::filesystem::path& folder);
  std::vector<std::filesystem::path> filesBeingOpened_;
  std::map<std::string, bool, std::less<>> recentFileExists_;
  std::set<std::string> recentFilesLookedFor_;
  std::vector<std::string> restoreRemaining_;
  bool restoreRunning_ = false;
  bool restoreInFlight_ = false;
  std::optional<std::string> restoreSelect_;
  gui_prefs::FilesNotOpened filesNotOpened_;
  std::optional<gui_session::SessionId> focusSession_;
  gui_popup::QuestionQueue questions_;

  gui_capture::CloseFlow closeFlow_;
  gui_capture::CloseFlow::Action lastCloseAction_;
  bool closeConfirmed_ = false;
};

}
