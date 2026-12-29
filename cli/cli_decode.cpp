/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_decode.h"

#include <algorithm>
#include <deque>
#include <exception>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <ranges>

#include "annotation_format.h"
#include "annotation_memory.h"
#include "capture_plan.h"
#include "decoded_results.h"
#include "derived_row_run.h"
#include "display_text.h"
#include "job_memory.h"
#include "result_budget.h"
#include "spec_display.h"
#include "stream.h"

namespace bitoscope::cli {

namespace {

namespace dec = bitoscope::decode;
namespace ag = bitoscope::annotation_groups;
using bitoscope::capture::plan_detail::withThousands;

constexpr std::size_t kPieceBytes = std::size_t{64} << 10;
constexpr std::string_view kResultsOutOfMemory = "out of memory";

template <typename Run>
dec::ChainOutcome guarded(Run&& run) {
  try {
    return run();
  } catch (const std::bad_alloc&) {
    throw;
  } catch (const std::exception& e) {
    return std::unexpected(std::format("decoder failed: {}", e.what()));
  } catch (...) {
    return std::unexpected(std::string("decoder failed with unknown error"));
  }
}

class PieceWriter {
 public:
  explicit PieceWriter(std::ostream& out) : out_(out) {}

  std::string& text() { return text_; }
  bool goesOn() { return text_.size() < kPieceBytes || flush(); }
  bool flush() {
    out_ << text_ << std::flush;
    text_.clear();
    return out_.good();
  }

 private:
  std::ostream& out_;
  std::string text_;
};

class LineLabels {
 public:
  LineLabels(std::string_view id, const dec::Decoder& decoder) : id_(id) {
    std::vector<dec::AnnotationRow> offered = decoder.rows();
    std::erase_if(offered, [&](const dec::AnnotationRow& row) {
      return !row.requires_channel.empty() && !decoder.boundChannels().contains(row.requires_channel);
    });
    for (const dec::AnnotationClass& cls : decoder.annotationClasses()) {
      const auto holds = [&cls](const dec::AnnotationRow& row) {
        return cls.rows.empty() || std::ranges::contains(cls.rows, row.id);
      };
      if (std::ranges::count_if(offered, holds) < 2) continue;
      for (const dec::AnnotationRow& row : offered | std::views::filter(holds)) {
        if (!row.name.empty()) with_row_[{cls.id, row.id}] = std::format("{} {}", id, display_text::displayText(row.name));
      }
    }
  }

  std::string_view of(const dec::Annotation& annotation) const {
    const auto found = with_row_.find({annotation.cls, annotation.row});
    return found == with_row_.end() ? id_ : std::string_view(found->second);
  }

 private:
  std::string_view id_;
  std::map<std::pair<uint32_t, uint32_t>, std::string> with_row_;
};

class ChainRun {
 public:
  ChainRun(std::span<ConfiguredDecoder> decoders, const dec::SignalView& decoded, const dec::SignalView& printed,
           std::ostream& out, const DecodeOptions& options)
      : decoders_(decoders),
        decoded_(decoded),
        printed_(printed),
        out_(out),
        options_(options),
        memory_(options.most_result_bytes) {
    for (std::size_t i = 0; i < decoders.size(); ++i) jobs_.emplace_back(memory_, options.stop);
  }

  std::expected<void, std::string> run() {
    (void)dec::runChain(
        decoders_, decoded_, [this](std::size_t) -> dec::AnnotationSink& { return *results_; },
        [this](std::size_t i) -> dec::AnnotationMemory& { return jobs_[i]; }, hooks());
    out_ << std::flush;
    if (!errors_.empty()) return std::unexpected(std::move(errors_));
    return {};
  }

 private:
  dec::ChainRunHooks hooks() {
    dec::ChainRunHooks hooks;
    hooks.before_instance = [this](std::size_t i) { return begin(i); };
    hooks.decode = [](std::size_t, dec::Decoder& decoder, const dec::Reading& reading, dec::AnnotationSink& sink,
                      dec::StreamOutputs* outputs) {
      return guarded([&] { return decoder.decode(reading, sink, outputs); });
    };
    hooks.after_instance = [this](std::size_t i, const dec::ChainOutcome& outcome) { end(i, outcome); };
    return hooks;
  }

  dec::ChainOutcome begin(std::size_t i) {
    if (options_.stop.stop_requested()) return std::unexpected(std::string("cancelled"));
    dec::JobMemory& job = jobs_[i];
    results_ = std::make_unique<DecodedResults>(
        job, DecodedResults::Hooks{[&job] { job.useUp(); }, options_.before_store_for_test});
    decoders_[i].decoder->watchJob(job.watch(memory_.limit()));
    return {};
  }

  void end(std::size_t i, const dec::ChainOutcome& outcome) {
    dec::ChainOutcome done;
    try {
      done = printed(i, outcome);
    } catch (const std::bad_alloc&) {
      done = std::unexpected(std::string(kResultsOutOfMemory));
    }
    results_.reset();
    if (done) return;
    errors_ += std::format("{}decoder '{}' failed: {}", errors_.empty() ? "" : "; ", decoders_[i].spec, done.error());
  }

  dec::ChainOutcome printed(std::size_t i, const dec::ChainOutcome& outcome) {
    if (results_ != nullptr) {
      if (const auto finished = results_->finish(); !finished) return std::unexpected(refusalText(finished.error()));
      if (jobs_[i].isUsedUp()) return std::unexpected(limitText());
    }
    if (!outcome) return outcome;
    return print(i);
  }

