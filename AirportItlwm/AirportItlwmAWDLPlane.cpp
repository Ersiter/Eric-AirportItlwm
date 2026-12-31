//
//  AirportItlwmAWDLPlane.cpp
//  AirportItlwm
//
//  Skywalk data plane for awdl0. Everything here runs on the AWDL interface's
//  work loop (the controller's), the same thread the command gate uses.
//

#include "AirportItlwmAWDLPlane.hpp"

#include <Airport/IOSkywalkDataPlaneABI.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/clock.h>

// Pool type: IOSkywalkFamily turns 0 into a quantum pool; on Sequoia and Sonoma
// nx_check_pp rejects that for a network interface (EINVAL), so those builds ask
// for a packet pool. AppleBCMWLANCoreMac's own Skywalk pool wrapper passes 1 on
// all three local builds (23J631, 25E246, 26B131; the prox-interface path has no
// withName call of its own), so macOS 27 starts at 1. Tahoe keeps the 0 that the
// hardware runs used; the registration retry below switches once either way.
static UInt32 preferredPoolType()
{
#if __IO80211_TARGET == __MAC_15_2 || __IO80211_TARGET == __MAC_14_4 || __IO80211_TARGET == __MAC_14_0
    return 1;
#elif defined(ITL_MACOS27)
    return 1;
#else
    return 0;
#endif
}

static uint64_t planeHostUs()
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

bool AirportItlwmAWDLPlane::
matchesVtable(const void *object, const char *vtable)
{
    if (!object || !vtable)
        return false;
    return *(void *const *)object == (const void *)(vtable + 2 * sizeof(void *));
}

bool AirportItlwmAWDLPlane::
anchored(const void *object, const char *vtable, const char *what)
{
    if (matchesVtable(object, vtable))
        return true;
    snprintf(fReason, sizeof(fReason), "%s layout", what);
    return false;
}

void AirportItlwmAWDLPlane::
note(const char *what, int error)
{
    if (!error)
        return;
    snprintf(fReason, sizeof(fReason), "%s %d", what, error);
}

bool AirportItlwmAWDLPlane::
start(OSObject *owner, IOSkywalkEthernetInterface *interface,
      IOWorkLoop *loop, const uint8_t *mac, TxNotifyFn txNotify)
{
    return startAs(owner, interface, loop, mac, "awdl", nullptr, nullptr, txNotify);
}

bool AirportItlwmAWDLPlane::
startAs(OSObject *owner, IOSkywalkEthernetInterface *interface,
        IOWorkLoop *loop, const uint8_t *mac, const char *prefix,
        TxHandler txHandler, OSObject *txContext, TxNotifyFn txNotify,
        UInt32 unit, UInt32 mtu)
{
    if (fActive)
        return true;
    if (!owner || !interface || !loop || !mac) {
        snprintf(fReason, sizeof(fReason), "not ready");
        return false;
    }
    fOwner = owner;
    fTxNotify = txNotify;
    fTxContext = txContext;
    fTxHandler = txHandler;
    fInterface = interface;
    fLoop = loop;
    fUnit = unit;
    fMtu = mtu ? mtu : 1428;
    memcpy(fMac, mac, sizeof(fMac));
    strlcpy(fPrefix, prefix ?: "awdl", sizeof(fPrefix));

    fPoolType = preferredPoolType();
    int result = attach(fPoolType);
    if (result == 1) {
        // The pool type is the one thing that varies per family: retry once with the other.
        const UInt32 other = fPoolType ? 0 : 1;
        release();
        fPoolType = other;
        result = attach(fPoolType);
    }
    if (result) {
        release();
        if (!fReason[0])
            snprintf(fReason, sizeof(fReason), "attach failed");
        return false;
    }
    fActive = true;
    snprintf(fReason, sizeof(fReason), "skywalk");
    return true;
}

