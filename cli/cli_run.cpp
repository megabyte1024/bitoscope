/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_run.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <stop_token>
#include <string>
#include <string_view>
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
#include "cli_devices.h"
#include "cli_drivers.h"
#include "cli_exit_codes.h"
#include "cli_firmware.h"
#include "cli_open.h"
#include "cli_output_check.h"
#include "cli_print.h"
#include "cli_repeat.h"
#include "cli_save.h"
#include "cli_trigger_file.h"
#include "hdf5_capture_writer.h"
#include "ipc_time_limits.h"
#include "live_capture_end.h"
#include "numbers_as_text.h"
#include "pipe_driver_host.h"
#include "poll_waker.h"
#include "result_budget.h"
#include "run_stop.h"
#include "system_memory_probe.h"
#include "trigger_schema.h"
#include "typed_path.h"
#include "watched_output.h"

namespace bitoscope::cli {

using typed_text::pathOf;

namespace {

using namespace std::chrono_literals;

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

struct Opened {
  const host::PipeDriverHost& host;
  std::shared_ptr<host::DeviceLink> link;
  host::pipe::DriverDevice device;
};

class CommandRun {
 public:
  CommandRun(CliOptions opts, const CliEnvironment& environment, std::ostream& raw_out, std::ostream& raw_err,
             TerminalLine& terminal, const WatchedOutput& watched_out);

  int run();

 private:
  decoder_host::ClientOptions decoderClient() const;
  decoder_host::PluginDecoderOptions decoderOptions() const;

  int refused(int code, std::string_view text);
  int refused(const Refusal& refusal) { return refused(refusal.code, refusal.text); }

  std::expected<void, Refusal> checkFolders() const;
  std::expected<void, Refusal> prepareAcquisition();
  std::expected<void, Refusal> prepareDecoders();

  host::PipeDriverHostOptions hostOptions();
  int onDevice(int (CommandRun::*work)(Opened&));

  int acquire(Opened& opened);
  int updateFirmware(Opened& opened);
  int act(Opened& opened);
  void holdLiveCapture(const Opened& opened);

  AcquireSeams acquireSeams();
  void setDeviceSeams(AcquireSeams& seams, const std::shared_ptr<host::DeviceLink>& link);
  FinishSeams finishSeams();
  std::shared_ptr<capture::CaptureWriter> writerFor(const std::string& path) const;
  std::expected<std::string, std::string> checkCaptureAfterFirmware(const host::pipe::DriverDevice& device,
                                                                    const std::shared_ptr<host::DeviceLink>& link);
  uint64_t mostResultBytes();
  DevicesRun devicesRun() { return {opts_, driver_directory_, raw_out_, raw_err_, stop_}; }

