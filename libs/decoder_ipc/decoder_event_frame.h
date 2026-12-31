/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>

#include "ipc_capnp_boundary.h"
#include "ipc_frame.h"

namespace bitoscope::ipc::decoder {

std::expected<Frame, std::string> encodeEventFrame(const ipc::detail::MessageBuildFn& event);

}
