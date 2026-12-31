/*
 * SPDX-License-Identifier: MIT
 */

#include "firmware_window.h"

#include <imgui.h>

#include <device_label.h>
#include <facet_access.h>
#include <numbers_as_text.h>
#include <popup.h>

#include <algorithm>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <utility>

#include "measured_text.h"
#include "path_text.h"
#include "tr.h"
#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace {

namespace fw = bitoscope::ipc::firmware;
namespace gf = bitoscope::gui_firmware;

constexpr const char* kFirmwareId = "firmware_window";

void copyText(std::array<char, 1024>& into, const std::string& text) {
  std::snprintf(into.data(), into.size(), "%s", text.c_str());
}

void errorText(const std::string& text, bool dark) {
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

void wrappedHint(const char* text) {
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("%s", text);
  ImGui::PopTextWrapPos();
}

}

bool FirmwareWindow::Frame::checking() const {
  return view.stage == gf::Stage::Reading || view.stage == gf::Stage::Working;
}

FirmwareWindow::FirmwareWindow(const Parts& parts) : parts_(parts) {
  listener_.onFirmwareDeviceOpened = [this](std::string_view driverDeviceId,
                                            const gui_devices::DeviceEvents::Opened& opened) {
    deviceOpened(driverDeviceId, opened);
  };
}

void FirmwareWindow::open() {
  if (!state_) {
    state_.emplace();
  }
}

gui_devices::DeviceQueue* FirmwareWindow::queueOfDevice() {
  gui_devices::DeviceWorker* const worker = parts_.devices.worker();
  return worker != nullptr ? &worker->device(state_->driver, state_->deviceId) : nullptr;
}

void FirmwareWindow::beginHold() {
  if (state_->flaggedUpdating) {
    return;
  }
  if (parts_.devices.router().isOpen(state_->driver, state_->deviceId)) {
    parts_.devices.holdOpen(state_->driver, state_->deviceId);
    state_->held = true;
  }
  parts_.sessions.setDeviceUpdating(state_->driver, state_->deviceId, true);
  state_->flaggedUpdating = true;
}

void FirmwareWindow::endHold() {
  if (!state_->flaggedUpdating) {
    return;
  }
  parts_.sessions.setDeviceUpdating(state_->driver, state_->deviceId, false);
  state_->flaggedUpdating = false;
  if (state_->held) {
    state_->held = false;
    parts_.devices.releaseHold(state_->driver, state_->deviceId);
  }
}

void FirmwareWindow::close() {
  if (!state_) {
    return;
  }
  letGoModel();
  state_.reset();
}

void FirmwareWindow::letGoModel() {
  state_->model.reset();
  endHold();
  leaveDevice();
}

void FirmwareWindow::openDevice(const Candidate& picked) {
  state_->driver = picked.driver;
  state_->deviceId = picked.deviceId;
  state_->deviceName = picked.label;
  state_->error.clear();
  state_->lastResult.reset();
  state_->page = Page::Opening;
  if (gui_devices::DeviceQueue* const queue = queueOfDevice()) {
    ++opensAsked_;
    queue->openForFirmware();
  }
}

void FirmwareWindow::leaveDevice() {
  if (state_->driver.empty()) {
    return;
  }
  if (gui_devices::DeviceQueue* const queue = queueOfDevice()) {
    queue->giveBack();
  }
}

void FirmwareWindow::deviceOpened(std::string_view driverDeviceId, const gui_devices::DeviceEvents::Opened& opened) {
  --opensAsked_;
  if (opensAsked_ != 0 || !state_ || state_->page != Page::Opening ||
      driverDeviceId != std::format("{}/{}", state_->driver, state_->deviceId)) {
    return;
  }
  auto info = opened ? acquisition::firmwareUpdateInfo({std::string(driverDeviceId), opened->device})
                     : std::expected<fw::FirmwareUpdateInfo, std::string>(std::unexpected(opened.error().message));
  if (!info) {
    state_->error = info.error();
    state_->page = Page::ChooseDevice;
    leaveDevice();
    return;
  }
  const auto queue = [&devices = parts_.devices, driver = state_->driver,
                      deviceId = state_->deviceId]() -> gui_devices::DeviceQueue& {
    return devices.worker()->device(driver, deviceId);
  };
  using Work = gf::FirmwareUpdateModel::Work;
  using Failed = gf::FirmwareUpdateModel::Failed;
  gf::FirmwareUpdateModel::Device device;
  device.ask = [queue, opening = opened->opening](Work work, Failed failed) {
    queue().work(opening, std::move(work), std::move(failed));
  };
  device.writeFirmware = [queue, opening = opened->opening](Work work, Failed failed) {
    queue().writeFirmware(opening, std::move(work), std::move(failed));
  };
  device.changed = [&events = parts_.events] { events.wakeWithNothingToTell(); };
  state_->model = std::make_unique<gf::FirmwareUpdateModel>(std::move(device), parts_.files, std::string(driverDeviceId),
                                                            std::move(*info), board_);
  state_->seenStage = gf::Stage::Idle;
  state_->page = Page::Update;
  if (state_->path[0] != '\0') {
    state_->model->chooseFile(state_->path.data());
  }
}

