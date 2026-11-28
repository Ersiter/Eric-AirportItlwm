//
//  IOSkywalkDataPlaneABI.h
//  AirportItlwm
//
//  The IOSkywalkFamily entry points the awdl0 Skywalk data plane calls. Every
//  one is an exported symbol of the family, so nothing here depends on a
//  hand-written class layout; the exported vtable symbols are used only as
//  runtime anchors (an object's vptr must equal its class's __ZTV plus the two
//  header entries).
//
//  Names are taken from the x86_64 kernel collections of 14.8.9 (23J631),
//  26.4 (25E246) and 27.2.1 (26B131); all three carry the same symbols.
//  See work/awdl-skywalk-20261127/abi/ and notes-M1.md.
//

#ifndef IOSkywalkDataPlaneABI_h
#define IOSkywalkDataPlaneABI_h

#include <IOKit/IOTypes.h>
#include <net/ethernet.h>
#include <Airport/apple_private_spi.h>
#include <Airport/IOSkywalkPacketBufferPool.h>
#include <Airport/IOSkywalkEthernetInterface.h>

class IOSkywalkPacket;
class IOSkywalkPacketQueue;
class IOSkywalkPacketBufferPool;
class OSObject;

// Callbacks handed to the queue factories. The concrete queue class is passed
// as an opaque pointer: only its identity matters to the callback.
typedef UInt32 (*ItlSkywalkTxSubmitAction)(OSObject *owner, void *queue, void *const *packets,
                                           UInt32 count, void *arg);
typedef UInt32 (*ItlSkywalkRxSubmitAction)(OSObject *owner, void *queue, void *const *packets,
                                           UInt32 count, void *arg);
typedef UInt32 (*ItlSkywalkCompleteAction)(OSObject *owner, void *queue, void **packets,
                                           UInt32 count, void *arg);

