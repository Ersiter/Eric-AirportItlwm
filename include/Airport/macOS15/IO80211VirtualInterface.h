//
//  IO80211VirtualInterface.h
//  AirportItlwm
//
//  macOS 15 (Sequoia) ABI, 15.8.x x86_64. Slot order and symbols come from the IO80211Family
//  virtual table (checked against the 24H232 / 15.8.2 table: IO80211VirtualInterface 500 slots,
//  IO80211AWDLProtocol 563). Opaque slots keep the layout and must not be called from the driver;
//  setLinkState is declared because awdl0 uses it. Class sizes: IO80211SkywalkInterface 0x118,
//  IO80211VirtualInterface 0x120.
//
#pragma once
#include "IO80211SkywalkInterface.h"

class IO80211VirtualInterface : public IO80211SkywalkInterface {
    OSDeclareAbstractStructors(IO80211VirtualInterface)
public:
    virtual void free() override;
    virtual IOReturn configureReport(IOReportChannelList*, unsigned int, void*, void*) override;
    virtual IOReturn updateReport(IOReportChannelList*, unsigned int, void*, void*) override;
    virtual bool start(IOService*) override;
    virtual void stop(IOService*) override;
    virtual bool terminate(IOOptionBits) override;
    virtual bool attach(IOService*) override;
    virtual void detach(IOService*) override;
    virtual IOReturn newUserClient(task*, void*, unsigned int, OSDictionary*, IOUserClient**) override;
    virtual const char* stringFromReturn(int) override;
    virtual IOReturn enable(unsigned int) override;
    virtual IOReturn prepareBSDInterface(struct __ifnet*, unsigned int) override;
    virtual IOReturn processBSDCommand(struct __ifnet*, unsigned int, void*) override;
    virtual SInt32 setInterfaceEnable(bool) override;
    virtual UInt32 getFeatureFlags() override;
    virtual bool bpfTap(unsigned int, unsigned int) override;
    virtual bool setMulticastAddresses(ether_addr const*, unsigned int) override;
    virtual void * createPeerManager() override;
    virtual void postMessage(unsigned int, void*, unsigned long, bool) override;
    virtual void logTxPacket(IO80211NetworkPacket*, PacketSkywalkScratch*, apple80211_wme_ac, bool) override;
    virtual void logTxCompletionPacket(IO80211NetworkPacket*, PacketSkywalkScratch*, unsigned char*, apple80211_wme_ac, int, unsigned int, bool, bool) override;
    virtual IOReturn inputPacket(IO80211NetworkPacket*, packet_info_tag*, ether_header*, bool*, bool) override;
    virtual void logSkywalkTxReqPacket(IO80211NetworkPacket*, PacketSkywalkScratch*, unsigned char*, apple80211_wme_ac, bool) override;
    virtual SInt64 pendingPackets(unsigned char) override;
    virtual SInt64 packetSpace(unsigned char) override;
    virtual IO80211LinkState linkState() override;
    virtual void setScanningState(unsigned int, bool, apple80211_scan_data*, int) override;
    virtual void updateLinkParameters(apple80211_interface_availability*) override;
    virtual void updateInterfaceCoexRiskPct(unsigned long long) override;
    virtual void setInterfaceNF(apple80211_channel, long long) override;
    virtual void setDebugFlags(unsigned long long, unsigned int) override;
    virtual SInt64 debugFlags() override;
    virtual void setInterfaceChipCounters(apple80211_stat_report*, apple80211_chip_counters_tx*, apple80211_chip_error_counters_tx*, apple80211_chip_counters_rx*) override;
    virtual void setInterfaceMIBdot11(apple80211_stat_report*, apple80211_ManagementInformationBasedot11_counters*) override;
    virtual void setFrameStats(apple80211_stat_report*, apple80211_frame_counters*) override;
    virtual void setInfraSpecificFrameStats(apple80211_stat_report*, apple80211_infra_specific_stats*) override;
    virtual SInt64 getWmeTxCounters(unsigned long long*) override;
    virtual void setWoWEnabled(bool) override;
    virtual bool wowEnabled() override;
    virtual void printDataPath(userPrintCtx*) override;
    private: virtual void _abi_0c68() __asm__("__ZN23IO80211VirtualInterface21findOrCreateFlowQueueE20IO80211FlowQueueHash") override; public:
    private: virtual void _abi_0c70() __asm__("__ZN23IO80211VirtualInterface30findOrCreateFlowQueueWithCacheE20IO80211FlowQueueHashPb") override; public:
    private: virtual void _abi_0c78() __asm__("__ZN23IO80211VirtualInterface21findExistingFlowQueueE20IO80211FlowQueueHash") override; public:
    private: virtual void _abi_0c80() __asm__("__ZN23IO80211VirtualInterface17removePacketQueueEPK20IO80211FlowQueueHash") override; public:
    virtual void flushPacketQueues() override;
    virtual void cachePeer(ether_addr*, unsigned int*) override;
    virtual bool shouldLog(unsigned long long) override;
    virtual void vlogDebug(unsigned long long, char const*, va_list) override;
    virtual void vlogDebugBPF(unsigned long long, char const*, va_list) override;
    virtual void * getP2PSkywalkPeerMgr() override;
    private: virtual void _abi_0cd0() __asm__("__ZN23IO80211VirtualInterface8findPeerER10ether_addr") override; public:
    virtual int getEventPipeSize() override;
    virtual UInt64 createEventPipe(IO80211APIUserClient*) override;
    virtual bool init(IO80211Controller*, ether_addr*, unsigned int, const char*);
    virtual IOReturn setLinkState(IO80211LinkState, unsigned int);  // 0x0e68
private: virtual void _abi_0e70() __asm__("__ZN23IO80211VirtualInterface13forwardPacketEP20IO80211NetworkPacket"); public:
private: virtual void _abi_0e78() __asm__("__ZN23IO80211VirtualInterface11handleIoctlEP7__ifnetmPv"); public:
private: virtual void _abi_0e80() __asm__("__ZN23IO80211VirtualInterface14addPeerToCacheEPh"); public:
private: virtual void _abi_0e88() __asm__("__ZN23IO80211VirtualInterface19deletePeerFromCacheEPh"); public:
private: virtual void _abi_0e90() __asm__("__ZN23IO80211VirtualInterface14handleDebugCmdEP24apple80211_debug_command"); public:
private: virtual void _abi_0e98() __asm__("__ZN23IO80211VirtualInterface20getPeerSlotDataStatsEP10ether_addrbP17peerSlotDataStats"); public:
private: virtual void _abi_0ea0() __asm__("__ZN23IO80211VirtualInterface16getPeerDataStatsEP10ether_addrbP16packetCounters_t"); public:
private: virtual void _abi_0ea8() __asm__("__ZN23IO80211VirtualInterface18clearPeerDataStatsEP10ether_addrb"); public:
private: virtual void _abi_0eb0() __asm__("__ZN23IO80211VirtualInterface34setAwdlCurrentChannelSequenceIndexEj"); public:
private: virtual void _abi_0eb8() __asm__("__ZN23IO80211VirtualInterface22isOutputFlowControlledEv"); public:
private: virtual void _abi_0ec0() __asm__("__ZN23IO80211VirtualInterface23setOutputFlowControlledEv"); public:
private: virtual void _abi_0ec8() __asm__("__ZN23IO80211VirtualInterface25clearOutputFlowControlledEv"); public:
private: virtual void _abi_0ed0() __asm__("__ZN23IO80211VirtualInterface18configureAQMOutputEv"); public:
private: virtual void _abi_0ed8() __asm__("__ZN23IO80211VirtualInterface11attachToBpfEv"); public:
private: virtual void _abi_0ee0() __asm__("__ZN23IO80211VirtualInterface14configureIfnetEv"); public:
private: virtual void _abi_0ee8() __asm__("__ZN23IO80211VirtualInterface5resetEv"); public:
private: virtual void _abi_0ef0() __asm__("__ZN23IO80211VirtualInterface25dupAndTransmitMcastPacketEP20IO80211NetworkPacketPhS2_"); public:
private: virtual void _abi_0ef8() __asm__("__ZN23IO80211VirtualInterface19freeMulticastPacketEP20IO80211NetworkPacket"); public:
private: virtual void _abi_0f00() __asm__("__ZN23IO80211VirtualInterface22triggerAWDLMulticastTxEjh"); public:
private: virtual void _abi_0f08() __asm__("__ZN23IO80211VirtualInterface14p2pMulticastTxEPP20IO80211NetworkPacketj"); public:
private: virtual void _abi_0f10() __asm__("__ZN23IO80211VirtualInterface25sendPendingPacketsToStackEPP20IO80211NetworkPacketj"); public:
private: virtual void _abi_0f18() __asm__("__ZN23IO80211VirtualInterface18freePendingPacketsEPP20IO80211NetworkPacketj"); public:
private: virtual void _abi_0f20() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface0Ev"); public:
private: virtual void _abi_0f28() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface1Ev"); public:
private: virtual void _abi_0f30() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface2Ev"); public:
private: virtual void _abi_0f38() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface3Ev"); public:
private: virtual void _abi_0f40() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface4Ev"); public:
private: virtual void _abi_0f48() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface5Ev"); public:
private: virtual void _abi_0f50() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface6Ev"); public:
private: virtual void _abi_0f58() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface7Ev"); public:
private: virtual void _abi_0f60() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface8Ev"); public:
private: virtual void _abi_0f68() __asm__("__ZN23IO80211VirtualInterface33_RESERVEDIO80211VirtualInterface9Ev"); public:
private: virtual void _abi_0f70() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface10Ev"); public:
private: virtual void _abi_0f78() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface11Ev"); public:
private: virtual void _abi_0f80() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface12Ev"); public:
private: virtual void _abi_0f88() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface13Ev"); public:
private: virtual void _abi_0f90() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface14Ev"); public:
private: virtual void _abi_0f98() __asm__("__ZN23IO80211VirtualInterface34_RESERVEDIO80211VirtualInterface15Ev"); public:
private:
    uint8_t _virtualLayout[0x120-sizeof(IO80211SkywalkInterface)];
};
static_assert(sizeof(IO80211VirtualInterface)==0x120, "Sequoia virtual interface ABI");