bool FirmwareWindow::update(bool programCloses) {
  if (!state_ || !state_->model) {
    return false;
  }
  bool changed = false;
  const gf::ModelView view = state_->model->view();
  if (view.stage != state_->seenStage) {
    seeStage(view, programCloses);
    changed = true;
  }
  const bool installed = view.finished && view.finished->outcome == fw::Outcome::done && !state_->leavingUpdateMode;
  if (view.stage == gf::Stage::Finished && view.finished && !installed) {
    state_->lastResult = LastResult{*view.finished, state_->leavingUpdateMode};
    state_->leavingUpdateMode = false;
    state_->runPage = false;
    state_->browse = false;
    state_->model.reset();
    leaveDevice();
    state_->page = Page::ChooseDevice;
    return true;
  }
  if (std::exchange(state_->browse, false)) {
    browseForFile();
    changed = true;
  }
  return changed;
}

void FirmwareWindow::seeStage(const gf::ModelView& view, bool programCloses) {
  if (view.stage == gf::Stage::Refused && !view.message.empty()) {
    parts_.logger.logf(log::LogLevel::warning, "firmware", "Firmware file or update refused: {}", view.message);
  }
  if (view.stage == gf::Stage::Finished && view.finished) {
    const int resends = view.progress ? view.progress->resends : 0;
    parts_.logger.logf(view.finished->outcome == fw::Outcome::done ? log::LogLevel::info : log::LogLevel::warning,
                       "firmware", "Firmware update ended: {}; {} transfers repeated", view.finished->message, resends);
  }
  if (view.stage == gf::Stage::Running) {
    beginHold();
  } else if (state_->flaggedUpdating && !programCloses) {
    endHold();
  }
  state_->seenStage = view.stage;
}

void FirmwareWindow::browseForFile() {
  PlatformServices::FileDialog dialog;
  dialog.title = tr("Choose firmware file");
  dialog.fileTypeName = tr("Firmware file");
  dialog.allFilesName = tr("All files");
  dialog.extension = "bin";
  const auto chosen = parts_.platform.askOpenPath(dialog);
  if (!chosen) {
    state_->error = trf("File dialog could not be shown: {}", chosen.error());
  } else if (*chosen) {
    copyText(state_->path, display_text::pathText(**chosen));
    state_->error.clear();
    state_->model->chooseFile(display_text::pathText(**chosen));
  }
}

std::vector<FirmwareWindow::Candidate> FirmwareWindow::candidates() const {
  const gui_devices::DeviceRouter& router = parts_.devices.router();
  std::vector<Candidate> found;
  for (const gui_devices::DeviceRouter::FacetDevice& device :
       router.devicesOffering(host::pipe::kFirmwareUpdateFacetName)) {
    const bool capturing = std::ranges::any_of(parts_.sessions.sessions(), [&](const gui_session::Session& s) {
      return s.running && s.device && s.device->driver == device.driver && s.device->id == device.deviceId;
    });
    found.push_back(Candidate{device.driver, device.deviceId,
                              gui_devices::deviceLabel(gui_devices::shownDriverName(router.catalog(), device.driver),
                                                       device.name, device.deviceId),
                              capturing});
  }
  return found;
}

FirmwareWindow::Frame FirmwareWindow::frameNow(bool dark) {
  Frame frame;
  frame.dark = dark;
  if (state_->model) {
    frame.view = state_->model->view();
  }
  if (state_->page != Page::Update || !state_->model) {
    frame.candidates = candidates();
    const std::size_t last = frame.candidates.empty() ? 0 : frame.candidates.size() - 1;
    state_->pickedIndex = (std::min)(state_->pickedIndex, last);
    frame.canPickDevice = state_->page != Page::Opening && !frame.candidates.empty() &&
                          !frame.candidates[state_->pickedIndex].capturing;
  } else {
    frame.step = state_->runPage || frame.updating() || frame.finished() ? Step::Install : Step::ChooseFile;
  }
  return frame;
}

