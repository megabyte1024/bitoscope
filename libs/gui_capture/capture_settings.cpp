/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_settings.h"

#include <algorithm>
#include <format>
#include <limits>

#include "block_clearing.h"
#include "bound_row.h"
#include "capture_plan.h"
#include "ring_config.h"
#include "trigger_split.h"
#include "triggered_window.h"

namespace bitoscope::gui_capture {

namespace {

using bitoscope::host::pipe::LaCapabilities;

std::vector<uint64_t> sortedRates(const LaCapabilities& capabilities) {
  std::vector<uint64_t> rates = capabilities.supported_sample_rates_milli_hz;
  std::sort(rates.begin(), rates.end());
  rates.erase(std::unique(rates.begin(), rates.end()), rates.end());
  return rates;
}

bool listed(const LaCapabilities& capabilities, uint64_t rate) {
  const auto& table = capabilities.supported_sample_rates_milli_hz;
  return std::find(table.begin(), table.end(), rate) != table.end();
}

uint64_t highestAllowedRate(const LaCapabilities& capabilities, uint32_t channelMask) {
  const std::vector<uint64_t> rates = sortedRates(capabilities);
  if (rates.empty()) return 0;
  uint64_t best = rates.front();
  for (uint64_t rate : rates) {
    if (capabilities.allowsRate(channelMask, rate)) best = rate;
  }
  return best;
}

uint64_t defaultRate(const LaCapabilities& capabilities, uint32_t channelMask) {
  const uint64_t preferred = capabilities.default_sample_rate_milli_hz;
  if (preferred != 0 && capabilities.allowsRate(channelMask, preferred)) return preferred;
  return highestAllowedRate(capabilities, channelMask);
}

}

std::expected<LaCapabilities, std::string> capabilitiesOf(const bitoscope::ipc::DeviceInfo& device) {
  for (const bitoscope::ipc::FacetInfo& facet : device.facets) {
    if (facet.name == bitoscope::ipc::la::kFacetName) {
      return bitoscope::host::pipe::LaAcquisitionClient::parseCapabilities(facet.info);
    }
  }
  return std::unexpected(std::format("device '{}' has no {} facet: it cannot capture", device.id,
                                     bitoscope::ipc::la::kFacetName));
}

CaptureSettings defaultSettings(const LaCapabilities& capabilities) {
  CaptureSettings settings;
  settings.channels.assign(capabilities.num_channels, true);
  settings.sampleRateMilliHz = defaultRate(capabilities, selectedChannelMask(settings));
  return settings;
}

CaptureSettings fitToDevice(CaptureSettings settings, const LaCapabilities& capabilities) {
  settings.channels.resize(capabilities.num_channels, false);
  if (!settings.channels.empty() && selectedChannelCount(settings) == 0) settings.channels[0] = true;
  if (!capabilities.supported_sample_rates_milli_hz.empty() && !listed(capabilities, settings.sampleRateMilliHz)) {
    settings.sampleRateMilliHz = defaultRate(capabilities, selectedChannelMask(settings));
  }
  lowerRateToChannels(settings, capabilities);
  return settings;
}

uint32_t selectedChannelCount(const CaptureSettings& settings) {
  return static_cast<uint32_t>(std::count(settings.channels.begin(), settings.channels.end(), true));
}

uint32_t selectedChannelMask(const CaptureSettings& settings) {
  uint32_t mask = 0;
  for (size_t c = 0; c < settings.channels.size() && c < 32; ++c) {
    if (settings.channels[c]) mask |= uint32_t{1} << c;
  }
  return mask;
}

void lowerRateToChannels(CaptureSettings& settings, const LaCapabilities& capabilities) {
  const uint32_t channels = selectedChannelMask(settings);
  if (capabilities.allowsRate(channels, settings.sampleRateMilliHz)) return;
  settings.sampleRateMilliHz = highestAllowedRate(capabilities, channels);
}

std::vector<RateChoice> rateChoices(const LaCapabilities& capabilities, uint32_t channelMask) {
  std::vector<RateChoice> choices;
  for (uint64_t rate : sortedRates(capabilities)) {
    choices.push_back(RateChoice{rate, capabilities.allowsRate(channelMask, rate)});
  }
  return choices;
}

std::expected<TriggerRange, std::string> triggerRange(uint64_t lengthSamples, uint32_t preTriggerPercent) {
  if (preTriggerPercent > 100) {
    return std::unexpected(std::format("pre-trigger ratio {} is outside 0-100", preTriggerPercent));
  }
  if (lengthSamples == 0) return std::unexpected("capture of zero samples has nothing to trigger in");
  const bitoscope::trigger::PrePostSplit split = bitoscope::trigger::splitPreTrigger(
      lengthSamples, bitoscope::trigger::preTriggerSamplesForRatio(lengthSamples, preTriggerPercent));
  return TriggerRange{split.pre, split.post};
}

std::expected<CaptureRequest, SettingsProblem> buildCaptureRequest(
    const CaptureSettings& settings, const LaCapabilities& capabilities, uint32_t hardwareThreads,
    const std::map<std::string, std::vector<ipc::props::PropertyValue>>& facetProperties,
    const trigger_file::TriggerFile& trigger, std::vector<trigger_items::Vocabulary> triggerWords) {
  using Kind = SettingsProblem::Kind;
  CaptureRequest built;
  for (uint32_t c = 0; c < settings.channels.size(); ++c) {
    if (!settings.channels[c]) continue;
    if (c >= capabilities.num_channels || c >= 32) {
      return std::unexpected(SettingsProblem{Kind::TooManyChannels, c});
    }
    built.deviceChannels.push_back(c);
  }
  const uint32_t mask = selectedChannelMask(settings);
  const uint32_t channels = static_cast<uint32_t>(built.deviceChannels.size());
  if (channels == 0) return std::unexpected(SettingsProblem{Kind::NoChannel});
  const uint64_t rate = settings.sampleRateMilliHz;
  if (rate == 0) return std::unexpected(SettingsProblem{Kind::NoRate});
  if (!capabilities.supported_sample_rates_milli_hz.empty() && !listed(capabilities, rate)) {
    return std::unexpected(SettingsProblem{.kind = Kind::RateNotOffered, .rate = rate});
  }
  if (const auto ceiling = capabilities.rateCeiling(mask); ceiling && rate > ceiling->milliHz) {
    return std::unexpected(SettingsProblem{.kind = Kind::RateAboveCeiling, .rate = rate, .ceiling = *ceiling});
  }
  if (settings.lengthSamples == 0) return std::unexpected(SettingsProblem{Kind::NoLength});
  if (const uint64_t longest = capture::longestCaptureSamples(rate); settings.lengthSamples > longest) {
    return std::unexpected(SettingsProblem{.kind = Kind::TooLong, .rate = rate, .longest = longest});
  }

  bitoscope::acquisition::AcquireRequest& r = built.request;
  r.channel_mask = mask;
  r.sample_rate_milli_hz = rate;
  r.total_samples = settings.lengthSamples;
  r.pyramid = true;
  r.live_tail = true;
  const uint64_t bytes_per_second = bitoscope::acquisition::captureBytesPerSecond(channels, rate);
  r.pack_workers = bitoscope::acquisition::defaultPackWorkers(hardwareThreads, bytes_per_second);
  r.clearing_workers = bitoscope::capture::defaultClearingWorkers(hardwareThreads);
  for (const auto& [facet, values] : facetProperties) {
    if (facet == bitoscope::ipc::la::kFacetName) {
      r.properties = values;
    } else {
      r.other_facet_properties[facet] = values;
    }
  }
  built.requestedSamples = settings.lengthSamples;
  built.samplesPerWindow = bitoscope::capture::triggeredWindowSamples(rate);
  if (!trigger.row.steps.empty()) {
    const auto bound = trigger_row::bind(trigger.row, built.deviceChannels, rate, triggerWords);
    if (!bound && bound.error().notCaptured) {
      return std::unexpected(
          SettingsProblem{.kind = Kind::TriggerNotCaptured, .trigger = trigger_row::problemText(bound.error())});
    }
    auto range = triggerRange(settings.lengthSamples, settings.preTriggerPercent);
    if (!range) return std::unexpected(SettingsProblem{Kind::BadPreTrigger});
    r.trigger = bitoscope::trigger::TriggerRequest{trigger.row, range->pre, range->post, 0,
                                                    std::move(triggerWords)};
    built.requestedSamples = range->pre + range->post;
    built.triggerName = trigger.name;
    built.triggerNote = trigger.note;
  }
  return built;
}

Alternatives alternativesThatStore(const CaptureSettings& settings, const LaCapabilities& capabilities,
                                   const std::function<bool(const CaptureSettings&)>& storesSomething) {
  const auto works = [&](const CaptureSettings& candidate) {
    return capabilities.allowsRate(selectedChannelMask(candidate), candidate.sampleRateMilliHz) &&
           storesSomething(candidate);
  };
  Alternatives found;
  std::vector<uint32_t> selected;
  for (uint32_t c = 0; c < settings.channels.size(); ++c) {
    if (settings.channels[c]) selected.push_back(c);
  }
  for (size_t count = selected.size(); count-- > 1;) {
    CaptureSettings candidate = settings;
    for (size_t i = count; i < selected.size(); ++i) {
      candidate.channels[selected[i]] = false;
    }
    if (works(candidate)) {
      found.channels = static_cast<uint32_t>(count);
      break;
    }
  }
  std::vector<uint64_t> rates = sortedRates(capabilities);
  for (auto it = rates.rbegin(); it != rates.rend(); ++it) {
    if (*it >= settings.sampleRateMilliHz) continue;
    CaptureSettings candidate = settings;
    candidate.sampleRateMilliHz = *it;
    if (works(candidate)) {
      found.rateMilliHz = *it;
      break;
    }
  }
  for (auto it = kLengthChoices.rbegin(); it != kLengthChoices.rend(); ++it) {
    if (*it >= settings.lengthSamples) continue;
    CaptureSettings candidate = settings;
    candidate.lengthSamples = *it;
    if (works(candidate)) {
      found.lengthSamples = *it;
      break;
    }
  }
  return found;
}

std::string channelDisplayName(const std::vector<std::string>& presetNames, std::uint32_t deviceChannel) {
  if (deviceChannel < presetNames.size() && !presetNames[deviceChannel].empty()) {
    return presetNames[deviceChannel];
  }
  return std::to_string(deviceChannel);
}

}
