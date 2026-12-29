/*
 * SPDX-License-Identifier: MIT
 */

#include <imgui.h>
#include <imgui_internal.h>

#include <acquisition.h>
#include <channel_names.h>
#include <capture_outcome.h>
#include <capture_plan.h>
#include <capture_span.h>
#include <channel_selection.h>
#include <color_choice.h>
#include <decode_budget.h>
#include <decoder_save.h>
#include <default_channel_colors.h>
#include <display_format.h>
#include <fixed_time.h>
#include <lane_buttons.h>
#include <length_text.h>
#include <numbers_as_text.h>
#include <rate_ceiling.h>
#include <saved_properties.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "gui_app.h"
#include "path_text.h"
#include "session_waveform.h"
#include "theme.h"
#include "tr.h"

namespace bitoscope::gui {

namespace {

namespace gc = gui_capture;
namespace gsf = gui_session_file;
namespace wv = waveform_view;

void tooltipAnyway(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", text);
  }
}

std::string rateNotOfferedText(const ipc::la::RateCeiling& ceiling) {
  const auto channels = static_cast<std::uint64_t>(std::popcount(ceiling.limitingChannelMask));
  const std::string highest = display_text::formatFrequency(ceiling.milliHz);
  if (ceiling.rule == ipc::la::CeilingRule::numberOfChannels) {
    return trfn("With {} channel at most {}", "With {} channels at most {}", channels, channels, highest);
  }
  return trfn("With channel {} at most {}", "With channels {} at most {}", channels,
              display_text::channelNumbers(ceiling.limitingChannelMask), highest);
}

gc::UnsavedPolicy policyOf(gui_prefs::UnsavedCapturePolicy policy) {
  return policy == gui_prefs::UnsavedCapturePolicy::DontSave ? gc::UnsavedPolicy::DontSave : gc::UnsavedPolicy::Ask;
}

std::uint32_t hardwareThreads() { return std::thread::hardware_concurrency(); }

}

std::string GuiApp::durationText(std::uint64_t samples, std::uint64_t rateMilliHz) {
  if (rateMilliHz == 0) {
    return {};
  }
  if (samples > capture::longestCaptureSamples(rateMilliHz)) {
    return trf("over {} days", capture::kLongestCaptureDays);
  }
  return display_text::formatTimePs(wv::sampleTimePicoseconds(static_cast<std::int64_t>(samples), rateMilliHz));
}

void GuiApp::syncCaptureSettings(const gui_session::Session& session, SessionUi& ui) {
  takeOverDevice(session, ui);
  if (ui.settings && ui.capabilities) {
    gc::lowerRateToChannels(*ui.settings, *ui.capabilities);
  }
}

void GuiApp::takeOverDevice(const gui_session::Session& session, SessionUi& ui) {
  if (!session.device.has_value()) {
    return;
  }
  const host::OpenedDevice* program = router_.openedNow(session.device->driver, session.device->id);
  if (program == nullptr) {
    return;
  }
  const ipc::DeviceInfo* opened = &program->device;
  const std::string key = std::format("{}/{}", session.device->driver, session.device->id);
  const auto read = ui.abilities.readAnew(key, *program);
  if (!read) {
    return;
  }
  const gc::DeviceAbilities::Abilities& capabilities = *read;
  if (!capabilities) {
    ui.capabilities.reset();
    ui.capabilitiesProblem = capabilities.error();
    logger_.logf(log::LogLevel::warning, "capture", "{}: {}", session.name, capabilities.error());
    return;
  }
  ui.capabilities = *capabilities;
  ui.capabilitiesProblem.clear();
  const bool otherDevice = ui.settings.has_value();
  ui.settings = ui.settings ? gc::fitToDevice(*ui.settings, *capabilities) : gc::defaultSettings(*capabilities);
  ui.generatorSwitchOff.clear();
  gui_properties::DevicePropertiesModel properties(*opened);
  if (ui.deviceProperties) properties.keepValuesOf(*ui.deviceProperties);
  ui.deviceProperties = std::move(properties);
  ui.propertyNumbers.clear();
  ui.propertyRefusals.clear();
  gui_properties::StopOutputs stops = gui_properties::everyOutputOf(*opened);
  if (const auto device = deviceOf(ui); device && !stops.generators.empty()) {
    stops.panel = session.id;
    std::vector<std::string> facets;
    for (const gui_properties::GeneratorSwitchOff& generator : stops.generators) {
      facets.push_back(generator.facet);
    }
    device->queue.stopOutputs(device->opening, std::move(stops));
    for (const std::string& facet : facets) {
      sendProperties(ui, facet, ui.deviceProperties->facet(facet)->valuesToSend());
    }
  }
  const std::uint32_t channels = capabilities->num_channels;
  const std::size_t before = ui.channelColors.size();
  ui.channelDefaultColors = gc::defaultChannelColors(channels, capabilities->channel_presets);
  ui.channelColors.resize(channels);
  for (std::uint32_t c = static_cast<std::uint32_t>(before); c < channels; ++c) {
    ui.channelColors[c] = ui.channelDefaultColors[c];
  }
  ui.channelNames.assign(channels, std::string());
  for (const ipc::la::ChannelPreset& preset : capabilities->channel_presets) {
    if (preset.channel >= channels) {
      continue;
    }
    ui.channelNames[preset.channel] = preset.name;
  }
  if (otherDevice) {
    gui_trigger::dropLaneButtonsFrom(ui.trigger, channels, triggerLaneNames(ui));
  }
  logger_.logf(log::LogLevel::info, "capture", "{}: {} channels, rates {}",
               session.name, channels,
               capabilities->supported_sample_rates_milli_hz.empty()
                 ? std::string("chosen by driver")
                 : std::format("{} to {}",
                              display_text::formatFrequency(capabilities->supported_sample_rates_milli_hz.front()),
                              display_text::formatFrequency(
                                std::ranges::max(capabilities->supported_sample_rates_milli_hz))));
}

std::string GuiApp::settingsProblemText(const gui_capture::SettingsProblem& problem) const {
  using Kind = gc::SettingsProblem::Kind;
  switch (problem.kind) {
  case Kind::NoChannel:
    return tr("No channel is selected: select at least one.");
  case Kind::TooManyChannels:
    return trf("Channel {} does not exist on this device.", problem.channel);
  case Kind::NoRate:
    return tr("No sample rate is chosen.");
  case Kind::RateNotOffered:
    return trf("This device does not offer sample rate {}.", display_text::formatFrequency(problem.rate));
  case Kind::RateAboveCeiling:
    return rateNotOfferedText(problem.ceiling);
  case Kind::NoLength:
    return tr("Capture length is zero.");
  case Kind::TooLong:
    return trf("Capture is longer than {} days: at {} it can have at most {} samples.", capture::kLongestCaptureDays,
               display_text::formatFrequency(problem.rate), display_text::withThousands(problem.longest));
  case Kind::TriggerNotCaptured:
    return trf("Trigger: {}. Select this channel, or clear trigger.", problem.trigger);
  case Kind::BadPreTrigger:
    return tr("Pre-trigger share is not between 0 and 100 %.");
  }
  return {};
}

std::optional<GuiApp::OpenedByPanel> GuiApp::deviceOf(const SessionUi& ui) {
  const auto key = gui_devices::splitDriverDeviceId(ui.abilities.driverDeviceId());
  const host::OpenedDevice* opened = key ? router_.opened(key->first, key->second) : nullptr;
  if (opened == nullptr || !deviceWorker_) {
    return std::nullopt;
  }
  return OpenedByPanel{deviceWorker_->device(key->first, key->second), opened->opening};
}

