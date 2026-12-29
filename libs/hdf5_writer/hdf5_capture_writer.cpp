/*
 * SPDX-License-Identifier: MIT
 */

#include "hdf5_capture_writer.h"
#include "hdf5_attribute.h"
#include "hdf5_file.h"
#include "hdf5_handle.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <new>
#include <system_error>
#include <thread>
#include <variant>
#include <vector>

#include <hdf5.h>

#include "chunk_deflater.h"
#include "device_edits.h"
#include "path_text.h"
#include "read_samples.h"

namespace bitoscope::hdf5 {

using display_text::pathText;

namespace {

using bitoscope::capture::CaptureMetadata;
using bitoscope::capture::EditsInFile;
using bitoscope::capture::RawCaptureBuffer;
using bitoscope::capture::readSamples;

const char* shortReasonText(bitoscope::capture::ShortReason reason) {
  switch (reason) {
    case bitoscope::capture::ShortReason::StoppedByUser:
      return "stopped by user";
    case bitoscope::capture::ShortReason::StoppedWithSession:
      return "stopped with session";
    case bitoscope::capture::ShortReason::Memory:
      break;
  }
  return "memory";
}

std::optional<bitoscope::capture::ShortReason> sessionShortReason(
    std::span<const bitoscope::hdf5::SessionDeviceCapture> devices) {
  std::optional<bitoscope::capture::ShortReason> reason;
  for (const auto& device : devices) {
    const auto& shortfall = device.metadata.shortfall;
    if (!shortfall) continue;
    if (shortfall->reason == bitoscope::capture::ShortReason::Memory) return shortfall->reason;
    if (!reason || shortfall->reason == bitoscope::capture::ShortReason::StoppedByUser) reason = shortfall->reason;
  }
  return reason;
}

constexpr uint32_t kFormatVersion = 4;
constexpr const char* kBitOrder = "lsb-first";
constexpr uint32_t kMaxGzipLevel = 9;
constexpr uint32_t kMaxAutoDeflateWorkers = 8;

uint32_t deflateWorkerCount(const Hdf5WriterOptions& options) {
  if (options.deflate_workers != 0) return options.deflate_workers;
  return (std::clamp)(std::thread::hardware_concurrency(), 1u, kMaxAutoDeflateWorkers);
}

std::unexpected<std::string> fail(std::string_view what) {
  return std::unexpected(std::format("HDF5: {}", what));
}

template <typename T>
std::expected<void, std::string> writeScalarAttr(hid_t obj, const char* name, hid_t file_type,
                                                 hid_t mem_type, const T& value) {
  Handle space(H5Screate(H5S_SCALAR), H5Sclose);
  if (!space.ok()) return fail("cannot create scalar dataspace");
  Handle attr(H5Acreate2(obj, name, file_type, space.id(), H5P_DEFAULT, H5P_DEFAULT), H5Aclose);
  if (!attr.ok()) return fail(std::format("cannot create attribute {}", name));
  if (H5Awrite(attr.id(), mem_type, &value) < 0) {
    return fail(std::format("cannot write attribute {}", name));
  }
  return {};
}

std::expected<void, std::string> writeStringAttr(hid_t obj, const char* name,
                                                 const std::string& text) {
  Handle type(H5Tcopy(H5T_C_S1), H5Tclose);
  if (!type.ok()) return fail("cannot create string type");
  const size_t size = text.empty() ? 1 : text.size();
  if (H5Tset_size(type.id(), size) < 0 || H5Tset_strpad(type.id(), H5T_STR_NULLPAD) < 0) {
    return fail("cannot size string type");
  }
  if (H5Tset_cset(type.id(), H5T_CSET_UTF8) < 0) return fail("cannot set string charset");
  Handle space(H5Screate(H5S_SCALAR), H5Sclose);
  if (!space.ok()) return fail("cannot create scalar dataspace");
  Handle attr(H5Acreate2(obj, name, type.id(), space.id(), H5P_DEFAULT, H5P_DEFAULT), H5Aclose);
  if (!attr.ok()) return fail(std::format("cannot create attribute {}", name));
  std::string padded = text;
  padded.resize(size, '\0');
  if (H5Awrite(attr.id(), type.id(), padded.data()) < 0) {
    return fail(std::format("cannot write attribute {}", name));
  }
  return {};
}

std::expected<Handle, std::string> createDataset(hid_t channels_group, const bitoscope::capture::SavedChannel& saved,
                                                 hsize_t dims, hsize_t chunk, uint32_t gzip_level) {
  Handle space(H5Screate_simple(1, &dims, nullptr), H5Sclose);
  if (!space.ok()) return fail("cannot create channel dataspace");
  Handle plist(H5Pcreate(H5P_DATASET_CREATE), H5Pclose);
  if (!plist.ok()) return fail("cannot create dataset property list");
  if (H5Pset_chunk(plist.id(), 1, &chunk) < 0) return fail("cannot set chunk size");
  if (gzip_level > 0 && H5Pset_deflate(plist.id(), gzip_level) < 0) {
    return fail("cannot enable gzip filter");
  }

  const std::string name = std::to_string(saved.index);
  Handle dataset(H5Dcreate2(channels_group, name.c_str(), H5T_STD_U8LE, space.id(), H5P_DEFAULT,
                            plist.id(), H5P_DEFAULT),
                 H5Dclose);
  if (!dataset.ok()) return fail(std::format("cannot create dataset for channel {}", name));

  if (auto r = writeScalarAttr(dataset.id(), "index", H5T_STD_U32LE, H5T_NATIVE_UINT32,
                               saved.index);
      !r) {
    return std::unexpected(r.error());
  }
  if (auto r = writeStringAttr(dataset.id(), "name", saved.name); !r) return std::unexpected(r.error());
  return dataset;
}

std::expected<void, std::string> writePiece(hid_t dataset, const std::string& channel, hsize_t start,
                                            std::span<const uint8_t> bytes) {
  const hsize_t count = bytes.size();
  const Handle file_space(H5Dget_space(dataset), H5Sclose);
  if (!file_space.ok() ||
      H5Sselect_hyperslab(file_space.id(), H5S_SELECT_SET, &start, nullptr, &count, nullptr) < 0) {
    return fail("cannot select region to write");
  }
  const Handle mem_space(H5Screate_simple(1, &count, nullptr), H5Sclose);
  if (!mem_space.ok()) return fail("cannot create memory dataspace");
  if (H5Dwrite(dataset, H5T_NATIVE_UINT8, mem_space.id(), file_space.id(), H5P_DEFAULT, bytes.data()) < 0) {
    return fail(std::format("cannot write channel {} at byte {}", channel, start));
  }
  return {};
}

std::expected<void, std::string> writeChannel(hid_t channels_group, const RawCaptureBuffer& buffer,
                                              uint32_t buffer_channel,
                                              const bitoscope::capture::SavedChannel& saved,
                                              uint64_t extent_first_sample,
                                              uint64_t total_samples, uint64_t total_bytes,
                                              const Hdf5WriterOptions& options, const NewFile& file) {
  const hsize_t chunk = static_cast<hsize_t>((std::min)(options.chunk_bytes, total_bytes));
  const std::string name = std::to_string(saved.index);
  const auto dataset = file.withHdf5(
      [&](FileId) { return createDataset(channels_group, saved, total_bytes, chunk, options.gzip_level); });
  if (!dataset) return std::unexpected(dataset.error());

  std::unique_ptr<ChunkDeflater> deflater;
  std::vector<uint8_t> piece;
  if (options.gzip_level > 0) {
    auto created = ChunkDeflater::create(deflateWorkerCount(options), options.gzip_level, static_cast<size_t>(chunk),
                                         options.before_deflate);
    if (!created) return std::unexpected(created.error());
    deflater = std::move(*created);
  } else {
    piece.resize(static_cast<size_t>(chunk));
  }
  const ChunkDeflater::Sink writeDeflated = [&](uint64_t index, std::span<const uint8_t> deflated) -> std::expected<void, std::string> {
    const hsize_t offset = static_cast<hsize_t>(index * chunk);
    return file.withHdf5([&](FileId) -> std::expected<void, std::string> {
      if (H5Dwrite_chunk(dataset->id(), H5P_DEFAULT, 0, &offset, deflated.size(), deflated.data()) < 0) {
        return fail(std::format("cannot write channel {} at byte {}", name, offset));
      }
      return {};
    });
  };

  for (uint64_t first = 0; first < total_bytes; first += chunk) {
    const uint64_t n = (std::min)(uint64_t{chunk}, total_bytes - first);
    const uint64_t sample_offset = extent_first_sample + 8 * first;
    const uint64_t samples_in_chunk = (std::min)(8 * n, total_samples - 8 * first);
    std::span<uint8_t> room(piece.data(), piece.size());
    if (deflater) {
      auto reserved = deflater->reserve(writeDeflated);
      if (!reserved) return std::unexpected(reserved.error());
      room = *reserved;
    }
    const std::span<uint8_t> out = room.first(static_cast<size_t>(n));
    if (auto r = readSamples(buffer, buffer_channel, sample_offset, samples_in_chunk, out); !r) {
      return std::unexpected(
          std::format("reading channel {} at sample {}: {}", buffer_channel, buffer.describeSample(sample_offset),
                      r.error()));
    }
    if (deflater) {
      deflater->submit(static_cast<size_t>(n));
      continue;
    }
    if (auto r = file.withHdf5([&](FileId) { return writePiece(dataset->id(), name, first, out); }); !r) return r;
  }
  if (deflater) {
    if (auto r = deflater->finish(writeDeflated); !r) return r;
  }
  return {};
}

std::expected<void, std::string> writeDecoderSetup(hid_t device_group,
                                                   std::span<const std::pair<std::string, std::string>> setup,
                                                   std::span<const std::string> presentation,
                                                   std::span<const bitoscope::capture::DecoderVersions> versions) {
  Handle group(H5Gcreate2(device_group, "decoder_setup", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
  if (!group.ok()) return fail("cannot create device's decoder_setup group");
  for (size_t i = 0; i < setup.size(); ++i) {
    const std::string name = std::to_string(i);
    Handle entry(H5Gcreate2(group.id(), name.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
    if (!entry.ok()) return fail(std::format("cannot create decoder_setup/{}", name));
    if (auto r = writeStringAttr(entry.id(), "key", setup[i].first); !r) return r;
    if (auto r = writeStringAttr(entry.id(), "value", setup[i].second); !r) return r;
    if (i < presentation.size() && !presentation[i].empty()) {
      if (auto r = writeStringAttr(entry.id(), "presentation", presentation[i]); !r) return r;
    }
    if (i < versions.size() && !versions[i].plugin_version.empty()) {
      if (auto r = writeStringAttr(entry.id(), "plugin_version", versions[i].plugin_version); !r) return r;
    }
    if (i < versions.size() && !versions[i].decoder_version.empty()) {
      if (auto r = writeStringAttr(entry.id(), "decoder_version", versions[i].decoder_version); !r) return r;
    }
  }
  if (!group.close()) return fail("cannot close group");
  return {};
}

std::expected<void, std::string> checkChannelNameCount(const bitoscope::capture::ViewState& view,
                                                       size_t channel_count) {
  if (!view.channel_names.empty() && view.channel_names.size() != channel_count) {
    return std::unexpected(std::format(
        "view state holds {} channel name{}, but capture has {} channel{}", view.channel_names.size(),
        view.channel_names.size() == 1 ? "" : "s", channel_count, channel_count == 1 ? "" : "s"));
  }
  return {};
}

std::expected<void, std::string> writeView(hid_t group, const bitoscope::capture::ViewState& view,
                                           size_t channel_count) {
  if (auto r = checkChannelNameCount(view, channel_count); !r) return r;
  if (!view.channel_colors.empty() && view.channel_colors.size() != channel_count) {
    return std::unexpected(std::format(
        "view state names {} channel color{}, but capture has {} channel{}",
        view.channel_colors.size(), view.channel_colors.size() == 1 ? "" : "s", channel_count,
        channel_count == 1 ? "" : "s"));
  }

  Handle view_group(H5Gcreate2(group, "view", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
  if (!view_group.ok()) return fail("cannot create device's view group");

  if (view.cursors) {
    const uint8_t shown = view.cursors->shown ? 1 : 0;
    if (auto r = writeScalarAttr(view_group.id(), "cursors_shown", H5T_STD_U8LE, H5T_NATIVE_UINT8,
                                 shown);
        !r) {
      return r;
    }
    if (auto r = writeScalarAttr(view_group.id(), "cursor_first", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, view.cursors->first);
        !r) {
      return r;
    }
    if (auto r = writeScalarAttr(view_group.id(), "cursor_second", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, view.cursors->second);
        !r) {
      return r;
    }
  }

  if (view.lane_order) {
    if (auto r = writeStringAttr(view_group.id(), "lane_order", *view.lane_order); !r) return r;
  }

  Handle markers(H5Gcreate2(view_group.id(), "markers", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
                H5Gclose);
  if (!markers.ok()) return fail("cannot create view's markers group");
  for (size_t i = 0; i < view.markers.size(); ++i) {
    const std::string name = std::to_string(i);
    Handle entry(H5Gcreate2(markers.id(), name.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
                H5Gclose);
    if (!entry.ok()) return fail(std::format("cannot create view/markers/{}", name));
    if (auto r = writeScalarAttr(entry.id(), "id", H5T_STD_U64LE, H5T_NATIVE_UINT64,
                                 view.markers[i].id);
        !r) {
      return r;
    }
    if (auto r = writeScalarAttr(entry.id(), "sample", H5T_STD_U64LE, H5T_NATIVE_UINT64,
                                 view.markers[i].sample);
        !r) {
      return r;
    }
    if (auto r = writeStringAttr(entry.id(), "name", view.markers[i].name); !r) return r;
  }
  if (!markers.close()) return fail("cannot close group");

  if (!view.channel_colors.empty()) {
    Handle colors(H5Gcreate2(view_group.id(), "channel_colors", H5P_DEFAULT, H5P_DEFAULT,
                             H5P_DEFAULT),
                  H5Gclose);
    if (!colors.ok()) return fail("cannot create view's channel_colors group");
    for (size_t i = 0; i < view.channel_colors.size(); ++i) {
      const std::string name = std::to_string(i);
      Handle entry(H5Gcreate2(colors.id(), name.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
                  H5Gclose);
      if (!entry.ok()) return fail(std::format("cannot create view/channel_colors/{}", name));
      if (auto r = writeStringAttr(entry.id(), "color", view.channel_colors[i]); !r) return r;
    }
    if (!colors.close()) return fail("cannot close group");
  }

  if (!view.channel_names.empty()) {
    Handle names(H5Gcreate2(view_group.id(), "channel_names", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
                 H5Gclose);
    if (!names.ok()) return fail("cannot create view's channel_names group");
    for (size_t i = 0; i < view.channel_names.size(); ++i) {
      const std::string name = std::to_string(i);
      Handle entry(H5Gcreate2(names.id(), name.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
                  H5Gclose);
      if (!entry.ok()) return fail(std::format("cannot create view/channel_names/{}", name));
      if (auto r = writeStringAttr(entry.id(), "name", view.channel_names[i]); !r) return r;
    }
    if (!names.close()) return fail("cannot close group");
  }

  if (!view_group.close()) return fail("cannot close group");
  return {};
}

std::expected<void, std::string> writeDeviceHead(hid_t group, const bitoscope::capture::CapturePlan& plan,
                                                 const CaptureMetadata& metadata, int64_t alignment_offset_ps) {
  const uint64_t stored_samples = metadata.extent.count;

  if (auto r = writeStringAttr(group, "device", metadata.device); !r) return r;
  if (auto r = writeScalarAttr(group, "alignment_offset_ps", H5T_STD_I64LE, H5T_NATIVE_INT64, alignment_offset_ps);
      !r) {
    return r;
  }
  if (auto r = writeScalarAttr(group, "sample_rate_milli_hz", H5T_STD_U64LE,
                               H5T_NATIVE_UINT64, plan.sampleRateMilliHz());
      !r) {
    return r;
  }
  if (auto r = writeScalarAttr(group, "sample_count", H5T_STD_U64LE, H5T_NATIVE_UINT64,
                               stored_samples);
      !r) {
    return r;
  }
  if (auto r = writeScalarAttr(group, "channel_count", H5T_STD_U32LE, H5T_NATIVE_UINT32,
                               plan.channels());
      !r) {
    return r;
  }
  if (auto r = writeScalarAttr(group, "capture_id", H5T_STD_U64LE, H5T_NATIVE_UINT64,
                               metadata.capture_id);
      !r) {
    return r;
  }
  if (metadata.origin_sample_index) {
    if (auto r = writeScalarAttr(group, "origin_sample_index", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, *metadata.origin_sample_index);
        !r) {
      return r;
    }
  }
  if (metadata.trigger_sample_index) {
    if (auto r = writeScalarAttr(group, "trigger_sample_index", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, *metadata.trigger_sample_index);
        !r) {
      return r;
    }
  }

  if (auto r = writeScalarAttr(group, "requested_sample_count", H5T_STD_U64LE,
                               H5T_NATIVE_UINT64, metadata.requested_samples);
      !r) {
    return r;
  }
  if (metadata.requested_pre_trigger_samples && metadata.requested_post_trigger_samples) {
    const uint64_t pre = *metadata.requested_pre_trigger_samples;
    if (auto r = writeScalarAttr(group, "requested_pre_trigger_sample_count", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, pre);
        !r) {
      return r;
    }
    if (auto r = writeScalarAttr(group, "requested_post_trigger_sample_count", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, *metadata.requested_post_trigger_samples);
        !r) {
      return r;
    }
    if (auto r = writeScalarAttr(group, "post_trigger_sample_count", H5T_STD_U64LE,
                                 H5T_NATIVE_UINT64, stored_samples - pre);
        !r) {
      return r;
    }
  }
  if (metadata.shortfall) {
    if (auto r = writeStringAttr(group, "short_reason", shortReasonText(metadata.shortfall->reason)); !r) {
      return r;
    }
    if (const auto full = metadata.shortfall->memory_full_device) {
      if (auto r = writeScalarAttr(group, "memory_full_device", H5T_STD_U32LE, H5T_NATIVE_UINT32, *full); !r) return r;
    }
  }

  if (metadata.trigger_text) {
    if (auto r = writeStringAttr(group, "trigger_json", *metadata.trigger_text); !r) return r;
  }
  return {};
}

std::expected<void, std::string> writeDeviceTail(hid_t group, const CaptureMetadata& metadata) {
  if (auto r = writeDecoderSetup(group, metadata.decoder_setup, metadata.decoder_presentation,
                                 metadata.decoder_versions);
      !r) {
    return r;
  }

  Handle props(H5Gcreate2(group, "device_properties", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
               H5Gclose);
  if (!props.ok()) return fail("cannot create device's device_properties group");
  for (size_t i = 0; i < metadata.device_properties.size(); ++i) {
    const std::string name = std::to_string(i);
    Handle entry(H5Gcreate2(props.id(), name.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT),
                 H5Gclose);
    if (!entry.ok()) return fail(std::format("cannot create device_properties/{}", name));
    const bitoscope::capture::SavedProperty& p = metadata.device_properties[i];
    if (auto r = writeStringAttr(entry.id(), "facet", p.facet); !r) return r;
    if (auto r = writeStringAttr(entry.id(), "id", p.id); !r) return r;
    if (auto r = writeStringAttr(entry.id(), "name", p.name); !r) return r;
    if (auto r = writeStringAttr(entry.id(), "formatted", p.formatted); !r) return r;
    if (const auto* integer = std::get_if<bitoscope::capture::SavedIntegerValue>(&p.value)) {
      if (auto r = writeStringAttr(entry.id(), "kind", "integer"); !r) return r;
      if (auto r = writeScalarAttr(entry.id(), "value", H5T_STD_I64LE, H5T_NATIVE_INT64,
                                   integer->value);
          !r) {
        return r;
      }
      if (auto r = writeScalarAttr(entry.id(), "digits", H5T_STD_U32LE, H5T_NATIVE_UINT32,
                                   integer->digits);
          !r) {
        return r;
      }
      if (!integer->unit.empty()) {
        if (auto r = writeStringAttr(entry.id(), "unit", integer->unit); !r) return r;
      }
    } else if (const auto* boolean = std::get_if<bool>(&p.value)) {
      if (auto r = writeStringAttr(entry.id(), "kind", "boolean"); !r) return r;
      const uint8_t v = *boolean ? 1 : 0;
      if (auto r = writeScalarAttr(entry.id(), "value", H5T_STD_U8LE, H5T_NATIVE_UINT8, v); !r) {
        return r;
      }
    } else if (const auto* enumeration = std::get_if<bitoscope::capture::SavedEnumValue>(&p.value)) {
      if (auto r = writeStringAttr(entry.id(), "kind", "enumeration"); !r) return r;
      if (enumeration->name) {
        if (auto r = writeStringAttr(entry.id(), "enum_name", *enumeration->name); !r) return r;
      }
      if (enumeration->number) {
        if (auto r = writeScalarAttr(entry.id(), "enum_number", H5T_STD_I64LE, H5T_NATIVE_INT64,
                                     *enumeration->number);
            !r) {
          return r;
        }
        if (auto r = writeScalarAttr(entry.id(), "digits", H5T_STD_U32LE, H5T_NATIVE_UINT32,
                                     enumeration->digits);
            !r) {
          return r;
        }
        if (!enumeration->unit.empty()) {
          if (auto r = writeStringAttr(entry.id(), "unit", enumeration->unit); !r) return r;
        }
      }
    }
  }

  if (metadata.view) {
    if (auto r = writeView(group, *metadata.view, metadata.channels.size()); !r) return r;
  }

  if (!props.close()) return fail("cannot close group");
  return {};
}

struct DeviceGroups {
  Handle device;
  Handle channels;
};

std::expected<EditsInFile, std::string> writeDevice(hid_t devices_group, const std::string& name,
                                                    const SessionDeviceCapture& device,
                                                    const Hdf5WriterOptions& options, const NewFile& file) {
  const CaptureMetadata& metadata = device.metadata;
  const bitoscope::capture::CapturePlan& plan = device.buffer.plan();
  auto groups = file.withHdf5([&](FileId) -> std::expected<DeviceGroups, std::string> {
    Handle group(H5Gcreate2(devices_group, name.c_str(), H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
    if (!group.ok()) return fail(std::format("cannot create /devices/{}", name));
    if (auto r = writeDeviceHead(group.id(), plan, metadata, device.alignment_offset_ps); !r) {
      return std::unexpected(r.error());
    }
    Handle channels(H5Gcreate2(group.id(), "channels", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
    if (!channels.ok()) return fail("cannot create device's channels group");
    return DeviceGroups{std::move(group), std::move(channels)};
  });
  if (!groups) return std::unexpected(groups.error());

  const uint64_t stored_samples = metadata.extent.count;
  const uint64_t stored_bytes = (stored_samples + 7) / 8;
  for (uint32_t c = 0; c < plan.channels(); ++c) {
    if (auto r = writeChannel(groups->channels.id(), device.buffer, c, metadata.channels[c], metadata.extent.first_sample,
                              stored_samples, stored_bytes, options, file);
        !r) {
      return std::unexpected(r.error());
    }
    if (options.after_channel) {
      if (auto r = options.after_channel(c); !r) return std::unexpected(r.error());
    }
  }

  return file.withHdf5([&](FileId) -> std::expected<EditsInFile, std::string> {
    if (auto r = writeDeviceTail(groups->device.id(), metadata); !r) return std::unexpected(r.error());
    const EditsInFile edits = editsOf(groups->device.id());
    if (!groups->channels.close() || !groups->device.close()) return fail("cannot close group");
    return edits;
  });
}

std::expected<Handle, std::string> writeSessionHead(hid_t file, std::span<const SessionDeviceCapture> devices,
                                                    const SessionInfo& session) {
  if (auto r = writeScalarAttr(file, "format_version", H5T_STD_U32LE, H5T_NATIVE_UINT32, kFormatVersion); !r) {
    return std::unexpected(r.error());
  }
  if (auto r = writeStringAttr(file, "bit_order", kBitOrder); !r) return std::unexpected(r.error());
  const auto count = static_cast<uint32_t>(devices.size());
  if (auto r = writeScalarAttr(file, "device_count", H5T_STD_U32LE, H5T_NATIVE_UINT32, count); !r) {
    return std::unexpected(r.error());
  }
  const uint8_t locked = session.alignment_locked ? 1 : 0;
  if (auto r = writeScalarAttr(file, "alignment_locked", H5T_STD_U8LE, H5T_NATIVE_UINT8, locked); !r) {
    return std::unexpected(r.error());
  }
  if (const auto reason = sessionShortReason(devices)) {
    if (auto r = writeStringAttr(file, "short_reason", shortReasonText(*reason)); !r) return std::unexpected(r.error());
  }
  Handle all(H5Gcreate2(file, "/devices", H5P_DEFAULT, H5P_DEFAULT, H5P_DEFAULT), H5Gclose);
  if (!all.ok()) return fail("cannot create /devices group");
  return all;
}

std::expected<void, std::string> writeSessionFile(NewFile& file, std::span<const SessionDeviceCapture> devices,
                                                  const SessionInfo& session, const Hdf5WriterOptions& options,
                                                  std::vector<EditsInFile>& edits) {
  auto all = file.withHdf5([&](FileId id) { return writeSessionHead(id, devices, session); });
  if (!all) return std::unexpected(all.error());
  for (size_t n = 0; n < devices.size(); ++n) {
    const auto written = writeDevice(all->id(), std::to_string(n), devices[n], options, file);
    if (!written) return std::unexpected(written.error());
    edits.push_back(*written);
  }
  if (!all->close()) return fail("cannot close group");
  return file.close();
}

}

std::expected<void, std::string> Hdf5CaptureWriter::write(const RawCaptureBuffer& buffer,
                                                          const CaptureMetadata& metadata) {
  const SessionDeviceCapture one{buffer, metadata, 0};
  if (auto written = writeSession({&one, 1}, SessionInfo{}); !written) {
    return std::unexpected(std::move(written.error().why));
  }
  return {};
}

std::expected<Hdf5CaptureWriter::EditsOfDevices, whole_file::NotWritten> Hdf5CaptureWriter::writeSession(
    std::span<const SessionDeviceCapture> devices, const SessionInfo& session) {
  EditsOfDevices edits;
  auto file = writeBeside(devices, session, edits);
  if (!file) return std::unexpected(std::move(file.error()));
  if (auto finished = file->finish(options_.existing); !finished) return std::unexpected(std::move(finished.error()));
  return edits;
}

std::expected<NewFile, whole_file::NotWritten> Hdf5CaptureWriter::writeBeside(
    std::span<const SessionDeviceCapture> devices, const SessionInfo& session, EditsOfDevices& edits) const {
  if (devices.empty()) return std::unexpected(std::string("session file needs at least one device"));
  if (options_.gzip_level > kMaxGzipLevel) {
    return std::unexpected(
        std::format("gzip level {} is not in 0-{}", options_.gzip_level, kMaxGzipLevel));
  }
  if (options_.chunk_bytes == 0) return std::unexpected(std::string("HDF5 chunk size must be at least 1 byte"));

  for (size_t n = 0; n < devices.size(); ++n) {
    if (auto ok = bitoscope::capture::checkSavable(devices[n].buffer, devices[n].metadata); !ok) {
      return std::unexpected(devices.size() == 1 ? ok.error() : std::format("device {}: {}", n, ok.error()));
    }
  }

  std::error_code ec;
  const std::filesystem::path directory =
      path_.has_parent_path() ? path_.parent_path() : std::filesystem::path(".");
  if (!std::filesystem::is_directory(directory, ec)) {
    return std::unexpected(
        std::format("directory {} does not exist", pathText(directory)));
  }
  if (options_.existing == whole_file::Existing::Keep && std::filesystem::exists(path_, ec)) {
    constexpr bool existsAlready = true;
    return std::unexpected(whole_file::NotWritten(
        std::format("{} already exists; remove it or choose another name (nothing was saved)", pathText(path_)),
        existsAlready));
  }

  auto file = NewFile::beside(path_);
  if (!file) return file;
  try {
    if (auto written = writeSessionFile(*file, devices, session, options_, edits); !written) {
      return std::unexpected(std::move(written.error()));
    }
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::string("out of memory while writing capture"));
  }
  return file;
}

namespace {

std::expected<Handle, std::string> openDeviceGroup(hid_t file, const std::string& native,
                                                   uint32_t device_index) {
  AttributesOf attributes(file);
  const auto version = attributes.number<uint32_t>("format_version");
  const auto count = attributes.number<uint32_t>("device_count");
  if (attributes.problem()) return std::unexpected(*attributes.problem());
  if (!version) {
    return fail(std::format("'{}' is not bitoscope session file: no format_version attribute", native));
  }
  if (*version != kFormatVersion) {
    return fail(std::format("'{}' is format version {}, which this build does not support (only {})", native,
                            *version, kFormatVersion));
  }
  if (H5Lexists(file, "devices", H5P_DEFAULT) <= 0) {
    return fail(std::format("'{}' is not bitoscope session file: it has no /devices group", native));
  }
  Handle devices(H5Gopen2(file, "devices", H5P_DEFAULT), H5Gclose);
  if (!devices.ok()) return fail(std::format("cannot open /devices group of '{}'", native));
  const std::string name = std::to_string(device_index);
  if (H5Lexists(devices.id(), name.c_str(), H5P_DEFAULT) <= 0) {
    return fail(std::format("device {} is out of range: '{}' has {} device{}", device_index, native,
                            count.value_or(0), count.value_or(0) == 1 ? "" : "s"));
  }
  Handle group(H5Gopen2(devices.id(), name.c_str(), H5P_DEFAULT), H5Gclose);
  if (!group.ok()) return fail(std::format("cannot open device {} of '{}'", device_index, native));
  return group;
}

std::expected<CaptureInFile, std::string> captureOf(hid_t device, const std::string& native, uint32_t device_index) {
  AttributesOf attributes(device);
  const uint64_t stored = attributes.requiredNumber<uint64_t>("sample_count");
  if (attributes.problem()) return std::unexpected(std::format("device {} of '{}': {}", device_index, native, *attributes.problem()));
  const uint64_t id_as_reader_takes_it = AttributesOf(device).number<uint64_t>("capture_id").value_or(0);
  return CaptureInFile{id_as_reader_takes_it, stored};
}

herr_t visitObject(hid_t, const char*, const H5O_info2_t*, void*) { return 0; }

bool groupReadable(hid_t device, const char* name) {
  Handle group(H5Gopen2(device, name, H5P_DEFAULT), H5Gclose);
  return group.ok() &&
         H5Ovisit3(group.id(), H5_INDEX_NAME, H5_ITER_NATIVE, visitObject, nullptr, H5O_INFO_BASIC) >= 0;
}

std::expected<void, std::string> removeOldGroup(hid_t device, const char* name, std::string_view shown) {
  if (H5Lexists(device, name, H5P_DEFAULT) <= 0) return {};
  if (!groupReadable(device, name)) {
    return fail(std::format("{} damaged: use Save as to write new file", shown));
  }
  if (H5Ldelete(device, name, H5P_DEFAULT) < 0) return fail(std::format("cannot remove old {} group", name));
  return {};
}

std::expected<void, std::string> replaceView(hid_t device, const std::string& native, uint32_t device_index,
                                             const bitoscope::capture::ViewState& view) {
  AttributesOf attributes(device);
  const uint32_t channel_count = attributes.requiredNumber<uint32_t>("channel_count");
  if (attributes.problem()) return std::unexpected(std::format("device {} of '{}': {}", device_index, native, *attributes.problem()));
  if (auto r = removeOldGroup(device, "view", std::format("view of device {} in '{}' is", device_index, native)); !r) {
    return r;
  }
  return writeView(device, view, channel_count);
}

std::expected<void, std::string> checkOneForEachDecoder(const SessionUpdate::Decoders& decoders) {
  if (!decoders.presentation.empty() && decoders.presentation.size() != decoders.setup.size()) {
    return std::unexpected(std::format(
        "capture names {} decoder_setup entries but {} decoder presentations: one per entry, or none at all",
        decoders.setup.size(), decoders.presentation.size()));
  }
  if (!decoders.versions.empty() && decoders.versions.size() != decoders.setup.size()) {
    return std::unexpected(std::format(
        "capture names {} decoder_setup entries but {} decoder versions: one per entry, or none at all",
        decoders.setup.size(), decoders.versions.size()));
  }
  return {};
}

std::expected<void, std::string> replaceDecoders(hid_t device, const std::string& native, uint32_t device_index,
                                                 const SessionUpdate::Decoders& decoders) {
  if (auto r = checkOneForEachDecoder(decoders); !r) return r;
  if (auto r = removeOldGroup(device, "decoder_setup",
                              std::format("decoders of device {} in '{}' are", device_index, native));
      !r) {
    return r;
  }
  return writeDecoderSetup(device, decoders.setup, decoders.presentation, decoders.versions);
}

bool replacesUnknown(uint32_t known, uint32_t before, uint32_t after) { return before != known && before != after; }

}

std::expected<EditsInFile, NotUpdated> updateSession(const std::filesystem::path& path, uint32_t device_index,
                                                     const SessionUpdate& update,
                                                     const std::optional<KnownDevice>& known) {
  using Reason = NotUpdated::Reason;
  const std::string native = pathText(path);
  Reason reason = Reason::Failed;
  EditsInFile after;
  const auto changed = changeFile(path, [&](hid_t file) -> std::expected<void, std::string> {
    const auto refused = [&reason](Reason because, std::string why) {
      reason = because;
      return std::unexpected(std::move(why));
    };
    reason = Reason::Failed;
    const auto device = openDeviceGroup(file, native, device_index);
    if (!device) return refused(known ? Reason::HoldsOther : Reason::Failed, device.error());
    if (known) {
      const auto held = captureOf(device->id(), native, device_index);
      if (!held) return std::unexpected(held.error());
      if (*held != known->capture) return refused(Reason::HoldsOther, std::format("'{}' holds other capture now", native));
    }

    const EditsInFile before = editsOf(device->id());
    if (update.view != nullptr) {
      if (auto r = replaceView(device->id(), native, device_index, *update.view); !r) return r;
    }
    if (update.decoders) {
      if (auto r = replaceDecoders(device->id(), native, device_index, *update.decoders); !r) return r;
    }
    after = editsOf(device->id());
    if (known && known->edits &&
        (replacesUnknown(known->edits->view, before.view, after.view) ||
         replacesUnknown(known->edits->decoders, before.decoders, after.decoders))) {
      return refused(Reason::ChangedMeanwhile, std::format("'{}' was changed meanwhile", native));
    }
    return {};
  });
  if (changed) return after;
  switch (changed.error().by) {
    case NotChanged::By::Disk:
      return std::unexpected(NotUpdated{changed.error().why, Reason::Failed});
    case NotChanged::By::ReplacedMeanwhile:
      return std::unexpected(NotUpdated{changed.error().why, Reason::ChangedMeanwhile});
    case NotChanged::By::Change:
      break;
  }
  return std::unexpected(NotUpdated{changed.error().why, reason});
}

}
