/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "ring_objects.h"

namespace bitoscope::bulk_ring {

std::expected<SharedMapping, std::string> createSharedMapping(std::string_view name, uint64_t bytes);

std::expected<WakeObject, std::string> createWakeObject(std::string_view ring_name, std::string_view name);

}