  std::string refusalText(const ag::GroupsRefusal& refusal) const {
    if (refusal.reason == ag::GroupsRefusal::Reason::OutOfMemory) return std::string(kResultsOutOfMemory);
    return std::format("{}; it was stopped at {} results", limitText(), withThousands(refusal.stored));
  }

  std::string limitText() const {
    return std::format("its results need more than {} MiB, limit for decoded results (capture less, bind fewer "
                       "channels or set {} to larger number)",
                       withThousands(memory_.limit() / ag::kMiB), ag::kBudgetEnvironmentVariable);
  }

  dec::ChainOutcome print(std::size_t i) {
    const ConfiguredDecoder& entry = decoders_[i];
    const std::vector<dec::AnnotationClass> classes = dec::displayClassesOf(*entry.decoder);
    const dec::OptionMap& options = entry.decoder->resolvedOptions();
    const std::vector<dec::AnnotationRow> names = entry.decoder->rows();
    const std::vector<dec::RowSource> host_rows = dec::hostDerivedRows(entry.decoder->rowSources());
    const double milli_hz = static_cast<double>(printed_.sampleRateMilliHz());
    const LineLabels labels(entry.id, *entry.decoder);
    PieceWriter piece(out_);
    const dec::HostRows rows{entry.derived_rows, names, options, entry.decoder->boundChannels(), printed_, host_rows};
    const auto put = [&](const dec::Annotation& a, std::span<const uint8_t> bytes) {
      if (options_.each_result_for_test) options_.each_result_for_test(i, a, bytes);
      if (options_.filter != nullptr && !options_.filter->wants(i, a.cls)) return true;
      std::format_to(std::back_inserter(piece.text()), "{}  {}-{}  {:.9f} s  {}\n", labels.of(a), a.begin, a.end,
                     static_cast<double>(a.begin) * 1000.0 / milli_hz,
                     dec::showsBytes(classes, a.cls) ? dec::formatAnnotation(classes, a, options, bytes)
                                                     : dec::formatAnnotation(classes, a, options));
      return piece.goesOn();
    };
    auto printed = results_->eachInOrder(rows, put, options_.stop);
    (void)piece.flush();
    return printed;
  }

  std::span<ConfiguredDecoder> decoders_;
  const dec::SignalView& decoded_;
  const dec::SignalView& printed_;
  std::ostream& out_;
  const DecodeOptions& options_;
  ag::AnnotationBudget memory_;
  std::deque<dec::JobMemory> jobs_;
  std::unique_ptr<DecodedResults> results_;
  std::string errors_;
};

}

std::expected<std::vector<ConfiguredDecoder>, std::string> validateDecoders(
    const CliOptions& opts, const bitoscope::decode::DecoderRegistry& registry, uint32_t samples_per_window) {
  std::vector<bitoscope::decode::CapturedChannel> captured;
  for (const Channel& channel : opts.channels) captured.push_back({channel.index, channel.name});

  uint64_t capture_samples = opts.total_samples;
  if (opts.trigger.has_value()) {
    const auto sizes = triggerSizesOf(opts, samples_per_window);
    if (!sizes) return std::unexpected(sizes.error());
    capture_samples = sizes->length;
  }
  const bitoscope::decode::CaptureFacts facts{opts.sample_rate_milli_hz,
                                              static_cast<uint32_t>(opts.channels.size()),
                                              capture_samples};
  auto plan = bitoscope::decode::planChain(opts.decoders, registry, captured, facts);
  if (!plan) return std::unexpected(std::move(plan.error()));
  for (ConfiguredDecoder& instance : plan->instances) {
    auto rows = bitoscope::decode::takeDerivedRows(*instance.decoder);
    if (!rows) return std::unexpected(std::format("-P '{}': {}", instance.spec, rows.error()));
    instance.derived_rows = std::move(*rows);
  }
  return std::move(plan->instances);
}

std::expected<void, std::string> runDecoders(std::span<ConfiguredDecoder> decoders,
                                             const bitoscope::capture::RawCaptureBuffer& buffer,
                                             bitoscope::capture::CaptureExtent extent, std::ostream& out,
                                             const DecodeOptions& options) {
  if (decoders.empty()) return {};
  const auto decoded = bitoscope::capture::RawBufferSignalView::create(buffer, extent, options.tail);
  const auto printed = bitoscope::capture::RawBufferSignalView::create(buffer, extent, options.tail);
  for (const auto* view : {&decoded, &printed}) {
    if (!*view) return std::unexpected(std::format("cannot decode capture: {}", view->error()));
  }
  try {
    return ChainRun(decoders, *decoded, *printed, out, options).run();
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("cannot decode capture: {}", kResultsOutOfMemory));
  }
}

std::vector<std::pair<std::string, std::string>> decoderSetup(std::span<const ConfiguredDecoder> decoders) {
  std::vector<std::pair<std::string, std::string>> setup;
  for (const ConfiguredDecoder& entry : decoders) {
    bitoscope::decode::DecoderSpec spec = bitoscope::decode::parseDecoderSpec(entry.spec).value();
    const bitoscope::decode::OptionMap& resolved = entry.decoder->resolvedOptions();
    for (const bitoscope::decode::OptionSpec& option : entry.decoder->options()) {
      if (option.type != bitoscope::decode::OptionType::Integer) continue;
      for (auto& [key, value] : spec.settings) {
        if (key == option.name) value = resolved.at(key);
      }
    }
    setup.emplace_back(spec.name, bitoscope::decode::settingsText(spec));
  }
  return setup;
}

}