void GuiApp::sendProperty(SessionUi& ui, const std::string& facetName, const gui_properties::PropertyValue& value) {
  sendProperties(ui, facetName, std::vector{value});
}

void GuiApp::sendProperties(SessionUi& ui, const std::string& facetName,
                            const std::vector<gui_properties::PropertyValue>& values) {
  ui.propertyRefusals.erase(facetName);
  if (const auto device = deviceOf(ui); device && !values.empty()) {
    device->queue.change(device->opening, facetName, values);
  }
}

void GuiApp::changeGenerator(SessionUi& ui, const std::string& facetName, const std::string& label,
                             gui_properties::StopOutputs stops, std::vector<gui_properties::PropertyValue> values) {
  const auto device = deviceOf(ui);
  if (!device) {
    return;
  }
  if (stops.generators.empty()) {
    sendProperties(ui, facetName, values);
    return;
  }
  const auto panel = std::ranges::find_if(sessionUi_, [&ui](const auto& one) { return &one.second == &ui; });
  stops.panel = panel == sessionUi_.end() ? 0 : panel->first;
  stops.what = label;
  stops.then = std::move(values);
  device->queue.stopOutputs(device->opening, std::move(stops));
}

void GuiApp::outputsStopped(std::string_view driverDeviceId, const gui_properties::StopOutputs& answer) {
  const auto panel = sessionUi_.find(answer.panel);
  const gui_session::Session* session = sessions_.find(answer.panel);
  if (panel == sessionUi_.end() || session == nullptr || panel->second.abilities.driverDeviceId() != driverDeviceId ||
      !panel->second.deviceProperties) {
    return;
  }
  SessionUi& ui = panel->second;
  if (!answer.what.empty() && !answer.allOff()) {
    propertyRefused(ui, answer.generators.empty() ? answer.what : answer.generators.front().facet, answer.what,
                     gui_properties::refusalText(answer));
  }
  for (const gui_properties::GeneratorSwitchOff& generator : answer.generators) {
    if (!answer.what.empty()) {
      break;
    }
    if (!generator.unreadable.empty()) {
      logger_.logf(log::LogLevel::warning, "capture",
                   "{}: generator outputs could not be switched off, state unknown: {}", session->name,
                   generator.unreadable);
    }
    for (const gui_properties::OutputLeftUnknown& output : generator.leftUnknown) {
      logger_.logf(log::LogLevel::warning, "capture",
                   "{}: generator output {} could not be switched off, state unknown: {}", session->name,
                   output.output, output.reason);
    }
    if (generator.allOff()) {
      logger_.logf(log::LogLevel::info, "capture", "{}: every generator output switched off ({})", session->name,
                   generator.outputs);
    }
  }
  if (!answer.allOff()) {
    ui.propertyNumbers.clear();
  }
  gui_properties::takeAnswer(answer, *ui.deviceProperties, ui.generatorSwitchOff);
}

void GuiApp::switchGeneratorOutputsOff(SessionUi& ui) {
  const auto device = deviceOf(ui);
  if (!device || !ui.deviceProperties) {
    return;
  }
  for (const std::string& facetName : ui.deviceProperties->facetNames()) {
    if (!gui_properties::isGeneratorFacet(facetName)) {
      continue;
    }
    gui_properties::FacetPropertiesModel* model = ui.deviceProperties->facet(facetName);
    model->resetAllToDefault();
    if (std::vector<gui_properties::PropertyValue> off = model->valuesToSend(); !off.empty()) {
      device->queue.leaveOutputsOff(device->opening, facetName, std::move(off));
    }
  }
}

std::expected<acquisition::MemoryCheck, std::string> GuiApp::checkMemory(const gui_capture::CaptureRequest& request,
                                                                        std::uint64_t freedBytes) {
  capture::MemoryBesideCaptures probe(memory_, freedBytes);
  return checkMemory(request, probe, std::nullopt);
}

std::expected<acquisition::MemoryCheck, std::string> GuiApp::checkMemory(const gui_capture::CaptureRequest& request,
                                                                        capture::MemoryProbe& probe,
                                                                        std::optional<acquisition::MemoryPromise> promised) {
  acquisition::AcquisitionSeams seams{probe, *blockSource_};
  seams.samples_per_window = request.samplesPerWindow;
  const auto decoders = decoderWorker_ ? decoderWorker_->triggerDecoders() : nullptr;
  seams.trigger_decoders = decoders.get();
  acquisition::SessionRequest session;
  session.promised = promised;
  return acquisition::checkMemoryBeforeStart(request.request, session, seams);
}

std::uint64_t GuiApp::steadyNowMs() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool GuiApp::deviceStillThere(const gui_session::Session& session) {
  return session.device && session.deviceState == gui_session::DeviceState::Connected &&
         router_.openedDevice(session.device->driver, session.device->id) != nullptr;
}

bool GuiApp::pumpRepeat() {
  bool changed = false;
  const std::uint64_t now = steadyNowMs();
  for (auto& [id, ui] : sessionUi_) {
    if (!ui.repeat.on() || ui.run || closeFlow_.leaving() || ui.startFlow.step() == gc::StartFlow::Step::WaitForRoom) {
      continue;
    }
    const gui_session::Session* session = sessions_.find(id);
    if (session == nullptr) {
      continue;
    }
    if (!deviceStillThere(*session)) {
      ui.repeat.deviceGone();
      sessions_.endCapture(id);
      logger_.logf(log::LogLevel::warning, "capture", "{}: Repeat ended: device gone", session->name);
      changed = true;
      continue;
    }
    if (ui.repeat.takeDue(now, savesFile(ui))) {
      ui.startFlow.press(false, gc::UnsavedPolicy::Ask);
      advanceStartFlow(id, ui);
      repeatStartTried(id, ui);
      changed = true;
      continue;
    }
    const std::uint64_t seconds = (ui.repeat.dueInMs(now).value_or(0) + 999) / 1000;
    if (seconds != ui.shownWaitSeconds) {
      ui.shownWaitSeconds = seconds;
      changed = true;
    }
  }
  return changed;
}

void GuiApp::repeatStartTried(gui_session::SessionId id, SessionUi& ui) {
  if (!ui.repeat.on() || ui.run || ui.startFlow.step() == gc::StartFlow::Step::WaitForRoom) {
    return;
  }
  sessions_.endCapture(id);
  ui.repeat.refused();
  const gui_session::Session* session = sessions_.find(id);
  logger_.logf(log::LogLevel::warning, "capture", "{}: Repeat ended: next capture was not started",
               session != nullptr ? session->name : std::to_string(id));
}

void GuiApp::goOnWithStarts(const std::function<bool(gc::StartFlow& flow)>& roomIsBack) {
  for (auto& [id, ui] : sessionUi_) {
    if (roomIsBack(ui.startFlow)) {
      advanceStartFlow(id, ui);
      repeatStartTried(id, ui);
    }
  }
}

gc::StillHolding GuiApp::stillHoldingMemory() const {
  std::vector<std::uint64_t> searches;
  for (const auto& [id, ui] : sessionUi_) {
    const auto add = [&searches](const auto& reader) {
      if (!reader) return;
      const std::vector<std::uint64_t> held = reader->holding();
      searches.insert(searches.end(), held.begin(), held.end());
    };
    add(ui.matches);
    add(ui.placeTake);
    add(ui.pieceTake);
  }
  return {decoderWorker_ ? decoderWorker_->runsLeaving() : std::vector<std::uint64_t>{}, freeWorker_.newest(),
          std::move(searches)};
}

