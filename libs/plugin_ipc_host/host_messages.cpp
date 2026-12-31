/*
 * SPDX-License-Identifier: MIT
 */

#include "host_messages.h"

#include <format>
#include <optional>
#include <string>
#include <utility>

#include <capnp/message.h>

#include "envelope.capnp.h"
#include "host_properties_wire.h"
#include "ipc_capnp_values.h"
#include "ipc_envelope_wire.h"

namespace bitoscope::ipc {

namespace {

namespace w = bitoscope::ipc::wire;
using detail::asData;
using detail::asText;
using detail::toBytes;

void buildBody(w::Envelope::Builder root, const Handshake& in) {
  auto out = root.initHandshake();
  out.setMinMajor(in.minMajor);
  out.setMaxMajor(in.maxMajor);
  out.setMinor(in.minor);
  if (!in.requestedFacets.empty()) {
    auto requested = out.initRequestedFacets(static_cast<unsigned>(in.requestedFacets.size()));
    for (unsigned i = 0; i < in.requestedFacets.size(); ++i) {
      const FacetRequest& request = in.requestedFacets[i];
      if (!request.name.empty()) requested[i].setName(asText(request.name));
      requested[i].setMinMajor(request.minMajor);
      requested[i].setMaxMajor(request.maxMajor);
    }
  }
}

void buildBody(w::Envelope::Builder root, const FacetCommand& in) {
  auto out = root.initFacetCommand();
  if (!in.facet.empty()) out.setFacet(asText(in.facet));
  if (!in.payload.empty()) out.setPayload(asData(in.payload));
}

void buildBody(w::Envelope::Builder root, const props::SetProperties& in) {
  props::detail::build(root.initSetProperties(), in);
}

void buildBody(w::Envelope::Builder root, const ListAgain&) { root.initListAgain(); }

std::vector<std::string> readTexts(capnp::List<capnp::Text>::Reader in) {
  std::vector<std::string> out;
  out.reserve(in.size());
  for (capnp::Text::Reader text : in) out.push_back(detail::toString(text));
  return out;
}

Version read(w::Version::Reader in) { return Version{in.getMajor(), in.getMinor()}; }

std::optional<DecodeError> read(w::FacetInfo::Reader in, FacetInfo& out) {
  out.name = detail::toString(in.getName());
  if (out.name.empty()) return missingField("facet has no name");
  out.version = read(in.getVersion());
  out.info = toBytes(in.getInfo());
  out.capabilities = readTexts(in.getCapabilities());
  out.unusable = detail::toString(in.getUnusable());
  for (uint32_t major : in.getMajors()) out.majors.push_back(major);
  if (auto error = props::detail::read(in.getProperties(), out.properties)) {
    error->message = std::format("facet {}: {}", out.name, error->message);
    return error;
  }
  return std::nullopt;
}

std::optional<DecodeError> read(w::DeviceInfo::Reader in, DeviceInfo& out, bool requireId) {
  out.id = detail::toString(in.getId());
  if (requireId && out.id.empty()) return missingField("device has no id");
  out.name = detail::toString(in.getName());
  for (w::FacetInfo::Reader facet : in.getFacets()) {
    FacetInfo info;
    if (auto error = read(facet, info)) return error;
    out.facets.push_back(std::move(info));
  }
  out.serialNumber = detail::toString(in.getSerialNumber());
  out.unavailable = static_cast<UnavailableReason>(static_cast<uint16_t>(in.getUnavailable()));
  out.unavailableDetail = detail::toString(in.getUnavailableDetail());
  out.identified = in.getIdentified();
  return std::nullopt;
}

std::optional<DecodeError> readBody(w::Envelope::Reader root, PluginBody& body) {
  const uint64_t requestId = root.getRequestId();
  switch (root.which()) {
    case w::Envelope::NONE:
      return emptyUnion("envelope holds no message");
    case w::Envelope::HANDSHAKE_REPLY: {
      if (auto error = needsRequestId(requestId, "handshake reply")) return error;
      auto in = root.getHandshakeReply();
      HandshakeReply out;
      out.accepted = in.getAccepted();
      out.major = in.getMajor();
      out.minor = in.getMinor();
      out.message = detail::toString(in.getMessage());
      if (auto error = read(in.getDevice(), out.device, out.accepted)) return error;
      out.unavailable = static_cast<UnavailableReason>(static_cast<uint16_t>(in.getUnavailable()));
      out.pluginVersion = detail::toString(in.getPluginVersion());
      body = std::move(out);
      return std::nullopt;
    }
    case w::Envelope::FACET_REPLY: {
      if (auto error = needsRequestId(requestId, "facet reply")) return error;
      auto in = root.getFacetReply();
      body = FacetReply{in.getOk(), detail::toString(in.getMessage()), toBytes(in.getPayload()),
                        detail::toString(in.getRefusedProperty())};
      return std::nullopt;
    }
    case w::Envelope::FACET_EVENT: {
      auto in = root.getFacetEvent();
      FacetEvent out{detail::toString(in.getFacet()), toBytes(in.getPayload())};
      if (out.facet.empty()) return missingField("facet event names no facet");
      body = std::move(out);
      return std::nullopt;
    }
    case w::Envelope::LOG_EVENT: {
      auto in = root.getLogEvent();
      body = LogEvent{static_cast<LogLevel>(static_cast<uint16_t>(in.getLevel())), detail::toString(in.getMessage()),
                      detail::toString(in.getSource())};
      return std::nullopt;
    }
    case w::Envelope::DEVICE_LIST: {
      auto in = root.getDeviceList();
      DeviceList out;
      for (w::DeviceInfo::Reader device : in.getDevices()) {
        DeviceInfo info;
        if (auto error = read(device, info, true)) return error;
        out.devices.push_back(std::move(info));
      }
      out.supportsWatch = in.getSupportsWatch();
      out.driverName = detail::toString(in.getDriverName());
      out.pluginVersion = detail::toString(in.getPluginVersion());
      body = std::move(out);
      return std::nullopt;
    }
    case w::Envelope::DEVICE_LISTED: {
      DeviceListed out;
      if (auto error = read(root.getDeviceListed().getDevice(), out.device, true)) return error;
      body = std::move(out);
      return std::nullopt;
    }
    case w::Envelope::DEVICE_DETACHED: {
      auto in = root.getDeviceDetached();
      DeviceDetached out{detail::toString(in.getId()), detail::toString(in.getReason())};
      if (out.id.empty()) return missingField("device-detached event names no device");
      body = std::move(out);
      return std::nullopt;
    }
    case w::Envelope::REFUSAL: {
      auto in = root.getRefusal();
      body = Refusal{detail::toString(in.getMessage())};
      return std::nullopt;
    }
    case w::Envelope::WATCH_FAILED: {
      body = WatchFailed{detail::toString(root.getWatchFailed().getReason())};
      return std::nullopt;
    }
    case w::Envelope::OPEN_PROGRESS: {
      auto in = root.getOpenProgress();
      body = OpenProgress{static_cast<OpenProgressCode>(static_cast<uint16_t>(in.getCode())),
                          detail::toString(in.getDetail())};
      return std::nullopt;
    }
    default:
      return unknownMessage("plugin", static_cast<uint16_t>(root.which()));
  }
}

}

std::expected<Frame, std::string> encodeFrame(const HostMessage& message) {
  return detail::encodeEnvelope(message, [](w::Envelope::Builder root, const auto& body) { buildBody(root, body); });
}

std::expected<PluginMessage, DecodeError> decodePluginMessage(std::span<const uint8_t> bytes) {
  return detail::decodeEnvelope<PluginMessage>(bytes, readBody);
}

}