// Returns 0 on success, 1 when registerEthernetInterface refused the pool type,
// 2 for anything else. Each step records why in fReason.
int AirportItlwmAWDLPlane::
attach(UInt32 poolType)
{
    const bool awdl = strcmp(fPrefix, "awdl") == 0;
    auto createPools = [&](UInt32 tx, UInt32 rx) {
        IOSkywalkPacketBufferPool::PoolOptions txOptions = { tx, tx, 2048, 1, 4096, 0, 0 };
        IOSkywalkPacketBufferPool::PoolOptions rxOptions = { rx, rx, 2048, 1, 4096, 0, 0 };
        char poolName[32];
        snprintf(poolName, sizeof(poolName), "itlwm-%s-tx", fPrefix);
        fTxPool = itlSkywalkPoolWithName(poolName, fOwner, poolType, &txOptions);
        if (!fTxPool)
            return false;
        snprintf(poolName, sizeof(poolName), "itlwm-%s-rx", fPrefix);
        fRxPool = itlSkywalkPoolWithName(poolName, fOwner, poolType, &rxOptions);
        return fRxPool != nullptr;
    };
    if (awdl && !createPools(4096, 1024))
        release();
    if (!fRxPool && !createPools(2048, 128)) {
        snprintf(fReason, sizeof(fReason), "pool create");
        return 2;
    }
    if (!anchored(fTxPool, itlSkywalkZTVPacketPool, "pool") ||
        !anchored(fRxPool, itlSkywalkZTVPacketPool, "pool"))
        return 2;

    OSObject *ownerObject = fOwner;
    auto createQueues = [&](UInt32 depth) {
        fTxSubmit = itlSkywalkTxSubmissionWithPool(fTxPool, depth, 0, ownerObject, txSubmitted, this, 0);
        fTxComplete = itlSkywalkTxCompletionWithPool(fTxPool, depth, 0, ownerObject, completionArrived, nullptr, 0);
        fRxSubmit = itlSkywalkRxSubmissionWithPool(fRxPool, depth, 1, 0, ownerObject, rxSupplied, this, 0);
        fRxComplete = itlSkywalkRxCompletionWithPool(fRxPool, depth, 0, ownerObject, completionArrived, nullptr, 0);
        return fTxSubmit && fTxComplete && fRxSubmit && fRxComplete;
    };
    if (awdl && !createQueues(128)) {
        // No event sources have been attached yet. Retry the entire set
        // at one depth, retaining the successfully allocated pools.
        IOSkywalkPacketQueue *partial[] = { fTxSubmit, fTxComplete, fRxSubmit, fRxComplete };
        for (auto *queue : partial)
            if (queue)
                reinterpret_cast<OSObject *>(queue)->release();
        fTxSubmit = nullptr;
        fTxComplete = nullptr;
        fRxSubmit = nullptr;
        fRxComplete = nullptr;
    }
    if (!fTxSubmit && !createQueues(64)) {
        snprintf(fReason, sizeof(fReason), "queue create");
        return 2;
    }
    if (!anchored(fTxSubmit, itlSkywalkZTVTxSubmission, "tx submit") ||
        !anchored(fTxComplete, itlSkywalkZTVTxCompletion, "tx complete") ||
        !anchored(fRxSubmit, itlSkywalkZTVRxSubmission, "rx submit") ||
        !anchored(fRxComplete, itlSkywalkZTVRxCompletion, "rx complete"))
        return 2;

    IOSkywalkPacketQueue *queues[4] = { fTxSubmit, fTxComplete, fRxSubmit, fRxComplete };
    for (auto *queue : queues) {
        if (fLoop->addEventSource(reinterpret_cast<IOEventSource *>(queue)) != kIOReturnSuccess) {
            snprintf(fReason, sizeof(fReason), "queue add");
            return 2;
        }
        fAddedQueues++;
    }

    // Pool round-trip: proves the packet methods and the queue pairing work
    // before awdl0 depends on them.
    IOSkywalkPacket *packet = nullptr;
    if (itlSkywalkPoolAllocate(fTxPool, 1, &packet, 1) != kIOReturnSuccess || !packet) {
        snprintf(fReason, sizeof(fReason), "packet allocate");
        return 2;
    }
    bool ok = matchesVtable(packet, itlSkywalkZTVNetworkPacket) &&
        itlSkywalkPacketPrepare(packet, fTxSubmit, 0, 0) == kIOReturnSuccess &&
        itlSkywalkPacketGetDataAddress(packet) != nullptr;
    itlSkywalkPacketSetDataLength(packet, 56);
    ok = ok && itlSkywalkPacketGetDataLength(packet) == 56;
    itlSkywalkPacketSetDataLength(packet, 0);
    itlSkywalkPacketComplete(packet, fTxSubmit, 0, 0);
    itlSkywalkPoolDeallocate(fTxPool, packet);
    if (!ok) {
        snprintf(fReason, sizeof(fReason), "packet layout");
        return 2;
    }

    IOSkywalkEthernetInterface::RegistrationInfo info = {};
    if (!itlSkywalkInitRegistrationInfo(fInterface, &info, 1, sizeof(info))) {
        snprintf(fReason, sizeof(fReason), "registration info");
        return 2;
    }
    auto put32 = [](uint8_t *dst, size_t offset, UInt32 value) {
        memcpy(dst + offset, &value, sizeof(value));
    };
    uint8_t *bytes = (uint8_t *)&info;
    put32(bytes, 0x0c, 3);
    put32(bytes, 0x14, 2);
    put32(bytes, 0x24, 0x80);
    put32(bytes, 0x28, 0x80);
    const char *prefix = fPrefix;
    memcpy(bytes + 0x30, &prefix, sizeof(prefix));
    put32(bytes, 0x38, fUnit);
    const uint16_t headroom = 0x40;
    memcpy(bytes + 0x3c, &headroom, sizeof(headroom));
    put32(bytes, 0x40, 4);
    put32(bytes, 0x48, fMtu);
    put32(bytes, 0x4c, fMtu);
    memcpy(bytes + 0x108, fMac, 6);

    const UInt32 registered = itlSkywalkRegisterEthernetInterface(fInterface, &info, queues, 4,
                                                                 fTxPool, fRxPool, 0);
    if (registered != kIOReturnSuccess) {
        note("register", (int)registered);
        return 1;
    }
    fRegistered = true;
    itlSkywalkSetRunningState(static_cast<IOSkywalkNetworkInterface *>(fInterface), false);
    fInterface->registerService();
    for (auto *queue : queues)
        reinterpret_cast<ItlSkywalkQueueView *>(queue)->enable();
    fEnabled = true;
    return 0;
}

