/*
 * SPDX-License-Identifier: MIT
 */

#include "native_rffe.h"

#include "mipi_lines.h"
#include "rffe_bus.h"

namespace bitoscope::decoders_lowlevel {

std::expected<void, std::string> NativeRffe::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  RffeBus bus(out, job.option("show_bits") != "no");
  return decodeMipiLines("RFFE", job, input, bus);
}

}
