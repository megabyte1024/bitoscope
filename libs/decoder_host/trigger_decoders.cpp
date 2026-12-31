/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_decoders.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <utility>

#include "chain_inputs.h"
#include "plugin_decoder.h"

namespace bitoscope::decoder_host {

using trigger_items::AskedDecoder;
using trigger_items::AskedRead;
using trigger_items::SourceNeeds;
using trigger_items::SourceRequest;

namespace {

decode::DecoderRegistry decodersOf(std::span<const std::shared_ptr<DecoderPluginPool>> programs) {
  decode::DecoderRegistry decoders;
  for (const auto& program : programs) (void)addPluginDecoders(decoders, program);
  return decoders;
}

std::expected<std::vector<decode::ReadFrom>, std::string> readsOf(
    const SourceRequest& request, size_t at, const std::vector<std::unique_ptr<PluginDecoder>>& below) {
  std::vector<decode::ReadFrom> reads;
  for (const AskedRead& read : request.decoders[at].reads) {
    if (read.from >= below.size()) {
      return std::unexpected(std::format("decoder that input '{}' reads is not below it", read.input));
    }
    reads.push_back({read.input, request.decoders[read.from].calledInTrigger, below[read.from].get(), read.output});
  }
  return reads;
}

}

std::expected<trigger_items::Sources, std::string> TriggerDecoders::ask(const SourceRequest& request) {
  StackRequest stack;
  stack.samples_per_window = request.samplesPerWindow;
  std::vector<std::unique_ptr<PluginDecoder>> made;
  const decode::DecoderRegistry decoders = decodersOf(programs_);
  for (size_t at = 0; at < request.decoders.size(); ++at) {
    const AskedDecoder& asked = request.decoders[at];
    const auto serving = std::ranges::find_if(
        programs_, [&](const auto& programs) { return programs->decoder(asked.decoder) != nullptr; });
    if (serving == programs_.end()) {
      return std::unexpected(std::format("decoder '{}' ({}) is not available", asked.calledInTrigger, asked.decoder));
    }
    const auto refused = [&](const std::string& why) {
      return std::unexpected(std::format("decoder '{}': {}", asked.calledInTrigger, why));
    };
    auto decoder = std::make_unique<PluginDecoder>(*serving, *(*serving)->decoder(asked.decoder));
    const auto reads = readsOf(request, at, made);
    if (!reads) return refused(reads.error());
    if (auto fits = decode::configureReading(*decoder, asked.places, asked.options, *reads, decoders); !fits) {
      return refused(fits.error());
    }
    StackedDecoder& stacked = stack.decoders.emplace_back();
    stacked.programs = *serving;
    stacked.setup = decoder->jobSetup({request.sampleRateMilliHz, request.capturedLines, 0});
    stacked.rows = asked.rows;
    for (const AskedRead& read : asked.reads) stacked.reads.push_back({read.input, read.from, read.output});
    stacked.called = asked.calledInTrigger;
    made.push_back(std::move(decoder));
  }
  trigger_items::Sources sources;
  for (auto& source : worker_.askStack(std::move(stack))) sources.push_back(std::move(source));
  return sources;
}

std::expected<SourceNeeds, std::string> TriggerDecoders::leastNeeds(const SourceRequest& request) const {
  SourceNeeds all;
  for (const AskedDecoder& asked : request.decoders) {
    all.memoryBytes += asked.reads.size() * kItemQueueBytes + decode::kMostWaitingBytes;
    if (!asked.reads.empty() && asked.places.empty()) continue;
    const auto needs = leastSourceNeeds({static_cast<uint32_t>(asked.places.size()), request.sampleRateMilliHz,
                                         request.samplesPerWindow});
    if (!needs) return std::unexpected(needs.error());
    all.historySamples = (std::max)(all.historySamples, needs->historySamples);
    all.memoryBytes += needs->memoryBytes;
  }
  return all;
}

}
