/*
 * SPDX-License-Identifier: MIT
 */

#include "hdf5_capture_reader.h"
#include "device_edits.h"
#include "hdf5_attribute.h"
#include "hdf5_file.h"
#include "hdf5_handle.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <new>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include <hdf5.h>

#include "arena_growth.h"
#include "chunk_inflate.h"
#include "pack_pool.h"
#include "path_text.h"
#include "ring_config.h"
#include "stored_channel.h"
#include "system_memory_probe.h"

namespace bitoscope::hdf5 {

namespace {

using bitoscope::capture::AllocatorSettings;
using bitoscope::capture::BlockSource;
using bitoscope::capture::CapturePlan;
using bitoscope::capture::kMaxChannels;
using bitoscope::capture::makeCapturePlan;
using bitoscope::capture::MemoryProbe;
using bitoscope::capture::RawCaptureBuffer;
using bitoscope::capture::Reservation;
using bitoscope::capture::SavedChannel;
using bitoscope::capture::SavedEnumValue;
using bitoscope::capture::SavedIntegerValue;
using bitoscope::capture::SavedProperty;
using bitoscope::capture::SavedPropertyValue;
using bitoscope::host::WindowInfo;
using bitoscope::host::WindowPool;

constexpr uint32_t kFormatVersion = 4;

std::string hdf5Text(std::string_view what) { return std::format("HDF5: {}", what); }

std::unexpected<std::string> fail(std::string_view what) { return std::unexpected(hdf5Text(what)); }

using ReadEntry = std::function<void(AttributesOf& attributes)>;

std::expected<void, std::string> readNumberedEntries(hid_t parent, const char* name, std::string_view shown,
                                                     const ReadEntry& read) {
  if (H5Lexists(parent, name, H5P_DEFAULT) == 0) return {};
  const Handle group(H5Gopen2(parent, name, H5P_DEFAULT), H5Gclose);
  if (!group.ok()) return fail(std::format("cannot open {}", shown));
  for (uint32_t i = 0;; ++i) {
    const std::string number = std::to_string(i);
    if (H5Lexists(group.id(), number.c_str(), H5P_DEFAULT) == 0) return {};
    const Handle entry(H5Gopen2(group.id(), number.c_str(), H5P_DEFAULT), H5Gclose);
    if (!entry.ok()) return fail(std::format("cannot open {}/{}", shown, i));
    AttributesOf attributes(entry.id());
    read(attributes);
    if (const auto& problem = attributes.problem()) {
      return std::unexpected(std::format("{}/{}: {}", shown, i, *problem));
    }
  }
}

struct ChannelEntry {
  std::string name;
  StoredChannel stored;
  uint32_t index() const { return stored.index(); }
};

std::expected<ChannelEntry, std::string> readChannel(hid_t file, uint64_t file_bytes, const std::string& channels_path,
                                                     hsize_t place, const CapturePlan& plan) {
  const Handle channels_group(H5Gopen2(file, channels_path.c_str(), H5P_DEFAULT), H5Gclose);
  if (!channels_group.ok()) return fail("cannot open channels group");
  char name_buf[64] = {};
  const ssize_t len = H5Lget_name_by_idx(channels_group.id(), ".", H5_INDEX_NAME, H5_ITER_INC, place,
                                         name_buf, sizeof(name_buf), H5P_DEFAULT);
  if (len < 0 || static_cast<size_t>(len) >= sizeof(name_buf)) {
    return fail("cannot read channel dataset's name");
  }
  const Handle dataset(H5Dopen2(channels_group.id(), name_buf, H5P_DEFAULT), H5Dclose);
  if (!dataset.ok()) return fail(std::format("cannot open channel dataset '{}'", name_buf));

  Handle space(H5Dget_space(dataset.id()), H5Sclose);
  if (!space.ok() || H5Sget_simple_extent_ndims(space.id()) != 1) {
    return fail(std::format("channel dataset '{}' is not one-dimensional", name_buf));
  }
  hsize_t dim = 0;
  if (H5Sget_simple_extent_dims(space.id(), &dim, nullptr) < 0) {
    return fail(std::format("cannot read size of channel dataset '{}'", name_buf));
  }
  if (dim != plan.bytesPerChannel()) {
    return fail(std::format(
        "channel dataset '{}' holds {} bytes, but capture's sample_count needs {}: file "
        "is truncated or corrupt",
        name_buf, static_cast<uint64_t>(dim), plan.bytesPerChannel()));
  }

  AttributesOf attributes(dataset.id());
  const uint32_t index = attributes.requiredNumber<uint32_t>("index");
  std::string name = attributes.requiredText("name");
  if (const auto& problem = attributes.problem()) {
    return std::unexpected(std::format("channel '{}': {}", name_buf, *problem));
  }
  if (index >= kMaxChannels) {
    return fail(std::format("channel dataset '{}' has number {}, channels are numbered 0 to {}", name_buf, index,
                            kMaxChannels - 1));
  }

  auto stored = StoredChannel::open(dataset.id(), std::format("{}/{}", channels_path, name_buf), index,
                                    {plan.bytesPerChannel(), plan.samplesPerWindow() / 8, file_bytes});
  if (!stored) return std::unexpected(std::move(stored.error()));
  return ChannelEntry{std::move(name), std::move(*stored)};
}

std::expected<std::vector<ChannelEntry>, std::string> discoverChannels(const ReadFile& file,
                                                                       const std::string& channels_path,
                                                                       const CapturePlan& plan) {
  std::vector<ChannelEntry> out;
  try {
    out.reserve(plan.channels());
  } catch (const std::bad_alloc&) {
    return fail("out of memory listing channels");
  }
  for (hsize_t place = 0; place < plan.channels(); ++place) {
    auto channel = file.withHdf5([&](FileId id) { return readChannel(id, file.size(), channels_path, place, plan); });
    if (!channel) return std::unexpected(std::move(channel.error()));
    out.push_back(std::move(*channel));
  }
  std::vector<const StoredChannel*> stored;
  for (const ChannelEntry& channel : out) stored.push_back(&channel.stored);
  if (auto once = checkNoPlaceIsUsedTwice(stored); !once) return std::unexpected(std::move(once.error()));
  std::ranges::sort(out, {}, &ChannelEntry::index);
  for (size_t i = 1; i < out.size(); ++i) {
    if (out[i].index() == out[i - 1].index()) {
      return fail(std::format("two channel datasets share index {}", out[i].index()));
    }
  }
  return out;
}

struct LoadedDecoders {
  std::vector<std::pair<std::string, std::string>> setup;
  std::vector<std::string> presentation;
  std::vector<bitoscope::capture::DecoderVersions> versions;
};

std::expected<LoadedDecoders, std::string> readDecoders(hid_t device_group) {
  LoadedDecoders out;
  bool any_presentation = false;
  bool any_version = false;
  const auto read = readNumberedEntries(device_group, "decoder_setup", "decoder_setup", [&](AttributesOf& attributes) {
    std::string key = attributes.requiredText("key");
    std::string value = attributes.requiredText("value");
    out.setup.emplace_back(std::move(key), std::move(value));
    out.presentation.push_back(attributes.text("presentation").value_or(""));
    out.versions.push_back({attributes.text("plugin_version").value_or(""), attributes.text("decoder_version").value_or("")});
    any_presentation = any_presentation || !out.presentation.back().empty();
    any_version = any_version || out.versions.back() != bitoscope::capture::DecoderVersions{};
  });
  if (!read) return std::unexpected(read.error());
  if (!any_presentation) out.presentation.clear();
  if (!any_version) out.versions.clear();
  return out;
}

SavedPropertyValue propertyValueOf(AttributesOf& attributes) {
  const std::string kind = attributes.requiredText("kind");
  if (kind == "integer") {
    SavedIntegerValue integer;
    integer.value = attributes.requiredNumber<int64_t>("value");
    integer.digits = attributes.requiredNumber<uint32_t>("digits");
    integer.unit = attributes.text("unit").value_or("");
    return integer;
  }
  if (kind == "boolean") return attributes.requiredNumber<uint8_t>("value") != 0;
  SavedEnumValue enumeration;
  if (kind != "enumeration") {
    attributes.refuse(hdf5Text(std::format("unknown kind '{}'", kind)));
    return enumeration;
  }
  enumeration.name = attributes.text("enum_name");
  enumeration.number = attributes.number<int64_t>("enum_number");
  if (enumeration.name.has_value() == enumeration.number.has_value()) {
    attributes.refuse(hdf5Text("enumeration must have exactly one of enum_name and enum_number"));
  }
  if (enumeration.number) {
    enumeration.digits = attributes.requiredNumber<uint32_t>("digits");
    enumeration.unit = attributes.text("unit").value_or("");
  }
  return enumeration;
}

std::expected<std::vector<SavedProperty>, std::string> readDeviceProperties(hid_t device_group) {
  std::vector<SavedProperty> out;
  const auto read = readNumberedEntries(device_group, "device_properties", "device_properties", [&](AttributesOf& attributes) {
    SavedProperty property;
    property.facet = attributes.requiredText("facet");
    property.id = attributes.requiredText("id");
    property.name = attributes.requiredText("name");
    property.formatted = attributes.requiredText("formatted");
    property.value = propertyValueOf(attributes);
    out.push_back(std::move(property));
  });
  if (!read) return std::unexpected(read.error());
  return out;
}

std::expected<std::vector<std::string>, std::string> readTextOfEachChannel(hid_t view_group, const char* group,
                                                                           const char* attribute, std::string_view what,
                                                                           uint32_t channel_count) {
  std::vector<std::string> out;
  if (H5Lexists(view_group, group, H5P_DEFAULT) == 0) return out;
  const std::string shown = std::format("view/{}", group);
  const auto read = readNumberedEntries(view_group, group, shown, [&](AttributesOf& attributes) {
    out.push_back(attributes.requiredText(attribute));
  });
  if (!read) return std::unexpected(read.error());
  if (out.size() != channel_count) {
    return fail(std::format("{} holds {} channel {}{}, capture has {} channel{}", shown, out.size(), what,
                            out.size() == 1 ? "" : "s", channel_count, channel_count == 1 ? "" : "s"));
  }
  return out;
}

std::expected<bitoscope::capture::ViewState, std::string> readViewInner(hid_t device_group,
                                                                        uint32_t channel_count,
                                                                        std::vector<std::string>& warnings) {
  bitoscope::capture::ViewState view;
  const Handle group(H5Gopen2(device_group, "view", H5P_DEFAULT), H5Gclose);
  if (!group.ok()) return fail("cannot open view group");

  AttributesOf cursors(group.id());
  const auto shown = cursors.number<uint8_t>("cursors_shown");
  const auto first = cursors.number<uint64_t>("cursor_first");
  const auto second = cursors.number<uint64_t>("cursor_second");
  if (cursors.problem()) return std::unexpected(*cursors.problem());
  if (shown && first && second) {
    view.cursors = bitoscope::capture::SavedCursorPair{*first, *second, *shown != 0};
  } else if (shown || first || second) {
    return fail("view's cursor pair has only some of cursors_shown/cursor_first/cursor_second");
  }

  AttributesOf lanes(group.id());
  view.lane_order = lanes.text("lane_order");
  if (lanes.problem()) {
    warnings.push_back(std::format("saved lane order is malformed and was dropped: view/lane_order: {}", *lanes.problem()));
  }

  const auto markers = readNumberedEntries(group.id(), "markers", "view/markers", [&](AttributesOf& attributes) {
    bitoscope::capture::SavedMarker marker;
    marker.id = attributes.requiredNumber<uint64_t>("id");
    marker.sample = attributes.requiredNumber<uint64_t>("sample");
    marker.name = attributes.requiredText("name");
    view.markers.push_back(std::move(marker));
  });
  if (!markers) return std::unexpected(markers.error());

  auto colors = readTextOfEachChannel(group.id(), "channel_colors", "color", "color", channel_count);
  if (!colors) return std::unexpected(std::move(colors.error()));
  view.channel_colors = std::move(*colors);

  if (auto names = readTextOfEachChannel(group.id(), "channel_names", "name", "name", channel_count)) {
    view.channel_names = std::move(*names);
  } else {
    warnings.push_back(std::format("saved channel names are malformed and were dropped: {}", names.error()));
  }
  return view;
}

void dropMarksNoCaptureReaches(bitoscope::capture::ViewState& view, uint64_t sample_rate_milli_hz,
                               std::vector<std::string>& warnings) {
  using bitoscope::capture::kLongestCaptureDays;
  using bitoscope::capture::plan_detail::withThousands;
  const uint64_t last = bitoscope::capture::longestCaptureSamples(sample_rate_milli_hz);
  std::erase_if(view.markers, [&](const bitoscope::capture::SavedMarker& marker) {
    if (marker.sample <= last) return false;
    warnings.push_back(
        std::format("marker '{}' at sample {} is beyond {} days, longest that capture can be, and was dropped", marker.name,
                    withThousands(marker.sample), kLongestCaptureDays));
    return true;
  });
  if (view.cursors && (std::max)(view.cursors->first, view.cursors->second) > last) {
    warnings.push_back(
        std::format("cursors at samples {} and {} are beyond {} days, longest that capture can be, and were dropped",
                    withThousands(view.cursors->first), withThousands(view.cursors->second), kLongestCaptureDays));
    view.cursors.reset();
  }
}

struct LoadedView {
  std::optional<bitoscope::capture::ViewState> view;
  bitoscope::capture::EditsInFile edits;
  std::vector<std::string> warnings;
};

LoadedView readView(hid_t device_group, const CapturePlan& plan) {
  LoadedView out;
  out.edits = editsOf(device_group);
  if (H5Lexists(device_group, "view", H5P_DEFAULT) == 0) return out;
  auto view = readViewInner(device_group, plan.channels(), out.warnings);
  if (!view) {
    out.warnings = {std::format("saved view state is malformed and was dropped: {}", view.error())};
    return out;
  }
  dropMarksNoCaptureReaches(*view, plan.sampleRateMilliHz(), out.warnings);
  out.view = std::move(*view);
  return out;
}

std::expected<void, std::string> readRequestAndTrigger(AttributesOf& attributes, LoadedDeviceMetadata& meta) {
  meta.requested_samples = attributes.requiredNumber<uint64_t>("requested_sample_count");
  meta.short_reason = attributes.text("short_reason");
  meta.memory_full_device = attributes.number<uint32_t>("memory_full_device");
  meta.origin_sample_index = attributes.number<uint64_t>("origin_sample_index");
  meta.trigger_sample_index = attributes.number<uint64_t>("trigger_sample_index");
  if (attributes.problem()) return std::unexpected(*attributes.problem());
  if (meta.origin_sample_index.has_value() != meta.trigger_sample_index.has_value()) {
    return fail("has only one of origin_sample_index and trigger_sample_index");
  }
  if (!meta.origin_sample_index) return {};

  if (*meta.trigger_sample_index < *meta.origin_sample_index) {
    return fail("triggered device's origin_sample_index/trigger_sample_index are inconsistent");
  }
  const uint64_t pre_held = *meta.trigger_sample_index - *meta.origin_sample_index;
  if (meta.stored_samples < pre_held) {
    return fail(std::format("device holds {} samples, less than {} before its own recorded trigger", meta.stored_samples,
                            pre_held));
  }
  meta.requested_pre_trigger_samples = attributes.requiredNumber<uint64_t>("requested_pre_trigger_sample_count");
  meta.requested_post_trigger_samples = attributes.requiredNumber<uint64_t>("requested_post_trigger_sample_count");
  meta.stored_post_trigger_samples = attributes.requiredNumber<uint64_t>("post_trigger_sample_count");
  if (attributes.problem()) return std::unexpected(*attributes.problem());
  return {};
}

struct WindowJob {
  std::vector<std::unique_ptr<uint8_t[]>> stored;
  std::vector<size_t> stored_bytes;
  std::optional<std::string> failure;
};

struct LoadShape {
  uint32_t workers = 1;
  uint32_t depth = 1;
};

LoadShape loadShape(const Hdf5ReaderOptions& options, const CapturePlan& plan) {
  constexpr uint32_t kMostWorkers = 8;
  constexpr uint64_t kInFlightBytes = 64ULL << 20;
  constexpr uint64_t kBuffersPerWindow = 3;
  const uint32_t machine =
      (std::min)(bitoscope::acquisition::defaultClearingWorkers(std::thread::hardware_concurrency()), kMostWorkers);
  const uint64_t workers = (std::max)(options.pack_workers.value_or(machine), uint32_t{1});
  const uint64_t window_bytes = uint64_t{plan.channels()} * (plan.samplesPerWindow() / 8);
  const uint64_t by_bytes = (std::max)(kInFlightBytes / (kBuffersPerWindow * window_bytes), uint64_t{2});
  const uint64_t depth = (std::min)({workers + 1, by_bytes, plan.slots()});
  return {static_cast<uint32_t>((std::min)(workers, depth)), static_cast<uint32_t>(depth)};
}

std::expected<RawCaptureBuffer, std::string> buildBuffer(const ReadFile& file, const std::vector<ChannelEntry>& channels,
                                                          const CapturePlan& plan, const Hdf5ReaderOptions& options,
                                                          MemoryProbe& probe, BlockSource& blocks) {
  constexpr uint32_t kNoPackWorkers = 0;
  auto held_back =
      bitoscope::capture::captureHeldBackBytes(plan, kNoPackWorkers, options.build_pyramid);
  if (!held_back) return fail(held_back.error());

  AllocatorSettings settings;
  settings.budget.explicit_budget = plan.totalBytes();
  settings.budget.fit_explicit_to_ceiling = true;
  if (options.reserve_bytes) settings.budget.reserve = *options.reserve_bytes;
  settings.budget.held_back = *held_back;
  settings.budget.words = bitoscope::capture::kNothingToChange;
  if (options.build_pyramid) settings.budget.held_back_for_arena = bitoscope::capture::pyramidPlanesHeldBack(plan);
  settings.arena_block_bytes = options.arena_block_bytes;
  settings.reread_every_blocks = 1;
  settings.clearing_workers = options.clearing_workers.value_or(
      bitoscope::acquisition::defaultClearingWorkers(std::thread::hardware_concurrency()));
  settings.clearing_threads = options.clearing_threads;

  auto budget = bitoscope::capture::computeBudget(probe, settings.budget);
  if (!budget) {
    return fail(std::format("cannot reserve memory to load this capture ({} bytes): {}",
                            plan.totalBytes(), budget.error()));
  }
  if (budget->bytes < plan.slotBytes(0)) {
    return fail(std::format("not enough memory to load capture: its first {} samples on {} channels need {} bytes "
                            "unpacked and only {} bytes can be spared; free memory and open file again",
                            plan.slotSamples(0), plan.channels(), plan.slotBytes(0), budget->bytes));
  }
  auto arena = bitoscope::capture::planGrowingArena(plan, *budget, probe, blocks, settings);
  if (!arena) {
    return fail(std::format("cannot reserve memory to load this capture ({} bytes): {}",
                            plan.totalBytes(), arena.error()));
  }
  const uint64_t first_block_bytes = arena->reservation.blockSize(0);
  auto created = RawCaptureBuffer::create(std::move(arena->reservation), options.build_pyramid);
  if (!created) return fail(created.error());
  RawCaptureBuffer buffer = std::move(*created);

  const uint64_t bytes_per_full_window = plan.samplesPerWindow() / 8;
  const size_t most_deflated_bytes = StoredChannel::mostDeflatedBytes(bytes_per_full_window);
  const LoadShape shape = loadShape(options, plan);
  std::vector<WindowJob> jobs(shape.depth + 1);
  for (WindowJob& job : jobs) {
    job.stored.resize(channels.size());
    job.stored_bytes.assign(channels.size(), 0);
    for (size_t c = 0; c < channels.size(); ++c) {
      if (channels[c].stored.inDeflatedWindows()) {
        job.stored[c] = std::make_unique_for_overwrite<uint8_t[]>(most_deflated_bytes);
      }
    }
  }
  WindowPool leases(shape.depth + 1, plan.channels(), plan.samplesPerWindow());

  std::atomic<bool> failed{false};
  std::string failure;
  uint64_t committed = 0;
  const auto stop = [&](std::string text) {
    failure = std::move(text);
    failed.store(true, std::memory_order_release);
  };
  const auto commit = [&](const WindowInfo& info, const std::expected<bitoscope::capture::PackedWindow, std::string>& packed) {
    if (failed.load(std::memory_order_acquire)) return;
    const uint64_t seq = committed++;
    try {
      if (!packed) {
        stop(jobs[seq % jobs.size()].failure
                 ? packed.error()
                 : hdf5Text(std::format("cannot store window at sample {}: {}", info.first_sample_index, packed.error())));
        return;
      }
      auto outcome = buffer.appendPacked(*packed, &arena->growth);
      if (!outcome) {
        stop(hdf5Text(std::format("cannot store window at sample {}: {}", info.first_sample_index, outcome.error())));
      } else if (*outcome != bitoscope::capture::AppendOutcome::Stored && arena->growth.bytesTaken() == 0) {
        stop(hdf5Text(std::format("not enough memory to load capture: first memory block of {} bytes could not be taken "
                                  "(file's samples need {} bytes unpacked); free memory and open file again",
                                  first_block_bytes, plan.totalBytes())));
      } else if (*outcome != bitoscope::capture::AppendOutcome::Stored) {
        stop(hdf5Text(std::format(
            "not enough memory to load capture: memory ran out near sample {} of {}, its packed samples need more than "
            "{} bytes ({} bytes unpacked); free memory and open file again",
            info.first_sample_index, plan.totalSamples(), arena->growth.bytesTaken(), plan.totalBytes())));
      }
    } catch (...) {
      failed.store(true, std::memory_order_release);
    }
  };
  const auto prepare = [&](uint64_t seq, bitoscope::host::WindowLease& lease) -> std::expected<void, std::string> {
    WindowJob& job = jobs[seq % jobs.size()];
    if (job.failure) return std::unexpected(*job.failure);
    for (uint32_t c = 0; c < channels.size(); ++c) {
      const std::span<uint8_t> row = lease.channel(c);
      if (job.stored_bytes[c] != 0) {
        const std::span<const uint8_t> stored(job.stored[c].get(), job.stored_bytes[c]);
        if (!inflateChunk(stored, true, row)) {
          job.failure = channels[c].stored.cannotRead(seq * bytes_per_full_window);
          return std::unexpected(*job.failure);
        }
      }
    }
    return {};
  };

  bitoscope::capture::PackPoolConfig pool_config;
  pool_config.workers = shape.workers;
  pool_config.depth = shape.depth;
  pool_config.prepare = prepare;
  pool_config.hooks = options.pack_hooks_for_test;
  auto pool = bitoscope::capture::PackPool::create(buffer, std::move(pool_config), commit);
  if (!pool) return fail(pool.error());

  const auto readWindow = [&](uint64_t window, uint64_t n_bytes, WindowJob& job, bitoscope::host::WindowLease& lease) {
    const uint64_t byte_offset = window * bytes_per_full_window;
    job.failure.reset();
    for (uint32_t c = 0; c < channels.size() && !job.failure; ++c) {
      job.stored_bytes[c] = 0;
      const StoredChannel& stored = channels[c].stored;
      if (stored.inDeflatedWindows()) {
        const auto bytes = stored.readDeflatedWindow(file, byte_offset, {job.stored[c].get(), most_deflated_bytes});
        if (bytes) job.stored_bytes[c] = *bytes;
        else job.failure = bytes.error();
      } else if (auto read = stored.read(file, byte_offset, lease.channel(c).first(n_bytes)); !read) {
        job.failure = std::move(read.error());
      }
    }
    return !job.failure;
  };

  bitoscope::host::WaitLimit until_failed;
  until_failed.abandon = &failed;
  std::optional<std::string> stopped;
  for (uint64_t w = 0; w < plan.slots() && !failed.load(std::memory_order_acquire); ++w) {
    auto lease = leases.acquire();
    if (!lease) {
      stopped = "could not acquire window buffer while loading";
      break;
    }
    const uint64_t n = plan.slotSamples(w);

    WindowInfo& info = lease->info();
    info.first_sample_index = w * plan.samplesPerWindow();
    info.sample_rate_milli_hz = plan.sampleRateMilliHz();
    info.num_channels = plan.channels();
    info.num_samples = static_cast<uint32_t>(n);

    const bool readable = readWindow(w, (n + 7) / 8, jobs[w % jobs.size()], *lease);
    if (auto dispatched = (*pool)->dispatch(std::move(*lease), until_failed); !dispatched) {
      stopped = "loading stopped before every window was handed over";
      break;
    }
    if (!readable) break;
  }
  const auto drained = (*pool)->drain(until_failed);
  pool->reset();
  if (failed.load(std::memory_order_acquire)) {
    return failure.empty() ? fail("out of memory loading capture") : std::unexpected(failure);
  }
  if (!drained && !stopped) stopped = "loading stopped before every window was stored";
  if (stopped) return fail(*stopped);
  if (auto done = buffer.finalize(); !done) return fail(done.error());
  if (auto released = buffer.releaseUnusedBlocks(); !released) return fail(released.error());
  return buffer;
}

struct DeviceHead {
  LoadedDeviceMetadata meta;
  CapturePlan plan;
};

std::expected<DeviceHead, std::string> readDeviceHead(hid_t group) {
  LoadedDeviceMetadata meta;

  AttributesOf attributes(group);
  meta.device = attributes.requiredText("device");
  meta.alignment_offset_ps = attributes.requiredNumber<int64_t>("alignment_offset_ps");
  meta.sample_rate_milli_hz = attributes.requiredNumber<uint64_t>("sample_rate_milli_hz");
  meta.stored_samples = attributes.requiredNumber<uint64_t>("sample_count");
  const uint32_t channel_count = attributes.requiredNumber<uint32_t>("channel_count");
  if (attributes.problem()) return std::unexpected(*attributes.problem());
  const auto plan = makeCapturePlan(channel_count, meta.sample_rate_milli_hz, meta.stored_samples);
  if (!plan) return fail(plan.error());
  if (auto request = readRequestAndTrigger(attributes, meta); !request) return std::unexpected(request.error());

  AttributesOf id(group);
  meta.capture_id = id.number<uint64_t>("capture_id").value_or(0);
  if (id.problem()) meta.warnings.push_back(std::format("saved id of capture is malformed and was dropped: {}", *id.problem()));

  AttributesOf trigger(group);
  meta.trigger_text = trigger.text("trigger_json");
  if (trigger.problem()) meta.warnings.push_back("saved trigger is malformed and was dropped");

  if (auto decoders = readDecoders(group)) {
    meta.decoder_setup = std::move(decoders->setup);
    meta.decoder_presentation = std::move(decoders->presentation);
    meta.decoder_versions = std::move(decoders->versions);
  } else {
    meta.warnings.push_back(std::format("saved decoders are malformed and were dropped: {}", decoders.error()));
  }

  if (auto properties = readDeviceProperties(group)) {
    meta.device_properties = std::move(*properties);
  } else {
    meta.warnings.push_back(
        std::format("saved settings of device are malformed and were dropped: {}", properties.error()));
  }

  if (!H5Lexists(group, "channels", H5P_DEFAULT)) return fail("missing channels group");
  const Handle channels(H5Gopen2(group, "channels", H5P_DEFAULT), H5Gclose);
  if (!channels.ok()) return fail("cannot open channels group");
  H5G_info_t info{};
  if (H5Gget_info(channels.id(), &info) < 0) return fail("cannot read channels group");
  if (info.nlinks != plan->channels()) {
    return fail(std::format("channels group holds {} datasets, channel_count says {}",
                            static_cast<uint64_t>(info.nlinks), plan->channels()));
  }
  return DeviceHead{std::move(meta), *plan};
}

std::expected<Handle, std::string> openGroup(hid_t file, const std::string& path) {
  if (!H5Lexists(file, path.c_str(), H5P_DEFAULT)) return fail(std::format("missing {}", path));
  Handle group(H5Gopen2(file, path.c_str(), H5P_DEFAULT), H5Gclose);
  if (!group.ok()) return fail(std::format("cannot open {}", path));
  return group;
}

std::expected<LoadedDevice, std::string> readDevice(const ReadFile& file, const std::string& path,
                                                    const Hdf5ReaderOptions& options, MemoryProbe& probe,
                                                    BlockSource& blocks) {
  auto head = file.withHdf5([&](FileId id) {
    return openGroup(id, path).and_then([](const Handle& group) { return readDeviceHead(group.id()); });
  });
  if (!head) return std::unexpected(std::move(head.error()));
  LoadedDeviceMetadata& meta = head->meta;

  const auto channels = discoverChannels(file, std::format("{}/channels", path), head->plan);
  if (!channels) return std::unexpected(channels.error());
  for (const ChannelEntry& c : *channels) {
    meta.channels.push_back(SavedChannel{c.index(), c.name});
  }

  auto view = file.withHdf5([&](FileId id) {
    return openGroup(id, path).transform([&](const Handle& group) { return readView(group.id(), head->plan); });
  });
  if (!view) return std::unexpected(std::move(view.error()));
  meta.view = std::move(view->view);
  meta.edits = view->edits;
  std::ranges::move(view->warnings, std::back_inserter(meta.warnings));

  auto buffer = buildBuffer(file, *channels, head->plan, options, probe, blocks);
  if (!buffer) return std::unexpected(buffer.error());
  return LoadedDevice{std::move(*buffer), std::move(meta)};
}

struct SessionHead {
  LoadedSession session;
  uint32_t device_count = 0;
};

std::expected<SessionHead, std::string> readSessionHead(hid_t file, const std::string& native) {
  AttributesOf attributes(file);
  const auto version = attributes.number<uint32_t>("format_version");
  if (attributes.problem()) return std::unexpected(*attributes.problem());
  if (!version) {
    return fail(std::format("'{}' is not bitoscope capture file: no format_version attribute",
                            native));
  }
  if (*version != kFormatVersion) {
    return fail(std::format("'{}' is format version {}, which this reader does not support (only {})", native,
                            *version, kFormatVersion));
  }
  LoadedSession session;
  session.format_version = *version;
  const auto bit_order = attributes.text("bit_order");
  const uint32_t device_count = attributes.requiredNumber<uint32_t>("device_count");
  session.alignment_locked = attributes.number<uint8_t>("alignment_locked").value_or(0) != 0;
  session.short_reason = attributes.text("short_reason");
  if (attributes.problem()) return std::unexpected(*attributes.problem());
  if (bit_order != "lsb-first") {
    return fail(std::format("'{}' is format version {} but its bit_order attribute is missing or not 'lsb-first'",
                            native, *version));
  }
  if (device_count == 0) return fail("device_count is zero");

  if (!H5Lexists(file, "devices", H5P_DEFAULT)) return fail("missing /devices group");
  if (!Handle(H5Gopen2(file, "devices", H5P_DEFAULT), H5Gclose).ok()) return fail("cannot open /devices group");
  return SessionHead{std::move(session), device_count};
}

}

std::expected<LoadedSession, std::string> loadSession(const std::filesystem::path& path,
                                                       const Hdf5ReaderOptions& options) {
  try {
    bitoscope::capture::SystemMemoryProbe default_probe;
    bitoscope::capture::SystemBlockSource default_blocks;
    MemoryProbe& probe = options.probe != nullptr ? *options.probe : default_probe;
    BlockSource& blocks = options.blocks != nullptr ? *options.blocks : default_blocks;

    const auto file = ReadFile::open(path);
    if (!file) return std::unexpected(file.error());
    auto head = file->withHdf5([&](FileId id) { return readSessionHead(id, display_text::pathText(path)); });
    if (!head) return std::unexpected(std::move(head.error()));

    for (uint32_t n = 0; n < head->device_count; ++n) {
      const std::string group = std::format("/devices/{}", n);
      const auto there = file->withHdf5([&](FileId id) { return openGroup(id, group).transform([](const Handle&) {}); });
      if (!there) return std::unexpected(there.error());
      auto device = readDevice(*file, group, options, probe, blocks);
      if (!device) return std::unexpected(std::format("device {}: {}", n, device.error()));
      head->session.devices.push_back(std::move(*device));
    }
    return std::move(head->session);
  } catch (const std::bad_alloc&) {
    return fail(std::format("out of memory reading '{}'", display_text::pathText(path)));
  }
}

}
