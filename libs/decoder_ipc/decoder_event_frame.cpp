/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_event_frame.h"

#include <cstdint>
#include <span>

#include <capnp/message.h>

#include "envelope.capnp.h"
#include "ipc_capnp_builder.h"
#include "ipc_decoder.h"

namespace bitoscope::ipc::decoder {

std::expected<Frame, std::string> encodeEventFrame(const ipc::detail::MessageBuildFn& event) {
  return ipc::detail::buildFrame([&](capnp::MessageBuilder& message) {
    ipc::detail::ReusedBuilder built;
    event(built.get());
    auto out = message.initRoot<wire::Envelope>().initFacetEvent();
    out.setFacet(capnp::Text::Reader(kFacetName.data(), kFacetName.size()));
    auto payload = out.initPayload(static_cast<unsigned>(ipc::detail::serializedBytes(built.get())));
    ipc::detail::serializeInto(built.get(), std::span<uint8_t>(payload.begin(), payload.size()));
  });
}

}
