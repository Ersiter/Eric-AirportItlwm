#pragma once
#include "AWDLChannels.hpp"

namespace ItlAWDL {

// Stay within the bands for which the driver's action frames have an operating class.
inline bool data5GHz(uint8_t ch)
{
    return ch >= 36 && fixedScheduleChannel(ch);
}

inline unsigned dataEntries(const uint8_t (&plan)[16], uint8_t ch)
{
    unsigned count = 0;
    for (unsigned i = 0; i < 16; ++i)
        if ((i & 7) < 6 && ch && plan[i] == ch)
            ++count;
    return count;
}

// Infrastructure pairs may carry traffic, but by themselves do not establish
// that a peer moved its AWDL schedule to the station's primary.
inline uint8_t nativeDataChannel(uint8_t native, const uint8_t (&peer)[16],
    uint8_t current, uint8_t live, bool needsDiscovery)
{
    if (live && live == current)
        return data5GHz(live) && !socialBit(live) ? live : 0;
    if (!data5GHz(native) || socialBit(native) || needsDiscovery)
        return 0;
    return dataEntries(peer, native) ? native : 0;
}

// ForbiddenItlwm 3caa21bcb, AWDLRtgShare. A station change cancels a
// pending grant. Measure the cooldown from a completed hardware migration.
struct ShareState {
    uint64_t sinceUs;
    uint64_t lastMoveUs;
    uint8_t home;
    bool granted;

    uint8_t update(uint8_t eligible, bool realtime, unsigned entries, uint64_t now)
    {
        if (home != eligible) {
            home = eligible;
            sinceUs = 0;
            granted = false;
        }
        const bool want = home && realtime && entries > 6;
        if (want == granted) {
            sinceUs = 0;
        } else if (!sinceUs) {
            sinceUs = now;
        } else if (now - sinceUs >= (want ? 300000ULL : 3000000ULL) &&
            (!lastMoveUs || now - lastMoveUs >= 2000000ULL)) {
            granted = want;
            sinceUs = 0;
        }
        return granted ? home : 0;
    }
};

} // namespace ItlAWDL