extern "C" {
// Packet pool.
IOSkywalkPacketBufferPool *itlSkywalkPoolWithName(const char *name, OSObject *owner, UInt32 type,
    const IOSkywalkPacketBufferPool::PoolOptions *options)
    __asm__("__ZN25IOSkywalkPacketBufferPool8withNameEPKcP8OSObjectjPKNS_11PoolOptionsE");
IOReturn itlSkywalkPoolAllocate(IOSkywalkPacketBufferPool *pool, UInt32 requested,
    IOSkywalkPacket **packet, UInt32 count)
    __asm__("__ZN25IOSkywalkPacketBufferPool14allocatePacketEjPP15IOSkywalkPacketj");
void itlSkywalkPoolDeallocate(IOSkywalkPacketBufferPool *pool, IOSkywalkPacket *packet)
    __asm__("__ZN25IOSkywalkPacketBufferPool16deallocatePacketEP15IOSkywalkPacket");

// Packets (all implemented by IOSkywalkPacket and inherited by the network packets).
void itlSkywalkPacketSetDataLength(IOSkywalkPacket *packet, UInt32 length)
    __asm__("__ZN15IOSkywalkPacket13setDataLengthEj");
UInt32 itlSkywalkPacketGetDataLength(IOSkywalkPacket *packet)
    __asm__("__ZNK15IOSkywalkPacket13getDataLengthEv");
UInt32 itlSkywalkPacketGetDataOffset(IOSkywalkPacket *packet)
    __asm__("__ZNK15IOSkywalkPacket13getDataOffsetEv");
void *itlSkywalkPacketGetDataAddress(IOSkywalkPacket *packet)
    __asm__("__ZNK15IOSkywalkPacket21getDataVirtualAddressEv");
UInt32 itlSkywalkPacketPrepare(IOSkywalkPacket *packet, IOSkywalkPacketQueue *queue, UInt32 a, UInt32 b)
    __asm__("__ZN15IOSkywalkPacket16prepareWithQueueEP20IOSkywalkPacketQueuejj");
UInt32 itlSkywalkPacketComplete(IOSkywalkPacket *packet, IOSkywalkPacketQueue *queue, UInt32 a, UInt32 b)
    __asm__("__ZN15IOSkywalkPacket17completeWithQueueEP20IOSkywalkPacketQueuejj");
void itlSkywalkPacketSetHeadroom(IOSkywalkPacket *packet, unsigned char headroom)
    __asm__("__ZN22IOSkywalkNetworkPacket11setHeadroomEh");
void itlSkywalkPacketSetLinkHeaderLength(IOSkywalkPacket *packet, unsigned char length)
    __asm__("__ZN22IOSkywalkNetworkPacket19setLinkHeaderLengthEh");

// Queue factories (capacity, then the class-specific arguments; see the dumps).
IOSkywalkPacketQueue *itlSkywalkTxSubmissionWithPool(IOSkywalkPacketBufferPool *pool, UInt32 capacity,
    UInt32 flags, OSObject *owner, ItlSkywalkTxSubmitAction action, void *arg, UInt32 options)
    __asm__("__ZN26IOSkywalkTxSubmissionQueue8withPoolEP25IOSkywalkPacketBufferPooljjP8OSObjectPFjS3_PS_PKP15IOSkywalkPacketjPvES9_j");
IOSkywalkPacketQueue *itlSkywalkTxCompletionWithPool(IOSkywalkPacketBufferPool *pool, UInt32 capacity,
    UInt32 flags, OSObject *owner, ItlSkywalkCompleteAction action, void *arg, UInt32 options)
    __asm__("__ZN26IOSkywalkTxCompletionQueue8withPoolEP25IOSkywalkPacketBufferPooljjP8OSObjectPFjS3_PS_PP15IOSkywalkPacketjPvES8_j");
IOSkywalkPacketQueue *itlSkywalkRxSubmissionWithPool(IOSkywalkPacketBufferPool *pool, UInt32 capacity,
    UInt32 a, UInt32 b, OSObject *owner, ItlSkywalkRxSubmitAction action, void *arg, UInt32 options)
    __asm__("__ZN26IOSkywalkRxSubmissionQueue8withPoolEP25IOSkywalkPacketBufferPooljjjP8OSObjectPFjS3_PS_PKP15IOSkywalkPacketjPvES9_j");
IOSkywalkPacketQueue *itlSkywalkRxCompletionWithPool(IOSkywalkPacketBufferPool *pool, UInt32 capacity,
    UInt32 flags, OSObject *owner, ItlSkywalkCompleteAction action, void *arg, UInt32 options)
    __asm__("__ZN26IOSkywalkRxCompletionQueue8withPoolEP25IOSkywalkPacketBufferPooljjP8OSObjectPFjS3_PS_PP15IOSkywalkPacketjPvES8_j");

UInt32 itlSkywalkTxCompletionEnqueue(IOSkywalkPacketQueue *queue, IOSkywalkPacket *const *packets,
    UInt32 count, UInt32 flags)
    __asm__("__ZN26IOSkywalkTxCompletionQueue14enqueuePacketsEPKP15IOSkywalkPacketjj");
UInt32 itlSkywalkRxCompletionEnqueue(IOSkywalkPacketQueue *queue, IOSkywalkPacket *const *packets,
    UInt32 count, UInt32 flags)
    __asm__("__ZN26IOSkywalkRxCompletionQueue14enqueuePacketsEPKP15IOSkywalkPacketjj");

// Interface registration (called on the AWDL interface object, which is an
// IOSkywalkEthernetInterface through IO80211SkywalkInterface).
bool itlSkywalkInitRegistrationInfo(IOSkywalkEthernetInterface *interface,
    IOSkywalkEthernetInterface::RegistrationInfo *info, UInt32 a, unsigned long size)
    __asm__("__ZN26IOSkywalkEthernetInterface20initRegistrationInfoEPNS_16RegistrationInfoEjm");
UInt32 itlSkywalkRegisterEthernetInterface(IOSkywalkEthernetInterface *interface,
    const IOSkywalkEthernetInterface::RegistrationInfo *info, IOSkywalkPacketQueue **queues,
    UInt32 count, IOSkywalkPacketBufferPool *txPool, IOSkywalkPacketBufferPool *rxPool, UInt32 flags)
    __asm__("__ZN26IOSkywalkEthernetInterface25registerEthernetInterfaceEPKNS_16RegistrationInfoEPP20IOSkywalkPacketQueuejP25IOSkywalkPacketBufferPoolS7_j");
void itlSkywalkDeregisterEthernetInterface(IOSkywalkEthernetInterface *interface, UInt32 flags)
    __asm__("__ZN26IOSkywalkEthernetInterface27deregisterEthernetInterfaceEj");
SInt32 itlSkywalkSetRunningState(IOSkywalkNetworkInterface *interface, bool running)
    __asm__("__ZN25IOSkywalkNetworkInterface15setRunningStateEb");

// Exported class vtables, used to check that an object is exactly the class the
// slot offsets were read from.
extern char itlSkywalkZTVPacketPool[] __asm__("__ZTV25IOSkywalkPacketBufferPool");
extern char itlSkywalkZTVNetworkPacket[] __asm__("__ZTV22IOSkywalkNetworkPacket");
extern char itlSkywalkZTVTxSubmission[] __asm__("__ZTV26IOSkywalkTxSubmissionQueue");
extern char itlSkywalkZTVTxCompletion[] __asm__("__ZTV26IOSkywalkTxCompletionQueue");
extern char itlSkywalkZTVRxSubmission[] __asm__("__ZTV26IOSkywalkRxSubmissionQueue");
extern char itlSkywalkZTVRxCompletion[] __asm__("__ZTV26IOSkywalkRxCompletionQueue");
}

// Queue enable/disable are virtual only (no exported symbol). The offsets are
// the same in all three local builds (raw 0x160/0x168, i.e. vptr 0x150/0x158);
// the caller checks the object's vptr against the exported vtable first.
struct ItlSkywalkQueueView {
    void *vptr;
    static const unsigned kEnableOffset = 0x150 / sizeof(void *);
    static const unsigned kDisableOffset = 0x158 / sizeof(void *);

    void enable() const { ((void (*)(const ItlSkywalkQueueView *))((void **)vptr)[kEnableOffset])(this); }
    void disable() const { ((void (*)(const ItlSkywalkQueueView *))((void **)vptr)[kDisableOffset])(this); }
};

static_assert(sizeof(IOSkywalkPacketBufferPool::PoolOptions) == 0x20, "PoolOptions layout");
static_assert(sizeof(IOSkywalkEthernetInterface::RegistrationInfo) == 0x130, "RegistrationInfo layout");

#endif /* IOSkywalkDataPlaneABI_h */
