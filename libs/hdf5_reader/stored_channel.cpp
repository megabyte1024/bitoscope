/*
 * SPDX-License-Identifier: MIT
 */

#include "stored_channel.h"

#include <algorithm>
#include <format>
#include <new>
#include <tuple>
#include <utility>
#include <vector>

#include <zlib.h>

#include "capture_plan.h"
#include "chunk_inflate.h"

namespace bitoscope::hdf5 {

namespace {

constexpr uint64_t kSamplesPerByte = 8;

struct Piece {
  uint64_t first_byte = 0;
  uint64_t address = 0;
  uint64_t bytes = 0;
  bool every_filter_used = true;
};

int takePiece(const hsize_t* first_byte, unsigned filters_skipped, haddr_t address, hsize_t bytes,
              void* pieces) noexcept {
  try {
    static_cast<std::vector<Piece>*>(pieces)->push_back({first_byte[0], address, bytes, filters_skipped == 0});
  } catch (const std::bad_alloc&) {
    return H5_ITER_ERROR;
  }
  return H5_ITER_CONT;
}

bool everyPieceIsFiltered(hid_t plist) {
  unsigned options = 0;
  return H5Pget_chunk_opts(plist, &options) >= 0 && options == 0;
}

bool isDeflate(hid_t plist) {
  unsigned flags = 0;
  size_t parameters = 0;
  return H5Pget_nfilters(plist) == 1 &&
         H5Pget_filter2(plist, 0, &flags, &parameters, nullptr, 0, nullptr, nullptr) == H5Z_FILTER_DEFLATE;
}

std::string damagedFrom(uint32_t channel, uint64_t first_byte) {
  return std::format("HDF5: file is damaged: place of samples of channel {} from sample {} on is missing or wrong", channel,
                     capture::plan_detail::withThousands(first_byte * kSamplesPerByte));
}

}

std::expected<void, std::string> checkNoPlaceIsUsedTwice(std::span<const StoredChannel* const> channels) {
  struct UsedPlace {
    uint64_t address = 0;
    uint64_t bytes = 0;
    uint32_t channel = 0;
    uint64_t first_byte = 0;
  };
  std::vector<UsedPlace> places;
  for (const StoredChannel* channel : channels) {
    for (size_t k = 0; k < channel->places_.size(); ++k) {
      const StoredChannel::Place& place = channel->places_[k];
      places.push_back({place.address, place.bytes, channel->index_, k * channel->piece_bytes_});
    }
  }
  std::ranges::sort(places, {}, &UsedPlace::address);
  for (size_t i = 1; i < places.size(); ++i) {
    const UsedPlace& one = places[i - 1];
    const UsedPlace& next = places[i];
    if (next.address - one.address >= one.bytes) continue;
    const UsedPlace& first = std::tie(one.channel, one.first_byte) < std::tie(next.channel, next.first_byte) ? one : next;
    return std::unexpected(damagedFrom(first.channel, first.first_byte));
  }
  return {};
}

size_t StoredChannel::mostDeflatedBytes(uint64_t window_bytes) { return compressBound(static_cast<uLong>(window_bytes)); }

std::expected<StoredChannel, std::string> StoredChannel::open(hid_t dataset, std::string path, uint32_t index,
                                                              const Sizes& sizes) {
  StoredChannel channel(std::move(path), index);
  const Handle plist(H5Dget_create_plist(dataset), H5Pclose);
  const Handle type(H5Dget_type(dataset), H5Tclose);
  if (!plist.ok() || !type.ok()) return std::unexpected(channel.cannotRead(0));
  if (H5Tequal(type.id(), H5T_STD_U8LE) <= 0) {
    return std::unexpected(std::format("HDF5: channel {} does not hold bytes of packed samples", index));
  }
  if (H5Pget_layout(plist.id()) == H5D_CHUNKED) {
    if (auto checked = channel.checkPieces(dataset, plist.id(), sizes); !checked) {
      return std::unexpected(std::move(checked.error()));
    }
  } else if (H5Pget_external_count(plist.id()) != 0 || H5Dget_storage_size(dataset) < sizes.channel_bytes) {
    return std::unexpected(damagedFrom(index, 0));
  }
  return channel;
}

std::expected<void, std::string> StoredChannel::checkPieces(hid_t dataset, hid_t plist, const Sizes& sizes) {
  hsize_t piece_bytes = 0;
  if (H5Pget_chunk(plist, 1, &piece_bytes) != 1) return std::unexpected(cannotRead(0));
  std::vector<Piece> pieces;
  if (H5Dchunk_iter(dataset, H5P_DEFAULT, takePiece, &pieces) < 0) {
    return std::unexpected(std::format("HDF5: cannot read where samples of channel {} are in file", index_));
  }

  const int filters = H5Pget_nfilters(plist);
  const bool deflated = isDeflate(plist);
  read_by_place_ = (filters == 0 || deflated) && everyPieceIsFiltered(plist);
  bool every_filter_used = true;
  const uint64_t needed = sizes.channel_bytes / piece_bytes + (sizes.channel_bytes % piece_bytes != 0 ? 1 : 0);
  for (uint64_t k = 0; k < needed; ++k) {
    const uint64_t first_byte = k * piece_bytes;
    if (k == pieces.size()) return std::unexpected(damagedFrom(index_, first_byte));
    const Piece& piece = pieces[k];
    const bool plain = filters == 0 || (deflated && !piece.every_filter_used);
    const bool size_possible = plain      ? piece.bytes == piece_bytes
                               : deflated ? piece.bytes != 0 && piece.bytes <= mostDeflatedBytes(piece_bytes)
                                          : piece.bytes != 0;
    const bool in_file = piece.address <= sizes.file_bytes && piece.bytes <= sizes.file_bytes - piece.address;
    if (piece.first_byte != first_byte || !size_possible || !in_file) {
      return std::unexpected(damagedFrom(index_, first_byte));
    }
    hsize_t found = 0;
    if (!read_by_place_ &&
        (H5Dget_chunk_storage_size(dataset, &piece.first_byte, &found) < 0 || found != piece.bytes)) {
      return std::unexpected(damagedFrom(index_, first_byte));
    }
    every_filter_used = every_filter_used && piece.every_filter_used;
    places_.push_back({piece.address, piece.bytes, !plain});
  }
  piece_bytes_ = piece_bytes;
  in_deflated_windows_ = read_by_place_ && deflated && every_filter_used && piece_bytes == sizes.window_bytes;
  return {};
}

std::expected<size_t, std::string> StoredChannel::readDeflatedWindow(const ReadFile& file, uint64_t first_byte,
                                                                     std::span<uint8_t> room) const {
  const Place& place = places_[static_cast<size_t>(first_byte / piece_bytes_)];
  const size_t bytes = static_cast<size_t>(place.bytes);
  if (!file.readAt(place.address, room.first(bytes))) return std::unexpected(cannotRead(first_byte));
  return bytes;
}

std::expected<void, std::string> StoredChannel::read(const ReadFile& file, uint64_t first_byte,
                                                     std::span<uint8_t> out) const {
  if (!read_by_place_) return readThroughHdf5(file, first_byte, out);
  for (uint64_t at = first_byte; !out.empty();) {
    const uint64_t from = at % piece_bytes_;
    const size_t count = static_cast<size_t>((std::min)(uint64_t{out.size()}, piece_bytes_ - from));
    if (!readPart(file, at / piece_bytes_, from, out.first(count))) return std::unexpected(cannotRead(first_byte));
    out = out.subspan(count);
    at += count;
  }
  return {};
}

bool StoredChannel::readPart(const ReadFile& file, uint64_t piece, uint64_t from, std::span<uint8_t> out) const {
  const Place& place = places_[static_cast<size_t>(piece)];
  if (!place.deflated) return file.readAt(place.address + from, out).has_value();
  if (inflated_.piece != piece) {
    const size_t stored_bytes = static_cast<size_t>(place.bytes);
    const size_t piece_bytes = static_cast<size_t>(piece_bytes_);
    const auto stored = std::make_unique_for_overwrite<uint8_t[]>(stored_bytes);
    if (!inflated_.bytes) inflated_.bytes = std::make_unique_for_overwrite<uint8_t[]>(piece_bytes);
    inflated_.piece.reset();
    if (!file.readAt(place.address, {stored.get(), stored_bytes})) return false;
    constexpr bool deflated = true;
    if (!inflateChunk({stored.get(), stored_bytes}, deflated, {inflated_.bytes.get(), piece_bytes})) return false;
    inflated_.piece = piece;
  }
  std::copy_n(inflated_.bytes.get() + from, out.size(), out.begin());
  return true;
}

std::expected<void, std::string> StoredChannel::readThroughHdf5(const ReadFile& file, uint64_t first_byte,
                                                                std::span<uint8_t> out) const {
  return file.withHdf5([&](FileId id) -> std::expected<void, std::string> {
    if (opened_.file != id) opened_ = {id, Handle(H5Dopen2(id, path_.c_str(), H5P_DEFAULT), H5Dclose)};
    const hid_t dataset = opened_.dataset.id();
    const hsize_t start = first_byte;
    const hsize_t count = out.size();
    const Handle file_space(H5Dget_space(dataset), H5Sclose);
    const Handle mem_space(H5Screate_simple(1, &count, nullptr), H5Sclose);
    if (!file_space.ok() || !mem_space.ok() ||
        H5Sselect_hyperslab(file_space.id(), H5S_SELECT_SET, &start, nullptr, &count, nullptr) < 0 ||
        H5Dread(dataset, H5T_NATIVE_UINT8, mem_space.id(), file_space.id(), H5P_DEFAULT, out.data()) < 0) {
      return std::unexpected(cannotRead(first_byte));
    }
    return {};
  });
}

std::string StoredChannel::cannotRead(uint64_t first_byte) const {
  return std::format("HDF5: cannot read channel {} at byte {}", index_, first_byte);
}

}
