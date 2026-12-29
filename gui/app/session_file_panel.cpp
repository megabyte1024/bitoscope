/*
 * SPDX-License-Identifier: MIT
 */

#include <imgui.h>

#include <decoder_chain_config.h>
#include <decoder_presentation.h>
#include <decoder_save.h>
#include <decoder_versions.h>
#include <default_channel_colors.h>
#include <dialog_folder.h>
#include <numbers_as_text.h>
#include <plugin_decoder.h>
#include <popup.h>
#include <recent_files.h>
#include <save_command.h>
#include <save_name.h>
#include <saved_triggers.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "gui_app.h"
#include "path_text.h"
#include "platform_services.h"
#include "session_waveform.h"
#include "theme.h"
#include "tr.h"

namespace bitoscope::gui {

using display_text::pathOf;
using display_text::pathText;

namespace {

namespace gc = gui_capture;
namespace gsf = gui_session_file;
namespace wv = waveform_view;

using Then = gui_file_work::FileWorker::Then;
using whole_file::Existing;

bool fileExists(const std::filesystem::path& path) {
  std::error_code ec;
  return std::filesystem::is_regular_file(path, ec);
}

void tooltipAnyway(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", text);
  }
}

}

std::string GuiApp::saveBlockedText(gc::PanelCapture::SaveBlocked why) {
  switch (why) {
  case gc::PanelCapture::SaveBlocked::NoCapture:
    return tr("No capture to save");
  case gc::PanelCapture::SaveBlocked::Running:
    return tr("Capture is running: it can be saved when it ends");
  case gc::PanelCapture::SaveBlocked::Saving:
    return tr("Saving...");
  case gc::PanelCapture::SaveBlocked::Repeating:
    return tr("Repeat is on: stop it to save");
  case gc::PanelCapture::SaveBlocked::DecodersStarting:
    return tr("Waiting for decoders: capture can be saved when they are ready");
  }
  return {};
}

std::optional<gc::PanelCapture::SaveBlocked> GuiApp::saveBlockedOf(const SessionUi& ui) {
  auto why = ui.capture.saveBlocked(ui.repeat.on());
  if (!why && ui.history.saving()) {
    why = gc::PanelCapture::SaveBlocked::Saving;
  }
  if (!why && ui.decodersWait) {
    why = gc::PanelCapture::SaveBlocked::DecodersStarting;
  }
  return why;
}

bool GuiApp::savesFile(const SessionUi& ui) { return ui.capture.saving() || ui.history.saving() || ui.writingTable; }

std::size_t GuiApp::unsavedCount(const SessionUi& ui) { return gc::unsavedCaptures(ui.history, ui.capture).size(); }

bool GuiApp::isOnScreen(const SessionUi& ui, const gc::CaptureOutcome& capture) {
  return ui.capture.kept() && ui.capture.kept()->saving == capture.saving;
}

std::optional<GuiApp::SaveJob> GuiApp::saveJobOf(gui_session::SessionId id, const SessionUi& ui,
                                                  std::optional<std::uint64_t> number) {
  const gc::HistoryEntry* const listed = number && number != ui.history.shown() ? ui.history.find(*number) : nullptr;
  gc::HistoryEntry entry = listed != nullptr
                             ? *listed
                             : gc::HistoryEntry{0, ui.capturedAt, ui.capture.kept(), {}, ui.keptDeviceChannels,
                                                ui.keptDeviceProperties};
  if (!entry.capture) {
    return std::nullopt;
  }
  auto save = gc::CaptureSaving::Save::of(entry.capture->saving);
  if (!save) {
    return std::nullopt;
  }
  const bool withMarks = listed == nullptr || entry.capture->saving->viewUnsaved();
  return SaveJob{id, std::move(entry), std::move(*save), withMarks};
}

void GuiApp::requestSave(gui_session::SessionId id, gsf::SaveCommand command) {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end()) {
    return;
  }
  if (const auto blocked = saveBlockedOf(ui->second)) {
    tell(trf("Capture was not saved: {}", saveBlockedText(*blocked)));
    return;
  }
  auto job = saveJobOf(id, ui->second);
  if (!job) {
    return;
  }
  const std::optional<gc::KnownFile>& known = ui->second.capture.knownFile();
  if (gsf::saveAsksWhere(command, known)) {
    askFileFor(std::move(*job), FileRequest::Kind::Save);
  } else {
    saveOntoKnownFile(std::move(*job), pathOf(known->path), Existing::Keep);
  }
}

void GuiApp::saveNextUnsaved(gui_session::SessionId id) {
  const auto found = sessionUi_.find(id);
  if (found == sessionUi_.end()) {
    return;
  }
  const SessionUi& ui = found->second;
  if (const auto blocked = saveBlockedOf(ui)) {
    tell(trf("Capture was not saved: {}", saveBlockedText(*blocked)));
    return;
  }
  const auto next = gc::nextToSave(ui.history, ui.capture, ui.filesOfSaveAll.has_value());
  auto job = next ? saveJobOf(id, ui, next->capture.number) : std::nullopt;
  if (!job) {
    return;
  }
  switch (next->file) {
  case gc::FileOfSave::Known: {
    const std::filesystem::path path = pathOf(job->entry.capture->saving->file()->path);
    saveOntoKnownFile(std::move(*job), path, Existing::Keep);
    break;
  }
  case gc::FileOfSave::ToBeAsked:
    askFileFor(std::move(*job), FileRequest::Kind::Save);
    break;
  case gc::FileOfSave::Numbered:
    if (ui.filesOfSaveAll) {
      saveNumbered(std::move(*job), &SessionUi::filesOfSaveAll);
    } else {
      askFileFor(std::move(*job), FileRequest::Kind::SaveEach);
    }
    break;
  }
}