std::optional<std::string> GuiApp::startBlockedText(gui_session::SessionId id, const SessionUi& ui) const {
  if (const auto why = sessions_.startDisabledReason(id)) {
    return disabledReasonText(*why);
  }
  if (savesFile(ui)) {
    return tr("Saving: capture can start when save has ended");
  }
  if (!ui.capabilities || !ui.settings) {
    return ui.capabilitiesProblem.empty() ? std::string(tr("Capture settings of this device are not known yet."))
                                          : trf("This device cannot capture: {}", ui.capabilitiesProblem);
  }
  return std::nullopt;
}

void GuiApp::pressStart(gui_session::SessionId id, bool repeats, std::optional<std::filesystem::path> seriesFile) {
  if (sessions_.find(id) == nullptr || closeFlow_.leaving()) {
    return;
  }
  SessionUi& ui = sessionUi_[id];
  if (ui.startFlow.step() == gc::StartFlow::Step::WaitForRoom) {
    return;
  }
  if (const auto blocked = startBlockedText(id, ui)) {
    cannotStart(id, ui, *blocked);
    return;
  }
  if (!sessions_.canStart(id) || startRefusedByTrigger(id, ui)) {
    return;
  }
  const std::map<std::string, std::vector<ipc::props::PropertyValue>> noProperties;
  auto request = gc::buildCaptureRequest(*ui.settings, *ui.capabilities, hardwareThreads(),
                                         ui.deviceProperties ? ui.deviceProperties->valuesToSend() : noProperties,
                                         ui.trigger, triggerWords(ui));
  if (!request) {
    ui.startProblem = settingsProblemText(request.error());
    return;
  }
  if (repeats && ui.saveEach && !seriesFile) {
    askForFile({FileRequest::Kind::RepeatName, id});
    return;
  }
  showNewestNow(id, ui);
  ui.pendingSeriesFile = std::move(seriesFile);
  ui.startRequest = std::move(*request);
  ui.startRepeats = repeats;
  ui.alternatives.reset();
  ui.rememberUnsavedChoice = false;
  ui.startFlow.press(unsavedCount(ui) != 0, policyOf(prefs_.unsavedCapture));
  advanceStartFlow(id, ui);
}

bool GuiApp::saveBeforeStart() {
  if (closeFlow_.active()) {
    return false;
  }
  bool changed = false;
  for (auto& [id, ui] : sessionUi_) {
    if (ui.startFlow.step() != gc::StartFlow::Step::SaveFirst) {
      continue;
    }
    if (ui.startFlow.saveNext(unsavedCount(ui), savesFile(ui))) {
      saveNextUnsaved(id);
      changed = true;
    } else if (ui.startFlow.step() != gc::StartFlow::Step::SaveFirst) {
      endSaveAll(id, ui);
      advanceStartFlow(id, ui);
      changed = true;
    }
  }
  return changed;
}

void GuiApp::endSaveAll(gui_session::SessionId id, SessionUi& ui) {
  ui.filesOfSaveAll.reset();
  std::erase_if(fileRequests_, [id](const FileRequest& request) { return request.job && request.session == id; });
}

void GuiApp::cannotStart(gui_session::SessionId id, SessionUi& ui, std::string why) {
  const gui_session::Session* session = sessions_.find(id);
  logger_.logf(log::LogLevel::warning, "capture", "{}: capture was not started: {}",
               session != nullptr ? session->name : std::to_string(id), why);
  if (!ui.repeat.on()) {
    ui.startProblem = std::move(why);
  }
}

std::string GuiApp::deviceNotReadyText(gui_session::SessionId id) const {
  const auto why = sessions_.startDisabledReason(id);
  return why ? disabledReasonText(*why) : std::string(tr("Device is not open"));
}

void GuiApp::advanceStartFlow(gui_session::SessionId id, SessionUi& ui) {
  if (const auto remembered = ui.startFlow.takeRememberedPolicy()) {
    prefs_.unsavedCapture = *remembered == gc::UnsavedPolicy::DontSave ? gui_prefs::UnsavedCapturePolicy::DontSave
                                                                       : gui_prefs::UnsavedCapturePolicy::Ask;
    savePreferencesNow();
  }
  if (ui.startFlow.step() == gc::StartFlow::Step::CheckMemory && ui.startRequest) {
    const auto& kept = ui.capture.kept();
    const std::vector<std::uint64_t> held = ui.history.heldBytes(kept ? kept->buffer.get() : nullptr);
    ui.startRoom = gc::planRoom(
      held, [&](std::uint64_t freedBytes) { return checkMemory(*ui.startRequest, freedBytes); },
      [this] { return stillHoldingMemory(); });
    if (!ui.startRoom->check && ui.capabilities && ui.settings) {
      const std::uint64_t allHeld = std::accumulate(held.begin(), held.end(), std::uint64_t{0});
      ui.alternatives = gc::alternativesThatStore(*ui.settings, *ui.capabilities, [&](const gc::CaptureSettings& s) {
        auto candidate = gc::buildCaptureRequest(s, *ui.capabilities, hardwareThreads(), {}, ui.trigger, triggerWords(ui));
        return candidate.has_value() && checkMemory(*candidate, allHeld).has_value();
      });
    }
    ui.startFlow.memoryChecked(*ui.startRoom);
    if (ui.repeat.on()) {
      ui.startFlow.answerStartAnyway(true);
    }
  }
  if (ui.startFlow.step() == gc::StartFlow::Step::Start) {
    if (ui.startRoom && ui.startRoom->check) {
      ui.startFlow.holdMemory(std::make_shared<capture::CaptureMemory>(memory_, ui.startRoom->check->needed_bytes));
    }
    if (!makeRoomForCapture(id, ui)) {
      ui.startFlow.reset();
      return;
    }
    const bool lettingGo = ui.startRoom && ui.startRoom->letGo != 0;
    ui.startFlow.roomMade(lettingGo ? stillHoldingMemory() : gc::StillHolding{});
  }
  if (ui.startFlow.step() == gc::StartFlow::Step::Launch && ui.startRequest && ui.startFlow.memory()) {
    ui.startFlow.memoryCheckedAgain(
      checkMemory(*ui.startRequest, *ui.startFlow.memory(), ui.startFlow.promised()));
    if (ui.startFlow.step() == gc::StartFlow::Step::CheckMemory) {
      sessions_.endCapture(id);
      const gui_session::Session* session = sessions_.find(id);
      logger_.logf(log::LogLevel::info, "capture", "{}: free memory fell before start, checked again",
                   session != nullptr ? session->name : std::to_string(id));
      advanceStartFlow(id, ui);
      return;
    }
  }
  if (ui.startFlow.step() == gc::StartFlow::Step::Launch) {
    const std::optional<acquisition::MemoryPromise> promised = ui.startFlow.promised();
    std::shared_ptr<capture::CaptureMemory> memory = ui.startFlow.takeMemory();
    ui.startFlow.reset();
    launchCapture(id, ui, std::move(memory), promised);
  }
}

void GuiApp::letGoShownCapture(SessionUi& ui, const std::string& name) {
  logger_.logf(log::LogLevel::info, "capture", "{}: capture shown is let go for new one", name);
  status(tr("Shown capture is let go first: memory does not hold both"));
  if (ui.matches) ui.matches->cancel();
  forgetSignalTakes(ui);
  ui.capture.release();
  ui.keptDeviceChannels.clear();
  dropWaveformCapture(ui);
  letGoDecodes(ui);
}

