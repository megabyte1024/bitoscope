/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_repeat.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <utility>

#include "cli_output_check.h"
#include "path_text.h"
#include "repeat_limits.h"
#include "save_name.h"
#include "typed_path.h"

namespace bitoscope::cli {

namespace {

struct Tally {
  uint64_t captured = 0;
  uint64_t failed = 0;
  uint32_t failed_in_row = 0;
  uint64_t last_number = 0;
  bool error = false;
  bool memory_short = false;
};

enum class Next { Go, Wait, End };

std::expected<std::string, std::string> nextOutput(const CliOptions& opts, Tally& tally) {
  const auto next = save_name::nextNumberedFile(typed_text::pathOf(opts.output_file), tally.last_number);
  if (!next) return std::unexpected(next.error());
  return display_text::pathText(next->path);
}

Next captureOnce(const CliOptions& opts, uint64_t index, const bitoscope::host::pipe::DriverDevice& session,
                 bitoscope::host::FacetTransport& transport, std::ostream& out, const AcquireSeams& seams,
                 RepeatSeams& repeat, Tally& tally) {
  std::ostream& err = *seams.err;
  const auto interrupted = [&repeat] { return repeat.finish.interrupted && repeat.finish.interrupted(); };
  const auto fail = [&err, &tally](const std::string& message) {
    err << "bitoscope_cli: " << message << std::endl;
    tally.error = true;
    ++tally.failed;
  };

  CliOptions one = opts;
  if (!opts.output_file.empty()) {
    auto path = nextOutput(opts, tally);
    if (!path) {
      fail(path.error());
      return Next::End;
    }
    one.output_file = std::move(*path);
  }

  std::shared_ptr<bitoscope::capture::CaptureSession> attached;
  AcquireSeams own = seams;
  own.on_session = [&attached, &seams](std::shared_ptr<bitoscope::capture::CaptureSession> current) {
    if (current) attached = current;
    if (seams.on_session) seams.on_session(std::move(current));
  };

  if (const auto startable = checkStart(one, session, transport, own); !startable) {
    err << "bitoscope_cli: " << startable.error() << std::endl;
    tally.error = true;
    return Next::End;
  }

  const auto acquired = runAcquire(one, session, transport, out, own);
  if (!acquired) {
    const bool data_is_broken = attached && attached->failure();
    if (interrupted() && !data_is_broken) {
      err << "bitoscope_cli: " << acquired.error() << std::endl;
      return Next::End;
    }
    fail(acquired.error());
    const bool lost = (seams.device_lost && seams.device_lost()) || (seams.driver_closed && seams.driver_closed());
    if (lost) {
      err << "bitoscope_cli: device is lost; no more captures are started" << std::endl;
      return Next::End;
    }
    if (++tally.failed_in_row >= acquisition::kFailuresInARow) {
      err << "bitoscope_cli: " << acquisition::kFailuresInARow
          << " captures failed in succession; no more are started" << std::endl;
      return Next::End;
    }
    return Next::Wait;
  }
  if (const auto interrupted_late = interruptedDuringStop(repeat.finish)) {
    err << "bitoscope_cli: " << *interrupted_late << std::endl;
    return Next::End;
  }
  if (repeat.on_result) repeat.on_result(*acquired);
  if (!repeat.decoders.empty()) out << "capture " << index << std::endl;

  std::shared_ptr<bitoscope::capture::CaptureWriter> writer;
  if (!opts.output_file.empty()) {
    auto path = nextOutput(opts, tally);
    if (!path) {
      fail(path.error());
      return Next::End;
    }
    one.output_file = std::move(*path);
    writer = repeat.make_writer(one.output_file);
  }
  const auto finished =
      finishAcquisition(one, *acquired, session, writer.get(), out, repeat.decoders, repeat.finish);
  if (!finished) {
    if (finished.error().problem == FinishProblem::NotSaved) {
      fail(finished.error().text);
      return Next::End;
    }
    err << "bitoscope_cli: " << finished.error().text << std::endl;
    if (finished.error().problem == FinishProblem::Interrupted) return Next::End;
    tally.error = true;
  }
  ++tally.captured;
  tally.failed_in_row = 0;
  if (writer) ++tally.last_number;
  if (acquired->shortfall) tally.memory_short = true;
  return Next::Go;
}

}

std::expected<void, std::string> checkRepeatOutput(const CliOptions& opts) {
  if (opts.output_file.empty()) return {};
  const std::filesystem::path chosen(opts.output_file);
  std::error_code ec;
  if (!chosen.has_filename() || std::filesystem::is_directory(chosen, ec)) {
    return std::unexpected(std::format("output file '{}' is directory; give file name", opts.output_file));
  }
  Tally tally;
  auto path = nextOutput(opts, tally);
  if (!path) return std::unexpected(path.error());
  CliOptions first = opts;
  first.output_file = std::move(*path);
  return checkOutputTarget(first);
}

int runRepeat(const CliOptions& opts, const bitoscope::host::pipe::DriverDevice& session,
              bitoscope::host::FacetTransport& transport, std::ostream& out, AcquireSeams& seams,
              RepeatSeams& repeat) {
  const uint64_t wanted = opts.repeat.value_or(1);
  const auto interrupted = [&repeat] { return repeat.finish.interrupted && repeat.finish.interrupted(); };
  const auto asked_for_all = [&](const Tally& tally) { return wanted != 0 && tally.captured >= wanted; };
  Tally tally;
  for (uint64_t index = 1; !interrupted() && !asked_for_all(tally); ++index) {
    const Next next = captureOnce(opts, index, session, transport, out, seams, repeat, tally);
    if (next == Next::End) break;
    if (next == Next::Wait) repeat.wait_unless_stopped(std::chrono::milliseconds(acquisition::kWaitAfterFailureMs));
  }
  namespace pd = bitoscope::capture::plan_detail;
  out << pd::withThousands(tally.captured) << " captured, " << pd::withThousands(tally.failed) << " failed"
      << std::endl;

  const bool stopped_early = interrupted() && !asked_for_all(tally) && (wanted != 0 || tally.captured == 0);
  if (tally.error || stopped_early) return kExitFailed;
  return tally.memory_short ? kExitMemoryFull : kExitComplete;
}

}
