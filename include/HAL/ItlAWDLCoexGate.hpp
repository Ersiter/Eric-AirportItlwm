//
//  ItlAWDLCoexGate.hpp
//  AirportItlwm / Shared AWDL Coexistence Scheduler
//
//  Fine-grained per-peer pause margins, pause-duration ceilings, and
//  idle/dozing peer send-gate scheduling (adapted from ForbiddenItlwm).
//

#ifndef ItlAWDLCoexGate_hpp
#define ItlAWDLCoexGate_hpp

#include <HAL/ItlAWDLWindow.hpp>
#include <stdint.h>

namespace ItlAWDL {

constexpr unsigned kPeerSeqEntries = 16;
constexpr uint64_t kPeerPauseEarlyUs = 3000;      // Pause 3 ms before peer leaves our channel.
constexpr uint64_t kPeerResumeLateUs = 1000;      // Resume 1 ms after peer returns.
constexpr uint64_t kPeerPauseMaxUs = 150000;      // Fallback pause ceiling when run length is unknown.
constexpr uint64_t kPeerPauseCeilingUs = 450000;  // Hard upper bound for firmware peer pause.
constexpr uint64_t kGateHoldMaxUs = 1500000;      // Max send-gate hold (~1 full 16-slot peer cycle).
constexpr uint64_t kPeerPauseHoldOffUs = 50000;   // Cooldown after a forced resume/open.
constexpr unsigned kPeerDozeMaxEntries = 5;       // <= 5/16 entries on our channel => idle/dozing schedule.
constexpr uint64_t kPeerDataActiveUs = 2500000;
// scheduleTx starts data 4 ms into the first AW. Leave room for the frame.
constexpr uint64_t kAwActiveWindowUs = 16 * 1024;
constexpr uint64_t kGateLeadUs = 3 * 1024;        // Lead time after entering a new on-channel stretch.
// Peer sequence calibration, after ForbiddenItlwm's AWDLPeerSchedule.hpp. Which of the 16 entries
// is current is eaw % 16 plus an offset that is found from the peer's own frames, not assumed:
// frames heard on our channel can only fall in entries where the peer is on it.
constexpr uint32_t kPeerCalibrateFrames = 300;      // Frames heard on our channel before an offset is chosen.
constexpr uint32_t kPeerCalibrateMaxAwayPercent = 3; // The chosen offset must leave this few frames in away entries.
constexpr uint64_t kPeerEdgeUs = 1500;              // Frames this close to an entry edge are not counted.
constexpr uint64_t kPeerPhaseJumpUs = 8192;         // An anchor this far from the AW counter is a new phase.
// An extended AW, the unit one sequence entry covers, is four AWs. TLV 4 byte 27 is the presence
// mode (a peer with a schedule reports 4), not this multiplier.
constexpr uint16_t kPeerAwPerEaw = 4;
constexpr int64_t kPeerAnchorOutlierUs = 5000;
constexpr int64_t kPeerDelayedAfMaxUs = 50000;
constexpr int64_t kPeerMaxAnchorJitterUs = 12 * 1024;

enum class SendGateReason : uint8_t {
    Open = 0,
    Away = 1,
    Doze = 2,
};

struct SendGateResult {
    SendGateReason reason;
    uint64_t nextOpenUs;
};

struct PeerScheduleView {
    int64_t refUs;
    uint16_t refSeq;
    uint16_t pm;
    uint32_t slotUs;
    uint8_t channels[kPeerSeqEntries];
    bool hasChannels;
    uint8_t lastDataRxChan;
    uint64_t lastDataRxUs;
    // Rotation from the extended AW number to the entry naming its channel (PeerCalibration).
    uint8_t offset;
};

// Where each of the peer's 16 entries falls, learned from the frames it sends (ForbiddenItlwm
// AWDLPeerSchedule.hpp). Offset 0 is the wire format's own reading - the entry is the extended AW
// number modulo 16 - and every calibration recorded there found it, so it is used until a
// calibration or the peer's own frames contradict it.
struct PeerCalibration {
    uint16_t misses[kPeerSeqEntries];  // channel mismatches for each candidate rotation
    uint32_t binFrames;
    uint32_t checkedFrames, awayFrames;
    uint32_t lastAwayEntry;
    uint32_t sequenceChanges, calibrations, decalibrations, refutations;
    uint32_t anchorRejects;
    uint8_t anchorOutliers;
    int8_t anchorOutlierSign;
    uint8_t offset;
    bool calibrated;
    bool assumeZero;                   // policy: offset 0 usable before calibration, kept across invalidate()
    bool refuted;
    bool multipleAwayEntries;
    uint64_t refutedUs;

