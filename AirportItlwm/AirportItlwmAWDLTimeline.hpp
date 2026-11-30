//
//  AirportItlwmAWDLTimeline.hpp
//  Pure conversion from a peer's AWDL clock anchor to the current local slot.
//

#ifndef AirportItlwmAWDLTimeline_hpp
#define AirportItlwmAWDLTimeline_hpp

#include <stdint.h>

namespace ItlAWDL {

struct TimelineClock {
    int64_t refUs;
    uint16_t refSeq;
    uint16_t presenceMode;
    uint32_t slotUs;
};

inline int64_t timelineFloorDiv(int64_t value, int64_t divisor)
{
    return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}

inline bool timelineNow(const TimelineClock &clock, uint64_t nowUs,
    int64_t *refUs, uint16_t *refSeq)
{
    if (!clock.slotUs || !clock.presenceMode || !refUs || !refSeq)
        return false;
    const int64_t elapsed = static_cast<int64_t>(nowUs) - clock.refUs;
    const int64_t slots = timelineFloorDiv(elapsed, clock.slotUs);
    *refUs = clock.refUs + slots * clock.slotUs;
    *refSeq = static_cast<uint16_t>(clock.refSeq + slots * clock.presenceMode);
    return true;
}

}  // namespace ItlAWDL

#endif /* AirportItlwmAWDLTimeline_hpp */
