#pragma once

#include <stddef.h>
#include <stdint.h>

class ItlAwdlTxRing {
public:
    enum { kTxRingLen = 8192, kTxRingFallbackLen = 4096, kTxFrameMax = 1514 };

    unsigned txCount() const { return fCount; }
    uint64_t txDropFull() const { return fTxDropFull; }

    void txKeep(unsigned index, unsigned to)
    {
        if (index >= fCount || to >= fCount || index == to)
            return;
        auto &src = orderAt(index);
        auto &dst = orderAt(to);
        const auto tmp = src;
        src = dst;
        dst = tmp;
    }

    void txFinishPass(unsigned processed, unsigned kept)
    {
        // Move held indices backwards into the gap before the untouched tail.
        const unsigned consumed = processed - kept;
        if (!consumed)
            return;
        if (processed < fCount) {
            while (kept) {
                --kept;
                txKeep(kept, consumed + kept);
            }
            fHead = (fHead + consumed) % fRingCap;
        }
        fCount -= consumed;
    }

protected:
    struct TxFrame {
        uint32_t length;
        uint32_t repeatCount;
        uint64_t queuedUs;
        uint8_t data[kTxFrameMax];
    };

    // Frames start at the allocation base. The order table follows the last frame.
    TxFrame *fRing = nullptr;
    unsigned fCount = 0;
    uint64_t fTxDropFull = 0;

    bool txFull() const { return fRingCap && fCount >= fRingCap; }
    TxFrame &txSlot(unsigned index) const { return fRing[orderAt(index)]; }

    template<class Allocate>
    TxFrame *reserveTx(Allocate allocate)
    {
        if (!fRing && !allocateRing(kTxRingLen, allocate) &&
            !allocateRing(kTxRingFallbackLen, allocate))
            return nullptr;
        if (txFull()) {
            ++fTxDropFull;
            return nullptr;
        }
        return &txSlot(fCount);
    }

    template<class Free>
    void releaseRing(Free freeBlock)
    {
        if (fRing)
            freeBlock(fRing, fRingBytes);
        fRing = nullptr;
        fRingOrder = nullptr;
        fRingCap = 0;
        fRingBytes = 0;
        fHead = fCount = 0;
    }

private:
    uint16_t *fRingOrder = nullptr;
    unsigned fRingCap = 0;
    size_t fRingBytes = 0;
    unsigned fHead = 0;

    uint16_t &orderAt(unsigned index) const
    {
        return fRingOrder[(fHead + index) % fRingCap];
    }

    template<class Allocate>
    bool allocateRing(unsigned cap, Allocate allocate)
    {
        const size_t bytes = cap * (sizeof(TxFrame) + sizeof(uint16_t));
        auto *frames = static_cast<TxFrame *>(allocate(bytes));
        if (!frames)
            return false;
        fRing = frames;
        fRingBytes = bytes;
        fRingCap = cap;
        fRingOrder = reinterpret_cast<uint16_t *>(frames + cap);
        for (unsigned i = 0; i < cap; ++i)
            fRingOrder[i] = static_cast<uint16_t>(i);
        return true;
    }
};
