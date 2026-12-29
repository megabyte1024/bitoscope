/*
 * SPDX-License-Identifier: MIT
 */

#include "session_save.h"

#include <algorithm>
#include <ctime>
#include <exception>
#include <format>
#include <new>
#include <utility>

#include <hdf5_capture_writer.h>
#include <save_name.h>

#include "path_text.h"

namespace bitoscope::gui_session_file {

capture::ViewState viewStateOf(const SaveView& view) {
  capture::ViewState state;
  for (const waveform_view::Marker& marker : view.markers.markers()) {
    state.markers.push_back({marker.id, marker.sample, marker.name});
  }
  if (view.cursors) {
    state.cursors = capture::SavedCursorPair{view.cursors->first(), view.cursors->second(), view.showCursors};
  }
  for (const waveform_view::ColorChoice& color : view.channelColors) {
    state.channel_colors.push_back(waveform_view::toText(color));
  }
  if (view.laneOrder) state.lane_order = waveform_view::toTextWithDecoderKeys(*view.laneOrder, view.decoderIds);
  if (std::ranges::any_of(view.channelUserNames, [](const std::string& name) { return !name.empty(); })) {
    state.channel_names = view.channelUserNames;
  }
  return state;
}

std::expected<capture::CaptureMetadata, std::string> captureMetadataFor(const gui_capture::CaptureOutcome& kept,
                                                                        const SaveView& view) {
  if (!kept.kept()) {
    return std::unexpected(std::string("there is no capture to save: last run kept nothing"));
  }
  if (!kept.buffer) {
    return std::unexpected(std::string("capture's samples are not held any more; nothing can be saved"));
  }
  const std::uint32_t channels = kept.buffer->plan().channels();
  if (view.deviceChannels.size() != channels || view.channelNames.size() != channels) {
    return std::unexpected(std::format("capture has {} channels, but view shows {} lanes", channels,
                                       view.deviceChannels.size()));
  }
  if (view.channelColors.size() != channels) {
    return std::unexpected(std::format("capture has {} channels, but view has {} channel colors", channels,
                                       view.channelColors.size()));
  }
  if (!view.channelUserNames.empty() && view.channelUserNames.size() != channels) {
    return std::unexpected(std::format("capture has {} channels, but view holds {} channel names", channels,
                                       view.channelUserNames.size()));
  }

  capture::CaptureMetadata m;
  for (std::size_t k = 0; k < channels; ++k) {
    const std::uint32_t device = view.deviceChannels[k];
    m.channels.push_back(
        {device, view.channelNames[k].empty() ? std::format("D{}", device) : view.channelNames[k]});
  }
  m.capture_id = kept.captureId;
  m.origin_sample_index = kept.originSampleIndex;
  m.trigger_sample_index = kept.triggerSampleIndex;
  m.requested_samples = kept.requestedSamples;
  m.requested_pre_trigger_samples = kept.requestedPreTriggerSamples;
  m.requested_post_trigger_samples = kept.requestedPostTriggerSamples;
  m.shortfall = kept.shortfall;
  m.extent = kept.extent;
  m.trimmed = kept.trimmed;
  m.device = kept.device;
  m.device_properties = view.deviceProperties;
  m.trigger_text = kept.triggerText;
  m.decoder_setup = view.decoderSetup;
  m.decoder_presentation = view.decoderPresentation;
  m.decoder_versions = view.decoderVersions;

  m.view = viewStateOf(view);
  return m;
}

DecoderSetupForSave decoderSetupForSave(std::span<const std::pair<std::string, std::string>> loadedSetup,
                                        std::span<const std::size_t> skipped,
                                        std::span<const std::pair<std::string, std::string>> currentSetup,
                                        std::span<const std::string> loadedPresentation,
                                        std::span<const std::string> currentPresentation,
                                        std::span<const std::optional<std::size_t>> unchanged,
                                        std::span<const capture::DecoderVersions> loadedVersions,
                                        std::span<const capture::DecoderVersions> currentVersions) {
  std::vector<bool> isSkipped(loadedSetup.size(), false);
  for (const std::size_t j : skipped) {
    if (j < isSkipped.size()) isSkipped[j] = true;
  }
  DecoderSetupForSave out;
  out.setup.assign(currentSetup.begin(), currentSetup.end());
  for (std::size_t i = 0; i < out.setup.size() && i < unchanged.size(); ++i) {
    const std::optional<std::size_t> entry = unchanged[i];
    if (entry && *entry < loadedSetup.size() && !isSkipped[*entry] && loadedSetup[*entry].first == out.setup[i].first) {
      out.setup[i] = loadedSetup[*entry];
    }
  }
  for (std::size_t i = 0; i < currentSetup.size(); ++i) {
    out.presentation.push_back(i < currentPresentation.size() ? currentPresentation[i] : std::string());
    out.versions.push_back(i < currentVersions.size() ? currentVersions[i] : capture::DecoderVersions{});
  }
  std::vector<std::size_t> order;
  for (std::size_t j = 0; j < loadedSetup.size(); ++j) {
    if (isSkipped[j]) order.push_back(j);
  }
  for (const std::size_t j : order) {
    const std::size_t at = (std::min)(j, out.setup.size());
    out.setup.insert(out.setup.begin() + static_cast<std::ptrdiff_t>(at), loadedSetup[j]);
    out.presentation.insert(out.presentation.begin() + static_cast<std::ptrdiff_t>(at),
                            j < loadedPresentation.size() ? loadedPresentation[j] : std::string());
    out.versions.insert(out.versions.begin() + static_cast<std::ptrdiff_t>(at),
                        j < loadedVersions.size() ? loadedVersions[j] : capture::DecoderVersions{});
  }
  if (std::ranges::all_of(out.presentation, [](const std::string& p) { return p.empty(); })) out.presentation.clear();
  if (std::ranges::all_of(out.versions, [](const capture::DecoderVersions& v) { return v == capture::DecoderVersions{}; })) {
    out.versions.clear();
  }
  return out;
}

DecoderUpdate decoderSetupForUpdate(std::span<const std::pair<std::string, std::string>> loadedSetup,
                                    std::span<const std::size_t> skipped, std::span<const DecoderToSave> current,
                                    std::span<const std::string> loadedPresentation,
                                    std::span<const capture::DecoderVersions> loadedVersions) {
  std::vector<bool> isSkipped(loadedSetup.size(), false);
  for (const std::size_t j : skipped) {
    if (j < isSkipped.size()) isSkipped[j] = true;
  }
  std::vector<bool> claimed(loadedSetup.size(), false);
  DecoderUpdate out;
  for (std::size_t i = 0; i < current.size(); ++i) {
    const DecoderToSave& decoder = current[i];
    const std::optional<std::size_t> entry = decoder.unchangedEntry;
    if (entry && *entry < loadedSetup.size() && !isSkipped[*entry] && !claimed[*entry] &&
        loadedSetup[*entry].first == decoder.name) {
      claimed[*entry] = true;
      out.setup.push_back(loadedSetup[*entry]);
    } else {
      out.setup.emplace_back(decoder.name, decoder.specText);
    }
    out.presentation.push_back(decoder.presentation);
    out.versions.push_back(decoder.versions);
    out.currentAt.push_back(i);
  }
  for (std::size_t j = 0; j < loadedSetup.size(); ++j) {
    if (!isSkipped[j]) continue;
    const std::size_t at = (std::min)(j, out.setup.size());
    out.setup.insert(out.setup.begin() + static_cast<std::ptrdiff_t>(at), loadedSetup[j]);
    out.presentation.insert(out.presentation.begin() + static_cast<std::ptrdiff_t>(at),
                            j < loadedPresentation.size() ? loadedPresentation[j] : std::string());
    out.versions.insert(out.versions.begin() + static_cast<std::ptrdiff_t>(at),
                        j < loadedVersions.size() ? loadedVersions[j] : capture::DecoderVersions{});
    for (std::size_t& k : out.currentAt) {
      if (k >= at) ++k;
    }
    out.skippedAt.push_back(at);
  }
  if (std::ranges::all_of(out.presentation, [](const std::string& p) { return p.empty(); })) out.presentation.clear();
  if (std::ranges::all_of(out.versions, [](const capture::DecoderVersions& v) { return v == capture::DecoderVersions{}; })) {
    out.versions.clear();
  }
  return out;
}

InPlaceResult saveInPlace(const gui_capture::KnownFile& file, const gui_capture::CaptureOutcome& kept,
                          const SaveView& view, const std::optional<DecoderUpdate>& decoders,
                          whole_file::Existing existingEdits) {
  using End = InPlaceResult::End;
  using Reason = hdf5::NotUpdated::Reason;
  const std::filesystem::path path = display_text::pathOf(file.path);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return {End::FileGone};
  try {
    const capture::ViewState state = viewStateOf(view);
    hdf5::SessionUpdate update{&state, std::nullopt};
    if (decoders) update.decoders = hdf5::SessionUpdate::Decoders{decoders->setup, decoders->presentation, decoders->versions};
    hdf5::KnownDevice known{{kept.captureId, kept.extent.count}, file.edits};
    if (existingEdits == whole_file::Existing::Replace) known.edits.reset();
    const auto updated = hdf5::updateSession(path, file.deviceIndex, update, known);
    if (updated) {
      const auto decodersThisWindowKnows = decoders ? updated->decoders : file.edits.decoders;
      return {End::Saved, {}, {updated->view, decodersThisWindowKnows}};
    }
    const Reason reason = updated.error().reason;
    return {reason == Reason::HoldsOther         ? End::HoldsOther
            : reason == Reason::ChangedMeanwhile ? End::ChangedMeanwhile
                                                 : End::Failed,
            updated.error().why};
  } catch (const std::bad_alloc&) {
    return {End::Failed, "out of memory"};
  } catch (const std::exception& e) {
    return {End::Failed, e.what()};
  }
}

std::expected<capture::EditsInFile, whole_file::NotWritten> writeSessionFile(const std::filesystem::path& path,
                                                                             const gui_capture::CaptureOutcome& kept,
                                                                             const capture::CaptureMetadata& metadata,
                                                                             whole_file::Existing existing) {
  if (!kept.kept() || !kept.buffer) {
    return std::unexpected(std::string("there is no capture to save"));
  }
  hdf5::Hdf5WriterOptions options;
  options.existing = existing;
  constexpr std::int64_t alignmentOffsetPs = 0;
  const hdf5::SessionDeviceCapture one{*kept.buffer, metadata, alignmentOffsetPs};
  try {
    return hdf5::Hdf5CaptureWriter(path, options)
      .writeSession({&one, 1}, hdf5::SessionInfo{})
      .transform([](const auto& editsOfDevices) { return editsOfDevices.front(); });
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::string("out of memory while saving capture"));
  } catch (const std::exception& e) {
    return std::unexpected(std::format("capture could not be saved: {}", e.what()));
  }
}

