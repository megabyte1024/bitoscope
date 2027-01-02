/*
 * SPDX-License-Identifier: MIT
 */

#include "native_spmi.h"

#include "mipi_lines.h"
#include "spmi_bus.h"

namespace bitoscope::decoders_lowlevel {

std::expected<void, std::string> NativeSpmi::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  SpmiBus bus(out, job.option("show_bits") != "no");
  return decodeMipiLines("SPMI", job, input, bus);
}

}
