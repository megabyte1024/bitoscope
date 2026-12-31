/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>

#include "ipc_capnp_boundary.h"

namespace bitoscope::plugin_c_sdk {

std::expected<void, std::string> sendBuiltEvent(const ipc::detail::MessageBuildFn& event);

}
