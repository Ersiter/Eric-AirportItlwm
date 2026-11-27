//
//  IO80211VirtualInterface.h  (macOS 14, Sonoma 23J631)
//  AirportItlwm
//
//  The 39 virtual slots IO80211VirtualInterface adds on top of
//  IO80211SkywalkInterface, in native order (slots 448..486 of the 549-slot
//  AWDL table). Names and signatures are read from the 23J631 Kernel Debug Kit
//  dumps: slots 448..470 from the vtable itself, 471..486 are the class's 16
//  reserved slots. All of these are exported by IO80211Family, so an override
//  the driver does not provide resolves to Apple's implementation.
//

#ifndef IO80211VirtualInterface_h
#define IO80211VirtualInterface_h

#include <IOKit/IOService.h>
#include <Airport/apple80211_var.h>
#include <Airport/apple80211_ioctl.h>
#include "../IO80211SkywalkInterface.h"

struct packet_info_tx;
class IO80211Controller;
class IO80211NetworkPacket;
class IO80211BufferPool;
class IO80211VirtualInterface;

class IO80211VirtualInterface : public IO80211SkywalkInterface {
    OSDeclareAbstractStructors(IO80211VirtualInterface)

public:
    // IOService overrides the driver chains to (slot inherited from the base).
    virtual bool start(IOService *) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *) APPLE_KEXT_OVERRIDE;

    // 0x0e00
    virtual bool init(IO80211Controller *, ether_addr *, unsigned int, char const *);
    // 0x0e08
    virtual IOReturn setLinkState(IO80211LinkState, unsigned int);
    // 0x0e10
    virtual IOReturn forwardPacket(IO80211NetworkPacket *);
    // 0x0e18
    virtual IOReturn handleIoctl(__ifnet *, unsigned long, void *);
    // 0x0e20
    virtual IOReturn addPeerToCache(unsigned char *);
    // 0x0e28
    virtual IOReturn deletePeerFromCache(unsigned char *);
    // 0x0e30
    virtual IOReturn handleDebugCmd(apple80211_debug_command *);
    // 0x0e38
    virtual bool isOutputFlowControlled();
    // 0x0e40
    virtual void setOutputFlowControlled();
    // 0x0e48
    virtual void clearOutputFlowControlled();
    // 0x0e50
    virtual void configureAQMOutput();
    // 0x0e58
    virtual bool attachToBpf();
    // 0x0e60
    virtual bool configureIfnet();
    // 0x0e68
    virtual void reset();
    // 0x0e70
    virtual IOReturn dupAndTransmitMcastPacket(IO80211NetworkPacket *, unsigned char *, unsigned char *);
    // 0x0e78
    virtual void freeMulticastPacket(IO80211NetworkPacket *);
    // 0x0e80
    virtual void triggerAWDLMulticastTx(unsigned int, unsigned char);
    // 0x0e88
    virtual void p2pMulticastTx(IO80211NetworkPacket **, unsigned int);
    // 0x0e90
    virtual IOReturn sendPendingPacketsToStack(IO80211NetworkPacket **, unsigned int);
    // 0x0e98
    virtual IOReturn freePendingPackets(IO80211NetworkPacket **, unsigned int);
    // 0x0ea0
    virtual IOReturn outputPacket(__mbuf *, void *);
    // 0x0ea8
    virtual IOReturn inputPacket(__mbuf *, packet_info_tag *);
    // 0x0eb0
    virtual void reportTransmitStatus(__mbuf *, int, packet_info_tx *);

    // 0x0eb8..0x0f30: the class's 16 reserved slots.
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 0);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 1);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 2);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 3);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 4);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 5);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 6);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 7);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 8);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 9);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 10);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 11);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 12);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 13);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 14);
    OSMetaClassDeclareReservedUnused(IO80211VirtualInterface, 15);

public:
    // Sonoma keeps the management frame pool on the virtual interface, not on
    // the controller (IO80211VirtualInterface::getMgmtFramePool, exported).
    IO80211BufferPool *getMgmtFramePool();
};

#endif /* IO80211VirtualInterface_h */
