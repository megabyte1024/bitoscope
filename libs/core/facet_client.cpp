/*
 * SPDX-License-Identifier: MIT
 */

#include "facet_client.h"

#include <format>

namespace bitoscope::host {

std::expected<std::string, std::string> FacetClient::send(
    const std::expected<ipc::Bytes, std::string>& command) const {
  if (!command) return std::unexpected(std::format("command of {} cannot be encoded: {}", facet_, command.error()));
  const std::string_view payload(reinterpret_cast<const char*>(command->data()), command->size());
  return transport_->sendCommand(driver_device_id_, facet_, payload);
}

}
