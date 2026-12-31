/*
 * SPDX-License-Identifier: MIT
 */

#include "host_signal_generator.h"

#include <optional>
#include <string>
#include <utility>

#include <capnp/message.h>

#include "signal_generator.capnp.h"
#include "ipc_capnp_boundary.h"
#include "ipc_capnp_values.h"

namespace bitoscope::ipc::siggen {

namespace {

namespace w = bitoscope::ipc::wire::siggen;
using detail::asData;
using detail::asText;

void build(w::Waveform::Builder out, const Waveform& in) {
  if (!in.name.empty()) out.setName(asText(in.name));
  if (!in.params.empty()) out.setParams(asData(in.params));
}

}

std::expected<Bytes, std::string> encodeCommand(const SignalGeneratorCommand& command) {
  return detail::buildMessage([&](capnp::MessageBuilder& message) {
    auto root = message.initRoot<w::SignalGeneratorCommand>();
    root.setChannelMask(command.channelMask);
    if (const auto* start = std::get_if<StartOutput>(&command.action)) {
      build(root.initStart(), start->waveform);
    } else if (std::holds_alternative<StopOutput>(command.action)) {
      root.setStop();
    } else {
      build(root.initConfigure(), std::get<ConfigureOutput>(command.action).waveform);
    }
  });
}

std::expected<Bytes, std::string> encodeSquare(const SquareWaveParams& params) {
  return detail::buildMessage([&](capnp::MessageBuilder& message) {
    auto root = message.initRoot<w::SquareWaveParams>();
    root.setFrequencyMilliHz(params.frequencyMilliHz);
    root.setDutyPercent(params.dutyPercent);
  });
}

std::expected<SignalGeneratorInfo, DecodeError> decodeInfo(std::span<const uint8_t> bytes) {
  SignalGeneratorInfo out;
  auto error = detail::readMessage(bytes, [&](capnp::MessageReader& reader) -> std::optional<DecodeError> {
    auto root = reader.getRoot<w::SignalGeneratorInfo>();
    out.numChannels = root.getNumChannels();
    for (capnp::Text::Reader name : root.getSupportedWaveforms()) out.supportedWaveforms.push_back(detail::toString(name));
    out.minFrequencyMilliHz = root.getMinFrequencyMilliHz();
    out.maxFrequencyMilliHz = root.getMaxFrequencyMilliHz();
    out.supportsSynchronizedStart = root.getSupportsSynchronizedStart();
    if (out.numChannels == 0) return missingField("siggen info has no channels");
    return std::nullopt;
  });
  if (error) return std::unexpected(std::move(*error));
  return out;
}

}
