#ifndef ItlAWDLLegacyPolicy_hpp
#define ItlAWDLLegacyPolicy_hpp

#include <stdint.h>

namespace ItlAWDL {

/*
 * Pure non-MLD (AX200/AX201/AX210) AWDL policy primitives.
 * Zero IOKit/kernel dependencies so host ASan/UBSan tests exercise the exact
 * logic compiled into the kext.
 */

// An opt-in, time-bounded promiscuous receive lease on the station's channel
// while waiting for a peer's ADDBA/data path to come up.
// Aligned with ForbiddenItlwm's AWDLSameChannelProbe.hpp.
struct SameChannelProbe {
    static constexpr uint64_t maxWindowUS = 250000;

    bool enabled = true;
    bool applied = false;
    bool restorePending = false;
    uint32_t opens = 0;
    uint32_t closes = 0;
    uint32_t restoreFailures = 0;
    uint64_t sinceUS = 0;
    uint64_t lastUS = 0;
    uint64_t maxUS = 0;

    bool wants(unsigned own, unsigned station, bool hasPeerActivity, bool asking,
               bool receiveFilterOff, uint64_t deadline, uint64_t now) const {
        return enabled && own && own == station && hasPeerActivity && asking &&
               !receiveFilterOff && deadline > now && (deadline - now) <= maxWindowUS;
    }

    void noteApplied(bool live, uint64_t now) {
        if (live == applied)
            return;
        if (live) {
            ++opens;
            sinceUS = now;
        } else {
            ++closes;
            lastUS = now >= sinceUS ? now - sinceUS : 0;
            if (lastUS > maxUS)
                maxUS = lastUS;
            sinceUS = 0;
        }
        applied = live;
    }

    void reset() {
        applied = false;
        restorePending = false;
        sinceUS = 0;
        lastUS = 0;
        maxUS = 0;
        opens = 0;
        closes = 0;
        restoreFailures = 0;
    }
};

// Hard rule: never disable the LISTENER promiscuous filter merely because a
// peer station was added; require an established RX or TX Block Ack session.
inline bool legacyFilterOffReady(bool anyPeerBaEstablished) {
    return anyPeerBaEstablished;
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
