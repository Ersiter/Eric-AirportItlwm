#pragma once
#include <stdint.h>

namespace ItlAWDL {

// Annex E. listenerWidth encodes contiguous 20/40/80/160 MHz as 0/1/2/3.
inline uint8_t awdlOperatingClass(uint8_t chan, bool is6Ghz, uint8_t listenerChan,
                                  uint8_t listenerWidth, bool wide5gAllowed, bool isData5g)
{
    if (is6Ghz) return 131;
    if (!chan) return 0;
    if (chan <= 13) return 81;
    if (listenerChan == chan && isData5g && chan != 165) {
        if (listenerWidth == 3 && ((chan >= 36 && chan <= 64) ||
                                   (chan >= 100 && chan <= 128)))
            return 129;
        if (listenerWidth == 2) return 128;
        if (listenerWidth == 1) {
            const unsigned first = chan < 149 ? 36 : 149;
            return (chan < 149 ? 116 : 126) + (((chan - first) / 4) & 1);
        }
    }
    if (chan <= 48) return 115;
    if (chan <= 64) return 118;
    if (chan <= 144) return 121;
    return wide5gAllowed && chan > 161 ? 125 : 124;
}

} // namespace ItlAWDL
