/*
 * SPDX-License-Identifier: MIT
 */

#include "host_la_acquisition.h"

#include <optional>
#include <string>
#include <utility>

#include <capnp/message.h>

#include "la_acquisition.capnp.h"
#include "ipc_capnp_boundary.h"
#include "ipc_capnp_values.h"

namespace bitoscope::ipc::la {

namespace {

namespace w = bitoscope::ipc::wire::la;
using detail::asText;

}

std::expected<Bytes, std::string> encodeCommand(const LaAcquisitionCommand& command) {
  return detail::buildMessage([&](capnp::MessageBuilder& message) {
    auto root = message.initRoot<w::LaAcquisitionCommand>();
    if (const auto* start = std::get_if<StartCapture>(&command)) {
      auto out = root.initStart();
      out.setSampleRateMilliHz(start->sampleRateMilliHz);
      out.setChannelMask(start->channelMask);
      out.setSampleLimit(start->sampleLimit);
      out.setMode(static_cast<w::AcquisitionMode>(static_cast<uint16_t>(start->mode)));
      out.setCaptureId(start->captureId);
      if (!start->bulkRingName.empty()) out.setBulkRingName(asText(start->bulkRingName));
    } else {
      root.setStop();
    }
  });
}

std::expected<LaAcquisitionInfo, DecodeError> decodeInfo(std::span<const uint8_t> bytes) {
  LaAcquisitionInfo out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    auto root = reader.getRoot<w::LaAcquisitionInfo>();
    out.numChannels = root.getNumChannels();
    for (uint64_t rate : root.getSupportedSampleRatesMilliHz()) out.supportedSampleRatesMilliHz.push_back(rate);
    out.bulkRing = root.getBulkRing();
    for (uint64_t ceiling : root.getRateCeilingsMilliHz()) out.rateCeilingsMilliHz.push_back(ceiling);
    out.defaultSampleRateMilliHz = root.getDefaultSampleRateMilliHz();
    for (w::ChannelPreset::Reader preset : root.getChannelPresets()) {
      out.channelPresets.push_back(
          ChannelPreset{preset.getChannel(), detail::toString(preset.getName()), detail::toString(preset.getColorId())});
    }
    for (w::RateGroup::Reader group : root.getRateGroups()) {
      out.rateGroups.push_back(RateGroup{group.getChannelMask(), group.getRateCeilingMilliHz()});
    }
    if (out.numChannels == 0) return missingField("la.acquisition info has no channels");
    return std::nullopt;
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

std::expected<LaAcquisitionEvent, DecodeError> decodeEvent(std::span<const uint8_t> bytes) {
  LaAcquisitionEvent out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    auto root = reader.getRoot<w::LaAcquisitionEvent>();
    switch (root.which()) {
      case w::LaAcquisitionEvent::NONE:
        return emptyUnion("la.acquisition event holds no event");
      case w::LaAcquisitionEvent::CAPTURE_ENDED: {
        auto in = root.getCaptureEnded();
        CaptureEnded ended{in.getCaptureId(), static_cast<EndReason>(static_cast<uint16_t>(in.getReason())),
                           detail::toString(in.getMessage())};
        if (ended.reason == EndReason::unspecified) return missingField("capture ended with no reason");
        out = std::move(ended);
        return std::nullopt;
      }
    }
    return unknownMember("la.acquisition event", static_cast<uint16_t>(root.which()));
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

}