    struct AnchorResult {
        bool accept;
        bool phaseJump;
        int64_t acceptedBoundary;
        int64_t errUs;
    };

    AnchorResult evaluateAnchor(bool fresh, int64_t oldRefUs, uint16_t oldRefSeq,
        uint16_t oldPm, uint32_t oldSlotUs, bool oldHasChannels,
        int64_t boundary, uint16_t newRefSeq, uint32_t newSlotUs) {
        if (!fresh || !oldPm || oldSlotUs != newSlotUs) {
            anchorOutliers = 0;
            anchorOutlierSign = 0;
            return {true, fresh && oldPm && oldSlotUs != newSlotUs, boundary, 0};
        }

        // Use the wire EAW counter so a delayed frame cannot round into the next slot.
        const uint32_t expEaw = static_cast<uint32_t>(newRefSeq / kPeerAwPerEaw);
        const uint32_t oldEaw = static_cast<uint32_t>(oldRefSeq / oldPm);
        int32_t deltaEaw = static_cast<int32_t>((expEaw - oldEaw) & 0x3fffU);
        if (deltaEaw >= 0x2000)
            deltaEaw -= 0x4000;
        const int64_t expectedBoundary = oldRefUs + static_cast<int64_t>(deltaEaw) * newSlotUs;
        const int64_t err = boundary - expectedBoundary;
        if (err > kPeerAnchorOutlierUs || err < -kPeerAnchorOutlierUs) {
            const int8_t sign = err > 0 ? 1 : -1;
            if (anchorOutlierSign != sign) {
                anchorOutlierSign = sign;
                anchorOutliers = 0;
            }
            const uint8_t need = (err > kPeerAnchorOutlierUs && err < kPeerDelayedAfMaxUs) ? 5 : 2;
            if (++anchorOutliers < need) {
                ++anchorRejects;
                return {false, false, oldRefUs, err};
            }
            anchorOutliers = 0;
            anchorOutlierSign = 0;
            const bool jumped = oldHasChannels &&
                (err > kPeerMaxAnchorJitterUs || err < -kPeerMaxAnchorJitterUs);
            return {true, jumped, boundary, err};
        }

        anchorOutliers = 0;
        anchorOutlierSign = 0;
        // Receive latency biases the boundary late. Follow earlier samples immediately.
        const int64_t step = err / 4 < 250 ? err / 4 : 250;
        return {true, false, err > 0 ? expectedBoundary + step : boundary, err};
    }

    uint8_t entryOffset() const { return calibrated ? offset : 0; }
    bool known() const { return calibrated || (assumeZero && !refuted); }

    bool contradicted() const {
        return checkedFrames >= 200 && multipleAwayEntries && awayFrames * 10 > checkedFrames;
    }
    void clearChecks() {
        checkedFrames = awayFrames = lastAwayEntry = 0;
        multipleAwayEntries = false;
    }
    void clearBins() {
        for (unsigned i = 0; i < kPeerSeqEntries; ++i)
            misses[i] = 0;
        binFrames = 0;
    }
    void clearEvidence() {
        clearBins();
        clearChecks();
    }
    // A new anchor or a changed sequence: the old evidence does not describe it.
    void invalidate() {
        anchorOutliers = 0;
        anchorOutlierSign = 0;
        if (calibrated)
            ++decalibrations;
        calibrated = false;
        refuted = false;
        clearEvidence();
    }
    void noteSequenceChange(uint64_t nowUs) {
        refutedUs = nowUs;
        ++sequenceChanges;
        clearEvidence();
    }