void AirportItlwmAWDLPlane::
release()
{
    if (fRegistered) {
        fRegistered = false;
        itlSkywalkDeregisterEthernetInterface(fInterface, 0);
    }
    IOSkywalkPacketQueue *queues[4] = { fTxSubmit, fTxComplete, fRxSubmit, fRxComplete };
    for (unsigned i = fAddedQueues; i; --i) {
        auto *queue = reinterpret_cast<ItlSkywalkQueueView *>(queues[i - 1]);
        queue->disable();
        fLoop->removeEventSource(reinterpret_cast<IOEventSource *>(queues[i - 1]));
    }
    fAddedQueues = 0;
    for (auto *&queue : queues) {
        if (queue)
            ((OSObject *)queue)->release();
        queue = nullptr;
    }
    fTxSubmit = fTxComplete = fRxSubmit = fRxComplete = nullptr;
    if (fTxPool)
        fTxPool->release();
    if (fRxPool)
        fRxPool->release();
    fTxPool = fRxPool = nullptr;
    fEnabled = false;
    fActive = false;
}

void AirportItlwmAWDLPlane::
stop()
{
    if (fTxSubmit)
        reinterpret_cast<ItlSkywalkQueueView *>(fTxSubmit)->disable();
    release();
    if (fRing) {
        IOFree(fRing, sizeof(TxRing));
        fRing = nullptr;
    }
    fHead = fCount = 0;
}

bool AirportItlwmAWDLPlane::
setLink(bool up)
{
    if (!fActive || !fInterface)
        return false;
    return itlSkywalkSetRunningState(static_cast<IOSkywalkNetworkInterface *>(fInterface), up) == kIOReturnSuccess;
}

