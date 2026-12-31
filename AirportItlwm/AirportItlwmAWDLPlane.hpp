//
//  AirportItlwmAWDLPlane.hpp
//  AirportItlwm
//
//  Skywalk data plane for awdl0: two packet pools, the four packet queues and
//  the transmit frame ring. It is independent of the WCL headers so the Sonoma
//  build can reuse it (M7). The AWDL interface owns one instance.
//

#ifndef AirportItlwmAWDLPlane_hpp
#define AirportItlwmAWDLPlane_hpp

#include <IOKit/IOLib.h>
#include <sys/mbuf.h>
#include <HAL/ItlAwdlTxRing.hpp>

class IOSkywalkEthernetInterface;
class IOSkywalkPacket;
class IOSkywalkPacketBufferPool;
class IOSkywalkPacketQueue;
class IOEventSource;
class IOWorkLoop;

class AirportItlwmAWDLPlane : private ItlAwdlTxRing {
public:
    using ItlAwdlTxRing::kTxRingLen;
    using ItlAwdlTxRing::kTxRingFallbackLen;
    using ItlAwdlTxRing::kTxFrameMax;
    typedef bool (*TxHandler)(OSObject *, const uint8_t *, size_t);

    using TxNotifyFn = void (*)(OSObject *owner, uint64_t nowUs, const uint8_t *destination, size_t minLen);

    bool start(OSObject *owner, IOSkywalkEthernetInterface *interface,
               IOWorkLoop *loop, const uint8_t *mac, TxNotifyFn txNotify = nullptr);
    bool startAs(OSObject *owner, IOSkywalkEthernetInterface *interface,
                 IOWorkLoop *loop, const uint8_t *mac, const char *prefix,
                 TxHandler txHandler = nullptr, OSObject *txContext = nullptr,
                 TxNotifyFn txNotify = nullptr, UInt32 unit = 0, UInt32 mtu = 1428);
    void stop();
    bool setLink(bool up);

    bool active() const { return fActive; }
    const char *reason() const { return fReason; }
    UInt32 poolType() const { return fPoolType; }

    // Transmit ring: the Skywalk submission queue hands over Ethernet frames,
    // the scheduler pops them window by window.
    bool pushTx(const uint8_t *frame, size_t length, uint64_t nowUs);
    using ItlAwdlTxRing::txCount;
    const uint8_t *txFrameAt(unsigned index, size_t &length, uint64_t &queuedUs) const;
    using ItlAwdlTxRing::txKeep;
    unsigned txRepeatCount(unsigned index) const;
    void txRepeatAfter(unsigned index, uint64_t dueUs);
    using ItlAwdlTxRing::txFinishPass;
    using ItlAwdlTxRing::txDropFull;
    uint64_t txQueued() const { return fTxQueued; }

    // Receive: one Ethernet frame for awdl0, delivered through the RX queue.
    bool deliverRx(mbuf_t m);
    uint64_t rxBad() const { return fRxBad; }

    struct RxIdentity {
        uint8_t source[6];
        uint16_t seqControl;
        uint8_t tid;
        uint8_t subframe;
    };
    static constexpr unsigned kRxHistory = 64; // AWDL Block Ack window
    bool duplicateRx(const RxIdentity &frame, bool retry);
    void resetRxHistory() { fRxNext = 0; }
    void sampleStationTraffic(uint64_t nowUs, uint64_t packets);
    bool stationBusy() const { return fStationBusy; }

private:
    RxIdentity fRxHistory[kRxHistory];
    uint64_t fRxNext = 0;

    static UInt32 txSubmitted(OSObject *owner, void *queue, void *const *packets, UInt32 count, void *arg);
    static UInt32 rxSupplied(OSObject *owner, void *queue, void *const *packets, UInt32 count, void *arg);
    static UInt32 completionArrived(OSObject *owner, void *queue, void **packets, UInt32 count, void *arg);

    int attach(UInt32 poolType);
    void release();
    static bool matchesVtable(const void *object, const char *vtable);
    bool anchored(const void *object, const char *vtable, const char *what);
    void note(const char *what, int error);

    OSObject *fOwner;
    TxNotifyFn fTxNotify;
    OSObject *fTxContext;
    TxHandler fTxHandler;
    IOSkywalkEthernetInterface *fInterface;
    IOWorkLoop *fLoop;
    IOSkywalkPacketBufferPool *fTxPool;
    IOSkywalkPacketBufferPool *fRxPool;
    IOSkywalkPacketQueue *fTxSubmit;
    IOSkywalkPacketQueue *fTxComplete;
    IOSkywalkPacketQueue *fRxSubmit;
    IOSkywalkPacketQueue *fRxComplete;
    uint64_t fTxQueued;
    uint64_t fRxBad;
    UInt32 fPoolType;
    UInt32 fUnit;
    UInt32 fMtu;
    uint8_t fMac[6];
    char fPrefix[5];
    unsigned fAddedQueues;
    bool fActive;
    bool fRegistered;
    bool fEnabled;
    char fReason[80];
    uint64_t fStationSampleUs = 0;
    uint64_t fStationPackets = 0;
    bool fStationBusy = false;
};

#endif /* AirportItlwmAWDLPlane_hpp */
