/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_save.h"

#include <filesystem>
#include <format>
#include <optional>
#include <system_error>
#include <utility>

#include "capture_plan.h"
#include "cli_annotation_filter.h"
#include "cli_trigger_file.h"
#include "path_text.h"
#include "plugin_decoder.h"
#include "saved_properties.h"

namespace bitoscope::cli {

namespace {

namespace pd = bitoscope::capture::plan_detail;

std::string figuresOf(const acquisition::AcquireResult& result) {
  const bitoscope::capture::CapturePlan& plan = result.session->buffer().plan();
  const uint64_t stored = result.summary.stored_samples;
  return std::format("{} samples on {} channel{} ({})", pd::withThousands(stored), plan.channels(),
                     plan.channels() == 1 ? "" : "s", pd::formatDuration(stored, plan.sampleRateMilliHz()));
}

bitoscope::capture::CaptureMetadata metadataOf(const CliOptions& opts, const acquisition::AcquireResult& result,
                                               const bitoscope::host::pipe::DriverDevice& session,
                                               std::span<const ConfiguredDecoder> decoders, std::ostream& err) {
  bitoscope::capture::CaptureMetadata metadata;
  for (const Channel& channel : opts.channels) metadata.channels.push_back({channel.index, channel.name});
  metadata.decoder_setup = decoderSetup(decoders);
  for (const ConfiguredDecoder& entry : decoders) {
    metadata.decoder_versions.push_back(bitoscope::decoder_host::savedVersionsOf(*entry.decoder));
  }
  metadata.capture_id = result.summary.capture_id;
  metadata.origin_sample_index = result.session->triggerOrigin();
  metadata.trigger_sample_index = result.session->triggerSampleIndex();
  metadata.requested_samples = result.requested_samples;
  metadata.requested_pre_trigger_samples = result.requested_pre_trigger_samples;
  metadata.requested_post_trigger_samples = result.requested_post_trigger_samples;
  metadata.shortfall = result.shortfall;
  metadata.extent = result.session->captureExtent();
  metadata.device = result.device;
  metadata.trigger_text = keptTriggerText(opts, result.trigger_row, err);
  metadata.device_properties = saved_properties::savedDeviceProperties(result.properties, session.device);
  return metadata;
}

std::string savedText(const CliOptions& opts, const acquisition::AcquireResult& result) {
  std::string text = std::format("saved {} to '{}'", figuresOf(result), opts.output_file);
  if (result.shortfall) {
    text += std::format(" - SHORT: {} of {} samples, rest had no memory; file records this",
                        pd::withThousands(result.shortfall->stored_samples),
                        pd::withThousands(result.shortfall->requested_samples));
  }
  std::error_code ec;
  const auto bytes = std::filesystem::file_size(display_text::pathOf(opts.output_file), ec);
  if (!ec) text += std::format(" ({} bytes)", pd::withThousands(bytes));
  return text;
}

std::string interruptedText(std::string_view interrupted, std::string_view during, const std::string& written_file) {
  std::error_code ec;
  if (!written_file.empty()) std::filesystem::remove(std::filesystem::path(written_file), ec);
  if (!ec) return std::format("{} while {}; nothing was saved", interrupted, during);
  return std::format("{} while {}; '{}' could not be removed: {}", interrupted, during, written_file, ec.message());
}

}

std::optional<std::string> interruptedDuringStop(const FinishSeams& seams) {
  if (!seams.interrupted || !seams.interrupted()) return std::nullopt;
  return interruptedText(seams.interrupted_by(), "analyzer was being stopped", {});
}

std::expected<void, FinishError> finishAcquisition(const CliOptions& opts, const acquisition::AcquireResult& result,
                                                   const bitoscope::host::pipe::DriverDevice& session,
                                                   bitoscope::capture::CaptureWriter* writer, std::ostream& out,
                                                   std::span<ConfiguredDecoder> decoders, const FinishSeams& seams) {
  const auto filter = resolveAnnotationFilter(opts.annotation_classes, decoders);
  if (!filter) return std::unexpected(FinishError{FinishProblem::NotDecoded, filter.error()});
  const auto interrupted = [&](std::string_view during, bool written) -> std::optional<FinishError> {
    if (!seams.interrupted || !seams.interrupted()) return std::nullopt;
    return FinishError{FinishProblem::Interrupted,
                       interruptedText(seams.interrupted_by(), during, written ? opts.output_file : std::string())};
  };

  std::string save_error;
  if (writer != nullptr) {
    if (auto stopped = interrupted("capture was being saved", false)) return std::unexpected(std::move(*stopped));
    const auto written = writer->write(result.session->buffer(), metadataOf(opts, result, session, decoders, *seams.err));
    if (auto stopped = interrupted("capture was being saved", written.has_value())) {
      return std::unexpected(std::move(*stopped));
    }
    if (!written) {
      save_error = std::format("capture of {} could not be saved: {}; nothing was saved and capture is lost with this "
                               "process",
                               figuresOf(result), written.error());
    }
  }

  DecodeOptions decoding;
  decoding.tail = result.session->triggerOrigin().has_value() ? bitoscope::capture::ExtentTail::InsideLastWindow
                                                              : bitoscope::capture::ExtentTail::Exact;
  decoding.stop = seams.stop;
  if (!decoders.empty() && seams.most_result_bytes) decoding.most_result_bytes = seams.most_result_bytes();
  decoding.filter = &*filter;
  decoding.before_store_for_test = seams.before_store_for_test;
  const auto decoded = runDecoders(decoders, result.session->buffer(), result.session->captureExtent(), out, decoding);
  if (!decoders.empty()) {
    if (auto stopped = interrupted("decoding", writer != nullptr && save_error.empty())) {
      if (!decoded) stopped->text += std::format(": {}", decoded.error());
      return std::unexpected(std::move(*stopped));
    }
  }

  if (!save_error.empty()) {
    return std::unexpected(FinishError{FinishProblem::NotSaved,
                                       decoded ? save_error : std::format("{}; {}", save_error, decoded.error())});
  }
  if (writer == nullptr) {
    out << "captured " << figuresOf(result) << "; not saved (no -o output file given)" << std::endl;
    if (decoded) return {};
    return std::unexpected(FinishError{
        FinishProblem::NotDecoded,
        std::format("{}; capture itself was not saved (no -o output file given)", decoded.error())});
  }
  const std::string saved = savedText(opts, result);
  out << saved << std::endl;
  if (!out) *seams.err << "bitoscope_cli: " << saved << std::endl;
  if (decoded) return {};
  return std::unexpected(FinishError{FinishProblem::NotDecoded,
                                     std::format("{}; capture was saved to '{}'", decoded.error(), opts.output_file)});
}

}
