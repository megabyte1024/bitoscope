/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "capture_writer.h"
#include "edits_in_file.h"
#include "hdf5_file.h"
#include "whole_file.h"

namespace bitoscope::hdf5 {

struct Hdf5WriterOptions {
  uint32_t gzip_level = 6;
  uint64_t chunk_bytes = 128 * 1024;
  uint32_t deflate_workers = 0;
  whole_file::Existing existing = whole_file::Existing::Keep;
  std::function<std::expected<void, std::string>(uint32_t channel)> after_channel;
  std::function<std::expected<void, std::string>(uint64_t chunk)> before_deflate;
};

struct SessionDeviceCapture {
  const bitoscope::capture::RawCaptureBuffer& buffer;
  const bitoscope::capture::CaptureMetadata& metadata;
  int64_t alignment_offset_ps = 0;
};

struct SessionInfo {
  bool alignment_locked = false;
};

class Hdf5CaptureWriter final : public bitoscope::capture::CaptureWriter {
 public:
  explicit Hdf5CaptureWriter(std::filesystem::path path, Hdf5WriterOptions options = {})
      : path_(std::move(path)), options_(std::move(options)) {}

  std::expected<void, std::string> write(const bitoscope::capture::RawCaptureBuffer& buffer,
                                         const bitoscope::capture::CaptureMetadata& metadata) override;

  using EditsOfDevices = std::vector<bitoscope::capture::EditsInFile>;
  std::expected<EditsOfDevices, whole_file::NotWritten> writeSession(std::span<const SessionDeviceCapture> devices,
                                                                     const SessionInfo& session);

  const std::filesystem::path& path() const { return path_; }

 private:
  std::expected<NewFile, whole_file::NotWritten> writeBeside(std::span<const SessionDeviceCapture> devices,
                                                             const SessionInfo& session, EditsOfDevices& edits) const;

  std::filesystem::path path_;
  Hdf5WriterOptions options_;
};

struct CaptureInFile {
  uint64_t capture_id = 0;
  uint64_t stored_samples = 0;
  bool operator==(const CaptureInFile&) const = default;
};

struct KnownDevice {
  CaptureInFile capture;
  std::optional<bitoscope::capture::EditsInFile> edits;
};

struct SessionUpdate {
  struct Decoders {
    std::span<const std::pair<std::string, std::string>> setup;
    std::span<const std::string> presentation;
    std::span<const bitoscope::capture::DecoderVersions> versions;
  };
  const bitoscope::capture::ViewState* view = nullptr;
  std::optional<Decoders> decoders;
};

struct NotUpdated {
  enum class Reason { Failed, HoldsOther, ChangedMeanwhile };
  std::string why;
  Reason reason = Reason::Failed;
};

std::expected<bitoscope::capture::EditsInFile, NotUpdated> updateSession(
    const std::filesystem::path& path, uint32_t device_index, const SessionUpdate& update,
    const std::optional<KnownDevice>& known = std::nullopt);

}