    // ForbiddenItlwm b86487d: reconsider a refuted anchor at a sequence boundary,
    // not after a burst of frames from a single entry.
    void noteSync(uint64_t nowUs, uint64_t slotUs) {
        if (!refuted || !slotUs || nowUs < refutedUs || nowUs - refutedUs < kPeerSeqEntries * slotUs)
            return;
        if (!contradicted())
            refuted = false;
        else if (binFrames >= kPeerCalibrateFrames)
            calibrate();
        refutedUs = nowUs;
        if (!calibrated)
            clearEvidence();
    }

    // One frame heard from the peer in extended AW `eaw`, `intoUs` into it. Feeds calibration while
    // uncalibrated, then checks the calibration against every further frame.
    void noteFrame(uint64_t nowUs, uint32_t eaw, uint64_t intoUs, uint64_t eawUs, const uint8_t *channels,
        uint8_t ourChannel)
    {
        if (!eawUs || !channels || !ourChannel)
            return;
        if (intoUs < kPeerEdgeUs || intoUs >= eawUs || eawUs - intoUs < kPeerEdgeUs)
            return;
        const unsigned entry = eaw % kPeerSeqEntries;
        if (known() || refuted) {
            ++checkedFrames;
            if (channels[(entry + entryOffset()) % kPeerSeqEntries] != ourChannel) {
                multipleAwayEntries |= awayFrames && lastAwayEntry != eaw;
                lastAwayEntry = eaw;
                ++awayFrames;
            }
            // A single RX burst can distort timing. Require contradictions across entries.
            if (known() && contradicted()) {
                if (calibrated)
                    ++decalibrations;
                else
                    ++refutations;
                calibrated = false;
                refuted = true;
                refutedUs = nowUs;
                clearEvidence();
                return;
            }
            if (known() && checkedFrames >= 400)
                clearChecks();
        }
        // Assuming offset zero makes the schedule usable, not calibrated. Keep collecting
        // evidence in parallel with checking that assumption, as the reference does.
        if (!calibrated) {
            if (binFrames >= 4096) {
                if (refuted)
                    return;
                clearBins();
            }
            // A peer can be heard on both the discovery and data channels in one sequence.
            for (unsigned r = 0; r < kPeerSeqEntries; ++r)
                misses[r] += channels[(entry + r) % kPeerSeqEntries] != ourChannel;
            if (++binFrames >= kPeerCalibrateFrames && !refuted)
                calibrate();
        }
    }

    // Picks the rotation where the fewest of the peer's frames fall in entries that say it is away,
    // only when there is an away entry to tell rotations apart and the best one is nearly clean.
    void calibrate() {
        uint32_t best = 0xffffffff, second = 0xffffffff;
        uint8_t bestOffset = 0;
        for (unsigned r = 0; r < kPeerSeqEntries; ++r) {
            const uint32_t inAway = misses[r];
            if (inAway < best) {
                second = best;
                best = inAway;
                bestOffset = uint8_t(r);
            } else if (inAway < second) {
                second = inAway;
            }
        }
        if (best * 100 > binFrames * kPeerCalibrateMaxAwayPercent || second <= best)
            return;
        // One dense RX burst may reach the sample count in just one EAW.
        // Require the existing cross-entry check before moving off wire order.
        if (bestOffset && assumeZero && !refuted)
            return;
        offset = bestOffset;
        calibrated = true;
        refuted = false;
        ++calibrations;
        multipleAwayEntries = false;
        checkedFrames = awayFrames = 0;
    }
};

// ForbiddenItlwm AWDLPeerSchedule: timing may gate IWX for two seconds.
// The discovery cache outlives this interval and still identifies the peer.
constexpr uint64_t kIwxPeerGateUs = 2000000;
inline bool canGatePeer(bool iwx, const PeerCalibration &calib, uint64_t seenUs, uint64_t nowUs)
{
    return !iwx || (calib.known() && seenUs && nowUs >= seenUs && nowUs - seenUs < kIwxPeerGateUs);
}

struct PeerPauseState {
    uint64_t pausedSinceUs;
    uint64_t pausedTotalUs;
    uint64_t holdOffUntilUs;
    uint64_t limitUs;
    uint32_t pauses;
    uint32_t resumes;
    uint32_t forcedResumes;
    bool paused;