void GuiApp::askFileFor(SaveJob job, FileRequest::Kind kind) {
  FileRequest request{kind, job.session};
  request.job = std::move(job);
  askForFile(std::move(request));
}

void GuiApp::askForFile(FileRequest request) {
  const bool asksAgain = !request.job && std::ranges::any_of(fileRequests_, [&request](const FileRequest& other) {
    return !other.job && other.kind == request.kind && other.session == request.session;
  });
  if (!asksAgain) fileRequests_.push_back(std::move(request));
}

void GuiApp::requestOpen() { askForFile({FileRequest::Kind::Open}); }

std::filesystem::path GuiApp::dialogFolderOf(const FileRequest& request) {
  switch (request.kind) {
    case FileRequest::Kind::OpenTrigger:
    case FileRequest::Kind::SaveTriggerAs:
      return triggerFolder();
    case FileRequest::Kind::Save:
    case FileRequest::Kind::SaveEach:
      return gsf::saveDialogStart(request.job->entry.capture->saving->file(), pathOf(prefs_.lastFileFolder), {}).folder;
    case FileRequest::Kind::Open:
    case FileRequest::Kind::RepeatName:
    case FileRequest::Kind::SaveMatches:
      break;
  }
  return pathOf(prefs_.lastFileFolder);
}

void GuiApp::lookForDialogFolder(FileRequest& request) {
  request.folderAskedAt = std::chrono::steady_clock::now();
  request.number = ++foldersAsked_;
  const bool make = request.kind == FileRequest::Kind::OpenTrigger || request.kind == FileRequest::Kind::SaveTriggerAs;
  fileWorker_->read([this, number = request.number, make, folder = dialogFolderOf(request)]() -> Then {
    std::error_code error;
    if (make) std::filesystem::create_directories(folder, error);
    const bool there = !folder.empty() && std::filesystem::is_directory(folder, error);
    return [this, number, found = there ? folder : std::filesystem::path()] { dialogFolderFound(number, found); };
  }, [this, number = request.number](const std::string&) { dialogFolderFound(number, {}); });
}

void GuiApp::dialogFolderFound(std::uint64_t number, const std::filesystem::path& folder) {
  const auto request = std::ranges::find(fileRequests_, number, &FileRequest::number);
  if (request != fileRequests_.end()) request->folder = folder;
}

bool GuiApp::runFileRequest() {
  if (fileRequests_.empty()) {
    return false;
  }
  FileRequest& first = fileRequests_.front();
  if (!first.folderAskedAt) lookForDialogFolder(first);
  const bool answered = first.folder.has_value();
  const auto waited = std::chrono::steady_clock::now() - *first.folderAskedAt;
  first.folder = gui_file_work::dialogFolder(first.folder, std::chrono::floor<std::chrono::milliseconds>(waited));
  if (!first.folder) {
    return false;
  }
  if (!answered) {
    logger_.logf(log::LogLevel::warning, "file", "{} does not answer: file dialog starts in other folder",
                 pathText(dialogFolderOf(first)));
  }
  FileRequest request = std::move(first);
  fileRequests_.erase(fileRequests_.begin());
  switch (request.kind) {
  case FileRequest::Kind::OpenTrigger:
  case FileRequest::Kind::SaveTriggerAs:
    runTriggerDialog(request);
    return true;
  case FileRequest::Kind::SaveMatches:
    runMatchTableDialog(request);
    return true;
  case FileRequest::Kind::Save:
  case FileRequest::Kind::SaveEach:
  case FileRequest::Kind::RepeatName:
    runSaveDialog(std::move(request));
    return true;
  case FileRequest::Kind::Open:
    break;
  }
  PlatformServices::FileDialog dialog;
  dialog.fileTypeName = tr("bitoscope session");
  dialog.allFilesName = tr("All files");
  dialog.folder = *request.folder;
  dialog.title = tr("Open session");
  const auto chosen = platform_.askOpenPath(dialog);
  if (!chosen) {
    logger_.logf(log::LogLevel::error, "file", "Open dialog could not be shown: {}", chosen.error());
    tell(trf("Open dialog could not be shown: {}", chosen.error()));
  } else if (*chosen) {
    openFile(**chosen, OpenedBy::Dialog);
  }
  return true;
}