bool FirmwareWindow::draw(bool dark, const std::function<void()>& drawQuestions) {
  if (!state_) {
    return false;
  }
  const std::string title = withId(tr("Update firmware"), kFirmwareId);
  if (!ImGui::IsPopupOpen(title.c_str())) {
    ImGui::OpenPopup(title.c_str());
  }
  const float em = ImGui::GetFontSize();
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(em * 36.0f, em * 24.0f), ImGuiCond_Appearing);
  const ImGuiWindowFlags flags =
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  if (!ImGui::BeginPopupModal(title.c_str(), nullptr, flags)) {
    return true;
  }
  const Frame frame = frameNow(dark);
  switch (frame.step) {
  case Step::ChooseDevice:
    ImGui::TextUnformatted(tr("Step 1 of 3: Choose analyzer"));
    break;
  case Step::ChooseFile:
    ImGui::TextUnformatted(tr("Step 2 of 3: Choose firmware file"));
    break;
  case Step::Install:
    ImGui::TextUnformatted(tr("Step 3 of 3: Install firmware"));
    break;
  }
  ImGui::Separator();

  const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
  if (ImGui::BeginChild("page", ImVec2(0, -footer))) {
    switch (frame.step) {
    case Step::ChooseDevice:
      drawChooseDevice(frame);
      break;
    case Step::ChooseFile:
      drawChooseFile(frame);
      break;
    case Step::Install:
      drawInstall(frame);
      break;
    }
  }
  ImGui::EndChild();
  ImGui::Separator();

  if (drawButtons(frame)) {
    close();
  }
  drawQuestions();
  if (!state_) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  return true;
}

void FirmwareWindow::drawChooseDevice(const Frame& frame) {
  if (state_->page == Page::Opening) {
    ImGui::TextUnformatted(trf("Connecting to {}...", state_->deviceName).c_str());
    return;
  }
  if (state_->lastResult) {
    drawLastResult(frame);
  } else {
    ImGui::TextWrapped("%s", tr("Choose analyzer to update."));
  }
  ImGui::Spacing();
  if (frame.candidates.empty()) {
    wrappedHint(tr("No analyzer that bitoscope can update is connected. Connect one: it appears "
                   "here after some seconds."));
  }
  for (std::size_t i = 0; i < frame.candidates.size(); ++i) {
    const Candidate& candidate = frame.candidates[i];
    ImGui::PushID(static_cast<int>(i));
    ImGui::BeginDisabled(candidate.capturing);
    if (ImGui::Selectable(candidate.label.c_str(), state_->pickedIndex == i, ImGuiSelectableFlags_AllowDoubleClick)) {
      state_->pickedIndex = i;
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        openDevice(candidate);
      }
    }
    ImGui::EndDisabled();
    if (candidate.capturing) {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", tr("capturing now: stop capture first"));
    }
    ImGui::PopID();
  }
  if (!state_->error.empty()) {
    errorText(state_->error, frame.dark);
  }
}

void FirmwareWindow::drawLastResult(const Frame& frame) {
  const fw::Finished& done = state_->lastResult->finished;
  const bool leftUpdateMode = state_->lastResult->leftUpdateMode;
  const bool installed = done.outcome == fw::Outcome::done && !leftUpdateMode;
  switch (done.outcome) {
  case fw::Outcome::done:
    ImGui::TextWrapped("%s", leftUpdateMode ? tr("Analyzer left update mode and runs its firmware again.")
                                            : tr("Firmware installed. Analyzer restarted with new firmware."));
    break;
  case fw::Outcome::cancelled:
    errorText(tr("Update stopped."), frame.dark);
    break;
  case fw::Outcome::needsReplug:
    errorText(tr("Analyzer stopped responding. Unplug it and plug it in again."), frame.dark);
    break;
  case fw::Outcome::failed:
    errorText(tr("Update did not succeed."), frame.dark);
    break;
  }
  if (!done.message.empty() && !leftUpdateMode) {
    ImGui::TextWrapped("%s", done.message.c_str());
  }
  if (!done.canCapture) {
    errorText(tr("Analyzer cannot capture until firmware is installed completely. Run update again: this "
                 "repairs it."),
              frame.dark);
  }
  if (!installed) {
    ImGui::TextWrapped("%s", tr("To update, choose analyzer below once it appears again (some seconds)."));
  }
  ImGui::Separator();
}

