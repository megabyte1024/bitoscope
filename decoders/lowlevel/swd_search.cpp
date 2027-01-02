/*
 * SPDX-License-Identifier: MIT
 */

#include "swd_search.h"

#include <bit>

#include "swd_request.h"

namespace bitoscope::decoders_lowlevel {

static_assert(swdClocksWithData(4) < 64, "search looks back over one transfer of longest turnaround");

void SwdSearch::restart() { *this = SwdSearch(); }

void SwdSearch::restartAfterRefusal(uint32_t turnaround) {
  restart();
  const uint32_t clocksSinceRequest = kSwdRequestBits + turnaround + kSwdAnswerBits;
  chains_[(clock_ - 1 - clocksSinceRequest) % kRemembered].transfers = 1;
}

bool SwdSearch::transferEndsHere(uint64_t last64Bits, uint32_t turnaround) {
  const uint32_t withData = swdClocksWithData(turnaround);
  const uint32_t withoutData = swdClocksWithoutData(turnaround);
  const auto answerOf = [turnaround](uint64_t bits) {
    return static_cast<uint32_t>(bits >> (kSwdRequestBits + turnaround)) & 7u;
  };
  const auto refused = [&](uint64_t bits) {
    return swdRequestFits(bits & 0xFF) && (answerOf(bits) == kSwdWait || answerOf(bits) == kSwdFault);
  };

  Chain here;
  const auto offer = [&here](const Chain& chain) {
    const bool bothLeadHere = chain.transfers == here.transfers && chain.overrunDetection != here.overrunDetection;
    if (chain.transfers > here.transfers) here = chain;
    if (bothLeadHere) here.overrunDetection.reset();
  };
  const auto offerRefusal = [&](Chain chain, bool overrunDetection) {
    if (chain.overrunDetection.value_or(overrunDetection) != overrunDetection) return;
    chain.overrunDetection = overrunDetection;
    offer(chain);
  };

  const bool idle = last64Bits >> 63 == 0;
  if (idle) offer(chainBefore(1));
  if (const uint64_t bits = last64Bits >> (64 - withoutData); refused(bits)) offerRefusal(chainBefore(withoutData), false);

  bool proven = false;
  const uint64_t bits = last64Bits >> (64 - withData);
  if (refused(bits)) {
    offerRefusal(chainBefore(withData), true);
  } else if (swdRequestFits(bits & 0xFF) && answerOf(bits) == kSwdOk) {
    const uint64_t dataAndParity = bits >> swdFirstDataClock(swdRequestOf(bits & 0xFF), turnaround);
    if (std::popcount(dataAndParity & 0x1'FFFF'FFFF) % 2 == 0) {
      Chain chain = chainBefore(withData);
      ++chain.transfers;
      offer(chain);
      proven = chain.transfers >= kTransfersThatProve && onlyOneReading(withData);
      if (proven) overrunDetectionFound_ = here.overrunDetection;
    }
  }
  chains_[clock_++ % kRemembered] = here;
  return proven;
}

bool SwdSearch::onlyOneReading(uint32_t clocksOfTransfer) const {
  for (uint32_t clocks = 1; clocks < clocksOfTransfer; ++clocks) {
    if (chainBefore(clocks).transfers >= 2) return false;
  }
  return true;
}

}