void GuiApp::runSaveDialog(FileRequest request) {
  const gui_session::Session* session = sessions_.find(request.session);
  const auto ui = sessionUi_.find(request.session);
  if (session == nullptr || ui == sessionUi_.end()) {
    return;
  }
  const bool each = request.kind != FileRequest::Kind::Save;
  const auto suggested = [&](std::chrono::system_clock::time_point when) {
    return gsf::suggestedFileName(session->name, gsf::localCivilTime(when));
  };
  PlatformServices::FileDialog dialog;
  dialog.fileTypeName = tr("bitoscope session");
  dialog.allFilesName = tr("All files");
  dialog.folder = *request.folder;
  dialog.title = each ? trf("Save each capture of {}", session->name) : trf("Save {}", session->name);
  dialog.fileName = request.job ? gsf::saveDialogStart(request.job->entry.capture->saving->file(), dialog.folder,
                                                       suggested(request.job->entry.at))
                                    .fileName
                                : gsf::suggestedRunFileName(session->name);
  const auto chosen = platform_.askSavePath(dialog);
  if (!chosen) {
    const std::string message = trf("Save dialog could not be shown: {}", chosen.error());
    if (request.job) {
      captureNotSaved(*request.job, message, message);
    } else {
      logger_.log(log::LogLevel::error, "file", message);
      tell(message);
    }
    return;
  }
  if (!*chosen) {
    logger_.logf(log::LogLevel::info, "file", "{}: {}", session->name,
                 request.job ? "Save cancelled; capture is not saved" : "no file name chosen: Repeat was not started");
    return;
  }
  if (!each) {
    saveAsChosen(std::move(*request.job), **chosen);
    return;
  }
  prefs_.lastFileFolder = pathText((*chosen)->path.parent_path());
  if (request.job) {
    ui->second.filesOfSaveAll = NumberedFiles{{.path = (*chosen)->path, .numberedAfter = 0}};
    saveNumbered(std::move(*request.job), &SessionUi::filesOfSaveAll);
  } else {
    pressStart(request.session, true, (*chosen)->path);
  }
}

void GuiApp::saveAsChosen(SaveJob job, const gui_file_work::ChosenFile& chosen) {
  const auto held = std::make_shared<SaveJob>(std::move(job));
  fileWorker_->lookBeforeWriting(pathText(chosen.path.filename()),
                                 [this, held, chosen, known = held->entry.capture->saving->file()]() -> Then {
    std::error_code ec;
    const bool agreed = gui_file_work::agreedToReplace(chosen);
    const bool toBeAsked = !agreed && std::filesystem::exists(chosen.path, ec);
    const bool ownFile = known && gsf::sameFile(pathOf(known->path), chosen.path);
    return [this, held, path = chosen.path, agreed, toBeAsked, ownFile] {
      const auto save = [this, path, ownFile](SaveJob looked, Existing existing) {
        if (ownFile) {
          saveOntoKnownFile(std::move(looked), path, existing);
        } else {
          saveWhole(std::move(looked), {path, std::nullopt, existing});
        }
      };
      if (toBeAsked) {
        askToReplace(std::move(*held), path, ReplaceReason::FileExists,
                     [save](SaveJob agreedTo) { save(std::move(agreedTo), Existing::Replace); });
      } else {
        save(std::move(*held), agreed ? Existing::Replace : Existing::Keep);
      }
    };
  }, [this, held](const std::string& why) { captureNotSaved(*held, why, trf("Capture was not saved: {}", why)); });
}

void GuiApp::askToReplace(gui_session::SessionId session, const std::filesystem::path& path, ReplaceReason reason,
                          ReplaceAnswer answered) {
  if (closeFlow_.forced()) {
    logger_.logf(log::LogLevel::error, "file", "NOT saved to {}: file exists and nobody is asked any more",
                 pathText(path));
    answered(false);
    return;
  }
  replaceQuestions_.push_back({++questionsAsked_, session, path, reason, std::move(answered)});
}

void GuiApp::askToReplace(SaveJob job, const std::filesystem::path& path, ReplaceReason reason,
                          std::function<void(SaveJob job)> save) {
  const auto held = std::make_shared<SaveJob>(std::move(job));
  askToReplace(held->session, path, reason, [held, save = std::move(save)](bool replace) {
    if (replace) save(std::move(*held));
  });
}

gsf::SaveView GuiApp::saveViewOf(const SessionUi& ui, const SaveJob& job) const {
  gsf::SaveView view;
  view.deviceChannels = job.entry.deviceChannels;
  for (const std::uint32_t d : view.deviceChannels) {
    view.channelNames.push_back(d < ui.channelNames.size() ? ui.channelNames[d] : std::string());
    view.channelUserNames.push_back(d < ui.channelUserNames.size() ? ui.channelUserNames[d] : std::string());
    view.channelColors.push_back(d < ui.channelColors.size() ? ui.channelColors[d] : wv::ColorChoice::palette(d));
  }
  if (job.withMarks && ui.waveform) {
    view.markers = ui.waveform->markers;
    view.cursors = ui.waveform->cursors;
    view.showCursors = ui.waveform->showCursors;
  }
  view.laneOrder = ui.laneOrder;
  view.laneOrder->sync(view.deviceChannels, ui.decoders.size());
  view.decoderIds = gui_decode::decoderLaneKeys(ui.decoders);
  return view;
}