    // Transitions pause state on changes only, enforcing limitUs and post-force holdoff.
    // Returns +1 on pause, -1 on resume, 0 when state is unchanged.
    int step(bool wantPause, uint64_t nowUs, uint64_t newLimitUs = kPeerPauseMaxUs) {
        const uint64_t effectiveLimit = limitUs ? limitUs : kPeerPauseMaxUs;
        if (paused && nowUs >= pausedSinceUs && nowUs - pausedSinceUs >= effectiveLimit) {
            ++forcedResumes;
            holdOffUntilUs = nowUs + kPeerPauseHoldOffUs;
            wantPause = false;
        }
        if (wantPause && nowUs < holdOffUntilUs)
            wantPause = false;
        if (wantPause == paused)
            return 0;
        if (wantPause) {
            paused = true;
            pausedSinceUs = nowUs;
            limitUs = newLimitUs ? newLimitUs : kPeerPauseMaxUs;
            ++pauses;
            return 1;
        }
        paused = false;
        if (nowUs >= pausedSinceUs)
            pausedTotalUs += nowUs - pausedSinceUs;
        limitUs = 0;
        ++resumes;
        return -1;
    }

    // Next timestamp when this state's ceiling or holdoff expires, or UINT64_MAX if none pending.
    uint64_t nextEventUs(uint64_t nowUs) const {
        if (paused) {
            const uint64_t effectiveLimit = limitUs ? limitUs : kPeerPauseMaxUs;
            const uint64_t deadline = pausedSinceUs + effectiveLimit;
            return deadline > nowUs ? deadline : nowUs;
        }
        if (holdOffUntilUs > nowUs)
            return holdOffUntilUs;
        return UINT64_MAX;
    }
};

inline bool validSchedule(const PeerScheduleView &peer) {
    return peer.hasChannels && peer.slotUs > 0 && peer.pm > 0;
}

inline int64_t slotIndexAt(const PeerScheduleView &peer, uint64_t us) {
    return slotFloor(static_cast<int64_t>(us) - peer.refUs, static_cast<int64_t>(peer.slotUs));
}

inline uint8_t peerChannelForSlot(const PeerScheduleView &peer, int64_t slotIdx) {
    if (!validSchedule(peer))
        return 0;
    const uint16_t seq = static_cast<uint16_t>(peer.refSeq + slotIdx * peer.pm);
    return peer.channels[((seq / peer.pm) + peer.offset) % kPeerSeqEntries];
}

// Two equal-length local slots can overlap three peer slots. Give the STA the
// less useful local slot, keeping the later break when the overlaps tie.
inline bool earlierStationBreak(const PeerScheduleView &peer, int64_t firstUs, uint8_t channel)
{
    const int64_t slot = slotFloor(firstUs - peer.refUs, peer.slotUs);
    const int64_t offset = firstUs - (peer.refUs + slot * peer.slotUs);
    const int64_t remaining = peer.slotUs - offset;
    const bool shared = peerChannelForSlot(peer, slot + 1) == channel;
    const int64_t early = (peerChannelForSlot(peer, slot) == channel ? remaining : 0) +
        (shared ? offset : 0);
    const int64_t late = (shared ? remaining : 0) +
        (peerChannelForSlot(peer, slot + 2) == channel ? offset : 0);
    return early < late;
}

inline uint8_t peerChannelAt(const PeerScheduleView &peer, uint64_t us) {
    if (!validSchedule(peer))
        return 0;
    return peerChannelForSlot(peer, slotIndexAt(peer, us));
}

inline unsigned countChannelEntries(const PeerScheduleView &peer, uint8_t chan) {
    if (!peer.hasChannels || !chan)
        return 0;
    unsigned n = 0;
    for (unsigned i = 0; i < kPeerSeqEntries; ++i)
        n += (peer.channels[i] == chan);
    return n;
}

inline bool isPeerDozing(const PeerScheduleView &peer, uint8_t chan, uint64_t nowUs) {
    if (!validSchedule(peer) || !chan)
        return false;
    if (countChannelEntries(peer, chan) > kPeerDozeMaxEntries)
        return false;
    return peer.lastDataRxChan != chan || !peer.lastDataRxUs || nowUs < peer.lastDataRxUs ||
           nowUs - peer.lastDataRxUs >= kPeerDataActiveUs;
}

// Compute allowed pause duration starting at nowUs across contiguous away slots,
// bounded to [kPeerPauseMaxUs or run, kPeerPauseCeilingUs].
inline uint64_t peerPauseLimitUs(const PeerScheduleView &peer, uint8_t chan, uint64_t nowUs) {
    if (!validSchedule(peer) || !chan)
        return kPeerPauseMaxUs;
    int64_t slot = slotIndexAt(peer, nowUs);
    const uint64_t slotStart = static_cast<uint64_t>(peer.refUs + slot * static_cast<int64_t>(peer.slotUs));
    const uint64_t into = nowUs >= slotStart ? nowUs - slotStart : 0;
    uint64_t limit = kPeerPauseEarlyUs + kPeerResumeLateUs + 2000;
    const uint64_t remain = peer.slotUs > into ? peer.slotUs - into : 0;
    if (peerChannelForSlot(peer, slot) == chan) {
        limit += remain;
        ++slot;
    } else {
        limit -= kPeerPauseEarlyUs;
        limit += remain;
        ++slot;
    }
    for (unsigned k = 0; k < kPeerSeqEntries && peerChannelForSlot(peer, slot) != chan; ++k, ++slot)
        limit += peer.slotUs;
    return limit > kPeerPauseCeilingUs ? kPeerPauseCeilingUs : limit;
}

// Idle/low-duty peers (1-2 slots per 16-entry ~1.05s cycle) are away > 450 ms between visits.
// Allow send-gate holds up to one full peer cycle before forced resume (clamped at 1.5s).
inline uint64_t sendGateHoldLimitUs(const PeerScheduleView &peer, uint8_t chan,
    uint8_t homeChan = 0, uint64_t nowUs = 0) {
    if (!validSchedule(peer) || !chan)
        return kPeerPauseCeilingUs;
    const uint64_t cycleUs = static_cast<uint64_t>(peer.slotUs) * kPeerSeqEntries + kPeerResumeLateUs + 2000;
    const uint64_t limit = cycleUs > kGateHoldMaxUs ? kGateHoldMaxUs : cycleUs;
    if (cycleUs < kPeerPauseCeilingUs)
        return kPeerPauseCeilingUs;
    if (countChannelEntries(peer, chan) == 0)
        return limit;
    /*
     * A 5 GHz home link is the data channel. When the peer's 16-slot plan also
     * visits the 2.4 GHz discovery channel, shorten the hold only if the peer
     * reaches home again within the pause ceiling. Otherwise keep the normal
     * hold: releasing early would transmit to a peer that is not there.
     */
    if (homeChan && homeChan == chan && homeChan != 6 &&
        countChannelEntries(peer, 6) && countChannelEntries(peer, homeChan)) {
        int64_t slot = slotIndexAt(peer, nowUs);
        for (unsigned step = 0; step < kPeerSeqEntries; ++step, ++slot) {
            if (peerChannelForSlot(peer, slot) != homeChan)
                continue;
            const int64_t start = peer.refUs + slot * static_cast<int64_t>(peer.slotUs);
            if (start <= static_cast<int64_t>(nowUs))
                continue;
            const uint64_t waitUs = static_cast<uint64_t>(start) - nowUs +
                kPeerResumeLateUs + 2000;
            if (waitUs > kPeerPauseMaxUs)
                break;
            return waitUs < limit ? waitUs : limit;
        }
    }
    return limit;
}

// Evaluate whether sending to peer should pause at nowUs (including 3ms early / 1ms late margins),
// and return the next transition timestamp in *nextTransitionUs if non-null.
inline bool evaluatePeerPause(const PeerScheduleView &peer, uint8_t chan, uint64_t nowUs,
    bool heardHere, uint64_t *nextTransitionUs) {
    if (nextTransitionUs)
        *nextTransitionUs = UINT64_MAX;
    if (!validSchedule(peer) || !chan)
        return false;

    const uint64_t slotUs = peer.slotUs;
    const int64_t slot = slotIndexAt(peer, nowUs);
    const uint64_t slotStart = static_cast<uint64_t>(peer.refUs + slot * static_cast<int64_t>(slotUs));
    const uint64_t slotEnd = slotStart + slotUs;
    const uint64_t into = nowUs >= slotStart ? nowUs - slotStart : 0;
    const uint64_t remain = slotEnd > nowUs ? slotEnd - nowUs : 0;

    const bool curPresent = peerChannelForSlot(peer, slot) == chan;
    const bool nextPresent = peerChannelForSlot(peer, slot + 1) == chan;
    const bool prevPresent = peerChannelForSlot(peer, slot - 1) == chan;

    // Guard very short slots so margins never overlap and invert ordering.
    const uint64_t earlyMargin = slotUs > kPeerPauseEarlyUs + kPeerResumeLateUs ? kPeerPauseEarlyUs : 0;
    const uint64_t lateMargin = slotUs > kPeerPauseEarlyUs + kPeerResumeLateUs ? kPeerResumeLateUs : 0;

    const bool scheduledPause = !curPresent ||
        (remain <= earlyMargin && !nextPresent) ||
        (into < lateMargin && !prevPresent);

    if (nextTransitionUs) {
        if (!curPresent || (remain <= earlyMargin && !nextPresent)) {
            // Currently away or in pre-departure pause: find end of away run + lateMargin.
            int64_t s = curPresent ? (slot + 2) : (slot + 1);
            uint64_t transition = slotEnd;
            for (unsigned step = 0; step < kPeerSeqEntries; ++step, ++s) {
                if (peerChannelForSlot(peer, s) == chan) {
                    const uint64_t ret = static_cast<uint64_t>(peer.refUs + s * static_cast<int64_t>(slotUs));
                    transition = ret + lateMargin;
                    break;
                }
            }
            if (transition > nowUs)
                *nextTransitionUs = transition;
        } else if (into < lateMargin && !prevPresent) {
            const uint64_t resumeAt = slotStart + lateMargin;
            if (resumeAt > nowUs)
                *nextTransitionUs = resumeAt;
        } else {
            // Currently active on chan: find next transition from present to away minus earlyMargin.
            for (unsigned step = 0; step < kPeerSeqEntries; ++step) {
                if (peerChannelForSlot(peer, slot + step + 1) != chan) {
                    const uint64_t leave = static_cast<uint64_t>(
                        peer.refUs + (slot + step + 1) * static_cast<int64_t>(slotUs));
                    const uint64_t earlyAt = leave > earlyMargin ? leave - earlyMargin : leave;
                    *nextTransitionUs = earlyAt > nowUs ? earlyAt : leave;
                    break;
                }
            }
        }
    }

    return scheduledPause && !heardHere;
}

// End of this continuous visit, capped by the actual local dwell. A hole
// between two visits (44,149,44,44,44) cannot be spent on the first run.
inline uint64_t peerRunEnd(const PeerScheduleView &peer, uint8_t chan, uint64_t from, uint64_t endUs)
{
    if (!chan || peerChannelAt(peer, from) != chan)
        return from;
    const int64_t first = slotIndexAt(peer, from);
    for (unsigned i = 1; i <= kPeerSeqEntries; ++i) {
        const int64_t slot = first + i;
        const uint64_t boundary = static_cast<uint64_t>(peer.refUs + slot * peer.slotUs);
        if (boundary >= endUs)
            break;
        if (peerChannelForSlot(peer, slot) != chan)
            return boundary;
    }
    return endUs;
}

// Unicast send gate combining channel availability (Away + early/late margins)
// and idle-schedule active AW gating (Doze).
inline SendGateResult evaluateSendGate(const PeerScheduleView &peer, uint8_t chan,
    uint64_t nowUs, uint64_t endUs, uint64_t guardUs, bool shortFrame,
    uint64_t tailDrainUs = 0) {
    if (nowUs >= endUs || endUs - nowUs < guardUs)
        return { SendGateReason::Away, endUs };
    if (!validSchedule(peer) || !chan)
        return { SendGateReason::Open, nowUs };

    const int64_t slotUs = static_cast<int64_t>(peer.slotUs);
    const int64_t ref = peer.refUs;
    const auto boundaryAfter = [&](uint64_t us) -> uint64_t {
        const int64_t k = slotIndexAt(peer, us);
        return static_cast<uint64_t>(ref + (k + 1) * slotUs);
    };
    const auto runStart = [&](uint64_t from) -> uint64_t {
        for (unsigned i = 0; i < kPeerSeqEntries; ++i) {
            const int64_t k = slotIndexAt(peer, from);
            const uint64_t start = static_cast<uint64_t>(ref + k * slotUs);
            if (start == 0 || peerChannelAt(peer, start - 1) != chan)
                return start;
            from = start - 1;
        }
        return from;
    };

    const uint64_t minLeadUs = kGateLeadUs > kPeerResumeLateUs ? kGateLeadUs : kPeerResumeLateUs;
    // Short replies (e.g. ADDBA responses via baTxReady) answer a peer that is already awake.
    const bool dozing = !shortFrame && isPeerDozing(peer, chan, nowUs);
    const uint64_t awUs = (peer.pm > 0 && peer.slotUs >= peer.pm) ?
        (peer.slotUs / peer.pm) : peer.slotUs;
    SendGateReason reasonAtNow = SendGateReason::Away;
    bool reasonSet = false;

    uint64_t earlyLeave = tailDrainUs > kPeerPauseEarlyUs ? tailDrainUs : kPeerPauseEarlyUs;
    if (guardUs > earlyLeave)
        earlyLeave = guardUs;
    uint64_t candidate = nowUs;
    const unsigned maxSteps = kPeerSeqEntries * (peer.pm > 0 && peer.pm <= 16 ? peer.pm : 4);
    for (unsigned i = 0; i <= maxSteps && candidate + guardUs <= endUs; ++i) {
        if (peerChannelAt(peer, candidate) == chan) {
            const uint64_t rs = runStart(candidate);
            uint64_t rawRe = endUs;
            bool peerLeaves = false;
            uint64_t from = candidate;
            for (unsigned j = 0; j < kPeerSeqEntries && from < endUs; ++j) {
                const uint64_t boundary = boundaryAfter(from);
                if (peerChannelAt(peer, boundary) != chan) {
                    rawRe = boundary;
                    // With no drain, the original gate only advanced departures strictly inside our window.
                    peerLeaves = tailDrainUs != 0 || boundary < endUs;
                    break;
                }
                from = boundary;
            }
            const uint64_t re = rawRe < endUs ? rawRe : endUs;
            const uint64_t earliestInRun = rs + minLeadUs;
            const uint64_t at = candidate > earliestInRun ? candidate : earliestInRun;

            const bool fitsOwnWindow = at + guardUs <= re;
            const bool fitsBeforePeerLeaves = !peerLeaves ||
                (rawRe > earlyLeave && at <= rawRe - earlyLeave);
            if (fitsOwnWindow && fitsBeforePeerLeaves) {
                if (dozing && awUs) {
                    const int64_t curSlot = slotIndexAt(peer, at);
                    const uint64_t curSlotStart = static_cast<uint64_t>(ref + curSlot * slotUs);
                    const uint64_t intoSlot = at >= curSlotStart ? (at - curSlotStart) : 0;
                    const uint64_t intoAw = intoSlot % awUs;
                    const uint64_t activeWindow = kAwActiveWindowUs < awUs ? kAwActiveWindowUs : awUs;
                    if (intoAw + guardUs > activeWindow) {
                        if (!reasonSet) {
                            reasonAtNow = SendGateReason::Doze;
                            reasonSet = true;
                        }
                        candidate = at - intoAw + awUs;
                        continue;
                    }
                }
                if (at == nowUs)
                    return { SendGateReason::Open, nowUs };
                if (!reasonSet)
                    reasonAtNow = SendGateReason::Away;
                return { reasonAtNow, at };
            }
        }
        if (!reasonSet) {
            reasonAtNow = SendGateReason::Away;
            reasonSet = true;
        }
        candidate = boundaryAfter(candidate);
    }

    return { reasonAtNow, endUs };
}

} // namespace ItlAWDL

#endif /* ItlAWDLCoexGate_hpp */
