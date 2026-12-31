/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_events.h"

#include "decoder_event_frame.h"
#include "frame_output.h"

namespace bitoscope::plugin_c_sdk {

std::expected<void, std::string> sendBuiltEvent(const ipc::detail::MessageBuildFn& event) {
  return sendEvent([&] { return ipc::decoder::encodeEventFrame(event); });
}

}
