#ifndef ItlAWDLLegacyPolicy_hpp
#define ItlAWDLLegacyPolicy_hpp

#include <stdint.h>

namespace ItlAWDL {

/*
 * Pure non-MLD (AX200/AX201/AX210) AWDL policy primitives.
 * Zero IOKit/kernel dependencies so host ASan/UBSan tests exercise the exact
 * logic compiled into the kext.
 */

constexpr uint16_t legacyDiscoveryMaxTU = 128;

struct LegacyDiscoveryWindow {
    uint16_t budgetTU;
    uint16_t durationTU;
};

inline LegacyDiscoveryWindow legacyDiscoveryWindow(uint64_t remainingTU, uint16_t startDelayTU,
                                                    bool active) {
    constexpr uint16_t minTU = 16;
    if (remainingTU < minTU)
        return {};
    const uint16_t limit = active ? legacyDiscoveryMaxTU : 64;
    const uint16_t budget = remainingTU < limit ? uint16_t(remainingTU) : limit;
    // Firmware counts from START. Keep at least minTU after the measured command delay.
    const uint16_t duration = startDelayTU < budget - minTU ? budget - startDelayTU : minTU;
    return {budget, duration};
}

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

inline unsigned legacyMaxRateStep(unsigned width, bool antennasAB) {
    return width == 80 && antennasAB ? 5 : 3;
}

// ForbiddenItlwm 3caa21bc and AirportIntel b07e578 use the failure ratio
// of 64 attributed unicast completions, with separate up/down thresholds.
inline void legacyRateFeedback(uint8_t &step, uint16_t &ok, uint16_t &failed,
                               bool success, unsigned width, bool antennasAB) {
    ++(success ? ok : failed);
    const unsigned total = ok + failed;
    if (total < 64)
        return;
    if (failed * 5U > total && step)
        --step;
    else if (failed * 20U < total && step < legacyMaxRateStep(width, antennasAB))
        ++step;
    ok = failed = 0;
}

// Hard rule: never pause non-MLD peers (IWX_STA_FLG_DISABLE_TX) during
// discovery or handshake; only allow pausing while an active TX BA queue has
// queued frames.
inline bool legacyPeerPauseAllowed(bool txBaActive, int qid, int queued) {
    return txBaActive && qid >= 0 && queued > 0;
}

// Small agreements constrain the host queue. At the standard BA window
// firmware drains the backlog in several aggregates (ForbiddenItlwm awdlPeerTxCap).
inline bool legacyQueueBackpressure(unsigned queued, unsigned window, unsigned cap) {
    return queued >= (window && window < 64 ? window : cap);
}

enum class LegacyDataRateTier : uint8_t {
    Ofdm24M, Ht20Mcs4, Ht20Mcs5, Ht20Mcs7, Vht80Mcs4, Vht80Mcs7
};

inline LegacyDataRateTier legacyDataRateTier(unsigned step, unsigned width, bool antennasAB) {
    if (!width)
        return LegacyDataRateTier::Ofdm24M;
    const unsigned top = legacyMaxRateStep(width, antennasAB);
    return static_cast<LegacyDataRateTier>(step < top ? step : top);
}

// Hard rule: short unicast handshake/control frames bypass the 1.5s Doze gate.
inline bool shortFrameBypassesDoze(bool shortFrame, uint64_t marginOverrideUs,
                                   uint64_t shortMarginUs) {
    return shortFrame || (shortMarginUs != 0 && marginOverrideUs == shortMarginUs);
}

} // namespace ItlAWDL

#endif
