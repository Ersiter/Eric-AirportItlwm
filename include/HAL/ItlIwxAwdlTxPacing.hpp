#pragma once

#include <stdint.h>

namespace ItlAWDL {
// Total outstanding MPDUs, including those already posted to firmware.
constexpr unsigned computeInFlightCap(bool sameChannel, bool dedicated,
    uint32_t remainingWindowUs, uint32_t txRateKbps, bool baActive,
    unsigned hwRingFree, unsigned maxCap, bool recentFail = false,
    bool ownedVstaCoex = true)
{
    const unsigned ceiling = recentFail ? (dedicated || sameChannel ? 16 : 8) :
        dedicated ? 48 : sameChannel ? 40 : ownedVstaCoex ? 24 : 16;
    unsigned cap = baActive ? 8 + txRateKbps / 10000 : 8;
    if (cap > ceiling)
        cap = ceiling;

    // Stop replenishing for the last millisecond. Ramp over the preceding
    // 15 ms, rounding up so short windows can still make progress.
    if (remainingWindowUs <= 1000)
        return 0;
    if (remainingWindowUs < 16000)
        cap = (cap * (remainingWindowUs - 1000) + 14999) / 15000;
    if (hwRingFree == 0)
        return 0;
    if (cap > maxCap)
        cap = maxCap;
    return cap;
}
}
