#pragma once

#include <stdint.h>

namespace ItlAWDL {

inline int64_t slotFloor(int64_t time, int64_t duration)
{
    return time / duration - (time % duration < 0);
}

struct PeerWindow {
    uint8_t channel;
    int64_t startUs;
    int64_t endUs;
};

#ifdef ITL_EXTERNAL_AWDL_OVERLAP
struct PeerOverlap {
    int64_t endUs;
    uint64_t usable;
};
static_assert(sizeof(PeerOverlap) == 16 && __builtin_offsetof(PeerOverlap, usable) == 8,
    "AWDL overlap C ABI");
extern "C" PeerOverlap itl_awdl_overlap(int64_t, int64_t, int64_t, int64_t);
#endif

template <typename ChannelAt, typename ChannelAllowed>
PeerWindow peerWindow(int64_t startUs, int64_t endUs, int64_t peerReferenceUs,
    int64_t peerSlotUs, ChannelAt channelAt, ChannelAllowed channelAllowed)
{
    if (peerSlotUs <= 0)
        return {};
    while (startUs < endUs) {
#ifdef ITL_EXTERNAL_AWDL_OVERLAP
        const auto window = itl_awdl_overlap(startUs, endUs, peerReferenceUs, peerSlotUs);
        const int64_t overlapEnd = window.endUs;
        const bool usable = window.usable != 0;
#else
        const int64_t slot = slotFloor(startUs - peerReferenceUs, peerSlotUs);
        const int64_t slotEnd = peerReferenceUs + (slot + 1) * peerSlotUs;
        const int64_t overlapEnd = slotEnd < endUs ? slotEnd : endUs;
        const bool usable = overlapEnd - startUs >= 8 * 1024;
#endif
        const unsigned channel = channelAt(startUs);
        if (usable && channel && channelAllowed(channel))
            return {static_cast<uint8_t>(channel), startUs, overlapEnd};
        startUs = overlapEnd;
    }
    return {};
}

}
