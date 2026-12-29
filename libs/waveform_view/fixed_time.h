/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::waveform_view {

int64_t sampleTimePicoseconds(int64_t sample, uint64_t sampleRateMilliHz);

int64_t samplesFromPicoseconds(int64_t picoseconds, uint64_t sampleRateMilliHz);

uint64_t frequencyMilliHzFromPeriod(int64_t periodPicoseconds);

uint32_t dutyBasisPoints(int64_t highPicoseconds, int64_t periodPicoseconds);

}
