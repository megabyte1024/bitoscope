/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_run.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <algorithm>
#include <exception>
#include <expected>
#include <format>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <ostream>
#include <stop_token>
#include <string>
#include <syncstream>
#include <system_error>
#include <utility>
#include <vector>

#include "capture_allocator.h"
#include "capture_plan.h"
#include "cli_acquire.h"
#include "cli_args.h"
#include "cli_check_driver.h"
#include "cli_commands.h"
#include "cli_decode.h"
#include "cli_decoder_plugins.h"
#include "cli_exit_codes.h"
#include "cli_open.h"
#include "cli_output_check.h"
#include "cli_repeat.h"
#include "cli_trigger_file.h"
#include "cli_drivers.h"
#include "cli_firmware.h"
#include "cli_save.h"
#include "each_on_own_thread.h"
#include "hdf5_capture_writer.h"
#include "ipc_time_limits.h"
#include "numbers_as_text.h"
#include "path_text.h"
#include "pipe_driver_host.h"
#include "poll_waker.h"
#include "result_budget.h"
#include "run_stop.h"
#include "system_memory_probe.h"
#include "thrown_text.h"
#include "trigger_schema.h"
#include "watched_output.h"

namespace bitoscope::cli {

using display_text::pathOf;
using display_text::pathText;

namespace {

using namespace std::chrono_literals;

void printLine(std::ostream& stream, std::string_view line) {
  std::osyncstream(stream) << line << '\n' << std::flush;
}

int interruptedBeforeStart(const CliOptions& opts, const RunStop& stop, std::ostream& err) {
  printLine(err, std::format("bitoscope_cli: {}{}", stop.reason(),
                             opts.action == Action::Acquire ? " before capture was started; nothing was saved" : ""));
  return kExitFailed;
}

bool onlyPrints(const CliOptions& opts) {
  switch (opts.action) {
    case Action::Listen:
    case Action::Help:
    case Action::StartCapture:
    case Action::ListDevices:
    case Action::WatchDevices:
    case Action::ListProperties:
    case Action::CheckDriver:
    case Action::TriggerSchema:
      return true;
    case Action::Open:
      return opts.matches_to.empty();
    case Action::Acquire:
      return opts.output_file.empty();
    case Action::Stop:
    case Action::PwmStart:
    case Action::PwmStop:
    case Action::FlashFirmware:
    case Action::StartProgram:
      break;
  }
  return false;
}

int listDrivers(host::PipeDriverHost& host, const CliOptions& opts, const std::filesystem::path& directory,
                const std::filesystem::path& decoder_directory, const decoder_host::ClientOptions& decoder_client,
                std::ostream& out, std::ostream& err, RunStop& stop) {
  int code = kExitComplete;
  if (opts.driver.empty()) {
    const std::vector<decoder_host::ListedDecoderPlugin> plugins =
        decoder_host::listDecoderPlugins(decoder_directory, decoder_client, stop.token());
    if (stop.requested()) return interruptedBeforeStart(opts, stop, err);
    if (std::ranges::any_of(plugins, [](const auto& plugin) { return plugin.info.has_value(); })) {
      printLine(out, std::format("decoder plugins in {}:", pathText(decoder_directory)));
    }
    for (const auto& [name, info] : plugins) {
      if (info) {
        std::osyncstream(out) << describeDecoderPlugin(name, *info) << std::flush;
        continue;
      }
      printLine(err, std::format("bitoscope_cli: decoder plugin \"{}\" in {} could not list its decoders: {}", name,
                                 pathText(decoder_directory), info.error()));
      code = kExitFailed;
    }
  }
  std::vector<std::string> drivers;
  if (!opts.driver.empty()) {
    auto driver = selectDriver(host.drivers(), opts.driver, directory);
    if (!driver) {
      printLine(err, std::format("bitoscope_cli: {}", driver.error()));
      return kExitFailed;
    }
    drivers.push_back(*driver);
  } else {
    drivers = host.drivers();
    if (drivers.empty()) {
      printLine(err, std::format("bitoscope_cli: no drivers in {} (give driver directory with --driver-dir)",
                                 pathText(directory)));
      return kExitFailed;
    }
    std::string names;
    for (const std::string& driver : drivers) names += std::format("{}{}", names.empty() ? "" : ", ", driver);
    printLine(out, std::format("drivers in {}: {}", pathText(directory), names));
  }
  std::vector<std::future<std::expected<ipc::DeviceList, std::string>>> lists;
  for (const std::string& driver : drivers) {
    lists.push_back(std::async(std::launch::async, [&] { return host.listDevices(driver, {}, stop.token()); }));
  }
  for (size_t i = 0; i < drivers.size(); ++i) {
    const std::string& driver = drivers[i];
    const auto list = lists[i].get();
    if (stop.requested()) return interruptedBeforeStart(opts, stop, err);
    if (!list) {
      printLine(err, std::format("bitoscope_cli: driver \"{}\" could not list its devices: {}", driver, list.error()));
      code = kExitFailed;
      continue;
    }
    std::osyncstream(out) << describeDevices(driver, *list) << std::flush;
  }
  return code;
}

int listProperties(host::PipeDriverHost& host, const CliOptions& opts, const std::filesystem::path& directory,
                   std::ostream& out, std::ostream& err, RunStop& stop) {
  auto driver = selectDriver(host.drivers(), opts.driver, directory);
  if (!driver) {
    printLine(err, std::format("bitoscope_cli: {}", driver.error()));
    return kExitFailed;
  }
  auto list = host.listDevices(*driver, {}, stop.token());
  if (stop.requested()) return interruptedBeforeStart(opts, stop, err);
  if (!list) {
    printLine(err, std::format("bitoscope_cli: driver \"{}\" could not list its devices: {}", *driver, list.error()));
    return kExitFailed;
  }
  auto device = selectDevice(*list, *driver, opts.device);
  if (!device) {
    printLine(err, std::format("bitoscope_cli: {}", device.error()));
    return kExitFailed;
  }
  std::osyncstream(out) << describeDeviceProperties(*driver, *device) << std::flush;
  return kExitComplete;
}

constexpr uint64_t kWatchListAgainIntervalMs = 2000;

uint64_t steadyMs() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

int watchDevices(host::PipeDriverHost& host, const CliOptions& opts, const std::filesystem::path& directory,
                 std::ostream& out, std::ostream& err, RunStop& stop, uint64_t listAgainIntervalMs) {
  std::vector<std::string> drivers;
  if (!opts.driver.empty()) {
    auto driver = selectDriver(host.drivers(), opts.driver, directory);
    if (!driver) {
      printLine(err, std::format("bitoscope_cli: {}", driver.error()));
      return kExitFailed;
    }
    drivers.push_back(*driver);
  } else {
    drivers = host.drivers();
    if (drivers.empty()) {
      printLine(err, std::format("bitoscope_cli: no drivers in {} (give driver directory with --driver-dir)",
                                 pathText(directory)));
      return kExitFailed;
    }
  }
  auto ended = std::make_shared<std::atomic<bool>>(false);
  std::mutex watchers_mutex;
  std::vector<std::unique_ptr<host::DeviceWatcher>> watchers;
  const auto watch = [&](const std::string& driver) {
    host::DeviceWatcherEvents events;
    events.onDeviceAppeared = [&out, driver](const ipc::DeviceInfo& d) {
      if (d.unavailable != ipc::UnavailableReason::noAnswerYet) printLine(out, describeListedDevice(driver, d));
    };
    events.onDeviceChanged = events.onDeviceAppeared;
    events.onListed = [told = events.onDeviceAppeared](const ipc::DeviceList& list) {
      for (const ipc::DeviceInfo& d : list.devices) told(d);
    };
    events.onDeviceLost = [&out, driver](std::string_view id, std::string_view reason) {
      printLine(out, std::format("{}/{} lost: {}", driver, id, reason));
    };
    events.onLog = [&out, &err, driver](const ipc::LogEvent& e) {
      printLine(isErrorLog(e) ? err : out, formatLogLine(driver, e));
    };
    events.onEnded = [&err, ended](const host::WatchEnd& end) {
      printLine(err, std::format("bitoscope_cli: {}", end.message));
      ended->store(true);
    };
    auto watcher = host.watch(driver, std::move(events), {}, stop.token());
    if (watcher) {
      const std::lock_guard lock(watchers_mutex);
      watchers.push_back(std::move(*watcher));
      return;
    }
    if (stop.requested()) return;
    const auto list = host.listDevices(driver, {}, stop.token());
    if (stop.requested()) return;
    if (!list) {
      printLine(err, std::format("bitoscope_cli: driver \"{}\" could not list its devices: {}", driver, list.error()));
    } else if (list->supportsWatch) {
      printLine(err, std::format("bitoscope_cli: {}", watcher.error()));
    } else {
      std::string ids;
      for (const ipc::DeviceInfo& d : list->devices) ids += std::format("{}{}", ids.empty() ? "" : ", ", d.id);
      printLine(out, std::format("{}: does not watch for devices; found now: {}", driver,
                                 ids.empty() ? std::string("none") : ids));
    }
  };
  host::eachOnOwnThread(drivers, [&watch, &err](const std::string& driver) {
    try {
      watch(driver);
    } catch (const std::exception& e) {
      printLine(err, std::format("bitoscope_cli: driver \"{}\" cannot be watched: {}", driver, decoder_host::thrownText(e)));
    }
  });
  if (watchers.empty() && !stop.requested()) {
    printLine(err, "bitoscope_cli: no driver can watch for devices");
    return kExitFailed;
  }
  if (!stop.requested()) {
    printLine(out, opts.duration.count() > 0
                     ? std::format("watching for devices for {} s (Ctrl+C to stop)", opts.duration.count())
                     : std::string("watching for devices (Ctrl+C to stop)"));
  }
  const uint64_t until = opts.duration.count() > 0 ? steadyMs() + static_cast<uint64_t>(opts.duration.count()) * 1000
                                                   : UINT64_MAX;
  uint64_t listAgainAt = steadyMs() + listAgainIntervalMs;
  while (!stop.requested() && steadyMs() < until && !ended->load()) {
    if (steadyMs() >= listAgainAt) {
      for (auto& watcher : watchers) (void)watcher->listAgain();
      listAgainAt = steadyMs() + listAgainIntervalMs;
    }
    (void)stop.waitFor(50ms);
  }
  for (auto& watcher : watchers) watcher->stop();
  printLine(out, "stopped watching");
  return ended->load() ? kExitFailed : kExitComplete;
}

}

namespace {

std::expected<std::string, std::string> captureCheckAfterUpdate(const host::pipe::DriverDevice& session,
                                                                const std::shared_ptr<host::DeviceLink>& link,
                                                                const CaptureEvents& events, std::ostream& out,
                                                                std::ostream& err, RunStop& stop) {
  constexpr uint64_t kCheckSamples = 1'000'000;
  constexpr uint64_t kPreferredRateMilliHz = 10'000'000'000ull;
  constexpr uint64_t kLowestUsefulRateMilliHz = 1'000'000'000ull;
  constexpr uint32_t kCheckChannels = 4;

  auto la = acquisition::makeLaClient(session, *link);
  if (!la) return std::unexpected(la.error());
  const auto& rates = la->capabilities().supported_sample_rates_milli_hz;
  uint64_t rate = rates.empty() ? kPreferredRateMilliHz : rates.front();
  if (std::ranges::find(rates, kPreferredRateMilliHz) != rates.end()) {
    rate = kPreferredRateMilliHz;
  } else if (const auto usable = std::ranges::find_if(rates, [&](uint64_t r) { return r >= kLowestUsefulRateMilliHz; });
             usable != rates.end()) {
    rate = *usable;
  }
  const uint32_t channels = (std::min)(kCheckChannels, la->capabilities().num_channels);
  if (channels == 0) return std::unexpected("analyzer offers no channels");

  CliOptions check;
  check.action = Action::Acquire;
  check.sample_rate_milli_hz = rate;
  check.channel_mask = (1u << channels) - 1;
  check.total_samples = kCheckSamples;

  bitoscope::capture::SystemMemoryProbe probe;
  bitoscope::capture::SystemBlockSource blocks;
  AcquireSeams seams{probe, blocks};
  seams.samples_per_window = windowSizeForCapture(check);
  seams.now_ms = steadyMs;
  seams.sleep_ms = [&stop](uint64_t ms) { (void)stop.waitFor(std::chrono::milliseconds(ms)); };
  seams.abandon = stop.token();
  seams.err = &err;
  seams.driver_closed = [link] { return link->closedReason(); };
  seams.device_lost = [link] { return link->deviceLostReason(); };
  seams.capture_ended = [&events](uint64_t capture_id) { return events.ended(capture_id); };
  const auto checked = checkCaptureAfterUpdate(check, session, *link, out, seams);
  if (!checked) return std::unexpected(checked.error());
  return std::format("capture check passed: {} samples on {} channels at {}",
                     bitoscope::capture::plan_detail::withThousands(kCheckSamples), channels,
                     display_text::formatFrequency(rate));
}

int runCommand(std::span<const std::string_view> args, const CliEnvironment& environment, std::ostream& raw_out,
               std::ostream& raw_err, TerminalLine& terminal, const WatchedOutput& watched_out) {
  CaptureEvents events;
  FirmwareEvents firmware_events;
  PollWaker poll_waker;
  std::osyncstream out(raw_out);
  std::osyncstream err(raw_err);
  out.rdbuf()->set_emit_on_sync(true);
  err.rdbuf()->set_emit_on_sync(true);
  auto parsed = parseArgs(args);
  if (!parsed.has_value()) {
    err << "bitoscope_cli: " << parsed.error() << "\n\n" << usageText() << std::flush;
    return kExitUsage;
  }
  const auto nobody_reads = [&watched_out, printing_is_all = onlyPrints(*parsed)] {
    return printing_is_all && watched_out.failed();
  };
  RunStop stop(environment.interrupted, environment.clear_interrupt,
               environment.look_for_stop_every_for_test.value_or(RunStop::kLookEvery), nobody_reads);
  const auto refused = [&](int code, std::string_view text) {
    if (stop.requested()) return interruptedBeforeStart(*parsed, stop, raw_err);
    err << "bitoscope_cli: " << text << std::endl;
    return code;
  };
  for (const auto& [option, folder] : {std::pair("--decoder-dir", parsed->decoder_dir),
                                       std::pair("--decoder-script-dir", parsed->decoder_script_dir.value_or("."))}) {
    std::error_code ignored;
    if (folder.empty() || std::filesystem::is_directory(pathOf(folder), ignored)) continue;
    return refused(kExitUsage, std::format("{}: there is no folder '{}'", option, folder));
  }
  const std::filesystem::path decoder_directory = decoderDirectory(parsed->decoder_dir, environment.executable);
  decoder_host::ClientOptions decoder_client;
  decoder_client.on_log = [&raw_err](std::string_view line) { printLine(raw_err, line); };
  decoder_client.memory_limit_mib = environment.decoder_memory_limit_mib;
  decoder_host::PluginDecoderOptions decoder_options;
  decoder_options.before_feed = environment.before_decode_feed_for_test;
  if (environment.decode_ring_limit_for_test) {
    decoder_options.job.max_ring_bytes_per_channel = *environment.decode_ring_limit_for_test;
  }
  RunDecoders run_decoders({decoder_directory, parsed->decoder_plugin, parsed->decoder_script_dir},
                           decoder_client, std::move(decoder_options), stop.token());
  const DecoderSource decoder_source = [&run_decoders] { return run_decoders.registry(); };
  if (parsed->action == Action::Acquire) {
    if (const auto loaded = loadTriggerFile(*parsed, decoder_source); !loaded.has_value()) {
      return refused(loaded.error().code, loaded.error().text);
    }
  }
  const CliOptions& opts = *parsed;
  bitoscope::capture::SystemMemoryProbe system_probe;
  bitoscope::capture::MemoryProbe& probe =
      environment.probe_for_test != nullptr ? *environment.probe_for_test : system_probe;
  const auto most_result_bytes = [&probe]() -> uint64_t {
    namespace ag = bitoscope::annotation_groups;
    const auto free = probe.freePhysicalBytes();
    return ag::decoderBudgetBytes(ag::budgetMibFromEnvironment(), 0, free ? std::optional(*free) : std::nullopt);
  };
  std::unique_ptr<decoder_host::TriggerDecoders> trigger_decoders;
  if (opts.action == Action::Acquire && opts.trigger && opts.trigger->row && firstDecodedStep(*opts.trigger->row)) {
    auto made = run_decoders.forTrigger();
    if (!made) return refused(made.error().code, made.error().text);
    trigger_decoders = std::move(*made);
  }

  if (opts.action == Action::Help) {
    out << usageText() << std::flush;
    return kExitComplete;
  }
  if (opts.action == Action::TriggerSchema) {
    out << trigger_file::triggerSchema() << std::flush;
    return kExitComplete;
  }
  if (opts.action == Action::Open) {
    return runOpen(opts, OpenSeams{raw_out, raw_err, stop, decoder_source, most_result_bytes});
  }
  if (opts.action == Action::CheckDriver) {
    return checkDriver(opts.check_driver, out, err, stop, environment.inactivity_timeout_ms_for_test);
  }

  if (opts.action == Action::Acquire) {
    const auto target = opts.repeat ? checkRepeatOutput(opts) : checkOutputTarget(opts);
    if (!target.has_value()) return refused(kExitFailed, target.error());
  }

  const uint32_t samples_per_window = windowSizeForCapture(opts);

  std::vector<ConfiguredDecoder> decoders;
  if (opts.action == Action::Acquire && !opts.decoders.empty()) {
    const auto registry = run_decoders.registry();
    if (!registry) return refused(registry.error().code, registry.error().text);
    auto validated = validateDecoders(opts, **registry, samples_per_window);
    if (!validated.has_value()) return refused(kExitUsage, validated.error());
    if (auto classes = resolveAnnotationFilter(opts.annotation_classes, *validated); !classes.has_value()) {
      return refused(kExitUsage, classes.error());
    }
    for (const std::string& warning : decoderWindowWarnings(*validated)) {
      err << "bitoscope_cli: warning: " << warning << std::endl;
    }
    decoders = std::move(*validated);
  }
  const auto interrupted = [&stop] { return stop.requested(); };
  if (trigger_decoders) {
    bitoscope::capture::SystemBlockSource blocks;
    AcquireSeams seams{probe, blocks};
    seams.samples_per_window = samples_per_window;
    seams.trigger_decoders = trigger_decoders.get();
    seams.abandon = stop.token();
    if (const auto checked = checkTriggerDecoders(opts, seams); !checked) {
      return refused(kExitUsage, std::format("{}: {}", opts.trigger_file, checked.error()));
    }
  }

  const std::filesystem::path directory = driverDirectory(opts.driver_dir, environment.executable);
  host::PipeDriverHostOptions host_options;
  host_options.driverDirectory = directory;
  static_assert(ipc::kStartLimit == 30s, "help of --wait-s says 30");
  if (opts.wait) host_options.startTimeout = *opts.wait;
  host_options.onStderrLine = [&raw_err](std::string_view line) { printLine(raw_err, line); };
  host_options.onLog = [&raw_out, &raw_err](std::string_view driver_device_id, const ipc::LogEvent& event) {
    printLine(isErrorLog(event) ? raw_err : raw_out, formatLogLine(driver_device_id, event));
  };
  host_options.onOpenProgress = [&raw_out](std::string_view driver_device_id, const ipc::OpenProgress& progress) {
    printLine(raw_out, describeOpenProgress(driver_device_id, progress));
  };
  host_options.onFacetEvent = [&events, &firmware_events, &poll_waker](std::string_view,
                                                                      const ipc::FacetEvent& event) {
    events.onFacetEvent(event);
    firmware_events.onFacetEvent(event);
    poll_waker.wake();
  };
  host::PipeDriverHost driver_host(std::move(host_options));

  if (opts.action == Action::Listen || opts.action == Action::ListDevices) {
    return listDrivers(driver_host, opts, directory, decoder_directory, decoder_client, raw_out, raw_err, stop);
  }
  if (opts.action == Action::WatchDevices) {
    return watchDevices(driver_host, opts, directory, raw_out, raw_err, stop,
                        environment.list_again_interval_ms_for_test.value_or(kWatchListAgainIntervalMs));
  }
  if (opts.action == Action::ListProperties) {
    return listProperties(driver_host, opts, directory, raw_out, raw_err, stop);
  }

  auto opened = openDevice(driver_host, opts.driver, opts.device, directory, stop.token());
  if (!opened || stop.requested()) return refused(kExitFailed, opened ? std::string() : opened.error());
  std::shared_ptr<host::DeviceLink> link = opened->link;
  const host::pipe::DriverDevice device = std::move(opened->session);
  const auto driver_closed = [&link] { return link->closedReason(); };

  if (opts.action == Action::Acquire) {
    bitoscope::capture::SystemBlockSource blocks;
    AcquireSeams seams{probe, blocks};
    seams.samples_per_window = samples_per_window;
    seams.now_ms = steadyMs;
    seams.sleep_ms = [&poll_waker, &stop](uint64_t ms) {
      poll_waker.sleepFor(ms);
      (void)stop.requested();
    };
    seams.abandon = stop.token();
    const std::stop_callback wakes_poll(stop.token(), [&poll_waker] { poll_waker.wake(); });
    seams.err = &err;
    seams.terminal = &terminal;
    seams.stderr_columns = environment.stderr_columns;
    seams.driver_closed = driver_closed;
    seams.device_lost = [&link] { return link->deviceLostReason(); };
    seams.capture_ended = [&events](uint64_t capture_id) { return events.ended(capture_id); };
    seams.trigger_decoders = trigger_decoders.get();
    if (environment.inactivity_timeout_ms_for_test) {
      seams.inactivity_timeout_ms = *environment.inactivity_timeout_ms_for_test;
    }
    seams.for_test.ring_geometry = environment.ring_geometry_for_test;

    const auto make_writer = [&environment, &opts, &stop](const std::string& path)
        -> std::shared_ptr<bitoscope::capture::CaptureWriter> {
      if (environment.writer_for_test != nullptr) {
        return {std::shared_ptr<void>(), environment.writer_for_test};
      }
      bitoscope::hdf5::Hdf5WriterOptions writer_options;
      writer_options.gzip_level = opts.gzip_level.value_or(writer_options.gzip_level);
      const auto unless_stopped = [token = stop.token()](uint64_t) -> std::expected<void, std::string> {
        if (token.stop_requested()) return std::unexpected("interrupted (Ctrl+C)");
        return {};
      };
      writer_options.before_deflate = unless_stopped;
      writer_options.after_channel = unless_stopped;
      return std::make_shared<bitoscope::hdf5::Hdf5CaptureWriter>(path, writer_options);
    };

    const FinishSeams finish{.interrupted = interrupted,
                             .interrupted_by = [&stop] { return stop.reason(); },
                             .stop = stop.token(),
                             .most_result_bytes = most_result_bytes,
                             .before_store_for_test = environment.before_annotation_collect_for_test,
                             .err = &raw_err};
    if (opts.repeat) {
      RepeatSeams repeat;
      repeat.make_writer = make_writer;
      repeat.wait_unless_stopped = [&stop](std::chrono::milliseconds most) { (void)stop.waitFor(most); };
      repeat.decoders = decoders;
      repeat.finish = finish;
      repeat.on_result = environment.on_result_for_test;
      return runRepeat(opts, device, *link, out, seams, repeat);
    }

    const auto acquired = runAcquire(opts, device, *link, out, seams);
    if (!acquired.has_value()) {
      err << "bitoscope_cli: " << acquired.error() << std::endl;
      return kExitFailed;
    }
    if (const auto interrupted_late = interruptedDuringStop(finish)) {
      err << "bitoscope_cli: " << *interrupted_late << std::endl;
      return kExitFailed;
    }
    if (environment.on_result_for_test) environment.on_result_for_test(*acquired);
    const std::shared_ptr<bitoscope::capture::CaptureWriter> writer =
        opts.output_file.empty() ? nullptr : make_writer(opts.output_file);
    const auto saved = finishAcquisition(opts, *acquired, device, writer.get(), out, decoders, finish);
    if (!saved.has_value()) {
      err << "bitoscope_cli: " << saved.error().text << std::endl;
      return kExitFailed;
    }
    return exitCodeFor(*acquired);
  }

  if (opts.action == Action::FlashFirmware || opts.action == Action::StartProgram) {
    FirmwareSeams firmware_seams;
    firmware_seams.interrupted = interrupted;
    firmware_seams.clear_interrupt = [&stop] { stop.forget(); };
    firmware_seams.wait_unless_stopped = [&stop](std::chrono::milliseconds most) { (void)stop.waitFor(most); };
    firmware_seams.driver_closed = driver_closed;
    if (opts.action == Action::StartProgram) {
      return runStartProgram(device, *link, firmware_events, out, err, firmware_seams);
    }
    firmware_seams.end_waits_when_stopped = [&](const std::function<void()>& work) {
      const std::stop_callback ends(stop.token(), [&link] { link->endWaits(); });
      work();
    };
    firmware_seams.reopen = [&](std::string_view device_id) -> std::expected<host::pipe::DriverDevice, std::string> {
      link->close();
      auto reopened = openDevice(driver_host, opts.driver, device_id.empty() ? std::string_view(opts.device) : device_id,
                                 directory, stop.token());
      if (!reopened) return std::unexpected(std::move(reopened.error()));
      link = std::move(reopened->link);
      return std::move(reopened->session);
    };
    firmware_seams.capture_check = [&](const host::pipe::DriverDevice& reopened) {
      return captureCheckAfterUpdate(reopened, link, events, out, err, stop);
    };
    return runFlashFirmware(opts, device, *link, firmware_events, out, err, firmware_seams);
  }

  const auto hold = [&] {
    const auto deadline = opts.duration.count() > 0 ? std::chrono::steady_clock::now() + opts.duration
                                                    : std::chrono::steady_clock::time_point::max();
    while (!stop.requested() && std::chrono::steady_clock::now() < deadline) {
      if (const auto ended = events.latest()) {
        if (ended->reason == ipc::la::EndReason::sampleLimitReached) {
          printLine(raw_out, std::format("capture ended by itself: {}", describeCaptureEnd(*ended)));
        }
        return;
      }
      if (driver_closed()) return;
      (void)stop.waitFor(50ms);
    }
  };
  StartCaptureSeams capture_seams;
  capture_seams.create_ring = acquisition::createHostRing;
  capture_seams.new_capture_id = acquisition::randomCaptureId;
  capture_seams.ring_geometry_for_test = environment.ring_geometry_for_test;
  capture_seams.driver_closed = driver_closed;
  capture_seams.capture_ended = [&events](uint64_t capture_id) { return events.ended(capture_id); };
  const auto result = runAction(opts, device, *link, out, hold, capture_seams);
  if (!result.has_value()) {
    err << "bitoscope_cli: " << result.error() << std::endl;
    return kExitFailed;
  }
  return kExitComplete;
}

}

int runCli(std::span<const std::string_view> args, const CliEnvironment& environment) {
  TerminalLine terminal(environment.err->rdbuf());
  WatchedOutput watched_out(environment.out->rdbuf(), terminal);
  WatchedOutput watched_err(environment.err->rdbuf(), terminal);
  std::ostream out(&watched_out);
  std::ostream err(&watched_err);
  const int code = runCommand(args, environment, out, err, terminal, watched_out);
  out << std::flush;
  if (!watched_out.failed()) return code;
  printLine(err, "bitoscope_cli: output could not be written (is disk full?)");
  return kExitFailed;
}

}
