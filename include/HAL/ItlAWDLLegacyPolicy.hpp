#ifndef ItlAWDLLegacyPolicy_hpp
#define ItlAWDLLegacyPolicy_hpp

#include <stdint.h>

namespace ItlAWDL {

/*
 * Pure non-MLD (AX200/AX201/AX210) AWDL policy primitives.
 * Zero IOKit/kernel dependencies so host ASan/UBSan tests exercise the exact
 * logic compiled into the kext.
 */

// Zero is the idle state, including after the driver clears the softc.
// Probe limits follow ForbiddenItlwm AWDLBaTxRules.hpp (3caa21bc, GPL-2.0).
struct LegacyProbe {
    uint64_t lastRx, until, retry;
    uint8_t asks, probes, asksAtProbe;

    bool allowed(uint64_t now, bool receiving, bool waiting) const {
        return receiving && waiting && (!lastRx || now - lastRx >= 300000);
    }

    bool due(uint64_t now) const {
        // The caller waits a full second between ADDBA requests.
        return asks >= asksAtProbe + 3 && asks < 40 && probes < 3 && now >= retry;
    }

    void open(uint64_t now) {
        ++probes;
        asksAtProbe = asks;
        until = now + 250000;
        retry = now + 5000000;
    }
};

struct LegacyFilter {
    bool filtered, uncertain;
    uint8_t failures;
};

inline uint8_t legacyMaxRateStep(unsigned width, bool twoAntennas) {
    return width == 80 && twoAntennas ? 4 : 2;
}

// Hard rule: never pause non-MLD peers (IWX_STA_FLG_DISABLE_TX) during
// discovery or handshake; only allow pausing while an active TX BA queue has
// queued frames.
inline bool legacyPeerPauseAllowed(bool txBaActive, int qid, int queued) {
    return txBaActive && qid >= 0 && queued > 0;
}

// Hard rule: cap non-MLD peer TX queue depth just like MLD
// kAwdlCoexBaTxQueuedMax and ForbiddenItlwm awdlPeerTxCap.
inline bool legacyQueueBackpressure(int queued, int hiMark, int cap = 48) {
    const int limit = cap < hiMark ? cap : hiMark;
    return queued >= limit;
}

enum class LegacyDataRateTier : uint8_t {
    Ofdm24M = 0,
    Ht20Mcs5 = 1,
    Ht20Mcs7 = 2,
    Vht80Mcs4 = 3,
    Vht80Mcs7 = 4,
};

// Gradual rate ladder aligned with ForbiddenItlwm:
// 24M OFDM -> HT20 MCS 5 -> HT20 MCS 7 -> VHT80 2SS MCS 4 -> VHT80 2SS MCS 7.
inline LegacyDataRateTier legacyDataRateTier(unsigned step, unsigned listenerWidth,
                                             bool twoAntennas) {
    if (step == 0 || listenerWidth == 0)
        return LegacyDataRateTier::Ofdm24M;
    if (step == 1)
        return LegacyDataRateTier::Ht20Mcs5;
    if (step == 2)
        return LegacyDataRateTier::Ht20Mcs7;
    if (step == 3)
        return (listenerWidth == 80 && twoAntennas)
                   ? LegacyDataRateTier::Vht80Mcs4
                   : LegacyDataRateTier::Ht20Mcs7;
    return (listenerWidth == 80 && twoAntennas)
               ? LegacyDataRateTier::Vht80Mcs7
               : LegacyDataRateTier::Ht20Mcs7;
}

// Hard rule: short unicast handshake/control frames bypass the 1.5s Doze gate.
inline bool shortFrameBypassesDoze(bool shortFrame, uint32_t marginOverrideUs,
                                   uint32_t shortMarginUs) {
    return shortFrame || (shortMarginUs != 0 && marginOverrideUs == shortMarginUs);
}

} // namespace ItlAWDL

#endif
