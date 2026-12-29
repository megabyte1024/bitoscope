/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include <edits_in_file.h>

namespace bitoscope::gui_capture {

struct KnownFile {
  std::string path;
  uint32_t deviceIndex = 0;
  capture::EditsInFile edits{};
  bool operator==(const KnownFile&) const = default;
};

class CaptureSaving {
 public:
  class Save;

  bool unsaved() const { return !file_ || viewUnsaved() || decodersUnsaved(); }
  bool viewUnsaved() const { return edits_.view != stored_.view; }
  bool decodersUnsaved() const { return edits_.decoders != stored_.decoders; }
  const std::optional<KnownFile>& file() const { return file_; }
  bool underWay() const { return underWay_; }
  const std::string& fileBeingWritten() const { return beingWritten_; }
  const std::optional<std::string>& lastError() const { return lastError_; }

  void viewEdited() { ++edits_.view; }
  void viewMayNotBeInFile() { ++edits_.view; }
  void decodersEdited() { ++edits_.decoders; }
  void loadedFrom(KnownFile file);
  void fileGone() { file_.reset(); }
  void fileHoldsNow(const capture::EditsInFile& edits);

 private:
  struct Edits {
    uint64_t view = 0;
    uint64_t decoders = 0;
  };

  std::optional<KnownFile> file_;
  Edits edits_;
  Edits stored_;
  bool underWay_ = false;
  std::string beingWritten_;
  std::optional<std::string> lastError_;
};

class CaptureSaving::Save {
 public:
  static std::optional<Save> of(std::shared_ptr<CaptureSaving> capture);
  Save(Save&& other) noexcept = default;
  Save& operator=(Save&& other) noexcept;
  ~Save() { end(); }

  void writesTo(std::string fileName);
  void saved(KnownFile file);
  void savedInPlace(const capture::EditsInFile& edits);
  void failed(std::string why);

 private:
  explicit Save(std::shared_ptr<CaptureSaving> capture) : capture_(std::move(capture)) {}
  void end();

  std::shared_ptr<CaptureSaving> capture_;
  Edits written_;
};

}
