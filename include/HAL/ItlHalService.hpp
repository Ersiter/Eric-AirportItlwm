/*
* Copyright (C) 2020  钟先耀
*
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation; either version 2 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*/

#ifndef ItlHalService_hpp
#define ItlHalService_hpp

#include <libkern/c++/OSObject.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/network/IOEthernetController.h>
#include <IOKit/network/IOEthernetInterface.h>
#ifdef AIRPORT_VTD
#include <ItlDma.hpp>
#endif

#include "ItlFtm.hpp"
#include "ItlRxTiming.hpp"
#include "ItlDriverInfo.hpp"
#include "ItlDriverController.hpp"
#include "ItlSap.hpp"
#include "ItlWow.hpp"

#include <net80211/ieee80211_var.h>
#include <sys/_task.h>

struct ether_addr;

class ItlHalService : public OSObject {
    OSDeclareAbstractStructors(ItlHalService)
    
public:
    
    virtual bool attach(IOPCIDevice *device) = 0;
    
    virtual void detach(IOPCIDevice *device) = 0;
    
    virtual IOReturn enable(IONetworkInterface *interface) = 0;
    
    virtual IOReturn disable(IONetworkInterface *interface) = 0;
    
    virtual struct ieee80211com *get80211Controller() = 0;
#ifdef AIRPORT_WCL
    virtual IOReturn setScanHomeAwayTime(uint32_t) { return kIOReturnUnsupported; }
#ifdef ITL_MACOS27
    virtual IOReturn setStationPowerSave(bool) { return kIOReturnUnsupported; }
#endif
#endif
    virtual IOReturn applyMacAddress() { return kIOReturnUnsupported; }
    virtual void leaveNetwork() {}
    
    virtual ItlDriverInfo *getDriverInfo() = 0;
    
    virtual ItlDriverController *getDriverController() = 0;
    
    // Keys must come from completed authentication. The callback context is owned until a terminal event.
    virtual ItlFtm::Capabilities ftmCapabilities() { return {}; }
    virtual int setFtmKey(const ItlFtm::PeerKey &) { return ENOTSUP; }
    virtual int startFtm(const ItlFtm::Request &, ItlFtm::Completion, void *) { return ENOTSUP; }
    virtual int cancelFtm(uint64_t) { return ENOTSUP; }

    // SoftAP resources are owned by the HAL because AP contexts, station IDs,
    // TSF timers, and TX queues are hardware-global.
    virtual bool supportsSoftAP() const { return false; }
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0
    virtual bool supportsSoftAPChannel(uint8_t) { return false; }
#endif
    virtual IOReturn startSoftAP(const ItlSapConfig &) { return kIOReturnNotReady; }
    virtual IOReturn stopSoftAP() { return kIOReturnNotReady; }
    virtual IOReturn configureSoftAP(ItlSapAction, const void *) {
        return kIOReturnNotReady;
    }
    virtual IOReturn configureSoftAPMulticast(const ether_addr *, uint32_t,
                                               bool) {
        return kIOReturnNotReady;
    }
    virtual IOReturn installSoftAPKey(const ItlSapKey &, bool) {
        return kIOReturnNotReady;
    }
    virtual IOReturn addSoftAPStation(const uint8_t *, uint16_t) {
        return kIOReturnNotReady;
    }
    virtual IOReturn removeSoftAPStation(const uint8_t *, uint16_t) {
        return kIOReturnNotReady;
    }
    // The HAL consumes packet regardless of the returned status.
    virtual IOReturn transmitSoftAP(mbuf_t packet) {
        if (packet)
            mbuf_freem(packet);
        return kIOReturnNotReady;
    }
    virtual IOReturn kickSoftAPStation(const uint8_t *, uint16_t) {
        return kIOReturnNotReady;
    }
    virtual struct ieee80211com *getSoftAPController() { return nullptr; }

    virtual bool supportsWowlan() const { return false; }
    virtual IOReturn configureWow(const ItlWowConfig &) {
        return kIOReturnNotReady;
    }
    virtual IOReturn setWowEnabled(bool) { return kIOReturnNotReady; }
    virtual bool getWowEnabled() const { return false; }
    virtual IOReturn setMagicPacketEnabled(bool) { return kIOReturnNotReady; }
    virtual IOReturn setWowRekeyMaterial(const ItlWowRekeyMaterial &) {
        return kIOReturnNotReady;
    }
    virtual IOReturn enterD3Wowlan() { return kIOReturnNotReady; }
    virtual IOReturn exitD3Wowlan() { return kIOReturnNotReady; }
    virtual bool wowlanEntered() const { return false; }

    virtual void free() override;

public:
    virtual bool initWithController(IOEthernetController *controller, IOWorkLoop *workloop, IOCommandGate *commandGate);
    // Passive hardware timestamps are independent of FTM initiation. Null stops observation.
    virtual void observeTiming(const uint8_t *) {}
    virtual IOReturn tuneRadioMonitor(unsigned, uint32_t, unsigned, bool) {
        return kIOReturnUnsupported;
    }
    virtual IOReturn setRadioMonitor(bool enable) {
        return enable ? kIOReturnUnsupported : kIOReturnSuccess;
    }
    const ItlRxTiming::SyncClock &awdlRxClock() const { return lastSyncClock; }
    void clearAwdlRxClock() { lastSyncClock = {}; }
    
protected:
    
    void recordRxTiming(IOPCIDevice *, const ieee80211com *, mbuf_t, uint8_t channel,
                        ItlRxTiming::Clock, uint64_t timestamp);
    void enableEapolWorker(struct taskq *queue);
    void enableEapolWorker(struct ieee80211com *ic, struct taskq *queue);
    int tsleep_nsec(void *ident, int priority, const char *wmesg, uint64_t nsecs);
    
    void wakeupOn(void* ident);
    
    IOEthernetController *getController();
    
    IOCommandGate *getMainCommandGate();
    
    IOWorkLoop *getMainWorkLoop();

#ifdef AIRPORT_VTD
    bool prepareDma(IOPCIDevice *device, uint8_t addressBits, uint32_t blockCount = 32,
                    bool enforce4GiBBoundary = false);
    ItlDmaArena *dmaArena;
    uint64_t dmaEpoch;
    bool dmaDetaching;
#endif
    
private:
    struct EapolWork;
    static void runEapolWork(void *);
    static void deferEapol(struct ieee80211com *, mbuf_t, struct ieee80211_node *);
    static void scheduleAuthorization(struct ieee80211com *);
    void queueEapolWork(struct ieee80211com *, mbuf_t, struct ieee80211_node *);
    struct taskq *eapolQueue;
    struct task authorizationTask;
    struct task sapAuthorizationTask;
    IOEthernetController *controller;
    IOCommandGate *mainCommandGate;
    IOWorkLoop *mainWorkLoop;

    lck_grp_t *inner_gp;
    lck_grp_attr_t *inner_gp_attr;
    lck_attr_t *inner_attr;
    lck_mtx_t *inner_lock;
    ItlRxTiming::SyncClock lastSyncClock{};
};

#endif /* ItlHalService_hpp */