namespace {

class NewFolder {
 public:
  explicit NewFolder(std::filesystem::path path) : path_(std::move(path)) {}
  ~NewFolder() {
    std::error_code ignored;
    if (!keeps_) std::filesystem::remove(path_, ignored);
  }
  NewFolder(const NewFolder&) = delete;
  NewFolder& operator=(const NewFolder&) = delete;

  void keep() { keeps_ = true; }

 private:
  std::filesystem::path path_;
  bool keeps_ = false;
};

}

std::expected<SavedFile, whole_file::NotWritten> writeSession(const SaveTarget& target,
                                                              const gui_capture::CaptureOutcome& kept,
                                                              const capture::CaptureMetadata& metadata) {
  SavedFile saved{target.path};
  std::optional<NewFolder> newFolder;
  if (!target.newFolder.empty()) {
    const auto folder = save_name::makeNewFolder(target.path.parent_path() / display_text::pathOf(target.newFolder));
    if (!folder) return std::unexpected(folder.error());
    newFolder.emplace(*folder);
    saved.path = *folder / target.path.filename();
  }
  if (target.numberedAfter) {
    const auto next = save_name::nextNumberedFile(saved.path, *target.numberedAfter);
    if (!next) return std::unexpected(next.error());
    saved = {next->path, next->number};
  }
  const auto written = writeSessionFile(saved.path, kept, metadata, target.existing);
  if (!written) return std::unexpected(written.error());
  if (newFolder) newFolder->keep();
  saved.edits = *written;
  return saved;
}