std::expected<capture::CaptureMetadata, std::string> GuiApp::metadataOf(const SessionUi& ui, const SaveJob& job) const {
  gsf::SaveView view = saveViewOf(ui, job);
  view.deviceProperties = job.entry.deviceProperties;
  view.decoderSetup = gui_decode::decoderSetupOf(ui.decoders, decoderRegistry());
  view.decoderPresentation = gui_decode::decoderPresentationOf(ui.decoders, decoderRegistry());
  view.decoderVersions = gui_decode::savedDecoderVersionsOf(ui.decoders, decoderRegistry());
  if (isOnScreen(ui, *job.entry.capture)) {
    auto save = gsf::decoderSetupForSave(ui.loadedDecoderSetup, ui.loadedDecoderSkipped, view.decoderSetup,
                                         ui.loadedDecoderPresentation, view.decoderPresentation,
                                         gui_decode::unchangedFileEntries(ui.decoders, decoderRegistry()),
                                         ui.loadedDecoderVersions, view.decoderVersions);
    view.decoderSetup = std::move(save.setup);
    view.decoderPresentation = std::move(save.presentation);
    view.decoderVersions = std::move(save.versions);
  }
  return gsf::captureMetadataFor(*job.entry.capture, view);
}

void GuiApp::tellOtherTabs(const SaveJob& job, const gc::KnownFile& file, gsf::Wrote wrote) const {
  std::vector<const gc::CaptureOutcome*> captures;
  for (const auto& [id, ui] : sessionUi_) {
    if (ui.capture.kept()) captures.push_back(&*ui.capture.kept());
    for (const gc::HistoryEntry& entry : ui.history.entries()) {
      if (entry.capture) captures.push_back(&*entry.capture);
    }
  }
  gsf::tellOfSavedFile(captures, *job.entry.capture, file, wrote);
}

void GuiApp::captureSaved(SaveJob& job, const gsf::SavedFile& file, std::string_view replacedRecent) {
  const std::filesystem::path& path = file.path;
  const gc::KnownFile known{pathText(path), 0, file.edits};
  tellOtherTabs(job, known, gsf::Wrote::WholeFile);
  job.save.saved(known);
  const gui_session::Session* session = sessions_.find(job.session);
  logger_.logf(log::LogLevel::info, "file", "{}: saved to {}",
               session != nullptr ? session->name : std::to_string(job.session), pathText(path));
  if (const auto ui = sessionUi_.find(job.session);
      ui != sessionUi_.end() && isOnScreen(ui->second, *job.entry.capture)) {
    sessions_.savedTo(job.session, pathText(path));
  }
  status(trf("Saved to {}", pathText(path.filename())));
  prefs_.lastFileFolder = pathText(gsf::dialogFolderAfter(file, pathOf(prefs_.lastFileFolder)));
  rememberFile(path, replacedRecent);
}

void GuiApp::captureNotSaved(SaveJob& job, const std::string& why, std::string message) {
  job.save.failed(why);
  const gui_session::Session* session = sessions_.find(job.session);
  logger_.logf(log::LogLevel::error, "file", "{}: NOT saved: {}",
               session != nullptr ? session->name : std::to_string(job.session), why);
  const auto ui = sessionUi_.find(job.session);
  const bool startAsks = ui != sessionUi_.end() && ui->second.startFlow.step() == gc::StartFlow::Step::SaveFirst &&
                         !closeFlow_.active();
  if (!startAsks) {
    tell(std::move(message));
  }
}

void GuiApp::saveWhole(SaveJob job, gsf::SaveTarget target, std::string replacedRecent, SaveEnded ended) {
  const gui_session::Session* session = sessions_.find(job.session);
  const auto ui = sessionUi_.find(job.session);
  if (session == nullptr || ui == sessionUi_.end()) {
    return;
  }
  auto metadata = metadataOf(ui->second, job);
  const auto held = std::make_shared<SaveJob>(std::move(job));
  const auto finished = [this, held, path = target.path, numbered = target.numberedAfter.has_value(),
                         replacedRecent = std::move(replacedRecent), ended = std::move(ended)](const SaveResult& result) {
    if (result) {
      captureSaved(*held, *result, replacedRecent);
    } else if (result.error().existsAlready && !numbered) {
      askToReplace(std::move(*held), path, ReplaceReason::FileExists, [this, path](SaveJob again) {
        saveWhole(std::move(again), {path, std::nullopt, Existing::Replace});
      });
    } else {
      captureNotSaved(*held, result.error().why, trf("Capture was not saved: {}", result.error().why));
    }
    if (ended) {
      ended(result);
    }
  };
  if (!metadata) {
    finished(std::unexpected(metadata.error()));
    return;
  }
  const std::string name =
    target.numberedAfter ? save_name::numberedFileName(pathText(target.path.filename()), *target.numberedAfter + 1)
                         : pathText(target.path.filename());
  logger_.logf(log::LogLevel::info, "file", "{}: saving {} samples to {}", session->name,
               display_text::withThousands(held->entry.capture->storedSamples), name);
  status(trf("Saving {}...", name));
  held->save.writesTo(name);
  fileWorker_->write(name, [held, finished, target = std::move(target), metadata = std::move(*metadata)]() -> Then {
    return [finished, result = gsf::writeSession(target, *held->entry.capture, metadata)] { finished(result); };
  }, [finished](const std::string& why) { finished(std::unexpected(why)); });
}

