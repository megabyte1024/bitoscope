/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <vector>

#include "ipc_decode_error.h"
#include "ipc_properties.h"
#include "ipc_properties_wire.h"
#include "properties.capnp.h"

namespace bitoscope::ipc::props::detail {

void build(wire::props::SetProperties::Builder out, const SetProperties& in);

std::optional<DecodeError> read(capnp::List<wire::props::PropertyNode>::Reader in, std::vector<PropertyNode>& out);

}
