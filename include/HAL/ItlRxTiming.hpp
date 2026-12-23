#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ItlRxTiming {
enum class Clock : uint8_t { Tsf, Gp2 };
enum class Kind : uint8_t { None, Tm, Ftm };

// An unprotected Action response has a 24-byte header followed by a
// category, action, dialog token, follow-up token and timing fields.
inline Kind response(const uint8_t *frame, size_t len)
{
    if (len < 38 || frame[0] != 0xd0 || (frame[1] & 0xc7) || (frame[22] & 15))
        return Kind::None;
    if (frame[24] == 11 && frame[25] == 1)
        return Kind::Tm;
    if (len >= 44 && frame[24] == 4 && frame[25] == 33)
        return Kind::Ftm;
    return Kind::None;
}

struct SyncClock {
    uint64_t us;
    uint32_t addressGeneration;
    uint8_t channel;
    Clock source;
};

inline const char *name(Clock source)
{
    return source == Clock::Tsf ? "tsf64Us" : "gp2Us";
}
}
