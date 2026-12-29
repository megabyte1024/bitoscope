/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <hdf5.h>

#include "hdf5_file.h"
#include "hdf5_handle.h"

namespace bitoscope::hdf5 {

class StoredChannel {
 public:
  struct Sizes {
    uint64_t channel_bytes = 0;
    uint64_t window_bytes = 0;
    uint64_t file_bytes = 0;
  };
  static std::expected<StoredChannel, std::string> open(hid_t dataset, std::string path, uint32_t index,
                                                        const Sizes& sizes);

  static size_t mostDeflatedBytes(uint64_t window_bytes);

  uint32_t index() const { return index_; }
  bool inDeflatedWindows() const { return in_deflated_windows_; }

  std::expected<size_t, std::string> readDeflatedWindow(const ReadFile& file, uint64_t first_byte,
                                                        std::span<uint8_t> room) const;
  std::expected<void, std::string> read(const ReadFile& file, uint64_t first_byte, std::span<uint8_t> out) const;

  std::string cannotRead(uint64_t first_byte) const;

 private:
  friend std::expected<void, std::string> checkNoPlaceIsUsedTwice(std::span<const StoredChannel* const> channels);

  struct Place {
    uint64_t address = 0;
    uint64_t bytes = 0;
    bool deflated = false;
  };

  struct Inflated {
    std::optional<uint64_t> piece;
    std::unique_ptr<uint8_t[]> bytes;
  };

  struct Opened {
    FileId file = H5I_INVALID_HID;
    Handle dataset;
  };

  StoredChannel(std::string path, uint32_t index) : path_(std::move(path)), index_(index) {}

  std::expected<void, std::string> checkPieces(hid_t dataset, hid_t plist, const Sizes& sizes);
  bool readPart(const ReadFile& file, uint64_t piece, uint64_t from, std::span<uint8_t> out) const;
  std::expected<void, std::string> readThroughHdf5(const ReadFile& file, uint64_t first_byte,
                                                   std::span<uint8_t> out) const;

  std::string path_;
  uint32_t index_ = 0;
  mutable Opened opened_;
  mutable Inflated inflated_;
  bool read_by_place_ = false;
  bool in_deflated_windows_ = false;
  uint64_t piece_bytes_ = 0;
  std::vector<Place> places_;
};

std::expected<void, std::string> checkNoPlaceIsUsedTwice(std::span<const StoredChannel* const> channels);

}
