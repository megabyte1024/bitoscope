/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>

#include "dense_span.h"

namespace bitoscope::waveform_view {

void widenEdges(std::span<uint8_t> columns, std::span<const DenseSpan> spans, uint32_t edgeColumns);

}