bool GuiApp::makeRoomForCapture(gui_session::SessionId id, SessionUi& ui) {
  const gui_session::Session* session = sessions_.find(id);
  if (session == nullptr || !session->device || !ui.startRequest || !deviceWorker_) {
    return false;
  }
  if (ui.repeat.on()) {
    sessions_.endCapture(id);
  }
  const ipc::DeviceInfo* opened = router_.openedDevice(session->device->driver, session->device->id);
  if (opened == nullptr || !sessions_.startCapture(id)) {
    cannotStart(id, ui, deviceNotReadyText(id));
    return false;
  }
  const std::string name = session->name;
  if (ui.startRoom && ui.startRoom->letGo != 0) {
    const auto& kept = ui.capture.kept();
    if (ui.history.letGo(ui.startRoom->letGo, kept ? kept->buffer.get() : nullptr)) {
      letGoShownCapture(ui, name);
    } else {
      logger_.logf(log::LogLevel::info, "capture", "{}: {} older capture(s) of list let go: memory does not hold them",
                   name, ui.startRoom->letGo);
    }
    ui.nextShown.keepOnly(ui.history);
    ui.history.hold(ui.nextShown.decoding());
  }
  return true;
}

void GuiApp::launchCapture(gui_session::SessionId id, SessionUi& ui,
                           std::shared_ptr<capture::CaptureMemory> memory,
                           std::optional<acquisition::MemoryPromise> promised) {
  const gui_session::Session* session = sessions_.find(id);
  if (session == nullptr || !session->device || !ui.startRequest || !deviceWorker_) {
    return;
  }
  const std::string name = session->name;
  const host::OpenedDevice* opened = router_.opened(session->device->driver, session->device->id);
  if (opened == nullptr) {
    sessions_.endCapture(id);
    cannotStart(id, ui, deviceNotReadyText(id));
    return;
  }
  if (!ui.repeat.on()) {
    ui.repeat = gc::RepeatRun{};
    if (ui.startRepeats) {
      ui.repeat.begin(ui.waitBetweenMs);
      logger_.logf(log::LogLevel::info, "capture", "{}: Repeat started", name);
    }
    ui.history.setKeep(static_cast<std::size_t>(ui.keepLast));
    ui.history.beginSeries();
    ui.seriesAttempts = 0;
    ui.filesOfSeries.reset();
    if (ui.startRepeats && ui.pendingSeriesFile) {
      const gsf::CivilTime now = gsf::localCivilTime(std::chrono::system_clock::now());
      const std::string folder = gsf::folderOfRun(display_text::pathText(ui.pendingSeriesFile->filename()), now);
      ui.filesOfSeries = NumberedFiles{{.path = *ui.pendingSeriesFile, .numberedAfter = 0, .newFolder = folder}};
    }
    ui.repeatFailure.clear();
  }
  const std::string& driver = session->device->driver;
  const std::string& deviceId = session->device->id;
  const std::string driverDeviceId = std::format("{}/{}", driver, deviceId);
  const std::uint64_t run = nextRun_++;
  gc::CaptureRunSetup setup;
  setup.run = run;
  setup.captureEnded = [this, driverDeviceId](std::uint64_t captureId) { return captureEnds_.ended(driverDeviceId, captureId); };
  setup.request = *ui.startRequest;
  setup.memory = std::move(memory);
  setup.promised = promised;
  setup.blocks = blockSource_.get();
  setup.triggerDecoders = decoderWorker_ ? decoderWorker_->triggerDecoders() : nullptr;
  if (decoderWorker_) decoderWorker_->runsMayStillTake(gui_decode::roomBesideCaptures(*memory_, memoryComingBack()));

  ui.slot = std::make_shared<gc::LiveCaptureSlot>();
  ui.running = setup.request;
  ui.takeover.reset();
  ui.runBehindShown = ui.repeat.on() && ui.capture.kept().has_value();
  ui.capture.started(run);
  ui.armedCounts.start(ui.running->request.trigger ? ui.running->request.trigger->row : trigger_row::RowSpec{});
  const auto& r = setup.request.request;
  logger_.logf(log::LogLevel::info, "capture", "{}: capture {} started on {}: {} channel(s) at {}, {} samples{}", name,
               run, driverDeviceId, setup.request.deviceChannels.size(), display_text::formatFrequency(r.sample_rate_milli_hz),
               display_text::withThousands(setup.request.requestedSamples), r.trigger ? ", triggered" : "");
  ui.run = deviceWorker_->capture(driver, deviceId, opened->opening, std::move(setup), ui.slot);
}

bool GuiApp::canStop(gui_session::SessionId id) const {
  const auto ui = sessionUi_.find(id);
  return sessions_.canStop(id) && (ui == sessionUi_.end() || !ui->second.capture.stopRequested());
}

void GuiApp::pressStop(gui_session::SessionId id) {
  SessionUi& ui = sessionUi_[id];
  if (ui.repeat.on()) {
    ui.repeat.stop();
    const gui_session::Session* session = sessions_.find(id);
    logger_.logf(log::LogLevel::info, "capture", "{}: Repeat stopped by user",
                 session != nullptr ? session->name : std::to_string(id));
    if (!ui.run) {
      ui.startFlow.reset();
      sessions_.endCapture(id);
      return;
    }
  }
  if (!ui.run && ui.startFlow.step() == gc::StartFlow::Step::WaitForRoom) {
    ui.startFlow.reset();
    sessions_.endCapture(id);
    return;
  }
  if (ui.capture.requestStop() && ui.run) {
    ui.run.stop();
    const gui_session::Session* session = sessions_.find(id);
    logger_.logf(log::LogLevel::info, "capture", "{}: Stop pressed: what was acquired is kept",
                 session != nullptr ? session->name : std::to_string(id));
  }
}

GuiApp::SessionUi* GuiApp::runOwner(std::uint64_t run, gui_session::SessionId* id) {
  for (auto& [sessionId, ui] : sessionUi_) {
    if (ui.capture.run() == run) {
      if (id != nullptr) {
        *id = sessionId;
      }
      return &ui;
    }
  }
  return nullptr;
}