void GuiApp::saveNumbered(SaveJob job, std::optional<NumberedFiles> SessionUi::*files, SaveEnded ended) {
  const gui_session::SessionId id = job.session;
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end()) {
    return;
  }
  const NumberedFiles& row = *(ui->second.*files);
  saveWhole(std::move(job), row.next, row.newest,
            [this, id, files, target = row.next, ended = std::move(ended)](const SaveResult& result) {
    if (const auto saved = sessionUi_.find(id); result && saved != sessionUi_.end() && saved->second.*files) {
      saved->second.*files = NumberedFiles{gsf::nextOfRow(target, *result), pathText(result->path)};
    }
    if (ended) {
      ended(result);
    }
  });
}

void GuiApp::saveSeriesCapture(gui_session::SessionId id, const gc::HistoryEntry& entry) {
  auto save = gc::CaptureSaving::Save::of(entry.capture->saving);
  if (!save) {
    return;
  }
  constexpr bool withMarks = false;
  saveNumbered(SaveJob{id, entry, std::move(*save), withMarks}, &SessionUi::filesOfSeries,
               [this, id](const SaveResult& result) { seriesSaveEnded(id, result); });
}

void GuiApp::seriesSaveEnded(gui_session::SessionId id, const SaveResult& result) {
  const auto found = sessionUi_.find(id);
  if (found == sessionUi_.end() || result) {
    return;
  }
  SessionUi& ui = found->second;
  ui.filesOfSeries.reset();
  ui.repeatFailure = result.error().why;
  const bool repeating = ui.repeat.on();
  ui.repeat.notSaved();
  if (repeating && !ui.run) {
    sessions_.endCapture(id);
    const gui_session::Session* session = sessions_.find(id);
    logger_.logf(log::LogLevel::warning, "capture", "{}: Repeat ended: file was not saved",
                 session != nullptr ? session->name : std::to_string(id));
  }
}

std::optional<gsf::DecoderUpdate> GuiApp::decoderUpdateOf(const SessionUi& ui, const SaveJob& job) const {
  if (!job.entry.capture->saving->decodersUnsaved()) {
    return std::nullopt;
  }
  const bool fileIsLoaded = isOnScreen(ui, *job.entry.capture);
  const std::vector<std::optional<std::size_t>> unchanged =
    gui_decode::unchangedFileEntries(ui.decoders, decoderRegistry());
  std::vector<gsf::DecoderToSave> current;
  for (std::size_t i = 0; i < ui.decoders.size(); ++i) {
    const gui_decode::DecoderConfig& config = ui.decoders[i];
    auto decoder = decoderRegistry().create(config.decoderName());
    if (!decoder) {
      continue;
    }
    current.push_back({config.decoderName(), config.toSpecString(**decoder, ui.decoders),
                       fileIsLoaded ? unchanged[i] : std::nullopt, gui_decode::presentationText(config),
                       decoder_host::savedVersionsOf(**decoder)});
  }
  if (!fileIsLoaded) {
    return gsf::decoderSetupForUpdate({}, {}, current);
  }
  return gsf::decoderSetupForUpdate(ui.loadedDecoderSetup, ui.loadedDecoderSkipped, current,
                                    ui.loadedDecoderPresentation, ui.loadedDecoderVersions);
}

void GuiApp::saveOntoKnownFile(SaveJob job, const std::filesystem::path& path, Existing existingEdits) {
  const gui_session::Session* session = sessions_.find(job.session);
  const auto ui = sessionUi_.find(job.session);
  if (session == nullptr || ui == sessionUi_.end()) {
    return;
  }
  const bool otherCaptureWasSavedToItMeanwhile = !job.entry.capture->saving->file();
  if (otherCaptureWasSavedToItMeanwhile) {
    saveWhole(std::move(job), {path});
    return;
  }
  const gc::KnownFile file = *job.entry.capture->saving->file();
  const std::string name = pathText(pathOf(file.path).filename());
  std::optional<gsf::DecoderUpdate> decoders = decoderUpdateOf(ui->second, job);
  gsf::SaveView view = saveViewOf(ui->second, job);
  const auto held = std::make_shared<SaveJob>(std::move(job));
  held->save.writesTo(name);
  logger_.logf(log::LogLevel::info, "file", "{}: saving {} to {}", session->name,
               decoders ? "view and decoders" : "view", file.path);
  status(trf("Saving {}...", name));
  fileWorker_->write(name, [this, held, file, existingEdits, view = std::move(view), decoders]() -> Then {
    return [this, held, file, decoders,
            result = gsf::saveInPlace(file, *held->entry.capture, view, decoders, existingEdits)] {
      inPlaceSaveEnded(std::move(*held), file, result, decoders);
    };
  }, [this, held, file, decoders](const std::string& why) {
    inPlaceSaveEnded(std::move(*held), file, {gsf::InPlaceResult::End::Failed, why}, decoders);
  });
}

