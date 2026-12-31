/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_firmware.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <thread>
#include <tuple>
#include <variant>
#include <vector>

#include "cli_exit_codes.h"
#include "facet_access.h"
#include "firmware_file.h"
#include "firmware_update_pipe_client.h"
#include "host_firmware_update.h"
#include "measured_text.h"
#include "numbers_as_text.h"
#include "path_text.h"
#include "typed_path.h"

namespace bitoscope::cli {

namespace {

namespace fw = bitoscope::ipc::firmware;
using display_text::withThousands;
using host::pipe::FirmwareConfirmations;
using host::pipe::FirmwareUpdateClient;

using namespace std::chrono_literals;

constexpr std::string_view kPrefix = "bitoscope_cli: ";

struct Outcome {
  std::optional<fw::Finished> finished;
  std::string error;
};

void sleepFor(const FirmwareSeams& seams, std::chrono::milliseconds duration) {
  if (seams.sleep) {
    seams.sleep(duration);
  } else {
    std::this_thread::sleep_for(duration);
  }
}

bool interrupted(const FirmwareSeams& seams) { return seams.interrupted && seams.interrupted(); }

std::string percent(uint64_t sent, uint64_t total) {
  return std::to_string(total == 0 ? 0 : sent * 100 / total);
}

std::string modelOptions(const std::vector<std::string>& models) {
  std::string text;
  for (size_t i = 0; i < models.size(); ++i) {
    const std::string_view between = i == 0 ? "" : i + 1 == models.size() ? " or " : ", ";
    const std::string_view quote = models[i].contains(' ') ? "'" : "";
    text += std::format("{}--model {}{}{}", between, quote, models[i], quote);
  }
  return text;
}

std::string hintFor(fw::Verdict verdict, const fw::FirmwareUpdateInfo& info) {
  switch (verdict) {
    case fw::Verdict::modelUnknown:
      return info.modelChoices.empty() ? std::string() : std::format("Name it with {}.", modelOptions(info.modelChoices));
    case fw::Verdict::unknownFile:
      return "To install it anyway, add --confirm-unknown-file.";
    case fw::Verdict::otherModel:
      return "To install it anyway, add --confirm-other-model.";
    case fw::Verdict::unreadable:
      return info.fileDescription.empty() ? std::string() : std::format("This analyzer takes: {}", info.fileDescription);
    case fw::Verdict::fits:
      break;
  }
  return {};
}

std::string withHint(std::string_view message, std::string_view hint) {
  if (message.empty() || hint.empty()) return std::format("{}{}", message, hint);
  return std::format("{}{} {}", message, message.ends_with('.') ? "" : ".", hint);
}

std::expected<std::string, std::string> namedModel(const std::optional<std::string>& named,
                                                   const fw::FirmwareUpdateInfo& info) {
  const std::vector<std::string>& models = info.modelChoices;
  if (info.running == fw::Running::program) {
    if (!named || *named == info.model) return std::string();
    return std::unexpected(std::format("--model {} differs from model of this analyzer ({}); --model is for analyzers "
                                       "in bootloader", *named, info.model));
  }
  if (models.empty() || (named && std::ranges::contains(models, *named))) return named.value_or("");
  if (named) {
    return std::unexpected(std::format("--model {} is no model of this analyzer: name it with {}", *named,
                                       modelOptions(models)));
  }
  return std::unexpected(std::format("analyzer is in its bootloader and its model is unknown there: name it with {}",
                                     modelOptions(models)));
}

int failed(std::ostream& err, const std::string& message) {
  err << kPrefix << message << std::endl;
  return kExitFailed;
}

Outcome waitForFinish(FirmwareUpdateClient& client, FirmwareEvents& events, std::ostream& out,
                      const FirmwareSeams& seams) {
  std::chrono::milliseconds sinceReport{0};
  std::chrono::milliseconds sinceStatus{0};
  std::chrono::milliseconds confirmWaited{0};
  bool cancelSent = false;
  bool confirming = false;
  std::optional<std::tuple<fw::Phase, std::string, uint32_t>> shown;

  for (;;) {
    if (auto done = events.finished()) return Outcome{*done, {}};
    if (seams.driver_closed) {
      if (auto why = seams.driver_closed()) return Outcome{std::nullopt, std::format("{} during update", *why)};
    }

    if (const auto progress = events.progress()) {
      const auto key = std::make_tuple(progress->phase, progress->imageName, progress->attempt);
      if (!shown || *shown != key || sinceReport >= seams.report_every) {
        out << describeFirmwareProgress(*progress) << std::endl;
        shown = key;
        sinceReport = 0ms;
      }
    }

    if (interrupted(seams)) {
      if (confirming) {
        if (confirmWaited >= seams.confirm_window) {
          if (seams.clear_interrupt) seams.clear_interrupt();
          confirming = false;
          out << "update goes on" << std::endl;
        }
      } else if (!cancelSent) {
        const auto answer = client.cancel(false);
        if (!answer) {
          out << "update could not be stopped: " << answer.error() << std::endl;
          if (seams.clear_interrupt) seams.clear_interrupt();
        } else if (*answer == fw::CancelAnswer::accepted) {
          cancelSent = true;
          if (seams.clear_interrupt) seams.clear_interrupt();
          out << "stopping update at next safe point" << std::endl;
        } else if (*answer == fw::CancelAnswer::needsConfirmation) {
          confirming = true;
          confirmWaited = 0ms;
          const auto now = events.progress();
          const std::string inside =
              now && !now->imageName.empty() ? std::format("update is inside {} image: ", now->imageName) : std::string();
          out << std::format("warning: {}analyzer cannot capture until update completes. "
                             "Press Ctrl+C again within 5 s to stop anyway",
                             inside)
              << std::endl;
        } else {
          if (seams.clear_interrupt) seams.clear_interrupt();
          out << "update is finishing: too late to stop it" << std::endl;
        }
      }
    }

    if (sinceStatus >= seams.status_every) {
      sinceStatus = 0ms;
      const auto status = client.status();
      if (status && !status->running && status->last && std::holds_alternative<fw::Finished>(*status->last)) {
        return Outcome{std::get<fw::Finished>(*status->last), {}};
      }
    }

    sleepFor(seams, seams.poll);
    sinceReport += seams.poll;
    sinceStatus += seams.poll;
    if (confirming) confirmWaited += seams.poll;
  }
}

}

void FirmwareEvents::onFacetEvent(const ipc::FacetEvent& event) {
  if (event.facet != fw::kFacetName) return;
  const auto decoded = fw::decodeEvent(event.payload);
  if (!decoded) return;
  std::lock_guard lock(mutex_);
  if (const auto* progress = std::get_if<fw::Progress>(&*decoded)) {
    progress_ = *progress;
  } else {
    finished_ = std::get<fw::Finished>(*decoded);
  }
}

std::optional<fw::Progress> FirmwareEvents::progress() const {
  std::lock_guard lock(mutex_);
  return progress_;
}

std::optional<fw::Finished> FirmwareEvents::finished() const {
  std::lock_guard lock(mutex_);
  return finished_;
}

std::string describeFirmwareProgress(const fw::Progress& progress) {
  const std::string attempt = std::format("attempt {} of {}", progress.attempt, progress.attempts);
  switch (progress.phase) {
    case fw::Phase::preparing:
      return std::format("update: preparing, {}", attempt);
    case fw::Phase::sending:
      return std::format("update: sending {}: {}% ({} of {} bytes), {}{}",
                         progress.imageName.empty() ? "firmware" : std::format("{} image", progress.imageName),
                         percent(progress.bytesSent, progress.bytesTotal), withThousands(progress.bytesSent),
                         withThousands(progress.bytesTotal), attempt,
                         progress.resends == 0 ? std::string()
                                               : std::format(", {} resend{}", progress.resends,
                                                             progress.resends == 1 ? "" : "s"));
    case fw::Phase::finishing:
      break;
  }
  return "update: finishing, analyzer restarts";
}

int runFlashFirmware(const CliOptions& opts, const host::pipe::DriverDevice& session, host::FacetTransport& transport,
                     FirmwareEvents& events, std::ostream& out, std::ostream& err, const FirmwareSeams& seams) {
  auto client = acquisition::makeFirmwareUpdateClient(session, transport);
  if (!client) return failed(err, client.error());
  const std::filesystem::path path = typed_text::pathOf(opts.firmware_file);
  const auto file = firmware_file::readFirmwareFile(path);
  if (!file) return failed(err, std::format("firmware file '{}' {}", opts.firmware_file, file.error()));

  const fw::FirmwareUpdateInfo info = client->info();
  const auto model = namedModel(opts.firmware_model, info);
  if (!model) return failed(err, model.error());

  const std::string fileName = display_text::pathText(path.filename());
  out << std::format("uploading firmware file '{}' ({} bytes)", fileName, withThousands(file->size())) << std::endl;
  const FirmwareConfirmations confirmed{opts.confirm_unknown_file, opts.confirm_other_model};
  std::expected<uint32_t, std::string> uploaded;
  std::expected<fw::CheckReply, std::string> checked;
  const auto uploadAndCheck = [&] {
    uploaded = client->upload(*file, fileName);
    if (uploaded && !interrupted(seams)) checked = client->check(*uploaded, *model, confirmed);
  };
  if (seams.end_waits_when_stopped) {
    seams.end_waits_when_stopped(uploadAndCheck);
  } else {
    uploadAndCheck();
  }
  if (interrupted(seams)) {
    return failed(err, "interrupted (Ctrl+C) before update was started; analyzer is unchanged");
  }
  if (!uploaded) return failed(err, uploaded.error());
  if (!checked) return failed(err, checked.error());
  if (checked->verdict != fw::Verdict::fits) {
    return failed(err, withHint(checked->message, hintFor(checked->verdict, info)));
  }
  out << checked->message << std::endl;

  if (const auto started = client->start(*uploaded, *model, confirmed); !started) return failed(err, started.error());
  const std::string time = info.estimatedSeconds == 0
                               ? std::string()
                               : std::format("; it takes up to {}", measured_text::formatExpectedTime(info.estimatedSeconds));
  out << std::format("firmware update started{}: do not unplug analyzer", time) << std::endl;

  const Outcome result = waitForFinish(*client, events, out, seams);
  if (!result.finished) return failed(err, result.error);
  if (result.finished->outcome != fw::Outcome::done) return failed(err, result.finished->message);
  out << result.finished->message << std::endl;

  if (!result.finished->canCapture || result.finished->replugBeforeCapture) return kExitComplete;
  if (!seams.reopen || !seams.capture_check) return kExitComplete;
  const auto notChecked = [&] {
    out << "update is finished; capture was not checked (interrupted, Ctrl+C)" << std::endl;
    return kExitComplete;
  };
  out << std::format("update finished; waiting {} s for analyzer to start",
                     std::chrono::duration_cast<std::chrono::seconds>(seams.program_start_wait).count())
      << std::endl;
  if (seams.wait_unless_stopped) {
    seams.wait_unless_stopped(seams.program_start_wait);
  } else {
    sleepFor(seams, seams.program_start_wait);
  }
  if (interrupted(seams)) return notChecked();
  out << "checking that analyzer captures" << std::endl;
  const auto reopened = seams.reopen(result.finished->deviceId);
  if (interrupted(seams)) return notChecked();
  if (!reopened) {
    return failed(err, std::format("update finished but analyzer could not be opened again: {}", reopened.error()));
  }
  const auto checkedCapture = seams.capture_check(*reopened);
  if (interrupted(seams)) return notChecked();
  if (!checkedCapture) {
    return failed(err, std::format("update finished but capture check failed: {}; run update again to its end",
                                   checkedCapture.error()));
  }
  out << *checkedCapture << std::endl;
  return kExitComplete;
}

int runStartProgram(const host::pipe::DriverDevice& session, host::FacetTransport& transport, FirmwareEvents& events,
                    std::ostream& out, std::ostream& err, const FirmwareSeams& seams) {
  auto client = acquisition::makeFirmwareUpdateClient(session, transport);
  if (!client) return failed(err, client.error());
  if (const auto started = client->startProgram(); !started) return failed(err, started.error());
  const Outcome result = waitForFinish(*client, events, out, seams);
  if (!result.finished) return failed(err, result.error);
  if (result.finished->outcome != fw::Outcome::done) return failed(err, result.finished->message);
  out << result.finished->message << std::endl;
  return kExitComplete;
}

}