SaveTarget nextOfRow(const SaveTarget& last, const SavedFile& saved) {
  SaveTarget next = last;
  next.path = saved.path.parent_path() / last.path.filename();
  next.numberedAfter = saved.number;
  next.newFolder.clear();
  return next;
}

std::filesystem::path dialogFolderAfter(const SavedFile& saved, const std::filesystem::path& chosenBefore) {
  const bool numbered = saved.number != 0;
  return numbered ? chosenBefore : saved.path.parent_path();
}

CivilTime localCivilTime(std::chrono::system_clock::time_point when) {
  const std::time_t t = std::chrono::system_clock::to_time_t(when);
  std::tm local{};
#ifdef _WIN32
  if (localtime_s(&local, &t) != 0) return {};
#else
  if (localtime_r(&t, &local) == nullptr) return {};
#endif
  return CivilTime{local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec};
}

namespace {

std::string fileStemOf(std::string_view sessionName) {
  std::string name = save_name::fileSafeName(sessionName);
  while (!name.empty() && (name.back() == '.' || name.back() == ' ')) {
    name.pop_back();
  }
  return name.empty() ? "capture" : name;
}

}

std::string suggestedFileName(std::string_view sessionName, const CivilTime& when) {
  return std::format("{} {:04}-{:02}-{:02} {:02}-{:02}.h5", fileStemOf(sessionName), when.year, when.month, when.day,
                     when.hour, when.minute);
}

std::string suggestedRunFileName(std::string_view sessionName) { return std::format("{}.h5", fileStemOf(sessionName)); }

std::string folderOfRun(std::string_view chosenName, const CivilTime& when) {
  return std::format("{}_{:04}-{:02}-{:02}_{:02}-{:02}-{:02}", save_name::nameWithoutExtension(chosenName), when.year,
                     when.month, when.day, when.hour, when.minute, when.second);
}

}