  const CliEnvironment& environment_;
  CliOptions opts_;
  std::ostream& raw_out_;
  std::ostream& raw_err_;
  std::osyncstream out_{raw_out_};
  std::osyncstream err_{raw_err_};
  TerminalLine& terminal_;
  CaptureEvents events_;
  FirmwareEvents firmware_events_;
  PollWaker poll_waker_;
  RunStop stop_;
  const std::filesystem::path driver_directory_;
  const std::filesystem::path decoder_directory_;
  decoder_host::ClientOptions decoder_client_;
  RunDecoders run_decoders_;
  capture::SystemMemoryProbe system_probe_;
  capture::MemoryProbe& probe_;
  capture::SystemBlockSource blocks_;
  std::unique_ptr<decoder_host::TriggerDecoders> trigger_decoders_;
  std::vector<ConfiguredDecoder> decoders_;
};

CommandRun::CommandRun(CliOptions opts, const CliEnvironment& environment, std::ostream& raw_out, std::ostream& raw_err,
                       TerminalLine& terminal, const WatchedOutput& watched_out)
    : environment_(environment), opts_(std::move(opts)), raw_out_(raw_out), raw_err_(raw_err), terminal_(terminal),
      stop_(environment.interrupted, environment.clear_interrupt,
            environment.look_for_stop_every_for_test.value_or(RunStop::kLookEvery),
            [&watched_out, printing_is_all = onlyPrints(opts_)] { return printing_is_all && watched_out.failed(); }),
      driver_directory_(driverDirectory(opts_.driver_dir, environment.executable)),
      decoder_directory_(decoderDirectory(opts_.decoder_dir, environment.executable)),
      decoder_client_(decoderClient()),
      run_decoders_({decoder_directory_, opts_.decoder_plugin, opts_.decoder_script_dir}, decoder_client_, decoderOptions(),
                    stop_.token()),
      probe_(environment.probe_for_test != nullptr ? *environment.probe_for_test : system_probe_) {
  out_.rdbuf()->set_emit_on_sync(true);
  err_.rdbuf()->set_emit_on_sync(true);
}

decoder_host::ClientOptions CommandRun::decoderClient() const {
  decoder_host::ClientOptions client;
  client.on_log = [&err = raw_err_](std::string_view line) { printLine(err, line); };
  client.memory_limit_mib = environment_.decoder_memory_limit_mib;
  return client;
}

decoder_host::PluginDecoderOptions CommandRun::decoderOptions() const {
  decoder_host::PluginDecoderOptions options;
  options.before_feed = environment_.before_decode_feed_for_test;
  if (environment_.decode_ring_limit_for_test) {
    options.job.max_ring_bytes_per_channel = *environment_.decode_ring_limit_for_test;
  }
  return options;
}

int CommandRun::refused(int code, std::string_view text) {
  if (stop_.requested()) return interruptedBeforeStart(opts_, stop_, raw_err_);
  err_ << "bitoscope_cli: " << text << std::endl;
  return code;
}

int CommandRun::run() {
  if (const auto there = checkFolders(); !there) return refused(there.error());
  switch (opts_.action) {
    case Action::Help:
      out_ << usageText() << std::flush;
      return kExitComplete;
    case Action::TriggerSchema:
      out_ << trigger_file::triggerSchema() << std::flush;
      return kExitComplete;
    case Action::Open:
      return runOpen(opts_, OpenSeams{raw_out_, raw_err_, stop_, [this] { return run_decoders_.registry(); },
                                      [this] { return mostResultBytes(); }});
    case Action::CheckDriver:
      return checkDriver(opts_.check_driver, out_, err_, stop_, environment_.inactivity_timeout_ms_for_test);
    case Action::Listen:
    case Action::ListDevices: {
      host::PipeDriverHost host(hostOptions());
      return listDrivers(host, devicesRun(), decoder_directory_, decoder_client_);
    }
    case Action::WatchDevices: {
      host::PipeDriverHost host(hostOptions());
      const auto& for_test = environment_.list_again_interval_ms_for_test;
      return watchDevices(host, devicesRun(), for_test ? std::chrono::milliseconds(*for_test) : kWatchListsAgainEvery);
    }
    case Action::ListProperties: {
      host::PipeDriverHost host(hostOptions());
      return listProperties(host, devicesRun());
    }
    case Action::Acquire:
      if (const auto prepared = prepareAcquisition(); !prepared) return refused(prepared.error());
      return onDevice(&CommandRun::acquire);
    case Action::FlashFirmware:
    case Action::StartProgram:
      return onDevice(&CommandRun::updateFirmware);
    case Action::StartCapture:
    case Action::Stop:
    case Action::PwmStart:
    case Action::PwmStop:
      break;
  }
  return onDevice(&CommandRun::act);
}

std::expected<void, Refusal> CommandRun::checkFolders() const {
  for (const auto& [option, folder] : {std::pair("--decoder-dir", opts_.decoder_dir),
                                       std::pair("--decoder-script-dir", opts_.decoder_script_dir.value_or("."))}) {
    std::error_code ignored;
    if (folder.empty() || std::filesystem::is_directory(pathOf(folder), ignored)) continue;
    return std::unexpected(Refusal{kExitUsage, std::format("{}: there is no folder '{}'", option, folder)});
  }
  return {};
}

std::expected<void, Refusal> CommandRun::prepareAcquisition() {
  if (const auto loaded = loadTriggerFile(opts_, [this] { return run_decoders_.registry(); }); !loaded) {
    return std::unexpected(loaded.error());
  }
  if (opts_.trigger && opts_.trigger->row && firstDecodedStep(*opts_.trigger->row)) {
    auto made = run_decoders_.forTrigger();
    if (!made) return std::unexpected(made.error());
    trigger_decoders_ = std::move(*made);
  }
  const auto target = opts_.repeat ? checkRepeatOutput(opts_) : checkOutputTarget(opts_);
  if (!target) return std::unexpected(Refusal{kExitFailed, target.error()});
  if (!opts_.decoders.empty()) {
    if (auto prepared = prepareDecoders(); !prepared) return prepared;
  }
  if (!trigger_decoders_) return {};
  if (const auto checked = checkTriggerDecoders(opts_, acquireSeams()); !checked) {
    return std::unexpected(Refusal{kExitUsage, std::format("{}: {}", opts_.trigger_file, checked.error())});
  }
  return {};
}

std::expected<void, Refusal> CommandRun::prepareDecoders() {
  const auto registry = run_decoders_.registry();
  if (!registry) return std::unexpected(registry.error());
  auto validated = validateDecoders(opts_, **registry, windowSizeForCapture(opts_));
  if (!validated) return std::unexpected(Refusal{kExitUsage, validated.error()});
  if (auto classes = resolveAnnotationFilter(opts_.annotation_classes, *validated); !classes) {
    return std::unexpected(Refusal{kExitUsage, classes.error()});
  }
  for (const std::string& warning : decoderWindowWarnings(*validated)) {
    err_ << "bitoscope_cli: warning: " << warning << std::endl;
  }
  decoders_ = std::move(*validated);
  return {};
}

host::PipeDriverHostOptions CommandRun::hostOptions() {
  host::PipeDriverHostOptions options;
  options.driverDirectory = driver_directory_;
  static_assert(ipc::kStartLimit == 30s, "help of --wait-s says 30");
  if (opts_.wait) options.startTimeout = *opts_.wait;
  options.onStderrLine = [this](std::string_view line) { printLine(raw_err_, line); };
  options.onLog = [this](std::string_view driver_device_id, const ipc::LogEvent& event) {
    printLine(isErrorLog(event) ? raw_err_ : raw_out_, formatLogLine(driver_device_id, event));
  };
  options.onOpenProgress = [this](std::string_view driver_device_id, const ipc::OpenProgress& progress) {
    printLine(raw_out_, describeOpenProgress(driver_device_id, progress));
  };
  options.onFacetEvent = [this](std::string_view, const ipc::FacetEvent& event) {
    events_.onFacetEvent(event);
    firmware_events_.onFacetEvent(event);
    poll_waker_.wake();
  };
  return options;
}

int CommandRun::onDevice(int (CommandRun::*work)(Opened&)) {
  const host::PipeDriverHost host(hostOptions());
  auto found = openDevice(host, opts_.driver, opts_.device, driver_directory_, stop_.token());
  if (!found || stop_.requested()) return refused(kExitFailed, found ? std::string() : found.error());
  Opened opened{host, std::move(found->link), std::move(found->session)};
  return (this->*work)(opened);
}

uint64_t CommandRun::mostResultBytes() {
  namespace ag = annotation_groups;
  const auto free = probe_.freePhysicalBytes();
  return ag::decoderBudgetBytes(ag::budgetMibFromEnvironment(), 0, free ? std::optional(*free) : std::nullopt);
}

AcquireSeams CommandRun::acquireSeams() {
  AcquireSeams seams{probe_, blocks_};
  seams.samples_per_window = windowSizeForCapture(opts_);
  seams.trigger_decoders = trigger_decoders_.get();
  seams.abandon = stop_.token();
  return seams;
}

void CommandRun::setDeviceSeams(AcquireSeams& seams, const std::shared_ptr<host::DeviceLink>& link) {
  seams.abandon = stop_.token();
  seams.err = &err_;
  seams.driver_closed = [link] { return link->closedReason(); };
  seams.device_lost = [link] { return link->deviceLostReason(); };
  seams.capture_ended = [this](uint64_t capture_id) { return events_.ended(capture_id); };
}

FinishSeams CommandRun::finishSeams() {
  return {.interrupted = [this] { return stop_.requested(); },
          .interrupted_by = [this] { return stop_.reason(); },
          .stop = stop_.token(),
          .most_result_bytes = [this] { return mostResultBytes(); },
          .before_store_for_test = environment_.before_annotation_collect_for_test,
          .err = &raw_err_};
}

std::shared_ptr<capture::CaptureWriter> CommandRun::writerFor(const std::string& path) const {
  if (environment_.writer_for_test != nullptr) return {std::shared_ptr<void>(), environment_.writer_for_test};
  hdf5::Hdf5WriterOptions options;
  options.gzip_level = opts_.gzip_level.value_or(options.gzip_level);
  const auto unless_stopped = [token = stop_.token()](uint64_t) -> std::expected<void, std::string> {
    if (token.stop_requested()) return std::unexpected("interrupted (Ctrl+C)");
    return {};
  };
  options.before_deflate = unless_stopped;
  options.after_channel = unless_stopped;
  return std::make_shared<hdf5::Hdf5CaptureWriter>(path, options);
}

int CommandRun::acquire(Opened& opened) {
  AcquireSeams seams = acquireSeams();
  setDeviceSeams(seams, opened.link);
  seams.sleep_ms = [this](uint64_t ms) {
    poll_waker_.sleepFor(ms);
    (void)stop_.requested();
  };
  const std::stop_callback wakes_poll(stop_.token(), [this] { poll_waker_.wake(); });
  seams.terminal = &terminal_;
  seams.stderr_columns = environment_.stderr_columns;
  if (environment_.inactivity_timeout_ms_for_test) {
    seams.inactivity_timeout_ms = *environment_.inactivity_timeout_ms_for_test;
  }
  seams.for_test.ring_geometry = environment_.ring_geometry_for_test;

  const FinishSeams finish = finishSeams();
  if (opts_.repeat) {
    RepeatSeams repeat;
    repeat.make_writer = [this](const std::string& path) { return writerFor(path); };
    repeat.wait_unless_stopped = [this](std::chrono::milliseconds most) { (void)stop_.waitFor(most); };
    repeat.decoders = decoders_;
    repeat.finish = finish;
    repeat.on_result = environment_.on_result_for_test;
    return runRepeat(opts_, opened.device, *opened.link, out_, seams, repeat);
  }

  const auto failed = [this](std::string_view why) {
    err_ << "bitoscope_cli: " << why << std::endl;
    return kExitFailed;
  };
  const auto acquired = runAcquire(opts_, opened.device, *opened.link, out_, seams);
  if (!acquired) return failed(acquired.error());
  if (const auto interrupted_late = interruptedDuringStop(finish)) return failed(*interrupted_late);
  if (environment_.on_result_for_test) environment_.on_result_for_test(*acquired);
  const std::shared_ptr<capture::CaptureWriter> writer = opts_.output_file.empty() ? nullptr : writerFor(opts_.output_file);
  const auto saved = finishAcquisition(opts_, *acquired, opened.device, writer.get(), out_, decoders_, finish);
  if (!saved) return failed(saved.error().text);
  return exitCodeFor(*acquired);
}

std::expected<std::string, std::string> CommandRun::checkCaptureAfterFirmware(const host::pipe::DriverDevice& device,
                                                                              const std::shared_ptr<host::DeviceLink>& link) {
  constexpr uint64_t kCheckSamples = 1'000'000;
  constexpr uint64_t kPreferredRateMilliHz = 10'000'000'000ull;
  constexpr uint64_t kLowestUsefulRateMilliHz = 1'000'000'000ull;
  constexpr uint32_t kCheckChannels = 4;

  auto la = acquisition::makeLaClient(device, *link);
  if (!la) return std::unexpected(la.error());
  const auto& rates = la->capabilities().supported_sample_rates_milli_hz;
  uint64_t rate = rates.empty() ? kPreferredRateMilliHz : rates.front();
  if (std::ranges::contains(rates, kPreferredRateMilliHz)) {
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

  AcquireSeams seams{system_probe_, blocks_};
  seams.samples_per_window = windowSizeForCapture(check);
  setDeviceSeams(seams, link);
  seams.sleep_ms = [this](uint64_t ms) { (void)stop_.waitFor(std::chrono::milliseconds(ms)); };
  const auto checked = checkCaptureAfterUpdate(check, device, *link, out_, seams);
  if (!checked) return std::unexpected(checked.error());
  return std::format("capture check passed: {} samples on {} channels at {}", display_text::withThousands(kCheckSamples),
                     channels, display_text::formatFrequency(rate));
}

int CommandRun::updateFirmware(Opened& opened) {
  FirmwareSeams seams;
  seams.interrupted = [this] { return stop_.requested(); };
  seams.clear_interrupt = [this] { stop_.forget(); };
  seams.wait_unless_stopped = [this](std::chrono::milliseconds most) { (void)stop_.waitFor(most); };
  seams.driver_closed = [&opened] { return opened.link->closedReason(); };
  if (opts_.action == Action::StartProgram) {
    return runStartProgram(opened.device, *opened.link, firmware_events_, out_, err_, seams);
  }
  seams.end_waits_when_stopped = [this, &opened](const std::function<void()>& work) {
    const std::stop_callback ends(stop_.token(), [&opened] { opened.link->endWaits(); });
    work();
  };
  seams.reopen = [this, &opened](std::string_view device_id) -> std::expected<host::pipe::DriverDevice, std::string> {
    opened.link->close();
    auto reopened = openDevice(opened.host, opts_.driver, device_id.empty() ? std::string_view(opts_.device) : device_id,
                               driver_directory_, stop_.token());
    if (!reopened) return std::unexpected(std::move(reopened.error()));
    opened.link = std::move(reopened->link);
    return std::move(reopened->session);
  };
  seams.capture_check = [this, &opened](const host::pipe::DriverDevice& reopened) {
    return checkCaptureAfterFirmware(reopened, opened.link);
  };
  return runFlashFirmware(opts_, opened.device, *opened.link, firmware_events_, out_, err_, seams);
}

void CommandRun::holdLiveCapture(const Opened& opened) {
  using Clock = std::chrono::steady_clock;
  const auto deadline = opts_.duration.count() > 0 ? Clock::now() + opts_.duration : Clock::time_point::max();
  while (!stop_.requested() && Clock::now() < deadline) {
    if (const auto ended = events_.latest()) {
      if (ended->reason == ipc::la::EndReason::sampleLimitReached) {
        printLine(raw_out_, std::format("capture ended by itself: {}", describeCaptureEnd(*ended)));
      }
      return;
    }
    if (opened.link->closedReason()) return;
    (void)stop_.waitFor(50ms);
  }
}

int CommandRun::act(Opened& opened) {
  StartCaptureSeams seams;
  seams.create_ring = acquisition::createHostRing;
  seams.new_capture_id = acquisition::randomCaptureId;
  seams.ring_geometry_for_test = environment_.ring_geometry_for_test;
  seams.driver_closed = [&opened] { return opened.link->closedReason(); };
  seams.capture_ended = [this](uint64_t capture_id) { return events_.ended(capture_id); };
  const auto result = runAction(opts_, opened.device, *opened.link, out_, [this, &opened] { holdLiveCapture(opened); }, seams);
  if (result) return kExitComplete;
  err_ << "bitoscope_cli: " << result.error() << std::endl;
  return kExitFailed;
}

int runCommand(std::span<const std::string_view> args, const CliEnvironment& environment, std::ostream& out, std::ostream& err,
               TerminalLine& terminal, const WatchedOutput& watched_out) {
  auto parsed = parseArgs(args);
  if (parsed) return CommandRun(std::move(*parsed), environment, out, err, terminal, watched_out).run();
  std::osyncstream(err) << "bitoscope_cli: " << parsed.error() << "\n\n" << usageText() << std::flush;
  return kExitUsage;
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