UInt32 AirportItlwmAWDLPlane::
txSubmitted(OSObject *, void *, void *const *packets, UInt32 count, void *arg)
{
    auto *self = static_cast<AirportItlwmAWDLPlane *>(arg);
    if (!self || !self->fActive)
        return 0;
    const uint64_t now = planeHostUs();
    UInt32 accepted = 0;
    bool queued = false;
    uint8_t firstDst[6] = {};
    bool hasMultipleDsts = false;
    size_t minLen = kTxFrameMax;
    for (; accepted < count; accepted++) {
        auto *packet = (IOSkywalkPacket *)packets[accepted];
        const UInt32 length = packet ? itlSkywalkPacketGetDataLength(packet) : 0;
        const UInt32 offset = packet ? itlSkywalkPacketGetDataOffset(packet) : 0;
        const uint8_t *bytes = packet ? (const uint8_t *)itlSkywalkPacketGetDataAddress(packet) : nullptr;
        if (!bytes || length < 14 || length > kTxFrameMax) {
            self->fTxDropFull++;
            continue;
        }
        const bool acceptedFrame = self->fTxHandler ?
            self->fTxHandler(self->fTxContext, bytes + offset, length) :
            self->pushTx(bytes + offset, length, now);
        if (!acceptedFrame) {
            // Draining the copy ring does not rearm Skywalk submission.
            if (!self->fTxHandler && self->fCount >= kTxRingLen)
                continue;
            break;
        }
        if (!queued) {
            memcpy(firstDst, bytes + offset, sizeof(firstDst));
            queued = true;
        } else if (!hasMultipleDsts && memcmp(firstDst, bytes + offset, sizeof(firstDst)))
            hasMultipleDsts = true;
        if (length < minLen)
            minLen = length;
    }
    if (!accepted)
        return 0;
    // Return every consumed packet, including drops, to Skywalk.
    const UInt32 completed = itlSkywalkTxCompletionEnqueue(self->fTxComplete,
        (IOSkywalkPacket *const *)packets, accepted, 0);
    if (completed != kIOReturnSuccess) {
        for (UInt32 i = 0; i < accepted; i++) {
            auto *packet = (IOSkywalkPacket *)packets[i];
            if (!packet)
                continue;
            itlSkywalkPacketSetDataLength(packet, 0);
            itlSkywalkPacketComplete(packet, self->fTxSubmit, 0, 0);
            itlSkywalkPoolDeallocate(self->fTxPool, packet);
        }
    }
    if (queued && self->fTxNotify)
        self->fTxNotify(self->fOwner, now, hasMultipleDsts ? nullptr : firstDst, minLen);
    return accepted;
}

UInt32 AirportItlwmAWDLPlane::
rxSupplied(OSObject *, void *, void *const *, UInt32, void *)
{
    // The RX submission queue exists for the registration handshake only; the
    // driver supplies receive buffers on its own.
    return 0;
}

UInt32 AirportItlwmAWDLPlane::
completionArrived(OSObject *, void *, void **, UInt32, void *)
{
    return 0;
}

void AirportItlwmAWDLPlane::
sampleStationTraffic(uint64_t nowUs, uint64_t packets)
{
    // Use the same half-second, 50 packets/s threshold as WCL without
    // depending on when the last infrastructure scan happened.
    if (!fStationSampleUs || nowUs <= fStationSampleUs || packets < fStationPackets) {
        fStationBusy = false;
    } else {
        const uint64_t elapsed = nowUs - fStationSampleUs;
        if (elapsed < 500000)
            return;
        fStationBusy = (packets - fStationPackets) * 1000000 >= 50 * elapsed;
    }
    fStationSampleUs = nowUs;
    fStationPackets = packets;
}

