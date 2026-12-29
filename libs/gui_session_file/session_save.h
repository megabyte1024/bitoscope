/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <capture_outcome.h>
#include <capture_writer.h>
#include <color_choice.h>
#include <cursors.h>
#include <edits_in_file.h>
#include <lane_order.h>
#include <marker_list.h>
#include <whole_file.h>

namespace bitoscope::gui_session_file {

struct SaveView {
  std::vector<std::uint32_t> deviceChannels;
  std::vector<std::string> channelNames;
  std::vector<waveform_view::ColorChoice> channelColors;
  std::vector<std::string> channelUserNames;
  waveform_view::MarkerList markers;
  std::optional<waveform_view::CursorPair> cursors;
  bool showCursors = false;
  std::optional<waveform_view::LaneOrder> laneOrder;
  std::vector<std::string> decoderIds;
  std::vector<capture::SavedProperty> deviceProperties;
  std::vector<std::pair<std::string, std::string>> decoderSetup;
  std::vector<std::string> decoderPresentation;
  std::vector<capture::DecoderVersions> decoderVersions;
};

struct DecoderSetupForSave {
  std::vector<std::pair<std::string, std::string>> setup;
  std::vector<std::string> presentation;
  std::vector<capture::DecoderVersions> versions;
};
DecoderSetupForSave decoderSetupForSave(std::span<const std::pair<std::string, std::string>> loadedSetup,
                                        std::span<const std::size_t> skipped,
                                        std::span<const std::pair<std::string, std::string>> currentSetup,
                                        std::span<const std::string> loadedPresentation = {},
                                        std::span<const std::string> currentPresentation = {},
                                        std::span<const std::optional<std::size_t>> unchanged = {},
                                        std::span<const capture::DecoderVersions> loadedVersions = {},
                                        std::span<const capture::DecoderVersions> currentVersions = {});

struct DecoderToSave {
  std::string name;
  std::string specText;
  std::optional<std::size_t> unchangedEntry;
  std::string presentation{};
  capture::DecoderVersions versions{};
};

struct DecoderUpdate {
  std::vector<std::pair<std::string, std::string>> setup;
  std::vector<std::string> presentation;
  std::vector<std::size_t> currentAt;
  std::vector<std::size_t> skippedAt;
  std::vector<capture::DecoderVersions> versions{};
};

DecoderUpdate decoderSetupForUpdate(std::span<const std::pair<std::string, std::string>> loadedSetup,
                                    std::span<const std::size_t> skipped, std::span<const DecoderToSave> current,
                                    std::span<const std::string> loadedPresentation = {},
                                    std::span<const capture::DecoderVersions> loadedVersions = {});

struct InPlaceResult {
  enum class End { Saved, FileGone, HoldsOther, ChangedMeanwhile, Failed };
  End end = End::Saved;
  std::string why{};
  capture::EditsInFile edits{};
};

InPlaceResult saveInPlace(const gui_capture::KnownFile& file, const gui_capture::CaptureOutcome& kept,
                          const SaveView& view, const std::optional<DecoderUpdate>& decoders,
                          whole_file::Existing existingEdits = whole_file::Existing::Keep);

capture::ViewState viewStateOf(const SaveView& view);

std::expected<capture::CaptureMetadata, std::string> captureMetadataFor(const gui_capture::CaptureOutcome& kept,
                                                                        const SaveView& view);

std::expected<capture::EditsInFile, whole_file::NotWritten> writeSessionFile(
  const std::filesystem::path& path, const gui_capture::CaptureOutcome& kept, const capture::CaptureMetadata& metadata,
  whole_file::Existing existing = whole_file::Existing::Keep);

struct SaveTarget {
  std::filesystem::path path;
  std::optional<std::uint64_t> numberedAfter{};
  whole_file::Existing existing = whole_file::Existing::Keep;
  std::string newFolder{};
};

struct SavedFile {
  std::filesystem::path path;
  std::uint64_t number = 0;
  capture::EditsInFile edits{};
};

std::expected<SavedFile, whole_file::NotWritten> writeSession(const SaveTarget& target,
                                                              const gui_capture::CaptureOutcome& kept,
                                                              const capture::CaptureMetadata& metadata);

SaveTarget nextOfRow(const SaveTarget& last, const SavedFile& saved);

std::filesystem::path dialogFolderAfter(const SavedFile& saved, const std::filesystem::path& chosenBefore);

struct CivilTime {
  int year = 1970;
  int month = 1;
  int day = 1;
  int hour = 0;
  int minute = 0;
  int second = 0;
  bool operator==(const CivilTime&) const = default;
};

CivilTime localCivilTime(std::chrono::system_clock::time_point when);

std::string suggestedFileName(std::string_view sessionName, const CivilTime& when);

std::string suggestedRunFileName(std::string_view sessionName);

std::string folderOfRun(std::string_view chosenName, const CivilTime& when);

}