void GuiApp::captureFinished(std::uint64_t run, const std::expected<acquisition::SessionResult, std::string>& result) {
  gui_session::SessionId id = 0;
  SessionUi* ui = runOwner(run, &id);
  if (ui == nullptr) {
    return;
  }
  ui->run = {};
  ui->slot.reset();
  gc::CaptureOutcome outcome = ui->running
                                 ? gc::outcomeOf(result, ui->running->triggerName, ui->running->triggerNote)
                                 : gc::outcomeOf(result);
  const gui_session::Session* session = sessions_.find(id);
  const std::string name = session != nullptr ? session->name : std::to_string(id);
  switch (outcome.kind) {
  case gc::OutcomeKind::Complete:
    logger_.logf(log::LogLevel::info, "capture", "{}: capture {} complete: {} samples", name, run,
                 display_text::withThousands(outcome.storedSamples));
    break;
  case gc::OutcomeKind::ShortMemory:
  case gc::OutcomeKind::ShortStoppedByUser:
  case gc::OutcomeKind::ShortStoppedWithSession:
    logger_.logf(log::LogLevel::warning, "capture", "{}: capture {} kept SHORT ({}): {} of {} samples", name, run,
                 outcome.kind == gc::OutcomeKind::ShortMemory        ? "memory full"
                 : outcome.kind == gc::OutcomeKind::ShortStoppedByUser ? "stopped by user"
                                                                     : "stopped with session",
                 display_text::withThousands(outcome.storedSamples), display_text::withThousands(outcome.requestedSamples));
    break;
  case gc::OutcomeKind::Failed:
    if (ui->capture.endedEmpty()) {
      logger_.logf(log::LogLevel::info, "capture", "{}: capture {}: {}", name, run, outcome.message);
      break;
    }
    logger_.logf(log::LogLevel::error, "capture", "{}: capture {} failed, nothing kept: {}", name, run,
                 outcome.message);
    break;
  }
  if (!outcome.triggerWarning.empty()) {
    logger_.logf(log::LogLevel::warning, "capture", "{}: capture {}: {}", name, run, outcome.triggerWarning);
  }
  const bool runKept = outcome.kept();
  std::optional<std::uint64_t> keptNumber;
  const bool behindShown = std::exchange(ui->runBehindShown, false);
  if (runKept || !ui->capture.endedEmpty()) {
    gc::HistoryEntry entry;
    entry.number = ++ui->seriesAttempts;
    entry.at = std::chrono::system_clock::now();
    if (runKept) {
      entry.capture = outcome;
      entry.deviceChannels = ui->running ? ui->running->deviceChannels : std::vector<std::uint32_t>{};
      if (session != nullptr && session->device) {
        if (const ipc::DeviceInfo* opened = router_.openedDevice(session->device->driver, session->device->id)) {
          entry.deviceProperties = saved_properties::savedDeviceProperties(outcome.sentProperties, *opened);
        }
      }
      if (behindShown) {
        if (!ui->history.selected()) {
          ui->nextShown.request(entry.number);
        }
      } else {
        takeCaptureFacts(*ui, entry);
      }
    } else {
      entry.failure = outcome.message;
      ui->repeatFailure = outcome.message;
    }
    const std::uint64_t number = entry.number;
    if (runKept) {
      keptNumber = number;
    }
    ui->history.add(std::move(entry));
    if (runKept && !behindShown) {
      ui->history.showing(number);
    }
  }
  const bool repeating = ui->repeat.on();
  if (!runKept && ui->capture.endedEmpty()) {
    ui->repeat.stoppedEmpty();
  } else {
    ui->repeat.finished(outcome.kind, session == nullptr || !deviceStillThere(*session), steadyNowMs());
  }
  if (const gc::HistoryEntry* entry = keptNumber ? ui->history.find(*keptNumber) : nullptr;
      entry != nullptr && ui->filesOfSeries) {
    saveSeriesCapture(id, *entry);
  }
  if (!ui->repeat.on()) {
    sessions_.endCapture(id);
    if (repeating) {
      logger_.logf(log::LogLevel::info, "capture", "{}: Repeat ended: {} captured, {} failed", name,
                   ui->repeat.captured(), ui->repeat.failed());
    }
  }
  if (runKept && behindShown) {
    ui->running.reset();
    ui->capture.finishedUnshown(run);
    return;
  }
  const gui_waveform_frame::LanesAfterRun lanes = ui->takeover.ended(runKept);
  const bool liveKept =
    lanes == gui_waveform_frame::LanesAfterRun::OfRun && ui->lanes.decodes.captureEnded(outcome);
  ui->running.reset();
  ui->capture.finished(run, std::move(outcome));
  if (lanes == gui_waveform_frame::LanesAfterRun::Stay && ui->capture.kept()) {
    return;
  }
  dropWaveformCapture(*ui);
  if (liveKept) {
    showCapturedLanes(*ui);
  } else {
    runDecodersForSession(id, *ui);
  }
}

void GuiApp::takeCaptureFacts(SessionUi& ui, const gc::HistoryEntry& entry) {
  ui.keptDeviceChannels = entry.deviceChannels;
  ui.capturedAt = entry.at;
  ui.keptDeviceProperties = entry.deviceProperties;
  ui.loadedDecoderSetup.clear();
  ui.loadedDecoderSkipped.clear();
  ui.loadedDecoderVersions.clear();
  gui_decode::recordLoadedSetup(ui.decoders, {}, decoderRegistry());
}

void GuiApp::dropWaveformCapture(SessionUi& ui) {
  if (!ui.waveform) {
    return;
  }
  ui.waveform->sources.drop();
  ui.waveform->columns.forget();
}

namespace {

void resetWaveformView(SessionWaveform& w, bool ofCapture) {
  if (w.viewport && w.fitted && w.viewOfCapture) {
    w.carriedView = wv::carriedViewOf(*w.viewport, w.fittedRequestedSamples);
  }
  w.viewOfCapture = ofCapture;
  w.columns.forget();
  w.fitted = false;
  w.viewport.reset();
}

}

void GuiApp::syncWaveform(gui_session::SessionId id, SessionUi& ui,
                          const std::optional<gui_waveform_frame::LiveSource>& live) {
  if (!ui.waveform) {
    ui.waveform = std::make_shared<SessionWaveform>();
    ui.waveform->view = id;
  }
  SessionWaveform& w = *ui.waveform;
  if (closeFlow_.ending()) {
    return;
  }

  gui_waveform_frame::SourceChoice choice;
  if (live && ui.running) {
    choice.live = *live;
  }
  if (const auto& kept = ui.capture.kept(); kept && kept->buffer) {
    choice.kept = gui_waveform_frame::KeptSource{kept->buffer,
                                                 kept->session,
                                                 kept->requestedSamples,
                                                 ui.keptDeviceChannels,
                                                 kept->extent,
                                                 gui_capture::timeZeroSample(*kept)};
  }
  std::vector<std::uint32_t> devices;
  if (ui.settings) {
    for (std::uint32_t c = 0; c < ui.settings->channels.size(); ++c) {
      if (ui.settings->channels[c]) {
        devices.push_back(c);
      }
    }
  }
  choice.idle = gui_waveform_frame::IdleSource{
    devices, ui.settings && ui.settings->sampleRateMilliHz != 0 ? ui.settings->sampleRateMilliHz : 1'000'000'000,
    ui.settings ? ui.settings->lengthSamples : 0};

  const gui_waveform_frame::SourceChange change = w.sources.sync(choice);
  if (change != gui_waveform_frame::SourceChange::None) w.channelsWithPulses.reset();
  switch (change) {
  case gui_waveform_frame::SourceChange::ReplacedCapture:
    w.note.clear();
    resetWaveformView(w, true);
    break;
  case gui_waveform_frame::SourceChange::NewExtent:
    w.columns.forget();
    break;
  case gui_waveform_frame::SourceChange::ReplacedIdle:
    resetWaveformView(w, false);
    break;
  case gui_waveform_frame::SourceChange::None:
    break;
  }
  if (w.sources.shows() == gui_waveform_frame::WaveformSourceChain::Shows::Nothing) {
    const gui_session::Session* session = sessions_.find(id);
    const bool lost = session != nullptr && session->deviceState == gui_session::DeviceState::Lost &&
                      !session->waitsForDevice();
    w.noteIsProblem = !ui.capture.endedEmpty();
    w.note = ui.capture.endedEmpty()  ? std::string(tr("Stopped before anything was captured"))
             : ui.capture.lastError() ? trf("Capture failed, nothing kept: {}", *ui.capture.lastError())
             : lost                   ? trf("Device lost: {}", session->lostReason)
             : !ui.capabilitiesProblem.empty() ? trf("This device cannot capture: {}", ui.capabilitiesProblem)
                                               : std::string();
  }
}