void FirmwareWindow::drawChooseFile(const Frame& frame) {
  const gf::ModelView& view = frame.view;
  ImGui::TextUnformatted(trf("Analyzer: {}", state_->deviceName).c_str());
  const fw::FirmwareUpdateInfo& info = state_->model->info();
  const bool asksForModel = view.inBootloader && !info.modelChoices.empty();
  if (view.inBootloader) {
    ImGui::TextWrapped("%s", tr("Analyzer is in update mode: it waits for new firmware and cannot capture."));
    if (asksForModel) {
      ImGui::TextWrapped("%s", tr("In this mode it cannot report its model, so choose it below."));
    }
    ImGui::TextWrapped("%s", tr("Not updating now? Press Leave update mode: analyzer restarts with firmware it "
                                "already has."));
  }
  ImGui::Spacing();
  ImGui::BeginDisabled(frame.checking());
  if (asksForModel) {
    drawModelChoice(frame);
  }
  ImGui::TextUnformatted(tr("Firmware file:"));
  ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 16.0f);
  ImGui::InputText("##firmware_path", state_->path.data(), state_->path.size());
  ImGui::SameLine();
  if (ImGui::Button(tr("Browse..."))) {
    state_->browse = true;
  }
  ImGui::SameLine();
  if (ImGui::Button(tr("Check file")) && state_->path[0] != '\0') {
    state_->error.clear();
    state_->model->chooseFile(state_->path.data());
  }
  ImGui::EndDisabled();
  if (!state_->error.empty()) {
    errorText(state_->error, frame.dark);
  }
  if (view.stage == gf::Stage::Idle && state_->error.empty()) {
    ImGui::TextWrapped("%s", tr("Choose firmware file, then press Check file."));
  } else if (frame.checking() || view.stage == gf::Stage::Ready) {
    ImGui::TextWrapped("%s", view.message.c_str());
  } else if (view.stage == gf::Stage::Refused) {
    errorText(view.message, frame.dark);
  }
  if ((view.stage == gf::Stage::Idle || view.stage == gf::Stage::Refused) && !info.fileDescription.empty()) {
    ImGui::TextWrapped("%s", trf("This analyzer takes: {}", info.fileDescription).c_str());
  }
}

void FirmwareWindow::drawModelChoice(const Frame& frame) {
  ImGui::TextUnformatted(tr("Model of your analyzer:"));
  for (const std::string& choice : state_->model->info().modelChoices) {
    const float width =
      ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(choice.c_str()).x;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) ImGui::NewLine();
    if (ImGui::RadioButton(withId(choice.c_str(), std::format("model_{}", choice).c_str()).c_str(),
                           frame.view.chosenModel == choice)) {
      state_->model->setChosenModel(choice);
    }
  }
}

void FirmwareWindow::drawInstall(const Frame& frame) {
  const gf::ModelView& view = frame.view;
  ImGui::TextUnformatted(trf("Analyzer: {}", state_->deviceName).c_str());
  if (!state_->leavingUpdateMode) {
    ImGui::TextUnformatted(trf("Firmware file: {}", std::string(state_->path.data())).c_str());
  }
  if (view.stage == gf::Stage::Ready) {
    ImGui::TextWrapped("%s", view.message.c_str());
  }
  if (view.stage == gf::Stage::Refused) {
    errorText(tr("Update could not start. Try again; if it keeps failing, unplug analyzer and plug it in "
                 "again."),
              frame.dark);
  }
  if (!frame.finished() && !state_->leavingUpdateMode) {
    ImGui::Spacing();
    const std::uint32_t seconds = state_->model->info().estimatedSeconds;
    if (seconds != 0) {
      const std::string time = measured_text::formatExpectedTime(seconds);
      ImGui::TextWrapped("%s", trf("Update takes up to {}. Do not unplug analyzer until it ends.", time).c_str());
    } else {
      ImGui::TextWrapped("%s", tr("Do not unplug analyzer until update ends."));
    }
  }
  if (frame.updating() || frame.finished()) {
    ImGui::Separator();
    drawProgress(frame);
  }
  if (frame.finished()) {
    ImGui::Spacing();
    ImGui::TextWrapped("%s", view.finished && !view.finished->canCapture
                               ? tr("Update finished.")
                               : tr("Firmware installed. Analyzer restarted with new firmware."));
    if (view.finished && !view.finished->message.empty()) {
      ImGui::TextWrapped("%s", view.finished->message.c_str());
    }
  }
  if (frame.updating() && view.cancelNeedsConfirmation) {
    errorText(tr("If you stop now, analyzer cannot capture until you run update again to its end."), frame.dark);
  }
  if (!frame.updating() && !frame.finished() && !state_->leavingUpdateMode) {
    ImGui::Spacing();
    wrappedHint(tr("You can stop update. If stopping would leave analyzer unable to capture, "
                   "you are asked first; running update again repairs it."));
  }
}

