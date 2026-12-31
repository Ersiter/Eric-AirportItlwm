#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ItlAWDL {

constexpr uint64_t kNoPauseBulkTailDrainUs = 14 * 1024;
constexpr uint64_t kNoPauseCoexBulkTailDrainUs = 38 * 1024;
constexpr uint64_t kNoPauseCoexShortTailDrainUs = 8 * 1024;
constexpr uint64_t kBulkTxActiveUs = 1000000;
constexpr uint64_t kBulkTxStallProbeUs = 300000;
constexpr size_t kBulkShortProbeMaxLen = 300;
constexpr size_t kColdStartShortMaxLen = 600;
constexpr size_t kColdStartLoneInitialMaxLen = 1350;

inline uint64_t dataFrameGateMarginUs(bool lowLatency, bool multicast,
    size_t length, unsigned queueCount, bool bulkTxActive, bool peerStalled300ms,
    uint64_t dataMarginUs, uint64_t shortMarginUs)
{
    if (lowLatency || multicast)
        return dataMarginUs;
    if (bulkTxActive) {
        if (queueCount <= 2 && length < kBulkShortProbeMaxLen && peerStalled300ms)
            return shortMarginUs;
        return dataMarginUs;
    }
    if (length < kColdStartShortMaxLen ||
        (queueCount == 1 && length <= kColdStartLoneInitialMaxLen))
        return shortMarginUs;
    return dataMarginUs;
}

inline uint64_t bulkTailDrainUs(bool peerPauseSupported, bool bulk,
    bool unicastShort, bool offHomeSta, bool mldVstaOffHome)
{
    if (peerPauseSupported || (!bulk && !unicastShort))
        return 0;
    if (!bulk)
        return offHomeSta ? kNoPauseCoexShortTailDrainUs : 0;
    if (!offHomeSta)
        return kNoPauseBulkTailDrainUs;
    return mldVstaOffHome ? kNoPauseBulkTailDrainUs : kNoPauseCoexBulkTailDrainUs;
}

inline bool needsStationBreak(bool staSuspended, bool staInitOrScan,
    bool staOnListenerChan, bool mldVstaOffHome, bool bulkTxActive)
{
    if (staSuspended || staInitOrScan)
        return false;
    if (mldVstaOffHome && bulkTxActive)
        return false;
    return !staOnListenerChan;
}

inline bool isMldVstaOffHome(bool isIwx, bool mldProfile, bool sharedPhy,
    uint8_t listenerChan, bool txQos, bool offHomeSta)
{
    return isIwx && mldProfile && !sharedPhy && listenerChan != 0 && txQos && offHomeSta;
}

inline bool isBulkTxActive(uint64_t lastBulkTxUs, uint64_t nowUs)
{
    return lastBulkTxUs != 0 && nowUs >= lastBulkTxUs &&
        nowUs - lastBulkTxUs <= kBulkTxActiveUs;
}

} // namespace ItlAWDL
