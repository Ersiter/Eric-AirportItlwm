#pragma once

#include <stdint.h>

struct iwx_he {
// Both TLC layouts carry peer MPDU capability, independent of TX mapping.
static constexpr uint16_t wireMpdu(bool vht, unsigned vhtCode, bool htLarge)
{
    if (!vht)
        return htLarge ? 4095 : 3839;
    return vhtCode == 2 ? 11454 : vhtCode == 1 ? 7991 : 3895;
}

static constexpr bool lowHe(uint32_t rate)
{
    return (rate & 0x700) == 0x400 && (rate & 0x1f) <= 1;
}

static constexpr bool windowOpen(bool paused, bool away,
    uint64_t now, uint64_t windowEnd)
{
    return !paused && !away && (!windowEnd || now < windowEnd);
}

static uint32_t payload(unsigned tid, uint32_t bitmap, uint32_t size,
    uint32_t peer, uint32_t dma, uint32_t overhead)
{
    if (tid >= 16 || !(bitmap & (1U << tid)) || size < 2000 || size > peer)
        return 0;
    const auto limit = size < dma ? size : dma;
    return limit > overhead ? limit - overhead : 0;
}

struct AmsduLimit {
    uint32_t payload;
    bool fromFw;
};

static AmsduLimit txAmsdu(unsigned tid, bool vsta, bool fwValid, uint32_t fwBitmap,
    uint32_t fwSize, uint32_t rate, bool baSeen, bool recoveryPending,
    uint32_t peerWireMpdu, uint32_t hostCap, uint32_t overhead)
{
    if (tid >= 16 || recoveryPending || hostCap <= overhead)
        return {0, false};
    const bool primary = vsta && tid == 0;
    if (primary && rate && ((rate & 0x700) < 0x100 || (rate & 0x1f) <= 1))
        return {0, false};

    uint32_t cap = peerWireMpdu < hostCap ? peerWireMpdu : hostCap;
    const bool authorized = fwValid && (fwBitmap & (1U << tid)) && fwSize >= 3100;
    if (authorized) {
        if (fwSize < cap)
            cap = fwSize;
    } else if (!primary || !baSeen) {
        // Only the primary virtual STA with BA may override an idle TLC limit.
        if (fwValid)
            return {0, true};
        if (cap > 3839)
            cap = 3839;
    }
    return {cap > overhead ? cap - overhead : 0, authorized};
}

struct Streak {
    uint64_t start, last;
    uint32_t frames;

    bool add(uint64_t now, uint32_t count)
    {
        if (!count)
            return false;
        if (!frames || now < last || now - last > 1500000) {
            start = now;
            frames = 0;
        }
        last = now;
        if (frames < 200)
            frames += count;
        return frames >= 200 && now - start >= 3000000;
    }
};

struct Recovery {
    Streak low, singles;
    uint32_t reclaimed;
    bool lowPending, singlePending;

    bool pending() const { return lowPending || singlePending; }

    void rate(uint32_t value)
    {
        if (!lowHe(value)) {
            low = {};
            lowPending = false;
        }
    }

    // eligible=false means station is no longer an HE candidate (hard reset).
    // sampleActive=false means transient pause/away/slot-edge (ignore without wiping).
    bool block(uint64_t now, bool eligible, bool sampleActive, uint32_t value,
        uint32_t txed, uint32_t large)
    {
        if (!eligible) {
            *this = {};
            return false;
        }
        if (!txed)
            return false;
        singles = {};
        singlePending = false;
        rate(value);
        if (!sampleActive || !lowHe(value) || lowPending || !low.add(now, large))
            return false;
        lowPending = true;
        return true;
    }

    bool single(uint64_t now, bool eligible, bool sampleActive, bool seen, unsigned len)
    {
        if (!eligible || !seen) {
            *this = {};
            return false;
        }
        if (!sampleActive || len < 600 || pending() || !singles.add(now, 1))
            return false;
        singlePending = true;
        return true;
    }
};
};