void GuiApp::inPlaceSaveEnded(SaveJob job, const gc::KnownFile& file, const gsf::InPlaceResult& result,
                              const std::optional<gsf::DecoderUpdate>& decoders) {
  using End = gsf::InPlaceResult::End;
  gc::CaptureSaving& saving = *job.entry.capture->saving;
  if (result.end == End::Failed || result.end == End::ChangedMeanwhile) saving.viewMayNotBeInFile();
  if (result.end == End::Failed) {
    captureNotSaved(job, result.why,
                    decoders ? trf("View and decoders could not be saved: {}", result.why)
                             : trf("View could not be saved: {}", result.why));
    return;
  }
  const std::filesystem::path path = pathOf(file.path);
  if (result.end == End::ChangedMeanwhile) {
    askToReplace(std::move(job), path, ReplaceReason::ChangedMeanwhile,
                 [this, path](SaveJob again) { saveOntoKnownFile(std::move(again), path, Existing::Replace); });
    return;
  }
  if (result.end != End::Saved) {
    saving.fileGone();
    if (result.end == End::FileGone) {
      saveWhole(std::move(job), {path});
      return;
    }
    askToReplace(std::move(job), path, ReplaceReason::HoldsOtherCapture, [this, path](SaveJob again) {
      saveWhole(std::move(again), {path, std::nullopt, Existing::Replace});
    });
    return;
  }
  tellOtherTabs(job, {file.path, file.deviceIndex, result.edits}, gsf::Wrote::OnlyEdits);
  job.save.savedInPlace(result.edits);
  if (const auto ui = sessionUi_.find(job.session); decoders && ui != sessionUi_.end() &&
                                                    isOnScreen(ui->second, *job.entry.capture) &&
                                                    !saving.decodersUnsaved()) {
    SessionUi& saved = ui->second;
    saved.loadedDecoderSetup = decoders->setup;
    saved.loadedDecoderSkipped = decoders->skippedAt;
    saved.loadedDecoderPresentation = decoders->presentation;
    saved.loadedDecoderVersions = decoders->versions;
    const std::vector<std::optional<std::size_t>> entries(decoders->currentAt.begin(), decoders->currentAt.end());
    gui_decode::recordLoadedSetup(saved.decoders, entries, decoderRegistry());
  }
  const gui_session::Session* session = sessions_.find(job.session);
  logger_.logf(log::LogLevel::info, "file", "{}: {} saved", session != nullptr ? session->name : std::to_string(job.session),
               decoders ? "view and decoders" : "view");
  status(tr("Saved"));
}

void GuiApp::openFile(const std::filesystem::path& path, OpenedBy by) {
  if (by == OpenedBy::Restore) {
    logger_.logf(log::LogLevel::info, "file", "Reopening {} from previous session", pathText(path));
  } else {
    logger_.logf(log::LogLevel::info, "file", "Opening {}", pathText(path));
  }
  status(trf("Opening {}...", pathText(path.filename())));
  if (by != OpenedBy::Restore) {
    filesBeingOpened_.push_back(path);
  }
  fileWorker_->read([this, path, by, memory = memory_]() -> Then {
    const auto read = std::make_shared<FileRead>();
    read->exists = by == OpenedBy::Dialog || fileExists(path);
    if (read->exists) {
      capture::MemoryBesideCaptures probe(memory);
      hdf5::Hdf5ReaderOptions options;
      options.probe = &probe;
      read->panels = gsf::openSessionFile(path, options);
    }
    return [this, path, by, read] { fileOpened(path, by, std::move(*read)); };
  }, [this, path, by](const std::string& why) { fileOpened(path, by, {true, std::unexpected(why)}); });
}

void GuiApp::recentFileMissing(const std::filesystem::path& path) {
  const gui_prefs::RecentChoice choice =
    gui_prefs::chooseRecentFile(prefs_.recentFiles, pathText(path), [](std::string_view) { return false; });
  logger_.log(log::LogLevel::warning, "file", choice.logLine);
  tell(trf("Not found, removed from recent files: {}", pathText(path)));
  savePreferencesNow();
}

void GuiApp::fileOpened(const std::filesystem::path& path, OpenedBy by, FileRead read) {
  if (closeFlow_.ending()) {
    return;
  }
  if (by != OpenedBy::Restore) {
    if (const auto entry = std::ranges::find(filesBeingOpened_, path); entry != filesBeingOpened_.end()) {
      filesBeingOpened_.erase(entry);
    }
    if (read.exists) {
      opened(path, std::move(read.panels), by);
    } else {
      filesNotOpened_.dropped(pathText(path));
      recentFileMissing(path);
    }
    return;
  }
  if (read.exists) {
    opened(path, std::move(read.panels), by);
  } else {
    logger_.logf(log::LogLevel::warning, "file", "Previous session file {} no longer exists: skipped", pathText(path));
  }
  restoreInFlight_ = false;
  restoreRemaining_.erase(restoreRemaining_.begin());
  continueRestore();
}

