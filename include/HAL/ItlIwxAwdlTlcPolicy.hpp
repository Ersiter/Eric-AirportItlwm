#pragma once

#include <stdint.h>

namespace ItlAWDL {

// Input and result are MHz, independent of the PHY and firmware enum values.
constexpr uint8_t selectTlcWidth(uint8_t phyWidth, bool peerVht160, bool peerVht80,
    bool peerHt40, bool localVht160, bool peerHe, bool localHe160)
{
    if (phyWidth == 160 && localVht160 && peerVht160 && (!peerHe || localHe160))
        return 160;
    if ((phyWidth == 160 || phyWidth == 80) && peerVht80)
        return 80;
    if ((phyWidth == 160 || phyWidth == 80 || phyWidth == 40) && peerHt40)
        return 40;
    return 20;
}

} // namespace ItlAWDL