bool AirportItlwmAWDLPlane::
pushTx(const uint8_t *frame, size_t length, uint64_t nowUs)
{
    if (!fActive || !frame || length < 14 || length > kTxFrameMax)
        return false;
    if (!fRing) {
        fRing = static_cast<TxRing *>(IOMalloc(sizeof(TxRing)));
        if (!fRing) {
            snprintf(fReason, sizeof(fReason), "ring allocate");
            return false;
        }
        for (unsigned i = 0; i < kTxRingLen; ++i)
            fRing->order[i] = i;
        fHead = fCount = 0;
    }
    if (fCount >= kTxRingLen) {
        fTxDropFull++;
        return false;
    }
    TxFrame &slot = txSlot(fCount);
    slot.length = (uint32_t)length;
    slot.repeatCount = 0;
    slot.queuedUs = nowUs;
    memcpy(slot.data, frame, length);
    fCount++;
    fTxQueued++;
    return true;
}

const uint8_t *AirportItlwmAWDLPlane::
txFrameAt(unsigned index, size_t &length, uint64_t &queuedUs) const
{
    if (!fRing || index >= fCount)
        return nullptr;
    const TxFrame &slot = txSlot(index);
    length = slot.length;
    queuedUs = slot.queuedUs;
    return slot.data;
}

void AirportItlwmAWDLPlane::
txKeep(unsigned index, unsigned to)
{
    if (!fRing || index >= fCount || to >= fCount || index == to)
        return;
    auto &src = fRing->order[(fHead + index) % kTxRingLen];
    auto &dst = fRing->order[(fHead + to) % kTxRingLen];
    const auto tmp = src;
    src = dst;
    dst = tmp;
}

void AirportItlwmAWDLPlane::
txFinishPass(unsigned processed, unsigned kept)
{
    // Held frames are compacted at the front. On backpressure move only their
    // indices just before the untouched tail, then advance past consumed slots.
    const unsigned consumed = processed - kept;
    if (!consumed)
        return;
    if (processed < fCount) {
        while (kept) {
            --kept;
            txKeep(kept, consumed + kept);
        }
        fHead = (fHead + consumed) % kTxRingLen;
    }
    fCount -= consumed;
}

unsigned AirportItlwmAWDLPlane::
txRepeatCount(unsigned index) const
{
    return fRing && index < fCount ? txSlot(index).repeatCount : 0;
}

void AirportItlwmAWDLPlane::
txRepeatAfter(unsigned index, uint64_t dueUs)
{
    if (!fRing || index >= fCount)
        return;
    TxFrame &frame = txSlot(index);
    frame.repeatCount++;
    frame.queuedUs = dueUs;
}

bool AirportItlwmAWDLPlane::
deliverRx(mbuf_t m)
{
    if (!fActive || !m)
        return false;
    const size_t length = mbuf_pkthdr_len(m);
    if (length < 14 || length > kTxFrameMax) {
        fRxBad++;
        return false;
    }
    IOSkywalkPacket *packet = nullptr;
    if (itlSkywalkPoolAllocate(fRxPool, 1, &packet, 1) != kIOReturnSuccess || !packet) {
        fRxBad++;
        return false;
    }
    if (itlSkywalkPacketPrepare(packet, fRxSubmit, 0, 0) != kIOReturnSuccess) {
        itlSkywalkPoolDeallocate(fRxPool, packet);
        fRxBad++;
        return false;
    }
    itlSkywalkPacketSetDataLength(packet, (UInt32)length);
    void *bytes = itlSkywalkPacketGetDataAddress(packet);
    if (!bytes || mbuf_copydata(m, 0, (size_t)length, bytes) != 0) {
        itlSkywalkPacketSetDataLength(packet, 0);
        itlSkywalkPacketComplete(packet, fRxSubmit, 0, 0);
        itlSkywalkPoolDeallocate(fRxPool, packet);
        fRxBad++;
        return false;
    }
    itlSkywalkPacketSetHeadroom(packet, 0);
    itlSkywalkPacketSetLinkHeaderLength(packet, 14);
    if (itlSkywalkRxCompletionEnqueue(fRxComplete, &packet, 1, 0) != kIOReturnSuccess) {
        itlSkywalkPacketSetDataLength(packet, 0);
        itlSkywalkPacketComplete(packet, fRxSubmit, 0, 0);
        itlSkywalkPoolDeallocate(fRxPool, packet);
        fRxBad++;
        return false;
    }
    // The completion queue owns the packet now; never touch it again.
    return true;
}