void GuiApp::opened(const std::filesystem::path& path,
                    std::expected<std::vector<gsf::LoadedPanel>, std::string> result, OpenedBy by) {
  const bool restore = by == OpenedBy::Restore;
  if (!result) {
    if (restore || by == OpenedBy::TriedAgain) {
      logger_.logf(log::LogLevel::warning, "file", "Previous session file {} could not be reopened: {}", pathText(path),
                   result.error());
      filesNotOpened_.failed(pathText(path), std::move(result.error()));
      return;
    }
    logger_.logf(log::LogLevel::error, "file", "{} could not be opened: {}", pathText(path), result.error());
    tell(trf("{} could not be opened: {}", pathText(path.filename()), result.error()));
    return;
  }
  filesNotOpened_.dropped(pathText(path));
  if (!restore) {
    prefs_.lastFileFolder = pathText(path.parent_path());
    noteRecentFile(path);
  }
  const std::string stem = pathText(path.stem());
  const std::size_t count = result->size();
  for (std::size_t k = 0; k < count; ++k) {
    gsf::LoadedPanel& panel = (*result)[k];
    const std::string base = count == 1 ? stem : std::format("{} #{}", stem, k + 1);
    const gui_session::SessionId id = sessions_.add(
      [&base](std::uint64_t n) { return n == 1 ? base : std::format("{} ({})", base, n); });
    sessions_.setOpenedFrom(id, pathText(path));
    SessionUi& ui = sessionUi_[id];
    ui.device = pathText(path.filename());
    ui.openedFrom = pathText(path);
    ui.openedInfo = trf("Opened from {}", pathText(path));
    if (!panel.device.empty()) {
      ui.openedInfo += std::format("\n{}", trf("Device: {}", panel.device));
    }
    ui.openedInfo += std::format("\n{}",
                                 trf("Sample rate: {}", display_text::formatFrequency(panel.sampleRateMilliHz)));
    ui.openedInfo += std::format(
        "\n{}", trfn("{} channel", "{} channels", panel.deviceChannels.size(), panel.deviceChannels.size()));
    if (panel.outcome.triggerSampleIndex) {
      ui.openedInfo += std::format("\n{}", tr("Triggered capture"));
    }
    ui.keptDeviceChannels = panel.deviceChannels;
    ui.fileLanesShown.assign(panel.deviceChannels.size(), true);
    ui.channelNames = std::move(panel.channelNames);
    ui.channelUserNames = std::move(panel.channelUserNames);
    ui.channelDefaultColors = gc::defaultChannelColors(static_cast<std::uint32_t>(panel.channelColors.size()), {});
    ui.channelColors = std::move(panel.channelColors);
    ui.keptDeviceProperties = std::move(panel.deviceProperties);
    ui.waveform = std::make_shared<SessionWaveform>();
    ui.waveform->view = id;
    ui.waveform->markers = std::move(panel.markers);
    ui.waveform->cursors = panel.cursors;
    ui.waveform->showCursors = panel.showCursors;
    const std::string name = sessions_.find(id)->name;
    for (const std::string& warning : panel.warnings) {
      logger_.logf(log::LogLevel::warning, "file", "{}: {}", name, warning);
    }
    logger_.logf(log::LogLevel::info, "file", "{}: opened from {}: {} of {} samples{}", name, pathText(path),
                 display_text::withThousands(panel.outcome.storedSamples),
                 display_text::withThousands(panel.outcome.requestedSamples),
                 panel.outcome.isShort() ? " (short)" : "");
    const auto deviceIndexInsideFile = static_cast<std::uint32_t>(k);
    ui.capture.loaded(std::move(panel.outcome), gc::KnownFile{pathText(path), deviceIndexInsideFile, panel.edits});
    takeTriggerOfCapture(ui, name);
    ui.loadedDecoderSetup = panel.decoderSetup;
    ui.loadedDecoderPresentation = panel.decoderPresentation;
    ui.loadedDecoderVersions = panel.decoderVersions;
    ui.loadedLaneOrder = panel.laneOrderText;
    ui.laneOrder = wv::defaultLaneOrder(ui.keptDeviceChannels, {});
    bringBackDecoders(id, ui);
  }
  status(trf("Opened {}", pathText(path.filename())));
  if (by == OpenedBy::TriedAgain) {
    focusSession_ = sessions_.active();
  }
  if (!restore) {
    savePreferencesNow();
  }
}

void GuiApp::takeTriggerOfCapture(SessionUi& ui, const std::string& name) {
  auto taken = gui_trigger::takeKeptTrigger(ui.trigger, ui.capture.kept()->triggerText);
  if (!taken) {
    logger_.logf(log::LogLevel::warning, "file", "{}: trigger kept in capture cannot be read: {}", name, taken.error());
    ui.keptTriggerProblem = std::move(taken.error());
    return;
  }
  if (!*taken) return;
  ui.trigger = std::move((*taken)->trigger);
  ui.triggerHome = std::move((*taken)->home);
}

