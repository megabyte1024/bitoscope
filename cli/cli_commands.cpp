/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_commands.h"

#include <format>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>

#include "channel_mask.h"
#include "cli_settings.h"
#include "facet_access.h"
#include "la_pipe_client.h"
#include "live_capture_end.h"
#include "numbers_as_text.h"
#include "siggen_pipe_client.h"
#include "start_messages.h"

namespace bitoscope::cli {

namespace {

using Done = std::expected<void, std::string>;
using display_text::formatFrequency;
using host::pipe::LaAcquisitionClient;

struct OnDevice {
  const host::pipe::DriverDevice& session;
  host::FacetTransport& transport;
  std::ostream& out;

  const std::string& id() const { return session.driver_device_id; }
};

std::expected<uint64_t, std::string> toMilliHz(uint64_t hz, std::string_view what) {
  if (hz > detail::kMaxWholeHz) {
    return std::unexpected(std::format("{} of {} Hz cannot be expressed in millihertz", what, display_text::withThousands(hz)));
  }
  return hz * 1000;
}

std::expected<host::pipe::CaptureRequest, std::string> liveCaptureRequest(const CliOptions& opts, const OnDevice& device,
                                                                          LaAcquisitionClient& la) {
  const auto rate = toMilliHz(opts.rate_hz, "sample rate");
  if (!rate) return std::unexpected(rate.error());
  host::pipe::CaptureRequest request{
      .sample_rate_milli_hz = *rate,
      .channel_mask = opts.channel_mask,
      .sample_limit = opts.sample_limit,
      .mode = opts.buffered ? ipc::la::AcquisitionMode::buffered : ipc::la::AcquisitionMode::streaming};
  if (auto checked = la.check(request); !checked) {
    return std::unexpected(acquisition::couldNotStartCapture(device.id(), checked.error()));
  }
  if (auto ceiling = checkRateCeiling(request.sample_rate_milli_hz, request.channel_mask, la.capabilities()); !ceiling) {
    return std::unexpected(acquisition::couldNotStartCapture(device.id(), ceiling.error()));
  }
  return request;
}

std::expected<std::unique_ptr<bulk_ring::RingConsumer>, std::string> ringOf(const CliOptions& opts, const OnDevice& device,
                                                                        const StartCaptureSeams& seams, uint64_t capture_id) {
  acquisition::RingGeometry geometry;
  if (seams.ring_geometry_for_test) {
    geometry = *seams.ring_geometry_for_test;
  } else {
    auto sized = acquisition::ringGeometryForMiB(opts.ring_mib);
    if (!sized) return std::unexpected(std::format("cannot size bulk ring - nothing was started: {}", sized.error()));
    geometry = *sized;
  }
  auto ring = seams.create_ring(geometry, capture_id);
  if (ring && *ring) return ring;
  return std::unexpected(
      acquisition::couldNotSetUpRing(device.id(), ring ? acquisition::ringNotCreatedMessage() : ring.error()));
}

Done startCapture(const CliOptions& opts, const OnDevice& device, const std::function<void()>& hold,
                  const StartCaptureSeams& seams) {
  const std::string& id = device.id();
  auto la = acquisition::makeLaClient(device.session, device.transport);
  if (!la) return std::unexpected(la.error());
  if (auto ring_ok = acquisition::requireBulkRing(device.session, *la); !ring_ok) return ring_ok;
  auto request = liveCaptureRequest(opts, device, *la);
  if (!request) return std::unexpected(request.error());
  auto settings = readAnalyzerSettings(opts.configure, device.session);
  if (!settings) return std::unexpected(settings.error());
  if (!seams.create_ring || !seams.new_capture_id) {
    return std::unexpected(
        acquisition::couldNotStartCapture(id, "nothing to make its bulk ring with - nothing was started"));
  }
  request->capture_id = seams.new_capture_id();
  if (request->capture_id == 0) return std::unexpected(acquisition::noCaptureIdMessage());
  const auto ring = ringOf(opts, device, seams, request->capture_id);
  if (!ring) return std::unexpected(ring.error());

  std::mutex out_mutex;
  const auto say = [&out = device.out, &out_mutex](const std::string& line) {
    const std::lock_guard<std::mutex> lock(out_mutex);
    out << line << '\n' << std::flush;
  };
  auto summary = RingSummary::start(**ring, id, say, seams.summary);
  if (!summary) {
    return std::unexpected(
        std::format("could not start live summary for '{}' - nothing was started: {}", id, summary.error()));
  }
  if (!settings->empty()) {
    if (auto set = device.transport.setProperties(id, host::pipe::kLaAcquisitionFacetName, *settings); !set) {
      return std::unexpected(acquisition::propertiesNotSet(id, set.error()));
    }
    say(std::format("set on '{}': {}", id, describeAnalyzerSettings(*settings, device.session)));
  }

  request->bulk_ring_name = (*ring)->name();
  if (auto started = la->start(*request); !started) {
    return std::unexpected(acquisition::couldNotStartCapture(id, started.error()));
  }
  (*ring)->removeNames();
  say(std::format("capture started on '{}': {}, channel mask 0x{}{}", id, formatFrequency(request->sample_rate_milli_hz),
                  host::maskToHex(opts.channel_mask), opts.buffered ? ", buffered" : ", streaming"));

  hold();

  const auto stopped = la->stop();
  const RingSummaryTotals totals = (*summary)->finish(seams.end_wait);
  if (!stopped) {
    if (const auto gone = seams.driver_closed ? seams.driver_closed() : std::nullopt) {
      return std::unexpected(std::format("capture on '{}' failed: {}", id, *gone));
    }
    return std::unexpected(acquisition::mayStillBeRunning(id, stopped.error()));
  }
  device.out << "capture stopped" << std::endl;
  return resultOfLiveCapture(id, seams.capture_ended ? seams.capture_ended(request->capture_id) : std::nullopt, totals,
                             opts.sample_limit);
}

Done stopCapture(const OnDevice& device) {
  auto la = acquisition::makeLaClient(device.session, device.transport);
  if (!la) return std::unexpected(la.error());
  if (auto stopped = la->stop(); !stopped) {
    return std::unexpected(std::format("could not stop capture on '{}': {}", device.id(), stopped.error()));
  }
  device.out << "stop sent to '" << device.id() << "'" << std::endl;
  return {};
}

Done startPwm(const CliOptions& opts, const OnDevice& device) {
  auto siggen = acquisition::makeSiggenClient(device.session, device.transport);
  if (!siggen) return std::unexpected(siggen.error());
  const auto frequency = toMilliHz(opts.freq_hz, "PWM frequency");
  if (!frequency) return std::unexpected(frequency.error());
  const host::pipe::SquareWave wave{*frequency, opts.duty_percent};
  if (auto configured = siggen->configureSquare(opts.port_mask, wave); !configured) {
    return std::unexpected(std::format("could not configure PWM on '{}': {}", device.id(), configured.error()));
  }
  if (auto started = siggen->start(opts.port_mask, host::pipe::StartMode::Independent); !started) {
    return std::unexpected(
        std::format("PWM was configured on '{}' but could not be started: {}", device.id(), started.error()));
  }
  device.out << "PWM started on '" << device.id() << "': ports 0x" << host::maskToHex(opts.port_mask) << ", "
             << formatFrequency(*frequency) << ", " << opts.duty_percent << "% duty" << std::endl;
  return {};
}

Done stopPwm(const CliOptions& opts, const OnDevice& device) {
  auto siggen = acquisition::makeSiggenClient(device.session, device.transport);
  if (!siggen) return std::unexpected(siggen.error());
  if (auto stopped = siggen->stop(opts.port_mask); !stopped) {
    return std::unexpected(std::format("could not stop PWM on '{}': {}", device.id(), stopped.error()));
  }
  device.out << "PWM stopped on '" << device.id() << "': ports 0x" << host::maskToHex(opts.port_mask) << std::endl;
  return {};
}

}

std::expected<void, std::string> runAction(const CliOptions& opts, const host::pipe::DriverDevice& session,
                                           host::FacetTransport& transport, std::ostream& out,
                                           const std::function<void()>& hold, const StartCaptureSeams& capture_seams) {
  const OnDevice device{session, transport, out};
  switch (opts.action) {
    case Action::StartCapture:
      return startCapture(opts, device, hold, capture_seams);
    case Action::Stop:
      return stopCapture(device);
    case Action::PwmStart:
      return startPwm(opts, device);
    case Action::PwmStop:
      return stopPwm(opts, device);
    case Action::Acquire:
      return std::unexpected("acquisition is run by runAcquire (cli_acquire.h), not runAction");
    case Action::FlashFirmware:
    case Action::StartProgram:
      return std::unexpected("firmware actions are run by runFlashFirmware and runStartProgram (cli_firmware.h), not runAction");
    case Action::Listen:
    case Action::Help:
    case Action::ListDevices:
    case Action::WatchDevices:
    case Action::ListProperties:
    case Action::CheckDriver:
    case Action::TriggerSchema:
    case Action::Open:
      break;
  }
  return std::unexpected("nothing to run: give --start-capture, --stop, --pwm-start or --pwm-stop");
}

}
