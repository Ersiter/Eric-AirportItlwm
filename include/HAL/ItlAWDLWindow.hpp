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

template <typename ChannelAt, typename ChannelAllowed>
PeerWindow peerWindow(int64_t startUs, int64_t endUs, int64_t peerReferenceUs,
    int64_t peerSlotUs, ChannelAt channelAt, ChannelAllowed channelAllowed)
{
    if (peerSlotUs <= 0)
        return {};
    while (startUs < endUs) {
        const int64_t slot = slotFloor(startUs - peerReferenceUs, peerSlotUs);
        const int64_t slotEnd = peerReferenceUs + (slot + 1) * peerSlotUs;
        const int64_t overlapEnd = slotEnd < endUs ? slotEnd : endUs;
        const unsigned channel = channelAt(startUs);
        if (overlapEnd - startUs >= 8 * 1024 && channel && channelAllowed(channel))
            return {static_cast<uint8_t>(channel), startUs, overlapEnd};
        startUs = overlapEnd;
    }
    return {};
}

}