void GuiApp::bringBackDecoders(gui_session::SessionId id, SessionUi& ui) {
  ui.decodersWait = gui_decode::waitsForPrograms(ui.loadedDecoderSetup, *decoders_);
  if (ui.decodersWait) {
    ui.loadedDecoderSkipped = gui_decode::everyEntryOf(ui.loadedDecoderSetup);
    return;
  }
  const std::string name = sessions_.find(id)->name;
  gui_decode::LoadedDecoders loaded =
    gui_decode::loadDecoders(ui.loadedDecoderSetup, ui.loadedDecoderPresentation, decoderRegistry(),
                             capturedChannelsFor(ui, ui.keptDeviceChannels));
  for (const std::string& problem : loaded.problems) {
    logger_.logf(log::LogLevel::warning, "file", "{}: {}", name, problem);
  }
  ui.decoders = std::move(loaded.configs);
  ui.loadedDecoderSkipped = std::move(loaded.skipped);
  const std::optional<std::string> laneOrderText = std::exchange(ui.loadedLaneOrder, std::nullopt);
  std::optional<wv::LaneOrder> saved;
  if (laneOrderText) {
    auto parsed = wv::parseWithDecoderKeys(*laneOrderText, gui_decode::decoderLaneKeys(ui.decoders));
    if (parsed) {
      for (const std::string& key : parsed->droppedKeys) {
        logger_.logf(log::LogLevel::warning, "file", "{}: saved lane order names decoder '{}', which this "
                     "file did not bring back: its lane takes its default place", name, key);
      }
      saved = std::move(parsed->order);
    } else {
      logger_.logf(log::LogLevel::warning, "file",
                   "{}: saved lane order '{}' is not one this version reads ({}); default lane order is used",
                   name, *laneOrderText, parsed.error());
    }
  }
  ui.laneOrder = saved ? std::move(*saved)
                       : wv::defaultLaneOrder(ui.keptDeviceChannels, gui_decode::laneOrder(ui.decoders));
  ui.laneOrder.sync(ui.keptDeviceChannels, ui.decoders.size());
  runDecodersForSession(id, ui);
}

void GuiApp::noteRecentFile(const std::filesystem::path& path, std::string_view replaced) {
  prefs_.recentFiles = gui_prefs::withRecentFileReplacing(std::move(prefs_.recentFiles), pathText(path), replaced);
  recentFileExists_.erase(pathText(path));
}

void GuiApp::rememberFile(const std::filesystem::path& path, std::string_view replaced) {
  noteRecentFile(path, replaced);
  savePreferencesNow();
}

std::string GuiApp::sessionFileOf(gui_session::SessionId id) const {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end() || !ui->second.capture.knownFile()) {
    return {};
  }
  return ui->second.capture.knownFile()->path;
}

void GuiApp::continueRestore() {
  if (restoreRunning_ && !restoreInFlight_ && !restoreRemaining_.empty()) {
    restoreInFlight_ = true;
    openFile(pathOf(restoreRemaining_.front()), OpenedBy::Restore);
  }
  if (restoreRunning_ && !restoreInFlight_ && restoreRemaining_.empty()) {
    finishRestore();
  }
}

void GuiApp::finishRestore() {
  restoreRunning_ = false;
  if (restoreSelect_) {
    for (const gui_session::Session& session : sessions_.sessions()) {
      const std::string file = sessionFileOf(session.id);
      if (!file.empty() && gui_prefs::sameFilePath(file, *restoreSelect_)) {
        sessions_.setActive(session.id);
        focusSession_ = session.id;
        break;
      }
    }
    restoreSelect_.reset();
  }
  savePreferencesNow();
}

void GuiApp::lookForRecentFiles() {
  for (const std::string& file : prefs_.recentFiles) {
    if (!recentFilesLookedFor_.insert(file).second) {
      continue;
    }
    fileWorker_->read([this, file]() -> Then {
      return [this, file, exists = fileExists(pathOf(file))] {
        recentFilesLookedFor_.erase(file);
        recentFileExists_[file] = exists;
      };
    }, [this, file](const std::string&) { recentFilesLookedFor_.erase(file); });
  }
}

void GuiApp::drawOpenRecentMenu() {
  if (ImGui::IsWindowAppearing()) {
    lookForRecentFiles();
  }
  const std::vector<gui_prefs::RecentFileEntry> entries =
    gui_prefs::recentFileEntries(prefs_.recentFiles, [this](std::string_view path) {
      const auto known = recentFileExists_.find(path);
      return known == recentFileExists_.end() || known->second;
    });
  if (entries.empty()) {
    ImGui::MenuItem(tr("No recent files"), nullptr, false, false);
  }
  std::optional<std::string> chosen;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const gui_prefs::RecentFileEntry& entry = entries[i];
    ImGui::PushID(static_cast<int>(i));
    if (!entry.exists) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    if (ImGui::MenuItem(entry.name.c_str())) {
      chosen = entry.path;
    }
    if (!entry.exists) {
      ImGui::PopStyleColor();
      tooltipAnyway(trf("{}\nNot found: choose it to remove it from this list", entry.path).c_str());
    } else {
      tooltipAnyway(entry.path.c_str());
    }
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::MenuItem(tr("Clear list"), nullptr, false, !entries.empty())) {
    prefs_.recentFiles.clear();
    logger_.log(log::LogLevel::info, "file", "Recent files list cleared");
    savePreferencesNow();
  }
  if (chosen) {
    openFile(pathOf(*chosen), OpenedBy::RecentFiles);
  }
}

}
