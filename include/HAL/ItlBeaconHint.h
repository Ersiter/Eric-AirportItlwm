#pragma once

static inline int ItlBeaconEligible(unsigned channel, unsigned received,
    int probe, int sixGHz, int ess, int dfs)
{
    return !probe && !sixGHz && received && channel == received && ess && !dfs;
}

static inline unsigned ItlBeaconGroup(unsigned channel, unsigned width, unsigned center)
{
    if (channel >= 149 && channel <= 161 &&
        ((width == 1 && center == 155) || (width == 2 && center == 163)))
        return 149;
    if (channel >= 36 && channel <= 48 &&
        ((width == 1 && center == 42) || (width == 2 && center == 50)))
        return 36;
    return 0;
}

static inline int ItlBeaconMember(int present, int dfs)
{
    return present && !dfs;
}
