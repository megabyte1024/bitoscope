/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "ipc_properties.h"

namespace bitoscope::property_text {

std::expected<ipc::props::PropertyValue, std::string> parseValue(const ipc::props::Property& property,
                                                                 std::string_view text);

std::expected<std::string, std::string> formatValue(const ipc::props::Property& property,
                                                    const ipc::props::PropertyValue& value);

std::expected<std::vector<ipc::props::PropertyValue>, std::string> readSettings(
    const std::vector<ipc::props::PropertyNode>& nodes, const std::map<std::string, std::string>& settings);

}