void GuiApp::rateCombo(SessionUi& ui, const char* id) {
  gc::CaptureSettings& settings = *ui.settings;
  const std::uint32_t channels = gc::selectedChannelMask(settings);
  const std::vector<gc::RateChoice> choices = gc::rateChoices(*ui.capabilities, channels);
  const std::optional<ipc::la::RateCeiling> ceiling = ui.capabilities->rateCeiling(channels);
  const std::string preview = display_text::formatFrequency(settings.sampleRateMilliHz);
  if (ImGui::BeginCombo(id, preview.c_str())) {
    for (const gc::RateChoice& choice : choices) {
      const std::string label = display_text::formatFrequency(choice.milliHz);
      const bool isSelected = choice.milliHz == settings.sampleRateMilliHz;
      if (ImGui::Selectable(label.c_str(), isSelected, choice.allowed ? 0 : ImGuiSelectableFlags_Disabled)) {
        settings.sampleRateMilliHz = choice.milliHz;
      }
      if (!choice.allowed && ceiling) {
        tooltipAnyway(rateNotOfferedText(*ceiling).c_str());
      }
      if (isSelected) {
        ImGui::SetItemDefaultFocus();
      }
    }
    ImGui::EndCombo();
  }
  tooltipAnyway(tr("Sample rate"));
}

void GuiApp::lengthCombo(SessionUi& ui, const char* id) {
  gc::CaptureSettings& settings = *ui.settings;
  const auto label = [&](std::uint64_t n) {
    const std::string duration = durationText(n, settings.sampleRateMilliHz);
    const std::string samples =
      trfn("{} sample", "{} samples", n,
           display_text::withThousands(n));
    return duration.empty() ? samples : trf("{} ({})", samples, duration);
  };
  const ImGuiStyle& style = ImGui::GetStyle();
  const float arrowWidth = ImGui::GetFrameHeight();
  const float total = ImGui::CalcItemWidth();
  ImGui::PushID(id);
  ImGui::SetNextItemWidth((std::max)(1.0f, total - arrowWidth - style.ItemInnerSpacing.x));
  gui_text_field::CheckedField& field = ui.lengthField;
  const auto take = [&settings](std::string_view typed) {
    return gc::parseLength(typed, settings.sampleRateMilliHz).transform([&settings](std::uint64_t samples) {
      settings.lengthSamples = samples;
    });
  };
  field.draw("##length_text", display_text::withThousands(settings.lengthSamples), errorTextColor(darkInUse()), take);
  const ImVec2 fieldMin = ImGui::GetItemRectMin();
  const ImVec2 fieldMax = ImGui::GetItemRectMax();
  tooltipAnyway(tr("Samples to capture: choose from list, or type count (1.5M) or time at sample rate (2 s, 50 ms)"));
  if (!field.editing() && field.refusal().empty() && settings.sampleRateMilliHz != 0) {
    const float numberEnd = fieldMin.x + style.FramePadding.x + ImGui::CalcTextSize(field.text()).x;
    for (const std::string& duration : {durationText(settings.lengthSamples, settings.sampleRateMilliHz),
                                        gui_trigger::spanText(settings.lengthSamples, settings.sampleRateMilliHz)}) {
      const std::string text = std::format("({})", duration);
      const float textX = fieldMax.x - style.FramePadding.x - ImGui::CalcTextSize(text.c_str()).x;
      if (textX <= numberEnd + style.ItemInnerSpacing.x) continue;
      ImGui::GetWindowDrawList()->AddText(ImVec2(textX, fieldMin.y + style.FramePadding.y),
                                          ImGui::GetColorU32(ImGuiCol_TextDisabled), text.c_str());
      break;
    }
  }
  ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
  if (ImGui::ArrowButton("##length_choices", ImGuiDir_Down)) {
    ImGui::OpenPopup("##length_list");
  }
  ImGui::SetNextWindowPos(ImVec2(fieldMin.x, fieldMax.y));
  ImGui::SetNextWindowSizeConstraints(ImVec2(total, 0.0f), ImVec2(FLT_MAX, FLT_MAX));
  if (ImGui::BeginPopup("##length_list")) {
    for (const std::uint64_t n : gc::kLengthChoices) {
      const bool isSelected = n == settings.lengthSamples;
      if (ImGui::Selectable(label(n).c_str(), isSelected)) {
        settings.lengthSamples = n;
        field.forgetRefusal();
      }
      if (isSelected) {
        ImGui::SetItemDefaultFocus();
      }
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

namespace {

struct StatusText {
  std::string text;
  std::string tip;
  bool problem = false;
};

StatusText keptStatus(const gc::PanelCapture& capture) {
  StatusText status;
  std::string& text = status.text;
  std::string& tip = status.tip;
  const auto& kept = capture.kept();
  const std::string counts = trf("{} of {} samples", display_text::withThousands(kept->storedSamples),
                                 display_text::withThousands(kept->requestedSamples));
  switch (kept->kind) {
  case gc::OutcomeKind::Complete:
    text = trfn("{} sample", "{} samples",
                kept->storedSamples,
                display_text::withThousands(kept->storedSamples));
    break;
  case gc::OutcomeKind::ShortMemory:
    text = trf("Short capture, memory full: {}", counts);
    status.problem = true;
    break;
  case gc::OutcomeKind::ShortStoppedByUser:
    text = trf("Short capture, stopped by user: {}", counts);
    status.problem = true;
    break;
  case gc::OutcomeKind::ShortStoppedWithSession:
    text = trf("Short capture, stopped with session: {}", counts);
    status.problem = true;
    break;
  case gc::OutcomeKind::Failed:
    break;
  }
  if (kept->requestedPostTriggerSamples && kept->storedPostTriggerSamples) {
    tip = trf("After trigger: {} of {} samples", display_text::withThousands(*kept->storedPostTriggerSamples),
              display_text::withThousands(*kept->requestedPostTriggerSamples));
  }
  if (capture.hasUnsavedCapture()) {
    tip += std::format("{}{}", tip.empty() ? "" : "\n", tr("Not saved"));
  }
  return status;
}

StatusText statusOf(const gc::PanelCapture& capture) {
  StatusText status;
  std::string& text = status.text;
  std::string& tip = status.tip;
  if (capture.running()) {
    if (capture.stopRequested()) {
      text = tr("Stopping...");
    } else if (const auto& p = capture.lastProgress()) {
      if (p->armed) {
        text = trf("Waiting for trigger ({} s)", p->armed->waited_ms / 1000);
      } else {
        text = trf("Capturing: {}", gui_format::formatWholePercent(p->stored_samples, p->requested_samples));
      }
    } else {
      text = tr("Starting...");
    }
    if (!capture.retries().empty()) {
      const acquisition::AcquireRetry& retry = capture.retries().back();
      text += std::format("  {}", trf("(attempt {} of {})", retry.attempt, retry.attempts_allowed));
      for (const acquisition::AcquireRetry& r : capture.retries()) {
        tip += std::format("{}\n", trf("Attempt {} lost its start: {}", r.attempt - 1, r.lost));
      }
    }
  } else if (capture.endedEmpty()) {
    text = capture.kept() ? tr("Stopped: last one stays") : tr("Stopped: nothing kept");
    tip = capture.lastError().value_or(std::string());
  } else if (const auto& error = capture.lastError()) {
    text = capture.kept() ? tr("Capture failed: last one stays") : tr("Capture failed: nothing kept");
    tip = *error;
    status.problem = true;
  } else if (capture.kept()) {
    return keptStatus(capture);
  }
  return status;
}

StatusText withCounts(StatusText status, const gc::PanelCapture& capture, const std::string& counts) {
  if (!capture.running() && capture.endedEmpty() && !counts.empty()) status.text += std::format(", {}", counts);
  return status;
}

void drawFittedText(const std::string& text) {
  const float room = ImGui::GetContentRegionAvail().x;
  const ImVec2 size = ImGui::CalcTextSize(text.c_str());
  if (size.x <= room) {
    ImGui::TextUnformatted(text.c_str());
    return;
  }
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float top = at.y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
  const float right = at.x + (std::max)(room, 0.0f);
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(at.x, top), ImVec2(right, top + size.y), right,
                            text.c_str(), nullptr, &size);
  ImGui::Dummy(ImVec2((std::max)(room, 1.0f), size.y));
}

std::string repeatPart(const gc::PanelCapture& capture, const gc::RepeatRun& repeat, const std::string& beingSaved,
                       std::uint64_t nowMs) {
  if (!beingSaved.empty()) {
    return trf("saving {}", beingSaved);
  }
  if (!capture.running()) {
    const auto left = repeat.dueInMs(nowMs);
    return left ? trf("next in {} s", (*left + 999) / 1000) : std::string();
  }
  std::string part;
  if (const auto& p = capture.lastProgress()) {
    part = p->armed ? trf("waiting for trigger ({} s)", p->armed->waited_ms / 1000)
                    : trf("capturing: {}", gui_format::formatWholePercent(p->stored_samples, p->requested_samples));
  } else {
    part = tr("starting...");
  }
  if (!capture.retries().empty()) {
    const acquisition::AcquireRetry& retry = capture.retries().back();
    part += std::format("  {}", trf("(attempt {} of {})", retry.attempt, retry.attempts_allowed));
  }
  return part;
}

std::string repeatEndText(gc::RepeatEnd end) {
  switch (end) {
  case gc::RepeatEnd::DeviceGone:
    return tr("device gone");
  case gc::RepeatEnd::TooManyFailures:
    return trf("{} failures in succession", gc::kFailuresInARow);
  case gc::RepeatEnd::Refused:
    return tr("start refused");
  case gc::RepeatEnd::FileNotSaved:
    return tr("file not saved");
  case gc::RepeatEnd::StoppedByUser:
    break;
  }
  return {};
}

StatusText statusOf(const gc::PanelCapture& capture, const gc::RepeatRun& repeat, const std::string& failure,
                    const std::string& beingSaved, std::uint64_t nowMs, bool decodersWait) {
  if (decodersWait) {
    StatusText status = statusOf(capture);
    status.text += std::format(", {}", tr("waiting for decoders"));
    return status;
  }
  const bool counted = repeat.captured() != 0 || repeat.failed() != 0;
  if (!repeat.on() && (!repeat.ended() || capture.running() || !counted)) {
    return statusOf(capture);
  }
  StatusText status;
  const auto addShortness = [&] {
    if (const auto& kept = capture.kept(); kept && kept->isShort() && !capture.running()) {
      status.text += std::format(". {}", keptStatus(capture).text);
      status.problem = true;
    }
  };
  status.text = trf("{} captured", display_text::withThousands(repeat.captured()));
  if (repeat.failed() != 0) {
    status.text += std::format(", {}", trf("{} failed", display_text::withThousands(repeat.failed())));
    status.tip = failure;
  }
  if (repeat.on()) {
    if (const std::string part = repeatPart(capture, repeat, beingSaved, nowMs); !part.empty()) {
      status.text += std::format(", {}", part);
    }
    addShortness();
    return status;
  }
  if (!beingSaved.empty()) {
    status.text += std::format(", {}", trf("saving {}", beingSaved));
  }
  if (repeat.ended() == gc::RepeatEnd::FileNotSaved) {
    status.tip = failure;
  }
  if (const std::string reason = repeatEndText(*repeat.ended()); !reason.empty()) {
    status.text += std::format(", {}", reason);
    status.problem = true;
  }
  addShortness();
  if (capture.hasUnsavedCapture()) {
    status.tip += std::format("{}{}", status.tip.empty() ? "" : "\n", tr("Not saved"));
  }
  return status;
}

}

std::string GuiApp::captureStatusText(gui_session::SessionId id) const {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end()) return {};
  const StatusText status = statusOf(ui->second.capture, ui->second.repeat, ui->second.repeatFailure,
                                     ui->second.history.fileBeingWritten(), steadyNowMs(), ui->second.decodersWait);
  return withCounts(status, ui->second.capture, ui->second.armedCounts.statusLine(currentTranslator())).text;
}

std::optional<std::size_t> GuiApp::waitsAtStep(const SessionUi& ui) {
  const auto& progress = ui.capture.lastProgress();
  if (!ui.capture.running() || ui.capture.stopRequested() || !progress || !progress->armed) return std::nullopt;
  return ui.armedCounts.waitsAt();
}

void GuiApp::drawCaptureStatus(SessionUi& ui) {
  ui.armedCounts.keepFor(ui.trigger.row);
  const StatusText status = withCounts(
    statusOf(ui.capture, ui.repeat, ui.repeatFailure, ui.history.fileBeingWritten(), steadyNowMs(), ui.decodersWait), ui.capture,
    ui.armedCounts.statusLine(currentTranslator()));
  if (status.text.empty()) {
    return;
  }
  ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 3);
  ImGui::AlignTextToFramePadding();
  if (status.problem) {
    ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(darkInUse()));
  }
  drawFittedText(status.text);
  if (status.problem) {
    ImGui::PopStyleColor();
  }
  const std::string tip = status.tip.empty() ? status.text : std::format("{}\n{}", status.text, status.tip);
  tooltipAnyway(tip.c_str());
}

