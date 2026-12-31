#pragma once

#include <stdint.h>

namespace IwmAwdlAgg {
constexpr uint16_t smaller(uint16_t a, uint16_t b) { return a < b ? a : b; }

constexpr uint16_t aggFrameLimit(uint16_t negotiatedWindow, uint16_t hwMax = 63)
{
    return smaller(63, smaller(negotiatedWindow, hwMax));
}

constexpr uint16_t txQueueBudget(uint16_t negotiatedWindow, uint16_t usableRingSpace,
                                 uint16_t baCredits)
{
    return smaller(smaller(128, negotiatedWindow), smaller(usableRingSpace, baCredits));
}

// q22 has one BA owner. Each outstanding descriptor consumes one credit.
constexpr uint16_t queueHeadroom(uint16_t window, unsigned ringSize, unsigned used)
{
    const unsigned capacity = txQueueBudget(window, ringSize ? ringSize - 1 : 0, window);
    return used < capacity ? capacity - used : 0;
}

struct RefillInput {
    bool active, peerMatch, generationMatch, tidMatch, queueMatch;
    bool slotAllowsTx, draining, paused, tearingDown, pending;
    uint16_t reclaimed, headroom;
};

struct RefillDecision {
    uint8_t passes;
    uint16_t frames;
};

constexpr RefillDecision shouldRefillAfterBa(const RefillInput &in)
{
    if (!in.active || !in.peerMatch || !in.generationMatch || !in.tidMatch ||
        !in.queueMatch || !in.slotAllowsTx || in.draining || in.paused ||
        in.tearingDown || !in.pending || !in.reclaimed || !in.headroom)
        return {};
    return {1, smaller(32, smaller(in.reclaimed, in.headroom))};
}

constexpr uint8_t normalTimeout = 0x40;
constexpr bool activeBulkBa(bool bulk, bool active, bool generationMatch, bool stopping)
{
    return bulk && active && generationMatch && !stopping;
}

struct CoalescingState { bool fast; };
struct CoalescingAction { bool writeRegister; uint8_t targetValue; };

inline void reset(CoalescingState &state) { state.fast = false; }

inline CoalescingAction coalescingTransition(CoalescingState &state, bool activeBulkBa,
                                             bool hwReady)
{
    if (!hwReady) {
        reset(state);
        return {false, normalTimeout};
    }
    const bool changed = state.fast != activeBulkBa;
    state.fast = activeBulkBa;
    return {changed, uint8_t(activeBulkBa ? 4 : normalTimeout)};
}
} // namespace IwmAwdlAgg
