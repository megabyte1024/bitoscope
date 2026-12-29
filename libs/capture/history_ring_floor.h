/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::capture {

class CapturePlan;
class Reservation;

uint64_t historyRingWindows(const Reservation& reservation);

uint64_t historyRingSamples(const Reservation& reservation);

uint64_t triggeredArenaCap(const CapturePlan& plan, uint64_t block_bytes);

}