std::vector<gc::ClosingPanel> GuiApp::closingPanels() const {
  std::vector<gc::ClosingPanel> panels;
  for (const gui_session::Session& session : sessions_.sessions()) {
    gc::ClosingPanel panel;
    panel.id = session.id;
    panel.name = session.name;
    if (const auto ui = sessionUi_.find(session.id); ui != sessionUi_.end()) {
      panel.unsaved = unsavedCount(ui->second);
      panel.saving = savesFile(ui->second) || savesTrigger(session.id, ui->second);
      panel.running = ui->second.capture.running();
      if (gui_trigger::losesWork(ui->second.trigger, ui->second.triggerHome)) {
        panel.trigger = ui->second.trigger.name;
      }
      gui_prefs::SessionPanelState now;
      storeTrigger(ui->second, now);
      panel.triggerComesBack =
        session.openedFrom.empty() && gui_prefs::bringsTriggerBack(preferencesInFile_, session.name, now.trigger);
    }
    panel.running = panel.running || !sessions_.canClose(session.id);
    panels.push_back(std::move(panel));
  }
  return panels;
}

gc::UnsavedPolicy GuiApp::rememberedUnsavedPolicy() const { return policyOf(prefs_.unsavedCapture); }

void GuiApp::requestPanelClose(gui_session::SessionId id) {
  const gc::UnsavedPolicy remembered = rememberedUnsavedPolicy();
  if (!closeFlow_.requestPanelClose(id, remembered)) {
    return;
  }
  if (const auto ui = sessionUi_.find(id);
      remembered == gc::UnsavedPolicy::DontSave && ui != sessionUi_.end() && unsavedCount(ui->second) != 0) {
    const gui_session::Session* session = sessions_.find(id);
    logger_.logf(log::LogLevel::info, "gui", "{}: closed without saving, Don't save is remembered",
                 session != nullptr ? session->name : std::to_string(id));
  }
  advanceCloseFlow();
}