void FirmwareWindow::drawProgress(const Frame& frame) {
  if (!frame.view.progress) {
    if (frame.updating()) {
      ImGui::TextUnformatted(frame.view.message.c_str());
    }
    return;
  }
  const fw::Progress& progress = *frame.view.progress;
  const float fraction =
    progress.bytesTotal == 0
      ? 0.0f
      : static_cast<float>(static_cast<double>(progress.bytesSent) / static_cast<double>(progress.bytesTotal));
  ImGui::ProgressBar(fraction, ImVec2(-1.0f, 0.0f));
  if (progress.phase == fw::Phase::sending && !progress.imageName.empty()) {
    ImGui::TextUnformatted(trf("Installing {} image...", progress.imageName).c_str());
  } else if (progress.phase == fw::Phase::sending) {
    ImGui::TextUnformatted(tr("Installing firmware..."));
  } else if (progress.phase == fw::Phase::finishing) {
    ImGui::TextUnformatted(tr("Finishing: analyzer restarts with new firmware"));
  } else {
    ImGui::TextUnformatted(tr("Getting analyzer ready..."));
  }
  if (progress.attempt > 1) {
    ImGui::TextUnformatted(
      trf("Problem during update: starting again (try {} of {})", progress.attempt, progress.attempts).c_str());
  }
}

bool FirmwareWindow::drawButtons(const Frame& frame) {
  const gf::ModelView& view = frame.view;
  const bool choosesDevice = frame.step == Step::ChooseDevice;
  const bool choosesFile = frame.step == Step::ChooseFile;
  const bool installs = frame.step == Step::Install;
  const bool ready = view.stage == gf::Stage::Ready;
  const bool stopping = installs && frame.updating();
  const bool offersToLeaveUpdateMode = choosesFile && view.inBootloader;
  const bool confirming = stopping && view.cancelNeedsConfirmation;

  const char* const back = tr("< Back");
  const char* const next = tr("Next >");
  const char* const startUpdate = tr("Start update");
  const char* const startProgram = tr("Leave update mode");
  const char* const stopAnyway = tr("Stop anyway");
  const bool nothingLeftToCancel = (choosesDevice && state_->lastResult) || (installs && frame.finished());
  const char* const cancel = stopping ? tr("Stop update") : nothingLeftToCancel ? tr("Close") : tr("Cancel");
  std::vector<const char*> labels{back, next, startUpdate, cancel};
  if (offersToLeaveUpdateMode) {
    labels.push_back(startProgram);
  }
  if (confirming) {
    labels.push_back(stopAnyway);
  }
  alignButtonsRight(labels);

  const bool canGoBack = (choosesFile && !frame.checking()) || (installs && (ready || view.stage == gf::Stage::Refused));
  if (buttonIf(canGoBack, back)) {
    if (choosesFile) {
      letGoModel();
      state_->error.clear();
      state_->page = Page::ChooseDevice;
    } else {
      state_->runPage = false;
    }
  }
  ImGui::SameLine();

  if (buttonIf(frame.canPickDevice || (choosesFile && ready), next)) {
    if (choosesDevice) {
      openDevice(frame.candidates[state_->pickedIndex]);
    } else {
      state_->runPage = true;
    }
  }
  ImGui::SameLine();

  if (buttonIf(installs && ready, startUpdate)) {
    state_->leavingUpdateMode = false;
    state_->model->start();
  }
  ImGui::SameLine();

  if (offersToLeaveUpdateMode) {
    if (buttonIf(!frame.checking(), startProgram)) {
      state_->leavingUpdateMode = true;
      state_->model->startProgram();
    }
    ImGui::SameLine();
  }
  if (confirming) {
    if (ImGui::Button(stopAnyway)) {
      state_->model->cancel(true);
    }
    ImGui::SameLine();
  }

  const bool busy = view.stage == gf::Stage::Working || frame.updating();
  const bool escape =
    !busy && gui_popup::onTop() && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive();
  const bool cancelPressed = buttonIf(!(busy && !stopping) && !(stopping && view.cancelRequested), cancel);
  if (!cancelPressed && !escape) {
    return false;
  }
  if (stopping) {
    state_->model->cancel(false);
    return false;
  }
  return true;
}

}
