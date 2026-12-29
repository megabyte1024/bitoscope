/*
 * SPDX-License-Identifier: MIT
 */

#include "facet_access.h"

#include <algorithm>
#include <format>
#include <utility>
#include <vector>

namespace bitoscope::acquisition {

namespace {

std::string joinSorted(std::vector<std::string> names) {
  std::sort(names.begin(), names.end());
  std::string joined;
  for (const std::string& name : names) {
    if (!joined.empty()) {
      joined += ", ";
    }
    joined += name;
  }
  return joined;
}

}

std::expected<const ipc::FacetInfo*, std::string> findFacet(const host::pipe::DriverDevice& session,
                                                            std::string_view name) {
  std::vector<std::string> advertised;
  for (const ipc::FacetInfo& facet : session.device.facets) {
    if (facet.name == name) {
      if (!facet.unusable.empty()) {
        return std::unexpected(std::format("driver '{}' has '{}' facet this host cannot use: {}",
                                           session.driver_device_id, name, facet.unusable));
      }
      return &facet;
    }
    advertised.push_back(facet.name);
  }
  return std::unexpected(std::format(
      "driver '{}' has no '{}' facet ({})", session.driver_device_id, name,
      advertised.empty() ? "it advertises none" : std::format("it advertises: {}", joinSorted(advertised))));
}

std::expected<host::pipe::LaAcquisitionClient, std::string> makeLaClient(const host::pipe::DriverDevice& session,
                                                                         host::FacetTransport& transport,
                                                                         FacetVersion required) {
  const auto facet = findFacet(session, host::pipe::kLaAcquisitionFacetName);
  if (!facet.has_value()) {
    return std::unexpected(facet.error());
  }
  const FacetVersion advertised{(*facet)->version.major, (*facet)->version.minor};
  if (advertised.major < required.major ||
      (advertised.major == required.major && advertised.minor < required.minor)) {
    return std::unexpected(std::format("driver '{}' advertises {} version {}.{}, but this host needs at least {}.{} "
                                       "(version that echoes capture id)", session.driver_device_id,
                                       host::pipe::kLaAcquisitionFacetName, advertised.major, advertised.minor,
                                       required.major, required.minor));
  }
  if (advertised.major > ipc::la::kFacetMajor) {
    return std::unexpected(std::format("driver '{}' gives {} in version {}.{}, and this program knows version {} only",
                                       session.driver_device_id, host::pipe::kLaAcquisitionFacetName, advertised.major,
                                       advertised.minor, ipc::la::kFacetMajor));
  }
  auto caps = host::pipe::LaAcquisitionClient::parseCapabilities((*facet)->info);
  if (!caps.has_value()) {
    return std::unexpected(std::format("driver '{}': {}", session.driver_device_id, caps.error()));
  }
  return host::pipe::LaAcquisitionClient(
      host::FacetClient(transport, session.driver_device_id, std::string(host::pipe::kLaAcquisitionFacetName)),
      std::move(*caps));
}

std::expected<void, std::string> requireBulkRing(const host::pipe::DriverDevice& session,
                                                 const host::pipe::LaAcquisitionClient& la) {
  if (la.capabilities().bulk_ring) return {};
  return std::unexpected(std::format("driver '{}' cannot deliver samples: its {} facet does not write bulk ring "
                                     "(LaAcquisitionInfo.bulk_ring), and samples travel no other way; nothing was "
                                     "started", session.driver_device_id, host::pipe::kLaAcquisitionFacetName));
}

std::expected<host::pipe::SiggenClient, std::string> makeSiggenClient(const host::pipe::DriverDevice& session,
                                                                      host::FacetTransport& transport) {
  const auto facet = findFacet(session, host::pipe::kSiggenFacetName);
  if (!facet.has_value()) {
    return std::unexpected(facet.error());
  }
  auto caps = host::pipe::SiggenClient::parseCapabilities((*facet)->info);
  if (!caps.has_value()) {
    return std::unexpected(std::format("driver '{}': {}", session.driver_device_id, caps.error()));
  }
  return host::pipe::SiggenClient(
      host::FacetClient(transport, session.driver_device_id, std::string(host::pipe::kSiggenFacetName)), std::move(*caps));
}

std::expected<ipc::firmware::FirmwareUpdateInfo, std::string> firmwareUpdateInfo(const host::pipe::DriverDevice& session) {
  const auto facet = findFacet(session, host::pipe::kFirmwareUpdateFacetName);
  if (!facet.has_value()) {
    return std::unexpected(facet.error());
  }
  auto info = host::pipe::FirmwareUpdateClient::parseInfo((*facet)->info);
  if (!info.has_value()) {
    return std::unexpected(std::format("driver '{}': {}", session.driver_device_id, info.error()));
  }
  return std::move(*info);
}

std::expected<host::pipe::FirmwareUpdateClient, std::string> makeFirmwareUpdateClient(
    const host::pipe::DriverDevice& session, host::FacetTransport& transport) {
  auto info = firmwareUpdateInfo(session);
  if (!info) return std::unexpected(std::move(info.error()));
  return host::pipe::FirmwareUpdateClient(
      host::FacetClient(transport, session.driver_device_id, std::string(host::pipe::kFirmwareUpdateFacetName)),
      std::move(*info));
}

}