void GuiApp::requestAppClose() {
  const gc::UnsavedPolicy remembered = rememberedUnsavedPolicy();
  if (!closeFlow_.requestAppClose(remembered)) {
    logger_.log(log::LogLevel::info, "gui", "Close asked while panel's own close question is open: answer it first");
    return;
  }
  logger_.log(log::LogLevel::info, "gui",
              remembered == gc::UnsavedPolicy::DontSave ? "Close asked: Don't save is remembered, nothing asked"
                                                        : "Close asked");
  savePreferencesNow();
  advanceCloseFlow();
}

void GuiApp::requestAppEnd() {
  if (closeConfirmed_ || closeFlow_.ending()) {
    return;
  }
  logger_.log(log::LogLevel::info, "gui", "End without questions: captures not saved are lost");
  fileRequests_.clear();
  for (const ReplaceQuestion& question : std::exchange(replaceQuestions_, {})) {
    question.answered(false);
  }
  triggerQuestions_.clear();
  closeFlow_.requestAppEnd();
  advanceCloseFlow();
}

std::string GuiApp::shownNameOf(const gui_devices::DeviceName& device) const {
  if (device.deviceId.empty()) {
    return tr("drivers");
  }
  for (const ipc::DeviceInfo* known : {router_.openedDevice(device.driver, device.deviceId),
                                       router_.catalog().find(device.driver, device.deviceId)}) {
    if (known != nullptr && !known->name.empty()) {
      return known->name;
    }
  }
  return device.deviceId;
}

std::vector<gc::StillGoing> GuiApp::stillGoing() const {
  using Kind = gc::StillGoing::Kind;
  std::vector<gc::StillGoing> going;
  if (storesAnswered_ != storesAsked_ && !settingsGivenUp_) {
    going.push_back({Kind::Settings, display_text::pathText(preferencesStore_->path().filename())});
  }
  for (std::string& file : fileWorker_->writes()) {
    going.push_back({Kind::File, std::move(file)});
  }
  if (deviceWorker_) {
    if (const auto device = deviceWorker_->writesFirmware()) {
      going.push_back({Kind::Firmware, shownNameOf(*device)});
    }
    for (const gui_devices::DeviceName& device : deviceWorker_->stillEnding()) {
      going.push_back({Kind::Device, shownNameOf(device)});
    }
  }
  if (decoderWorker_ && !decoderWorker_->ended()) {
    going.push_back({Kind::Decoders, {}});
  }
  return going;
}

void GuiApp::endRunsAndOutputsWhileDevicesAreOpen() {
  for (auto& [id, ui] : sessionUi_) {
    ui.startFlow.reset();
    ui.run = {};
    switchGeneratorOutputsOff(ui);
  }
}

void GuiApp::endPrograms() {
  savePreferencesNow();
  endRunsAndOutputsWhileDevicesAreOpen();
  closeFirmwareWindow();
  if (deviceWorker_) {
    deviceWorker_->end();
  }
  if (decoderWorker_) {
    decoderWorker_->end();
  }
}

bool GuiApp::tellsSettingsNotStored() const {
  return notStoredMessage_ && std::ranges::contains(messages_, *notStoredMessage_, &Message::number);
}

bool GuiApp::advanceCloseFlow() {
  using Kind = gc::CloseFlow::Action::Kind;
  const bool waitsForReader = closeFlow_.canBeCalledOff() && !closeFlow_.leavesWithoutWaiting();
  if (tellsSettingsNotStored() && closeFlow_.closingApp() && waitsForReader) {
    return false;
  }
  bool changed = false;
  for (int round = 0; round < 4; ++round) {
    const bool app = closeFlow_.closingApp();
    const std::optional<gc::StillGoing> shownBefore = closeFlow_.shownWait();
    const bool offeredBefore = closeFlow_.offersToLeaveWithoutWaiting();
    const gc::CloseFlow::Action action = closeFlow_.next(closingPanels(), stillGoing(), steadyNowMs());
    changed = changed || closeFlow_.shownWait() != shownBefore || closeFlow_.offersToLeaveWithoutWaiting() != offeredBefore;
    if (action != lastCloseAction_) {
      changed = true;
      lastCloseAction_ = action;
    }
    switch (action.kind) {
    case Kind::None:
    case Kind::Ask:
    case Kind::Wait:
      return changed;
    case Kind::StartSave: {
      const gui_session::Session* session = sessions_.find(action.panel);
      logger_.logf(log::LogLevel::info, "gui", "{}: saving before close",
                   session != nullptr ? session->name : std::to_string(action.panel));
      saveNextUnsaved(action.panel);
      continue;
    }
    case Kind::SaveTrigger:
      saveTriggerOf(action.panel, std::nullopt);
      continue;
    case Kind::ClosePanel:
      closeSession(action.panel);
      return true;
    case Kind::EndPrograms:
      logger_.log(log::LogLevel::info, "gui", "Closing");
      endPrograms();
      continue;
    case Kind::EndNow:
      deviceWorker_->endNow();
      continue;
    case Kind::CloseApp:
      closeConfirmed_ = true;
      return true;
    case Kind::Abort:
      for (auto& [id, ui] : sessionUi_) {
        endSaveAll(id, ui);
      }
      logger_.log(log::LogLevel::info, "gui", app ? "Close cancelled: bitoscope stays open" : "Close cancelled: panel stays open");
      return true;
    }
  }
  return changed;
}

void GuiApp::drawClosing() {
  const std::optional<gc::StillGoing>& wait = closeFlow_.shownWait();
  if (!wait) {
    return;
  }
  std::string text;
  switch (wait->kind) {
  case gc::StillGoing::Kind::File:
  case gc::StillGoing::Kind::Settings:
    text = trf("Closing: saving {}", wait->name);
    break;
  case gc::StillGoing::Kind::Firmware:
    text = trf("Closing: waiting until firmware of {} is written", wait->name);
    break;
  case gc::StillGoing::Kind::Device:
    text = trf("Closing: waiting for {}", wait->name);
    break;
  case gc::StillGoing::Kind::Decoders:
    text = tr("Closing: waiting for decoders");
    break;
  }
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImDrawList* draw = ImGui::GetForegroundDrawList();
  if (closeFlow_.ending() && !closeFlow_.offersToLeaveWithoutWaiting()) {
    draw->AddRectFilled(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
                        ImGui::GetColorU32(ImGuiCol_ModalWindowDimBg));
  }
  const float em = ImGui::GetFontSize();
  const ImVec2 size = ImGui::CalcTextSize(text.c_str());
  const ImVec2 box(size.x + 3.0f * em, size.y + 2.0f * em);
  const bool middleTaken = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
  const ImVec2 at(std::floor(viewport->Pos.x + (viewport->Size.x - box.x) * 0.5f),
                  std::floor(middleTaken ? viewport->WorkPos.y + em : viewport->Pos.y + (viewport->Size.y - box.y) * 0.5f));
  const ImVec2 end(at.x + box.x, at.y + box.y);
  draw->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_PopupBg), ImGui::GetStyle().PopupRounding);
  draw->AddRect(at, end, ImGui::GetColorU32(ImGuiCol_Border), ImGui::GetStyle().PopupRounding);
  draw->AddText(ImVec2(at.x + 1.5f * em, at.y + em), ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
}

}
