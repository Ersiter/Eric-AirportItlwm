//
//  WCL.cpp
//  AirportItlwm
//
//  Created by laobamac on 2026/10/1.
//  Copyright © 2026 laobamac. All rights reserved.
//

#ifdef AIRPORT_WCL
#include "../AirportItlwmV2.hpp"
#include "../AirportItlwmSkywalkInterface.hpp"
#include "HAL/ItlCountryLocalePolicy.hpp"
#include <Airport/WPA2Transition.hpp>
#include <HAL/ItlAWDLBootArg.hpp>
#include <HAL/ItlAWDLRegdom.hpp>
#include <pexpert/pexpert.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <net80211/ieee80211_node.h>
#include <net80211/ieee80211_ioctl.h>
#include <net80211/ieee80211_priv.h>
#include <sys/_mbuf.h>
#include <crypto/sha1.h>

extern IOCommandGate *_fCommandGate;

enum { WCL_USER_EAPOL_DEFER, WCL_USER_EAPOL_SET_LINK, WCL_USER_EAPOL_TAKE, WCL_USER_EAPOL_PURGE };

// IO80211 waits for the complete request, including every band and batch.
// airportd gives up on a scan after 17-20 s (-3905 'Timeout') and the Personal Hotspot fallback
// scans every channel, 6 GHz included, which takes longer than that; end earlier and keep what was heard.
static constexpr uint32_t WCL_SCAN_TIMEOUT_MS = 14000;

static AirportWCL::ChannelBand wclChannelBand(const ieee80211_channel *channel)
{
    return IEEE80211_IS_CHAN_6GHZ(channel) ? AirportWCL::ChannelBand::GHz6 :
        (IEEE80211_IS_CHAN_5GHZ(channel) ? AirportWCL::ChannelBand::GHz5 :
            AirportWCL::ChannelBand::GHz2);
}

static uint16_t wclCurrentChannelSpec(ieee80211com *ic)
{
    const auto ni = ieee80211_mld_active_node(ic);
    if (ic->ic_state != IEEE80211_S_RUN || !ni || !ni->ni_chan ||
        ni->ni_chan == IEEE80211_CHAN_ANYC)
        return 0;
    unsigned primary = ieee80211_chan2number(ic, ni->ni_chan);
    unsigned width;
    switch (ni->ni_chw) {
        case IEEE80211_CHAN_WIDTH_20_NOHT:
        case IEEE80211_CHAN_WIDTH_20: width = 20; break;
        case IEEE80211_CHAN_WIDTH_40: width = 40; break;
        case IEEE80211_CHAN_WIDTH_80: width = 80; break;
        case IEEE80211_CHAN_WIDTH_160: width = 160; break;
        case IEEE80211_CHAN_WIDTH_320:
            /* Native chanspec carries the primary 20 MHz; EHT Operation retains 320 MHz. */
            return AirportWCL::channelSpec20(primary, wclChannelBand(ni->ni_chan));
        default: return 0;
    }
    int centerFrequency = ni->ni_eht_center_freq1 ? ni->ni_eht_center_freq1 :
        ni->ni_chan->ic_center_freq1;
    int offset = centerFrequency - ni->ni_chan->ic_freq;
    if (width > 20 && (!centerFrequency || offset % 5))
        return 0;
    unsigned center = width == 20 ? primary : int(primary) + offset / 5;
    return AirportWCL::channelSpec(primary, center, width, wclChannelBand(ni->ni_chan));
}

static void clearWCLSAE(ieee80211com *ic)
{
    ++ic->ic_sae_generation;
    explicit_bzero(ic->ic_sae_pt, sizeof(ic->ic_sae_pt));
    explicit_bzero(ic->ic_sae_pwe, sizeof(ic->ic_sae_pwe));
    explicit_bzero(&ic->ic_sae_auth, sizeof(ic->ic_sae_auth));
    explicit_bzero(ic->ic_sae_password, sizeof(ic->ic_sae_password));
    ic->ic_sae_password_len = 0;
    ic->ic_sae_pt_valid = ic->ic_sae_pwe_valid = 0;
    ic->ic_sae_defer_active = 0;
    ic->ic_xflags &= ~IEEE80211_F_SAE_PWE;
}

static void drainWCLUserEapolQueue(mbuf_t &head, mbuf_t &tail, uint32_t &count)
{
    mbuf_t packet = head;
    head = tail = nullptr;
    count = 0;
    while (packet) {
        mbuf_t next = mbuf_nextpkt(packet);
        mbuf_setnextpkt(packet, nullptr);
        mbuf_freem(packet);
        packet = next;
    }
}

IOReturn AirportItlwmSkywalkInterface::wclUserEapolGated(
    OSObject *, void *arg0, void *arg1, void *arg2, void *arg3)
{
    auto self = static_cast<AirportItlwmSkywalkInterface *>(arg0);
    switch (uintptr_t(arg1)) {
        case WCL_USER_EAPOL_DEFER: {
            auto consumed = static_cast<bool *>(arg3);
            *consumed = false;
            mbuf_t packet = static_cast<mbuf_t>(arg2);
            if (self->isWCLStopping()) {
                mbuf_freem(packet);
                *consumed = true;
                return kIOReturnSuccess;
            }
            if (!self->fHalService->get80211Controller()->ic_wcl_enterprise || self->wclUserEapolReady) {
                return kIOReturnSuccess;
            }
            if (self->wclUserEapolCount >= 32) {
                XYLogE("%s: EAPOL defer queue full (%u), dropping packet\n",
                    __FUNCTION__, self->wclUserEapolCount);
                mbuf_freem(packet);
                *consumed = true;
                return kIOReturnSuccess;
            }
            mbuf_setnextpkt(packet, nullptr);
            if (self->wclUserEapolTail)
                mbuf_setnextpkt(self->wclUserEapolTail, packet);
            else
                self->wclUserEapolHead = packet;
            self->wclUserEapolTail = packet;
            ++self->wclUserEapolCount;
            *consumed = true;
            return kIOReturnSuccess;
        }
        case WCL_USER_EAPOL_SET_LINK:
            if (uintptr_t(arg2) != 0 && self->wclNativeLinkReady)
                return kIOReturnSuccess;
            self->wclNativeLinkReady = uintptr_t(arg2) != 0;
            self->wclUserEapolReady = false;
            if (!self->wclNativeLinkReady)
                drainWCLUserEapolQueue(self->wclUserEapolHead,
                    self->wclUserEapolTail, self->wclUserEapolCount);
            return kIOReturnSuccess;
        case WCL_USER_EAPOL_TAKE: {
            auto batch = static_cast<mbuf_t *>(arg2);
            auto done = static_cast<bool *>(arg3);
            *batch = nullptr;
            *done = false;
            if (self->isWCLStopping() || !self->wclNativeLinkReady) {
                *done = true;
                return kIOReturnSuccess;
            }
            *batch = self->wclUserEapolHead;
            self->wclUserEapolHead = self->wclUserEapolTail = nullptr;
            self->wclUserEapolCount = 0;
            if (!*batch) {
                self->wclUserEapolReady = true;
                *done = true;
            }
            return kIOReturnSuccess;
        }
        case WCL_USER_EAPOL_PURGE:
            self->wclNativeLinkReady = self->wclUserEapolReady = false;
            drainWCLUserEapolQueue(self->wclUserEapolHead,
                self->wclUserEapolTail, self->wclUserEapolCount);
            return kIOReturnSuccess;
    }
    return kIOReturnUnsupported;
}

bool AirportItlwmSkywalkInterface::deferWCLUserEapol(
    ieee80211com *, mbuf_t packet, void *arg)
{
    auto self = static_cast<AirportItlwmSkywalkInterface *>(arg);
    bool consumed = false;
    IOReturn status = _fCommandGate ? _fCommandGate->runAction(wclUserEapolGated, self,
        reinterpret_cast<void *>(WCL_USER_EAPOL_DEFER), packet, &consumed) : kIOReturnNotReady;
    if (status == kIOReturnSuccess)
        return consumed;
    XYLogE("%s: defer EAPOL gate failed status=0x%x\n", __FUNCTION__, status);
    mbuf_freem(packet);
    return true;
}

void AirportItlwmSkywalkInterface::setWCLNativeLinkReady(bool ready)
{
    if (_fCommandGate &&
        _fCommandGate->runAction(wclUserEapolGated, this,
            reinterpret_cast<void *>(WCL_USER_EAPOL_SET_LINK),
            reinterpret_cast<void *>(uintptr_t(ready))) != kIOReturnSuccess)
        XYLogE("%s: runAction failed\n", __FUNCTION__);
}

void AirportItlwmSkywalkInterface::releaseWCLUserEapol()
{
    while (_fCommandGate) {
        mbuf_t batch = nullptr;
        bool done = false;
        if (_fCommandGate->runAction(wclUserEapolGated, this,
                reinterpret_cast<void *>(WCL_USER_EAPOL_TAKE), &batch, &done) != kIOReturnSuccess)
            return;
        if (done)
            return;
        struct mbuf_list packets = MBUF_LIST_INITIALIZER();
        while (batch) {
            mbuf_t next = mbuf_nextpkt(batch);
            mbuf_setnextpkt(batch, nullptr);
            ml_enqueue(&packets, batch);
            batch = next;
        }
        int inErr = if_input(&fHalService->get80211Controller()->ic_if, &packets);
        if (inErr != 0) {
            XYLogE("%s: if_input failed err=%d\n", __FUNCTION__, inErr);
            ml_purge(&packets);
        }
    }
}

void AirportItlwmSkywalkInterface::purgeWCLUserEapol()
{
    if (_fCommandGate) {
        if (_fCommandGate->runAction(wclUserEapolGated, this,
                reinterpret_cast<void *>(WCL_USER_EAPOL_PURGE)) == kIOReturnSuccess)
            return;
        XYLogE("%s: runAction failed, purging directly\n", __FUNCTION__);
    }
    mbuf_t pkt = wclUserEapolHead;
    wclUserEapolHead = wclUserEapolTail = nullptr;
    wclUserEapolCount = 0;
    while (pkt) {
        mbuf_t next = mbuf_nextpkt(pkt);
        mbuf_setnextpkt(pkt, nullptr);
        mbuf_freem(pkt);
        pkt = next;
    }
}

struct AirportItlwmSkywalkInterface::CountryUpdate {
    AirportItlwmSkywalkInterface *interface;
    AirportItlwm *controller;
    IOCommandGate *gate;
    IO80211WorkQueue *queue;
    thread_call_t call;
};

void AirportItlwmSkywalkInterface::deferWCLCountryUpdate()
{
    auto queue = instance->getWorkQueue();
    if (isWCLStopping() || !_fCommandGate || !queue)
        return;
    auto update = static_cast<CountryUpdate *>(IOMalloc(sizeof(CountryUpdate)));
    if (!update)
        return;
    update->call = thread_call_allocate(wclCountryUpdateThread, update);
    if (!update->call) {
        IOFree(update, sizeof(*update));
        return;
    }
    update->interface = this;
    update->controller = instance;
    update->gate = _fCommandGate;
    update->queue = queue;
    retain();
    instance->retain();
    update->gate->retain();
    queue->retain();
    thread_call_enter(update->call);
}

void AirportItlwmSkywalkInterface::wclCountryUpdateThread(void *arg, void *)
{
    auto update = static_cast<CountryUpdate *>(arg);
    // Native country notifications synchronously query WCL. Holding the gate
    // is necessary, but executing on the driver's workloop thread is forbidden.
    if (update->gate->runAction(wclCountryUpdateGated, update) != kIOReturnSuccess)
        XYLogE("%s: wclCountryUpdateGated runAction failed\n", __FUNCTION__);
    thread_call_free(update->call);
    update->interface->release();
    update->controller->release();
    update->gate->release();
    update->queue->release();
    IOFree(update, sizeof(*update));
}

IOReturn AirportItlwmSkywalkInterface::wclCountryUpdateGated(
    OSObject *, void *arg, void *, void *, void *)
{
    auto update = static_cast<CountryUpdate *>(arg);
    if (update->interface->isWCLStopping())
        return kIOReturnNotReady;
    if (!update->queue->inGate() || update->queue->onThread())
        return kIOReturnNotPermitted;
    /*
     * The legacy notification only makes the framework ask for the country
     * code again, and it answers that from its own copy, which the driver never
     * refreshes - so it re-reads the old value and the domain looks unchanged.
     * WCL reloads that copy, channel table and country together, when it gets
     * CHANNEL_SPEC_QUERY_COMPLETED through the WCL route; refreshing first is
     * what lets the notification below report the new domain.
     */
    update->interface->postMessage(APPLE80211_M_CHANNEL_SPEC_QUERY_COMPLETED,
        nullptr, 0, true);
    update->interface->postMessage(APPLE80211_M_COUNTRY_CODE_CHANGED, nullptr, 0, false);
    return kIOReturnSuccess;
}

bool AirportItlwmSkywalkInterface::initWCL()
{
#if __IO80211_TARGET != __MAC_15_2
    auto ic = fHalService->get80211Controller();
    ic->ic_wcl_defer_user_eapol = deferWCLUserEapol;
    ic->ic_wcl_user_eapol_arg = this;
#endif
    joinTimer = IOTimerEventSource::timerEventSource(this, wclJoinTimeout);
    if (!joinTimer)
        return false;
    if (instance->getWorkQueue()->addEventSource(joinTimer) != kIOReturnSuccess)
        return false;
    wclEapolSource = IOTimerEventSource::timerEventSource(this, wclUserEapolAction);
    if (!wclEapolSource ||
        instance->getWorkQueue()->addEventSource(wclEapolSource) != kIOReturnSuccess)
        return false;
    return true;
}

void AirportItlwmSkywalkInterface::wclUserEapolAction(OSObject *owner, IOTimerEventSource *)
{
    auto self = OSDynamicCast(AirportItlwmSkywalkInterface, owner);
    if (self && !self->isWCLStopping())
        self->releaseWCLUserEapol();
}

void AirportItlwmSkywalkInterface::stopWCL()
{
    // Refuse new requests before teardown can wait on the work loop.
    __atomic_store_n(&wclStopping, true, __ATOMIC_RELEASE);
    rangingCommand(RangingOperation::Stop, nullptr);
    // Pending country tasks must observe shutdown under the same gate.
    if (_fCommandGate &&
        _fCommandGate->runAction(stopWCLGated, this) != kIOReturnSuccess)
        XYLogE("%s: stopWCLGated runAction failed\n", __FUNCTION__);
    if (fHalService) {
        auto ic = fHalService->get80211Controller();
        ic->ic_wcl_defer_user_eapol = nullptr;
        ic->ic_wcl_user_eapol_arg = nullptr;
    }
    if (joinTimer) {
        joinTimer->cancelTimeout();
        if (joinTimer->getWorkLoop())
            joinTimer->getWorkLoop()->removeEventSource(joinTimer);
        OSSafeReleaseNULL(joinTimer);
    }
    if (wclEapolSource) {
        wclEapolSource->cancelTimeout();
        if (wclEapolSource->getWorkLoop())
            wclEapolSource->getWorkLoop()->removeEventSource(wclEapolSource);
        OSSafeReleaseNULL(wclEapolSource);
    }
    if (scanSource)
        scanSource->cancelTimeout();
    scanPending = joinPending = false;
    joinDeferred = scanDeferred = false;
    clearWCLScanResults();
    explicit_bzero(&deferredJoin, sizeof(deferredJoin));
    explicit_bzero(&wclDerivedCredential, sizeof(wclDerivedCredential));
    if (fHalService) {
        ieee80211com *ic = fHalService->get80211Controller();
        ic->ic_wcl_join_requested = false;
        ic->ic_wcl_scan_requested = ic->ic_wcl_scan_restart = false;
        ic->ic_wcl_enterprise = false;
        ic->ic_wcl_enterprise_mode = IEEE80211_WCL_ENTERPRISE_NONE;
        ic->ic_flags &= ~IEEE80211_F_MFPR;
        explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
        clearWCLSAE(ic);
    }
    purgeWCLUserEapol();
}

IOReturn AirportItlwmSkywalkInterface::stopWCLGated(
    OSObject *, void *arg, void *, void *, void *)
{
    auto self = static_cast<AirportItlwmSkywalkInterface *>(arg);
    self->portAuthorized = false;
    self->publishWCLLinkQuality(true);
    self->finishWCLScan(kIOReturnAborted);
    if (self->fHalService) {
        auto ic = self->fHalService->get80211Controller();
        ic->ic_wcl_defer_user_eapol = nullptr;
        ic->ic_wcl_user_eapol_arg = nullptr;
    }
    return kIOReturnSuccess;
}

void AirportItlwmSkywalkInterface::updateWCLLinkQuality(bool force)
{
    if (!isWCLStopping() && _fCommandGate &&
        _fCommandGate->runAction(updateWCLLinkQualityGated, this,
                                 reinterpret_cast<void *>(uintptr_t(force))) != kIOReturnSuccess)
        XYLogE("%s: updateWCLLinkQualityGated runAction failed\n", __FUNCTION__);
}

IOReturn AirportItlwmSkywalkInterface::updateWCLLinkQualityGated(
    OSObject *, void *arg0, void *arg1, void *, void *)
{
    auto self = static_cast<AirportItlwmSkywalkInterface *>(arg0);
    if (self->isWCLStopping())
        return kIOReturnNotReady;
    // Link-up and the existing beacon LQM cadence share one measurement path.
    if (self->portAuthorized && !self->scanPending && !self->joinPending)
        self->fHalService->getDriverController()->requestBSSNoise();
    return self->publishWCLLinkQuality(arg1 != nullptr);
}

IOReturn AirportItlwmSkywalkInterface::publishWCLLinkQuality(bool force)
{
    if (!fHalService)
        return kIOReturnNotReady;
    auto queue = instance->getWorkQueue();
    if (!queue || !queue->inGate())
        return kIOReturnNotPermitted;
    auto interface = mExpansionData ? getBSDInterface() : nullptr;
    if (!interface) {
        wclLinkQualityInterface = nullptr;
        wclReportedLinkQuality = -2;
        return kIOReturnNotReady;
    }
    auto ic = fHalService->get80211Controller();
    int quality = -2;
    if (portAuthorized && linkState() == kIO80211NetworkLinkUp &&
        (ifnet_flags(interface) & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING) &&
        ic && ic->ic_state == IEEE80211_S_RUN && ic->ic_bss &&
        IEEE80211_ADDR_EQ(ic->ic_bss->ni_bssid, joinBSSID)) {
        int rssi = IWM_MIN_DBM + ieee80211_mld_active_node(ic)->ni_rssi;
        quality = rssi >= -70 ? 100 : (rssi >= -85 ? 50 : 20);
    }
    if (force || quality != wclReportedLinkQuality ||
        interface != wclLinkQualityInterface) {
        setLQM(static_cast<unsigned long long>(static_cast<long long>(quality)));
        wclReportedLinkQuality = quality;
        wclLinkQualityInterface = interface;
    }
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::runWCLCommand(uintptr_t operation, void *data)
{
    if (isWCLStopping())
        return kIOReturnNotReady;
    auto gate = _fCommandGate;
    if (!gate)
        return kIOReturnNotReady;
    return gate->runAction(wclCommand, this, reinterpret_cast<void *>(operation), data);
}

IOReturn AirportItlwmSkywalkInterface::wclCommand(OSObject *, void *a0, void *a1, void *a2, void *)
{
    auto self = static_cast<AirportItlwmSkywalkInterface *>(a0);
    if (self->isWCLStopping())
        return kIOReturnNotReady;
    switch (uintptr_t(a1)) {
#ifdef ITL_MACOS27
        case 17: {
            auto *power = static_cast<apple80211_powersave_data *>(a2);
            power->version = APPLE80211_VERSION;
            power->powersave_level = (self->fHalService->get80211Controller()->ic_flags & IEEE80211_F_PMGTON) ?
                APPLE80211_POWERSAVE_MODE_80211 : APPLE80211_POWERSAVE_MODE_DISABLED;
            return kIOReturnSuccess;
        }
        case 18:
            return self->fHalService->setStationPowerSave(
                static_cast<apple80211_powersave_data *>(a2)->powersave_level == APPLE80211_POWERSAVE_MODE_80211);
#endif
#if __IO80211_TARGET == __MAC_15_2
        case 16: return self->startWCLScan(*static_cast<AirportWCL::ScanRequest *>(a2));
#endif
        case 13: return self->copyWCLChannels(a2);
        case 14: return self->copyWCLTrafficCounters(a2);
        case 15:
            return self->fHalService->setScanHomeAwayTime(
                AirportWCL::read32(static_cast<const uint8_t *>(a2)));
        case 12:
            self->handleWCLEvent(int(uintptr_t(a2)), nullptr);
            return kIOReturnSuccess;
        case 11:
            self->clearWCLPMKSA();
            self->clearWCLDerivedCredential();
            return kIOReturnSuccess;
        case 8: return self->installWCLKey(static_cast<apple80211_key *>(a2));
        case 9: return self->accessWCLRSN(static_cast<apple80211_rsn_ie_data *>(a2), true);
        case 10: return self->accessWCLRSN(static_cast<apple80211_rsn_ie_data *>(a2), false);
        case 0: return self->beginWCLScan(static_cast<apple80211ScanRequest *>(a2));
        case 1: return self->beginWCLJoin(static_cast<apple80211AssocCandidates *>(a2));
        case 2: return self->abortWCLJoin();
        case 3: return self->leaveWCLNetwork();
        case 6: return self->copyWCLExtendedBss(a2);
        case 7:
            if (!a2 || !self->wclBssValid || !self->wclAssociatedBeacons)
                return kIOReturnNotReady;
            memcpy(a2, self->wclBeaconInfo, sizeof(self->wclBeaconInfo));
            return kIOReturnSuccess;
        case 5: {
            if (!a2 || !self->wclBssValid)
                return kIOReturnNotReady;
            memcpy(a2, self->wclBssInfo, sizeof(self->wclBssInfo));
            auto ic = self->fHalService->get80211Controller();
            if (uint16_t spec = wclCurrentChannelSpec(ic)) {
                auto bss = static_cast<AirportWCL::BeaconMetadata *>(a2);
                bss->channelSpec = spec;
                bss->channel = ieee80211_chan2number(ic,
                    ieee80211_mld_active_node(ic)->ni_chan);
            }
            /* WCL derives active PHY from this descriptor's EHT IEs. */
            if (self->fHalService->get80211Controller()->ic_bss &&
                !(self->fHalService->get80211Controller()->ic_bss->ni_flags &
                    IEEE80211_NODE_EHT)) {
                auto bss = static_cast<AirportWCL::BeaconMetadata *>(a2);
                auto ies = reinterpret_cast<uint8_t *>(bss + 1);
                size_t written = 0;
                for (size_t offset = 0; offset < bss->ieLength;) {
                    size_t size = 2 + ies[offset + 1];
                    bool eht = ies[offset] == IEEE80211_ELEMID_EXTENSION &&
                        size >= 3 && (ies[offset + 2] == IEEE80211_ELEMID_EXT_EHT_CAPABILITY ||
                            ies[offset + 2] == IEEE80211_ELEMID_EXT_EHT_OPERATION);
                    if (!eht) {
                        memmove(ies + written, ies + offset, size);
                        written += size;
                    }
                    offset += size;
                }
                bzero(ies + written, bss->ieLength - written);
                bss->ieLength = uint32_t(written);
            }
            return kIOReturnSuccess;
        }
        case 4:
            self->finishWCLScan(kIOReturnAborted);
            return kIOReturnSuccess;
    }
    return kIOReturnUnsupported;
}

IOReturn AirportItlwmSkywalkInterface::setWCL_SCAN_REQ(apple80211ScanRequest *request)
{
    return runWCLCommand(0, request);
}

IOReturn AirportItlwmSkywalkInterface::setWCL_SCAN_ABORT(void *)
{
    return runWCLCommand(4);
}

IOReturn AirportItlwmSkywalkInterface::setWCL_ASSOCIATE(apple80211AssocCandidates *request)
{
    return runWCLCommand(1, request);
}

#if __IO80211_TARGET == __MAC_15_2
IOReturn AirportItlwmSkywalkInterface::setWCL_JOIN_ABORT(void *)
#else
IOReturn AirportItlwmSkywalkInterface::setWCL_JOIN_ABORT(apple80211_wcl_abort_join *)
#endif
{
    return runWCLCommand(2);
}

IOReturn AirportItlwmSkywalkInterface::setWCL_LEAVE_NETWORK(apple80211_leave_network *)
{
    return runWCLCommand(3);
}

IOReturn AirportItlwmSkywalkInterface::beginWCLScan(apple80211ScanRequest *request)
{
    AirportWCL::ScanRequest scan;
    if (!AirportWCL::decodeScan(request, 0x1550, scan)) {
        return kIOReturnBadArgument;
    }
#if __IO80211_TARGET == __MAC_26_0
    // Extract all directed/wildcard SSIDs from Tahoe's native scan SSID list
    // (used by both AutoJoin hidden-network scans and Instant Hotspot).
    const auto raw = reinterpret_cast<const uint8_t *>(request);
    const uint32_t listCount = AirportWCL::read32(raw + 0x1318);
    constexpr size_t kFirstLength = 0x1320;
    constexpr size_t kEntrySize = 0x38;
    constexpr uint32_t kMaxListCount = 10; // (0x1550 - 0x1320) / 0x38
    if (listCount >= 1 && listCount <= kMaxListCount) {
        uint8_t outCount = 0;
        for (uint32_t i = 0; i < listCount; ++i) {
            const uint8_t *entry = raw + kFirstLength + size_t(i) * kEntrySize;
            const uint32_t length = AirportWCL::read32(entry);
            if (length > sizeof(scan.ssid))
                continue;
            scan.ssidListLength[outCount] = static_cast<uint8_t>(length);
            if (length > 0) {
                memcpy(scan.ssidList[outCount], entry + sizeof(length), length);
                if (!scan.ssidLength) {
                    scan.ssidLength = length;
                    memcpy(scan.ssid, entry + sizeof(length), length);
                }
            }
            ++outCount;
        }
        scan.ssidListCount = outCount;
        if (outCount > 0)
            XYLog("%s: native SSID list count=%u extracted=%u firstLen=%u\n",
                  __FUNCTION__, listCount, outCount, scan.ssidLength);
    }
#endif
    return startWCLScan(scan);
}

static bool wclWildcardScan(const AirportWCL::ScanRequest &scan)
{
    return !scan.ssidLength && scan.channelCount != 1 &&
        (IEEE80211_ADDR_EQ(scan.bssid, etheranyaddr) || IEEE80211_ADDR_EQ(scan.bssid, etherbroadcastaddr));
}

static bool wclRecentAWDLData(const ieee80211com *ic, uint64_t nowNs)
{
    const uint64_t last = __atomic_load_n(&ic->ic_awdl_last_data_us, __ATOMIC_RELAXED);
    return last && nowNs / 1000 - last < 3000000ULL;
}

IOReturn AirportItlwmSkywalkInterface::startWCLScan(const AirportWCL::ScanRequest &scan)
{
    auto ic = fHalService->get80211Controller();
    uint64_t nowNs;
    absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
    // ic_wcl_join_requested survives a successful managed association. In
    // RUN, only joinPending identifies an actual WCL join in progress.
    const bool offline = ic->ic_state == IEEE80211_S_SCAN && !ic->ic_wcl_join_requested &&
        ic->ic_awdl_standalone_roc;
    const bool associated = ic->ic_state == IEEE80211_S_RUN && portAuthorized && ic->ic_awdl_iwx;
    if (!joinPending && ieee80211_awdl_priority(ic)) {
        if (!scanPending && wclWildcardScan(scan) && tryServeWCLScanFromCache(ic, scan, nowNs))
            return kIOReturnSuccess;
        return kIOReturnBusy;
    }
    if (!joinPending && (offline || associated) && (ic->ic_if.if_flags & IFF_RUNNING) &&
        wclWildcardScan(scan) && wclRecentAWDLData(ic, nowNs)) {
        if (associated && !scanPending && tryServeWCLScanFromCache(ic, scan, nowNs))
            return kIOReturnSuccess;
        return kIOReturnBusy;
    }
    // A completion may already be queued on the work loop.
    if (scanPending)
        finishWCLScan(scanCompleted ? kIOReturnSuccess : kIOReturnAborted);
    if (joinPending) {
        XYLog("WCL scan busy pending scan=%d join=%d state=%d authorized=%d firstBeacon=%d bgscan=%d\n",
            scanPending, joinPending, ic->ic_state, portAuthorized, firstBeaconNotified,
            !!(ic->ic_flags & IEEE80211_F_BGSCAN));
        return kIOReturnBusy;
    }
    if (!(ic->ic_if.if_flags & (IFF_UP | IFF_RUNNING)))
        return kIOReturnNotReady;

    updateWCLTrafficBusy(ic, nowNs);
    if (tryServeWCLScanFromCache(ic, scan, nowNs))
        return kIOReturnSuccess;

    clearWCLScanResults();
    deferredScan = scan;
    scanPending = true;
    scanDeferred = !(ic->ic_if.if_flags & IFF_RUNNING);
    scanCompleted = false;
    wclScanCount++;
    wclScanLivePosts = wclScanLiveFailures = 0;
    wclScanStartNs = nowNs;
    bzero(wclScanBeaconByChan, sizeof(wclScanBeaconByChan));
    scanSource->setTimeoutMS(WCL_SCAN_TIMEOUT_MS);
    if (scanDeferred)
        return kIOReturnSuccess;

    IOReturn status = programWCLScan();
    if (status != kIOReturnSuccess) {
        resetWCLScan();
        clearWCLScanResults();
    }
    return status;
}

IOReturn AirportItlwmSkywalkInterface::programWCLScan()
{
    auto ic = fHalService->get80211Controller();
    if (!(ic->ic_if.if_flags & IFF_RUNNING))
        return kIOReturnNotReady;
    if (joinPending || ic->ic_state == IEEE80211_S_AUTH ||
        ic->ic_state == IEEE80211_S_ASSOC ||
        ((ic->ic_flags & IEEE80211_F_BGSCAN) && !ic->ic_wcl_scan_restart_supported)) {
        XYLog("WCL scan busy state scan=%d join=%d state=%d authorized=%d firstBeacon=%d bgscan=%d\n",
            scanPending, joinPending, ic->ic_state, portAuthorized, firstBeaconNotified,
            !!(ic->ic_flags & IEEE80211_F_BGSCAN));
        return kIOReturnBusy;
    }

    const auto &scan = deferredScan;
    uint8_t mappedChannels[sizeof(ic->ic_wcl_scan_channels)] = {};
    uint8_t mappedChannels6GHz[sizeof(ic->ic_wcl_scan_channels6GHz)] = {};
    unsigned mappedCount = 0;
    for (unsigned index = 1; index <= IEEE80211_CHAN_MAX; ++index) {
        const auto channel = &ic->ic_channels[index];
        if (!channel->ic_freq || !channel->ic_flags ||
            !isset(ic->ic_chan_active, index))
            continue;
        bool sixGHz = IEEE80211_IS_CHAN_6GHZ(channel);
        const unsigned channelNumber = ieee80211_chan2number(ic, channel);
        if (!AirportWCL::scanChannelSelected(sixGHz ? scan.channels6GHz : scan.channels,
                scan.channelCount != 0, channelNumber))
            continue;
        auto mapped = sixGHz ? mappedChannels6GHz : mappedChannels;
        setbit(mapped, channelNumber);
        ++mappedCount;
    }
    const bool restricted = scan.channelCount && mappedCount;
    if (!mappedCount && scan.channelCount) {
        for (unsigned index = 1; index <= IEEE80211_CHAN_MAX; ++index) {
            const auto channel = &ic->ic_channels[index];
            if (!channel->ic_freq || !channel->ic_flags ||
                !isset(ic->ic_chan_active, index))
                continue;
            const unsigned channelNumber = ieee80211_chan2number(ic, channel);
            setbit(IEEE80211_IS_CHAN_6GHZ(channel) ? mappedChannels6GHz : mappedChannels,
                channelNumber);
            ++mappedCount;
        }
    }
    if (!mappedCount)
        return kIOReturnUnsupported;
    if (scan.ssidLength && scan.channelCount == 1 &&
        AirportWCL::scanChannelSelected(scan.channels, true, 149) &&
        !getProperty("WCLHotspotTraceEnabled")) {
        auto data = OSData::withBytes(scan.ssid, scan.ssidLength);
        if (data) {
            setProperty("WCLHotspotTraceSSID", data);
            data->release();
        }
        setProperty("WCLHotspotTraceEnabled", true);
    }
    // The HAL consumes the old completion before programming this request.
    ic->ic_wcl_scan_restart = ic->ic_wcl_scan_restart_supported &&
        (ic->ic_state == IEEE80211_S_SCAN || (ic->ic_flags & IEEE80211_F_BGSCAN));
    ic->ic_wcl_scan_requested = true;
    ic->ic_wcl_scan_active = scan.type != 2;
    ic->ic_wcl_scan_ssid_length = scan.type == 2 ? 0 : scan.ssidLength;
    memcpy(ic->ic_wcl_scan_ssid, scan.ssid, sizeof(scan.ssid));
    ic->ic_wcl_scan_ssid_list_count = scan.type == 2 ? 0 : scan.ssidListCount;
    memcpy(ic->ic_wcl_scan_ssid_list_len, scan.ssidListLength, sizeof(scan.ssidListLength));
    memcpy(ic->ic_wcl_scan_ssid_list, scan.ssidList, sizeof(scan.ssidList));
    ic->ic_wcl_scan_restricted = restricted;
    memcpy(ic->ic_wcl_scan_channels, mappedChannels, sizeof(mappedChannels));
    memcpy(ic->ic_wcl_scan_channels6GHz, mappedChannels6GHz, sizeof(mappedChannels6GHz));
    ieee80211_seed_scan_rnr(ic);
    if (ic->ic_state == IEEE80211_S_RUN) {
        const int error = ieee80211_begin_cache_bgscan(&ic->ic_if);
        if (error == 0)
            return kIOReturnSuccess;
        XYLog("WCL scan busy bgscan-start scan=%d join=%d state=%d authorized=%d firstBeacon=%d bgscan=%d\n",
            scanPending, joinPending, ic->ic_state, portAuthorized, firstBeaconNotified,
            !!(ic->ic_flags & IEEE80211_F_BGSCAN));
        return error == EBUSY ? kIOReturnBusy : kIOReturnError;
    }
    return ic->ic_newstate(ic, IEEE80211_S_SCAN, -1) ? kIOReturnError : kIOReturnSuccess;
}

void AirportItlwmSkywalkInterface::resumeWCLScan()
{
    if (!scanDeferred)
        return;
    scanDeferred = false;
    auto *ic = fHalService->get80211Controller();
    IOReturn status = ieee80211_awdl_priority(ic) ? kIOReturnBusy : programWCLScan();
    if (status != kIOReturnSuccess)
        finishWCLScan(status);
}

void AirportItlwmSkywalkInterface::resetWCLScan()
{
    scanPending = scanDeferred = scanCompleted = false;
    scanSource->cancelTimeout();
    auto ic = fHalService->get80211Controller();
    ic->ic_wcl_scan_requested = ic->ic_wcl_scan_restart = false;
}

void AirportItlwmSkywalkInterface::finishWCLScan(IOReturn status)
{
    if (!scanPending)
        return;
    const bool firmwareDone = scanCompleted;
    auto ic = fHalService->get80211Controller();
    const bool abort = !firmwareDone && !scanDeferred && ic->ic_wcl_scan_requested;
    resetWCLScan();
    if (abort && ic->ic_scan_abort)
        ic->ic_scan_abort(ic);
    unsigned finalBSS = 0, finalFailures = 0;
    // WCL applies result-age limits when it consumes ScanDone.
    if (status == kIOReturnSuccess) {
        for (unsigned i = 0; i < wclScanResultCount; ++i) {
            IOReturn result = instance->postMessage(this, AirportWCL::ScanResult,
                wclScanCopies[i].data, wclScanCopies[i].size, true);
            if (result == kIOReturnSuccess)
                ++finalBSS;
            else
                ++finalFailures;
        }
    }
    {
        uint64_t nowNs;
        absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
        char summary[384];
        int o = snprintf(summary, sizeof(summary),
            "n=%u type=%u ssidLen=%u channels=%u buffered=%u livePosts=%u liveFailures=%u finalBSS=%u finalFailures=%u firmwareDone=%u status=0x%x ms=%llu beacons:",
            wclScanCount, (unsigned)deferredScan.type, (unsigned)deferredScan.ssidLength,
            (unsigned)deferredScan.channelCount, wclScanResultCount, wclScanLivePosts,
            wclScanLiveFailures, finalBSS, finalFailures, unsigned(firmwareDone), (unsigned)status,
            (nowNs - wclScanStartNs) / 1000000);
        for (unsigned c = 0; c < 256 && o < (int)sizeof(summary) - 12; ++c)
            if (wclScanBeaconByChan[c])
                o += snprintf(summary + o, sizeof(summary) - o, " %u:%u", c, wclScanBeaconByChan[c]);
        setProperty("WCLScanLast", summary);
        if (wclScanCount == 1)
            setProperty("WCLScanFirst", summary);
        if (deferredScan.ssidLength)
            setProperty("WCLScanLastDirected", summary);
        if (deferredScan.channelCount && deferredScan.channelCount <= 4)
            setProperty("WCLScanLastRestricted", summary);
    }
    // Keep the completed set in place until the next hardware request.
    if (status != kIOReturnSuccess || !firmwareDone || finalFailures ||
        !wclWildcardScan(deferredScan) || !ic->ic_awdl_action_handler)
        clearWCLScanResults();
    instance->postMessage(this, AirportWCL::ScanDone, &status, sizeof(status), true);
    // The legacy scan-complete notification still drives airportd's result
    // fetch on Tahoe; without it the cached results never reach the UI.
    uint32_t legacyScanDone = 0;
    this->postMessage(APPLE80211_M_SCAN_DONE, &legacyScanDone,
                      sizeof(legacyScanDone), false);
    if (firmwareDone && portAuthorized && !scanPending && !joinPending && !isWCLStopping())
        fHalService->getDriverController()->requestBSSNoise();
}

void AirportItlwmSkywalkInterface::keepWCLScanResult(
    const AirportWCL::BeaconMetadata *metadata, size_t size)
{
    if (size > sizeof(wclBssInfo))
        return;
    unsigned i = 0;
    for (; i < wclScanResultCount; ++i)
        if (wclScanCopies[i].channelSpec == metadata->channelSpec &&
            memcmp(wclScanCopies[i].bssid, metadata->bssid, 6) == 0)
            break;
    if (i == kWCLScanResultCopies)
        return;
    auto &slot = wclScanCopies[i];
    if (slot.size != size) {
        void *copy = IOMalloc(size);
        if (!copy)
            return;
        if (slot.data)
            IOFree(slot.data, slot.size);
        slot.data = copy;
        slot.size = size;
    }
    memcpy(slot.data, metadata, size);
    slot.channelSpec = metadata->channelSpec;
    memcpy(slot.bssid, metadata->bssid, 6);
    if (i == wclScanResultCount)
        ++wclScanResultCount;
}

void AirportItlwmSkywalkInterface::clearWCLScanResults()
{
    for (unsigned i = 0; i < wclScanResultCount; ++i)
        IOFree(wclScanCopies[i].data, wclScanCopies[i].size);
    bzero(wclScanCopies, sizeof(wclScanCopies));
    wclScanResultCount = 0;
}

bool AirportItlwmSkywalkInterface::updateWCLTrafficBusy(struct ieee80211com *ic, uint64_t nowNs)
{
    uint64_t totalPkts = 0;
    for (unsigned ac = 0; ac < 4; ++ac)
        totalPkts += ic->ic_wcl_tx_packets[ac] + ic->ic_wcl_rx_packets[ac];
    if (wclTrafficSampleNs && nowNs > wclTrafficSampleNs) {
        const uint64_t dtNs = nowNs - wclTrafficSampleNs;
        if (dtNs >= 500000000ULL) {
            const uint64_t delta = totalPkts >= wclTrafficSamplePkts ?
                (totalPkts - wclTrafficSamplePkts) : 0;
            const uint64_t fps = (delta * 1000000000ULL) / dtNs;
            wclTrafficHigh = (fps >= 50);
            wclTrafficSampleNs = nowNs;
            wclTrafficSamplePkts = totalPkts;
        }
    } else {
        wclTrafficSampleNs = nowNs;
        wclTrafficSamplePkts = totalPkts;
        wclTrafficHigh = false;
    }
    ic->ic_wcl_scan_high_traffic = wclTrafficHigh;
    return wclTrafficHigh;
}

bool AirportItlwmSkywalkInterface::tryServeWCLScanFromCache(
    struct ieee80211com *ic, const AirportWCL::ScanRequest &scan, uint64_t nowNs)
{
    if ((!ic->ic_awdl_transfer_busy && !ieee80211_awdl_priority(ic)) || ic->ic_state != IEEE80211_S_RUN ||
        !(ic->ic_if.if_flags & IFF_RUNNING) || !wclScanResultCount)
        return false;

    // A scan of another band or an old transfer cannot satisfy this request.
    if (scan.ssidLength || scan.channelCount == 1 || scan.type != deferredScan.type ||
        scan.channelCount != deferredScan.channelCount ||
        memcmp(scan.bssid, deferredScan.bssid, sizeof(scan.bssid)) ||
        memcmp(scan.channels, deferredScan.channels, sizeof(scan.channels)) ||
        memcmp(scan.channels6GHz, deferredScan.channels6GHz, sizeof(scan.channels6GHz)) ||
        nowNs - wclScanStartNs >= WCL_SCAN_TIMEOUT_MS * NSEC_PER_MSEC)
        return false;

    for (unsigned i = 0; i < wclScanResultCount; ++i) {
        const auto &result = wclScanCopies[i];
        if (instance->postMessage(this, AirportWCL::ScanResult, result.data,
                result.size, true) != kIOReturnSuccess)
            return false;
    }
    ++wclScanCount;
    IOReturn ok = kIOReturnSuccess;
    instance->postMessage(this, AirportWCL::ScanDone, &ok, sizeof(ok), true);
    uint32_t legacyScanDone = 0;
    this->postMessage(APPLE80211_M_SCAN_DONE, &legacyScanDone, sizeof(legacyScanDone), false);
    char summary[160];
    snprintf(summary, sizeof(summary), "cached=1 n=%u posted=%u ageMs=%llu awdl=1",
        wclScanCount, wclScanResultCount, (nowNs - wclScanStartNs) / NSEC_PER_MSEC);
    setProperty("WCLScanLastCached", summary);
    return true;
}

void AirportItlwmSkywalkInterface::yieldWCLScanToAWDL()
{
    if (!scanPending || scanDeferred || scanCompleted || isWCLStopping() || joinPending)
        return;
    auto *ic = fHalService->get80211Controller();
    if (ieee80211_awdl_priority(ic)) {
        // The scan timer owns completion even when no result has arrived yet.
        scanSource->setTimeoutMS(0);
        return;
    }
    if (!portAuthorized || !wclScanResultCount || !wclWildcardScan(deferredScan))
        return;
    if (ic->ic_awdl_listener_chan) {
        uint64_t nowNs;
        absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
        if (!wclRecentAWDLData(ic, nowNs))
            return;
    }

    // Finish on the scan timer so the HAL abort cannot reenter the AWDL timer.
    // finishWCLScan delivers the partial set once and excludes it from cache reuse.
    scanSource->setTimeoutMS(0);
}

void AirportItlwmSkywalkInterface::completeWCLScan()
{
    if (!isWCLStopping())
        finishWCLScan(scanCompleted || wclScanResultCount ? kIOReturnSuccess : kIOReturnTimeout);
}

static void wclTraceHotspot149(AirportItlwmSkywalkInterface *interface,
    const ieee80211_node *node, const uint8_t *ies, size_t length,
    const char *stage, unsigned scan, bool pending, IOReturn result = kIOReturnSuccess)
{
    if (!interface->getProperty("WCLHotspotTraceEnabled") || !node || !node->ni_chan ||
        node->ni_chan == IEEE80211_CHAN_ANYC || !IEEE80211_IS_CHAN_5GHZ(node->ni_chan) ||
        ieee80211_mhz2ieee(node->ni_chan->ic_freq, node->ni_chan->ic_flags) != 149)
        return;
    auto records = OSDynamicCast(OSDictionary, interface->getProperty("WCLHotspot149"));
    if (!records) {
        records = OSDictionary::withCapacity(128);
        if (!records)
            return;
        interface->setProperty("WCLHotspot149", records);
        records->release();
    }
    char key[20];
    snprintf(key, sizeof(key), "%02x%02x%02x%02x%02x%02x",
        node->ni_bssid[0], node->ni_bssid[1], node->ni_bssid[2],
        node->ni_bssid[3], node->ni_bssid[4], node->ni_bssid[5]);
    if (!records->getObject(key) && records->getCount() >= 128)
        return;
    auto record = OSDictionary::withCapacity(4);
    if (!record)
        return;
    uint64_t now;
    absolutetime_to_nanoseconds(mach_absolute_time(), &now);
    char state[192];
    snprintf(state, sizeof(state), "uptime_us=%llu scan=%u pending=%u stage=%s result=0x%x nodeSSIDLen=%u ieLength=%zu",
        (unsigned long long)(now / 1000), scan, pending, stage, result, node->ni_esslen, length);
    auto text = OSString::withCString(state);
    if (text) {
        record->setObject("State", text);
        text->release();
    }
    auto data = OSData::withBytes(ies, (unsigned)length);
    if (data) {
        record->setObject("IE", data);
        data->release();
    }
    data = OSData::withBytes(node->ni_essid, MIN(node->ni_esslen, IEEE80211_NWID_LEN));
    if (data) {
        record->setObject("NodeSSID", data);
        data->release();
    }
    auto updated = OSDictionary::withDictionary(records);
    if (updated) {
        updated->setObject(key, record);
        interface->setProperty("WCLHotspot149", updated);
        updated->release();
    }
    record->release();
}

void AirportItlwmSkywalkInterface::publishWCLBeacon(const ieee80211_node *node, const uint8_t *ies, size_t length)
{
    wclTraceHotspot149(this, node, ies, length, "entry", wclScanCount, scanPending);
    // The event ends at the last complete element parsed by net80211.
    size_t iePrefix = AirportWCL::validIEPrefix(ies, length, 0);
    /* Two keys: a reader cannot tell an element id from a length in one number. */
    if (!node || !iePrefix) {
        wclTraceHotspot149(this, node, ies, length, "drop-invalid-ie", wclScanCount, scanPending);
        return;
    }
    ieee80211com *ic = fHalService->get80211Controller();
    if (!node->ni_chan || node->ni_chan == IEEE80211_CHAN_ANYC) {
        return;
    }
    const unsigned channel = ieee80211_chan2number(ic, node->ni_chan);
    const bool sixGHz = IEEE80211_IS_CHAN_6GHZ(node->ni_chan);
    if (!sixGHz && channel < 256 && wclScanBeaconByChan[channel] != 0xffff)
        wclScanBeaconByChan[channel]++;
    const uint16_t spec = AirportWCL::channelSpec20(channel, wclChannelBand(node->ni_chan));
    if (!spec) {
        return;
    }
    length = iePrefix;

    uint8_t ssidBuf[IEEE80211_NWID_LEN] = {};
    uint8_t parsedLength = 0;
    const AirportWCL::SsidStatus ssidStatus = AirportWCL::parseSsid(
        ies, length, ssidBuf, sizeof(ssidBuf), parsedLength);

    const uint8_t *ssidPtr = node->ni_essid;
    size_t ssidBytes = node->ni_esslen > 32 ? 0 : node->ni_esslen;
    if (ssidBytes == 0 && ssidStatus == AirportWCL::SsidStatus::Ok) {
        ssidPtr = ssidBuf;
        ssidBytes = parsedLength;
    }
    /*
     * Once a name is known it stays. net80211 keeps it on the node, but a node
     * is dropped and rebuilt between scans, and the next frame from the same
     * BSSID may be one that carries no name at all, so remember it here too.
     */
    if (ssidBytes == 0) {
        for (unsigned i = 0; i < nitems(wclResultRing); ++i) {
            if (wclResultRing[i].used && wclResultRing[i].ssidLength &&
                memcmp(wclResultRing[i].bssid, node->ni_bssid,
                    sizeof(wclResultRing[i].bssid)) == 0) {
                memcpy(ssidBuf, wclResultRing[i].ssid, wclResultRing[i].ssidLength);
                ssidPtr = ssidBuf;
                ssidBytes = wclResultRing[i].ssidLength;
                break;
            }
        }
    }
    /*
     * A result with no name is one WCL keeps in its scan array and never shows
     * in the menu, which is the shape a 6 GHz BSS took. A frame that carries no
     * name only proves an AP is there, so leave the network out of the list
     * until one names it - except for the access point being joined. Its result
     * is what carries the link up, and it is the one place where a nameless
     * entry is still the right answer.
     */
    const bool joinedBssid = assocNotified &&
        IEEE80211_ADDR_EQ(node->ni_bssid, joinBSSID);
    if (ssidBytes == 0 && !joinedBssid) {
        wclTraceHotspot149(this, node, ies, length, "drop-hidden-ssid", wclScanCount, scanPending);
        return;
    }
    {
        size_t ssidLength = ssidBytes > sizeof(wclResultRing[0].ssid) ?
            sizeof(wclResultRing[0].ssid) : ssidBytes;
        /*
         * One slot per BSSID, so a scan leaves one entry per network instead of
         * whatever happened to be heard last.
         */
        unsigned slotIndex = nitems(wclResultRing);
        for (unsigned i = 0; i < nitems(wclResultRing); ++i) {
            if (wclResultRing[i].used &&
                memcmp(wclResultRing[i].bssid, node->ni_bssid,
                    sizeof(wclResultRing[i].bssid)) == 0) {
                slotIndex = i;
                break;
            }
        }
        if (slotIndex == nitems(wclResultRing)) {
            slotIndex = wclResultRingNext % nitems(wclResultRing);
            wclResultRingNext = uint8_t(slotIndex + 1);
        }
        auto &slot = wclResultRing[slotIndex];
        memset(&slot, 0, sizeof(slot));
        slot.used = 1;
        memcpy(slot.ssid, ssidPtr, ssidLength);
        slot.ssidLength = uint8_t(ssidLength);
        slot.channel = uint8_t(channel);
        slot.rssi = IWM_MIN_DBM + node->ni_rssi;
        memcpy(slot.bssid, node->ni_bssid, sizeof(slot.bssid));
    }
    postWCLScanResult(node, node->ni_bssid, ssidPtr, ssidBytes, spec, channel,
                      sixGHz, ies, length, node->ni_capinfo);
}

void AirportItlwmSkywalkInterface::postWCLScanResult(const ieee80211_node *node,
    const uint8_t bssid[6], const uint8_t *ssid, size_t ssidBytes, uint16_t spec,
    unsigned channel, bool sixGHz, const uint8_t *ies, size_t length,
    uint16_t capability)
{
    size_t size = sizeof(AirportWCL::BeaconMetadata) + length;
    auto metadata = static_cast<AirportWCL::BeaconMetadata *>(IOMalloc(size));
    if (!metadata) {
        wclTraceHotspot149(this, node, ies, length, "drop-allocation", wclScanCount, scanPending, kIOReturnNoMemory);
        return;
    }
    *metadata = {};
    metadata->ieLength = uint32_t(length);
    metadata->channelSpec = spec;
    metadata->channel = channel;
    metadata->ssidLength = uint32_t(ssidBytes);
    memcpy(metadata->ssid, ssid, ssidBytes);
    memcpy(metadata->bssid, bssid, 6);
    metadata->rssi = IWM_MIN_DBM + node->ni_rssi;
    if (node->ni_chan)
        metadata->noise = fHalService->getDriverInfo()->getBSSNoise(node->ni_chan);
    if (metadata->noise < 0)
        metadata->snr = (int16_t)(metadata->rssi - metadata->noise);
    metadata->interval = node->ni_intval;
    metadata->capability = capability;
    /*
     * Only claim the name is there when it actually is. A result that says
     * SSIDPresent while carrying an empty string is the shape WCL builds its
     * list from, so the entry shows up in the scan array and never in the
     * menu - which is what a 6 GHz BSS looked like before the name was taken
     * from the frame.
     */
    metadata->flags = AirportWCL::RSSIValid |
        (ssidBytes ? AirportWCL::SSIDPresent : 0U);
    memcpy(metadata + 1, ies, length);
    static int preferTransitionPsk = -1;
    if (preferTransitionPsk < 0) {
        int value = 0;
        preferTransitionPsk = PE_parse_boot_argn("-itlwpa2transition", &value, sizeof(value));
    }
    // Keep the AP's original IE and limit explicit PSK selection to legacy bands and non-MLD peers.
    if (!sixGHz && !node->ni_mld_valid && preferTransitionPsk)
        metadata->ieLength = uint32_t(AirportWPA2Transition::selectWPA2TransitionMode(
            reinterpret_cast<uint8_t *>(metadata + 1), length));
    size_t messageSize = sizeof(*metadata) + metadata->ieLength;
    auto ic = fHalService->get80211Controller();
    if (assocNotified && IEEE80211_ADDR_EQ(bssid, joinBSSID)) {
        if (uint16_t currentSpec = wclCurrentChannelSpec(ic)) {
            metadata->channelSpec = currentSpec;
            metadata->channel = ieee80211_chan2number(ic,
                ieee80211_mld_active_node(ic)->ni_chan);
        }
        wclBssValid = messageSize <= sizeof(wclBssInfo);
        if (wclBssValid) {
            bzero(wclBssInfo, sizeof(wclBssInfo));
            memcpy(wclBssInfo, metadata, messageSize);
        }
    }
    const bool currentScan = scanPending && !scanDeferred && !ic->ic_wcl_scan_restart &&
        AirportWCL::scanChannelSelected(sixGHz ? ic->ic_wcl_scan_channels6GHz :
            ic->ic_wcl_scan_channels, ic->ic_wcl_scan_restricted, channel);
    if (currentScan)
        keepWCLScanResult(metadata, messageSize);
    if (scanPending && deferredScan.ssidLength == ssidBytes && ssidBytes &&
        memcmp(deferredScan.ssid, ssid, ssidBytes) == 0) {
        char target[112];
        snprintf(target, sizeof(target), "n=%u bssid=%s channel=%u ieLength=%zu",
            wclScanCount, ether_sprintf(bssid), channel, size_t(metadata->ieLength));
        setProperty("WCLScanTarget", target);
        setProperty("WCLScanTargetIE", metadata + 1, metadata->ieLength);
    }
    IOReturn result = instance->postMessage(this, AirportWCL::ScanResult, metadata, messageSize, true);
    if (currentScan) {
        if (result == kIOReturnSuccess)
            ++wclScanLivePosts;
        else
            ++wclScanLiveFailures;
    }
    wclTraceHotspot149(this, node, ies, length, "posted-to-wcl", wclScanCount, scanPending, result);
    IOFree(metadata, size);
}

void AirportItlwmSkywalkInterface::clearWCLPMKSA()
{
    auto ic = fHalService->get80211Controller();
    ieee80211_pmk *pmk;
    while ((pmk = TAILQ_FIRST(&ic->ic_pmksa))) {
        TAILQ_REMOVE(&ic->ic_pmksa, pmk, pmk_next);
        explicit_bzero(pmk, sizeof(*pmk));
        ::free(pmk);
    }
}

void AirportItlwmSkywalkInterface::clearWCLDerivedCredential()
{
    explicit_bzero(&wclDerivedCredential, sizeof(wclDerivedCredential));
}

IOReturn AirportItlwmSkywalkInterface::setCLEAR_PMKSA_CACHE(void *)
{
    return runWCLCommand(11);
}

IOReturn AirportItlwmSkywalkInterface::installWCLKey(apple80211_key *key)
{
    static_assert(sizeof(apple80211_key) == 0x94, "WCL cipher key layout");
    static_assert(__offsetof(apple80211_key, key_rsc_len) -
        __offsetof(apple80211_key, key) >= 64, "WCL EAP MSK layout");
    static_assert(APPLE80211_KEY_BUFF_LEN + sizeof(key->pad) >=
        IEEE80211_PMK_MAX_LEN, "Suite-B PMK exceeds apple80211_key storage");
    if (!key)
        return kIOReturnBadArgument;
    updateWowRekey(key);
    const bool enterpriseKey =
        key->key_cipher_type == APPLE80211_CIPHER_PMK ||
        key->key_cipher_type == APPLE80211_CIPHER_PMKSA ||
        key->key_cipher_type == APPLE80211_CIPHER_MSK;
    if (enterpriseKey) {
        setProperty("AirportItlwm-EnterpriseKeyAccepted", false);
        setProperty("AirportItlwm-EnterpriseKeyCipher",
            key->key_cipher_type, 32);
        setProperty("AirportItlwm-EnterpriseKeyLength",
            key->key_len, 32);
        setProperty("AirportItlwm-EnterprisePmkLength",
            (uint32_t)0, 32);
    }
    if (!AirportWCL::validCipherKey(key->key_cipher_type, key->key_len,
            key->key_flags, key->key_index, key->key_rsc_len))
        return kIOReturnBadArgument;
    auto ic = fHalService->get80211Controller();
    auto ni = ic->ic_bss;
    if (!ic->ic_wcl_enterprise || !ni || ic->ic_state != IEEE80211_S_RUN)
        return kIOReturnNotReady;
    if (enterpriseKey) {
        // WCL's native user-client rejects PTK/GTK, and delivers a PMK/MSK
        // instead. Use the existing net80211 four-way/group-key handshake.
        if (!ieee80211_is_8021x_akm((enum ieee80211_akm)ni->ni_rsnakms))
            return kIOReturnBadArgument;
        uint8_t any = 0;
        for (auto byte : key->key_ea.octet) any |= byte;
        if (any && !IEEE80211_ADDR_EQ(key->key_ea.octet, ni->ni_bssid))
            return kIOReturnBadArgument;
        enum ieee80211_akm akm = (enum ieee80211_akm)ni->ni_rsnakms;
        size_t pmkLength;
        const uint8_t *pmkKey = AirportWCL::enterprisePmk(
            key->key_cipher_type, key->key, key->key_len,
            ieee80211_akm_pmk_len(akm), pmkLength);
        if (!pmkKey) {
            XYLogE("Enterprise key does not match AKM %u: cipher=%u length=%u\n",
                (unsigned)akm, key->key_cipher_type, key->key_len);
            return kIOReturnBadArgument;
        }
        auto pmk = ieee80211_pmksa_add(ic, (enum ieee80211_akm)ni->ni_rsnakms,
                                     ni->ni_macaddr, pmkKey, pmkLength, 0);
        setProperty("AirportItlwm-EnterprisePmkLength",
            (uint32_t)pmkLength, 32);
        setProperty("AirportItlwm-EnterpriseKeyAccepted", pmk != nullptr);
        IOReturn result = pmk ? kIOReturnSuccess : kIOReturnNoMemory;
        return result;
    }
    return kIOReturnUnsupported;
}

IOReturn AirportItlwmSkywalkInterface::accessWCLRSN(apple80211_rsn_ie_data *data, bool write)
{
    if (!data) return kIOReturnBadArgument;
    auto ic = fHalService->get80211Controller();
    if (write) {
        if (!AirportWCL::validRSNOverride(data->ie, data->len))
            return kIOReturnBadArgument;
        // net80211 constructs negotiated IEs for its own key handshake.
        return kIOReturnUnsupported;

    }
    const uint8_t *ie = ic->ic_bss ? ic->ic_bss->ni_rsnie : nullptr;
    if (!ie) return kIOReturnNotReady;
    size_t length = size_t(ie[1]) + 2;
    if (length > sizeof(data->ie)) return kIOReturnBadArgument;
    bzero(data, sizeof(*data));
    data->version = APPLE80211_VERSION;
    data->len = length;
    memcpy(data->ie, ie, length);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::beginWCLJoin(apple80211AssocCandidates *request)
{
    AirportWCL::JoinRequest join;
    if (!AirportWCL::decodeJoin(request, 0x2cc, join)) {
        explicit_bzero(&join, sizeof(join));
        return kIOReturnBadArgument;
    }
    return startWCLJoin(join);
}

// WPA/RSN parameters for net80211 from the authentication types WCL requested.
static ieee80211_wpaparams wclJoinWpaParams(const AirportWCL::JoinRequest &join,
                                            bool sae, bool owe,
                                            AirportWCL::EnterpriseMode enterpriseMode)
{
    ieee80211_wpaparams wpa = {};
    wpa.i_enabled = 1;
    if (join.upperAuth & (APPLE80211_AUTHTYPE_WPA | APPLE80211_AUTHTYPE_WPA_PSK))
        wpa.i_protos |= IEEE80211_WPA_PROTO_WPA1;
    if ((join.upperAuth & (APPLE80211_AUTHTYPE_WPA2 | APPLE80211_AUTHTYPE_WPA2_PSK |
                           APPLE80211_AUTHTYPE_SHA256_PSK | APPLE80211_AUTHTYPE_SHA256_8021X)) ||
        sae || owe || enterpriseMode == AirportWCL::EnterpriseMode::WPA3Transition ||
        enterpriseMode == AirportWCL::EnterpriseMode::WPA3Only ||
        enterpriseMode == AirportWCL::EnterpriseMode::SuiteB192)
        wpa.i_protos |= IEEE80211_WPA_PROTO_WPA2;
    if (join.upperAuth & (APPLE80211_AUTHTYPE_WPA_PSK | APPLE80211_AUTHTYPE_WPA2_PSK))
        wpa.i_akms |= IEEE80211_WPA_AKM_PSK;
    if (join.upperAuth & (APPLE80211_AUTHTYPE_WPA | APPLE80211_AUTHTYPE_WPA2))
        wpa.i_akms |= IEEE80211_WPA_AKM_8021X;
    if (join.upperAuth & APPLE80211_AUTHTYPE_SHA256_PSK)
        wpa.i_akms |= IEEE80211_WPA_AKM_SHA256_PSK | IEEE80211_WPA_AKM_PSK;
    if (join.upperAuth & APPLE80211_AUTHTYPE_SHA256_8021X)
        wpa.i_akms |= IEEE80211_WPA_AKM_SHA256_8021X;
    if (enterpriseMode == AirportWCL::EnterpriseMode::WPA3Transition ||
        enterpriseMode == AirportWCL::EnterpriseMode::WPA3Only)
        wpa.i_akms |= IEEE80211_WPA_AKM_SHA256_8021X;
    if (enterpriseMode == AirportWCL::EnterpriseMode::SuiteB192)
        wpa.i_akms |= IEEE80211_WPA_AKM_SHA384_8021X;
    if (sae)
        wpa.i_akms |= IEEE80211_WPA_AKM_SAE;
    if (owe)
        wpa.i_akms |= IEEE80211_WPA_AKM_OWE;
    wpa.i_ciphers = sae || owe ||
        enterpriseMode == AirportWCL::EnterpriseMode::WPA3Transition ||
        enterpriseMode == AirportWCL::EnterpriseMode::WPA3Only ?
        IEEE80211_WPA_CIPHER_CCMP :
        IEEE80211_WPA_CIPHER_CCMP | IEEE80211_WPA_CIPHER_TKIP;
    if (enterpriseMode == AirportWCL::EnterpriseMode::SuiteB192)
        wpa.i_ciphers = IEEE80211_WPA_CIPHER_GCMP_256;
    if (join.rsnLength >= 8 && join.rsn[0] == IEEE80211_ELEMID_RSN &&
        join.rsn[4] == 0 && join.rsn[5] == 0x0f && join.rsn[6] == 0xac) {
        if (join.rsn[7] == 2)
            wpa.i_groupcipher = IEEE80211_WPA_CIPHER_TKIP;
        if (join.rsn[7] == 4)
            wpa.i_groupcipher = IEEE80211_WPA_CIPHER_CCMP;
        if (join.rsn[7] == 9)
            wpa.i_groupcipher = IEEE80211_WPA_CIPHER_GCMP_256;
    }
    return wpa;
}

static enum ieee80211_wcl_enterprise_mode wclEnterpriseMode(
    AirportWCL::EnterpriseMode mode)
{
    switch (mode) {
    case AirportWCL::EnterpriseMode::Legacy:
        return IEEE80211_WCL_ENTERPRISE_LEGACY;
    case AirportWCL::EnterpriseMode::WPA3Transition:
        return IEEE80211_WCL_ENTERPRISE_WPA3_TRANSITION;
    case AirportWCL::EnterpriseMode::WPA3Only:
        return IEEE80211_WCL_ENTERPRISE_WPA3_ONLY;
    case AirportWCL::EnterpriseMode::SuiteB192:
        return IEEE80211_WCL_ENTERPRISE_SUITE_B_192;
    case AirportWCL::EnterpriseMode::None:
        break;
    }
    return IEEE80211_WCL_ENTERPRISE_NONE;
}

// Keep the request until the HAL reports READY; the join timer still bounds it.
IOReturn AirportItlwmSkywalkInterface::deferWCLJoin(AirportWCL::JoinRequest &join)
{
    deferredJoin = join;
    memcpy(joinBSSID, join.bssid, sizeof(joinBSSID));
    explicit_bzero(&join, sizeof(join));
    joinDeferred = joinPending = true;
    joinTimer->setTimeoutMS(30000);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::startWCLJoin(AirportWCL::JoinRequest &join)
{
    ieee80211com *ic = fHalService->get80211Controller();
    if (join.lowerAuth == APPLE80211_AUTHTYPE_OPEN && !join.upperAuth &&
        !join.keyLength && !join.rsnLength) {
        auto node = ieee80211_find_node(ic, join.bssid);
        if (node && node->ni_rsnie && AirportWCL::rsnIsOWE(node->ni_rsnie,
                size_t(node->ni_rsnie[1]) + 2)) {
            join.rsnLength = size_t(node->ni_rsnie[1]) + 2;
            memcpy(join.rsn, node->ni_rsnie, join.rsnLength);
        }
    }
    auto auth = AirportWCL::classifyLegacyAuth(join);
    auto credentialKind = auth == AirportWCL::LegacyAuth::Personal ?
        AirportWCL::DerivedCredentialKind::Personal : AirportWCL::DerivedCredentialKind::SAE;
    bool derivedCredential = (auth == AirportWCL::LegacyAuth::Personal && join.keyCipher == 10) ||
        auth == AirportWCL::LegacyAuth::PersonalSAE;
    bool cachedCredential = derivedCredential && AirportWCL::matchesDerivedCredential(
        wclDerivedCredential, credentialKind, join.ssid, join.ssidLength,
        join.key, join.keyLength);
    if (!cachedCredential)
        clearWCLDerivedCredential();
    bool personal = auth == AirportWCL::LegacyAuth::Personal;
    bool sae = auth == AirportWCL::LegacyAuth::PersonalSAE;
    bool owe = auth == AirportWCL::LegacyAuth::EnhancedOpen;
    bool enterprise = auth == AirportWCL::LegacyAuth::Enterprise;
    auto enterpriseMode = enterprise ? AirportWCL::enterpriseMode(join) :
        AirportWCL::EnterpriseMode::None;
    bool supported = auth != AirportWCL::LegacyAuth::Invalid;
    if (joinPending) {
        explicit_bzero(&join, sizeof(join));
        return supported ? kIOReturnBusy : kIOReturnUnsupported;
    }
    // A join also preempts a scan queued before firmware READY.
    if (supported && scanPending)
        finishWCLScan(scanCompleted ? kIOReturnSuccess : kIOReturnAborted);
    /*
     * Applying a private MAC restarts firmware asynchronously, and taking the
     * current link down for this very request clears IFF_RUNNING for a moment.
     * WCL can issue the association in either window; answering kIOReturnBusy
     * would drop it and make the user choose the network again.
     */
    if (supported && (ic->ic_if.if_flags & IFF_UP) &&
        (ic->ic_wcl_mac_reconfig || !(ic->ic_if.if_flags & IFF_RUNNING)))
        return deferWCLJoin(join);
    if (!supported || !(ic->ic_if.if_flags & IFF_RUNNING) || scanPending) {
        explicit_bzero(&join, sizeof(join));
        return !supported ? kIOReturnUnsupported : kIOReturnBusy;
    }
    if (enterpriseMode == AirportWCL::EnterpriseMode::SuiteB192) {
        bool hasAkm12 = AirportWCL::rsnHasAkm(join.rsn, join.rsnLength, 12);
        bool hasGcmp256 = AirportWCL::rsnHasPairwiseCipher(join.rsn,
            join.rsnLength, 9);
        bool hasBipGmac256 = AirportWCL::rsnHasGroupMgmtCipher(join.rsn,
            join.rsnLength, 12);
        if (!hasAkm12 && !join.rsnLength) {
            auto node = ieee80211_find_node(ic, join.bssid);
            hasAkm12 = node && (node->ni_rsnakms &
                IEEE80211_AKM_SHA384_8021X);
            hasGcmp256 = node && (node->ni_rsnciphers &
                IEEE80211_CIPHER_GCMP_256);
            hasBipGmac256 = node && (node->ni_rsngroupmgmtcipher ==
                IEEE80211_CIPHER_BIP_GMAC_256);
        }
        if (!(ic->ic_caps & IEEE80211_C_MFP) ||
            !(ic->ic_caps & IEEE80211_C_GCMP_256) ||
            !hasAkm12 || !hasGcmp256 || !hasBipGmac256) {
            XYLog("%s Suite-B-192 requires AKM 12, GCMP-256, BIP-GMAC-256 and PMF\n",
                __FUNCTION__);
            explicit_bzero(&join, sizeof(join));
            return kIOReturnUnsupported;
        }
        ic->ic_rsngroupmgmtcipher = IEEE80211_CIPHER_BIP_GMAC_256;
    } else if (enterpriseMode == AirportWCL::EnterpriseMode::WPA3Transition ||
        enterpriseMode == AirportWCL::EnterpriseMode::WPA3Only) {
        bool hasAkm5 = AirportWCL::rsnHasAkm(join.rsn, join.rsnLength, 5);
        if (!hasAkm5 && !join.rsnLength) {
            auto node = ieee80211_find_node(ic, join.bssid);
            hasAkm5 = node &&
                (node->ni_rsnakms & IEEE80211_AKM_SHA256_8021X);
        }
        if (!(ic->ic_caps & IEEE80211_C_MFP) ||
            !hasAkm5) {
            XYLog("%s WPA3 Enterprise requires AKM 5 and a native PMF path\n",
                __FUNCTION__);
            explicit_bzero(&join, sizeof(join));
            return kIOReturnUnsupported;
        }
    }
    unsigned joinChannel = 0;
    AirportWCL::ChannelBand joinBand = AirportWCL::ChannelBand::GHz2;
    if (!AirportWCL::decodeChannelSpec20(join.channelSpec, joinChannel, joinBand)) {
        clearWCLDerivedCredential();
        explicit_bzero(&join, sizeof(join));
        return kIOReturnBadArgument;
    }
    // The join scan covers only the channel WCL selected the network on.
    const u_int joinBandFlag = joinBand == AirportWCL::ChannelBand::GHz6 ? IEEE80211_CHAN_6GHZ :
        joinBand == AirportWCL::ChannelBand::GHz5 ? IEEE80211_CHAN_5GHZ : IEEE80211_CHAN_2GHZ;
    const u_int joinIndex = ieee80211_ieee2chanidx(ic, joinChannel, joinBandFlag);
    if (!joinIndex || !ic->ic_channels[joinIndex].ic_freq ||
        !isset(ic->ic_chan_active, joinIndex)) {
        clearWCLDerivedCredential();
        explicit_bzero(&join, sizeof(join));
        return kIOReturnUnsupported;
    }
    uint8_t joinChannels[sizeof(ic->ic_wcl_scan_channels)] = {};
    uint8_t joinChannels6GHz[sizeof(ic->ic_wcl_scan_channels6GHz)] = {};
    setbit(joinBand == AirportWCL::ChannelBand::GHz6 ? joinChannels6GHz : joinChannels,
           joinChannel);
    if (ic->ic_state >= IEEE80211_S_AUTH)
        leaveWCLNetwork();
    else
        purgeWCLUserEapol();
    ieee80211_disable_rsn(ic);
    ieee80211_disable_wep(ic);
    explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
    clearWCLSAE(ic);
    clearWCLPMKSA();
    ic->ic_flags &= ~(IEEE80211_F_AUTO_JOIN | IEEE80211_F_PSK);
    ic->ic_wcl_enterprise = enterprise;
    ic->ic_wcl_enterprise_mode = wclEnterpriseMode(enterpriseMode);
    if (enterpriseMode == AirportWCL::EnterpriseMode::WPA3Transition ||
        enterpriseMode == AirportWCL::EnterpriseMode::WPA3Only ||
        enterpriseMode == AirportWCL::EnterpriseMode::SuiteB192)
        ic->ic_flags |= IEEE80211_F_MFPR;
    else
        ic->ic_flags &= ~IEEE80211_F_MFPR;

    if (personal || sae || enterprise || owe) {
        ieee80211_wpaparams wpa = wclJoinWpaParams(join, sae, owe, enterpriseMode);
        int error = ieee80211_ioctl_setwpaparms(ic, &wpa);
        if (error && error != ENETRESET) {
            ieee80211_disable_rsn(ic);
            clearWCLSAE(ic);
            clearWCLDerivedCredential();
            explicit_bzero(&join, sizeof(join));
            return kIOReturnBadArgument;
        }
        if (sae) {
            if (cachedCredential) {
                memcpy(ic->ic_sae_pt, wclDerivedCredential.result, sizeof(ic->ic_sae_pt));
            } else if (ieee80211_sae_password_to_pt(ic->ic_sae_pt, join.key,
                join.keyLength, join.ssid, join.ssidLength) != 0) {
                clearWCLSAE(ic);
                clearWCLDerivedCredential();
                explicit_bzero(&join, sizeof(join));
                return kIOReturnBadArgument;
            } else {
                AirportWCL::rememberDerivedCredential(wclDerivedCredential, credentialKind,
                    join.ssid, join.ssidLength, join.key, join.keyLength,
                    ic->ic_sae_pt, sizeof(ic->ic_sae_pt));
            }
            ic->ic_sae_pt_valid = 1;
        }
        if (personal) {
            if (join.keyCipher == 10) {
                if (cachedCredential) {
                    memcpy(ic->ic_psk, wclDerivedCredential.result, sizeof(ic->ic_psk));
                } else {
                    join.key[join.keyLength] = 0;
                    if (pbkdf2_sha1(reinterpret_cast<const char *>(join.key), join.ssid,
                            join.ssidLength, 4096, ic->ic_psk, sizeof(ic->ic_psk)) != 0) {
                        explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
                        clearWCLDerivedCredential();
                        explicit_bzero(&join, sizeof(join));
                        return kIOReturnBadArgument;
                    }
                    AirportWCL::rememberDerivedCredential(wclDerivedCredential, credentialKind,
                        join.ssid, join.ssidLength, join.key, join.keyLength,
                        ic->ic_psk, sizeof(ic->ic_psk));

                }
            } else {
                memcpy(ic->ic_psk, join.key, sizeof(ic->ic_psk));
            }
            ic->ic_flags |= IEEE80211_F_PSK;
        } else if (!sae && (join.keyLength == IEEE80211_PMK_LEN ||
                   join.keyLength == IEEE80211_PMK_MAX_LEN)) {
            bool cached = true;
            enum ieee80211_akm akm = IEEE80211_AKM_8021X;
            if (enterpriseMode == AirportWCL::EnterpriseMode::SuiteB192)
                akm = IEEE80211_AKM_SHA384_8021X;
            else if (enterpriseMode == AirportWCL::EnterpriseMode::WPA3Only ||
                     enterpriseMode == AirportWCL::EnterpriseMode::WPA3Transition)
                akm = IEEE80211_AKM_SHA256_8021X;
            if (join.upperAuth & (APPLE80211_AUTHTYPE_WPA | APPLE80211_AUTHTYPE_WPA2))
                cached = ieee80211_pmksa_add(ic, akm, join.bssid, join.key,
                    join.keyLength, 0) != nullptr;
            if (cached && (join.upperAuth & APPLE80211_AUTHTYPE_SHA256_8021X))
                cached = ieee80211_pmksa_add(ic, IEEE80211_AKM_SHA256_8021X,
                    join.bssid, join.key, join.keyLength, 0) != nullptr;
            if (cached && enterpriseMode != AirportWCL::EnterpriseMode::None &&
                !(join.upperAuth & (APPLE80211_AUTHTYPE_WPA |
                    APPLE80211_AUTHTYPE_WPA2 |
                    APPLE80211_AUTHTYPE_SHA256_8021X)))
                cached = ieee80211_pmksa_add(ic, akm, join.bssid, join.key,
                    join.keyLength, 0) != nullptr;
            if (!cached) {
                clearWCLPMKSA();
                explicit_bzero(&join, sizeof(join));
                return kIOReturnNoMemory;
            }
        }
    } else if (auth == AirportWCL::LegacyAuth::Wep) {
        ieee80211_nwkey keys = {};
        keys.i_wepon = IEEE80211_NWKEY_WEP;
        keys.i_defkid = join.keyIndex + 1;
        keys.i_key[join.keyIndex].i_keylen = join.keyLength;
        keys.i_key[join.keyIndex].i_keydat = join.key;
        int error = ieee80211_ioctl_setnwkeys(ic, &keys);
        if (error && error != ENETRESET) {
            explicit_bzero(&join, sizeof(join));
            return kIOReturnBadArgument;
        }
    }
    ic->ic_des_esslen = join.ssidLength;
    memcpy(ic->ic_des_essid, join.ssid, sizeof(ic->ic_des_essid));
    memcpy(ic->ic_des_bssid, join.bssid, 6);
    memcpy(joinBSSID, join.bssid, 6);
    ic->ic_flags |= IEEE80211_F_DESBSSID;
    ic->ic_wcl_peer_is_mlo = join.peerIsMlo;
    if (join.peerIsMlo)
        memcpy(ic->ic_wcl_peer_mld_addr, join.peerMldAddress, sizeof(ic->ic_wcl_peer_mld_addr));
    else
        bzero(ic->ic_wcl_peer_mld_addr, sizeof(ic->ic_wcl_peer_mld_addr));
    ic->ic_wcl_scan_restricted = true;
    memcpy(ic->ic_wcl_scan_channels, joinChannels, sizeof(joinChannels));
    memcpy(ic->ic_wcl_scan_channels6GHz, joinChannels6GHz, sizeof(joinChannels6GHz));
    if (sae && join.keyLength <= sizeof(ic->ic_sae_password)) {
        memcpy(ic->ic_sae_password, join.key, join.keyLength);
        ic->ic_sae_password_len = join.keyLength;
    }
    ic->ic_wcl_join_failure_logged = false;
    ic->ic_wcl_join_rx_drop = 0;
    ic->ic_wcl_join_requested = true;
    ic->ic_wcl_scan_requested = false;
    current_authtype_lower = join.lowerAuth;
    current_authtype_upper = join.upperAuth;
    explicit_bzero(&join, sizeof(join));
    wclBssValid = false;
    joinPending = true;
    assocNotified = firstBeaconNotified = portAuthorized = false;
    wclAssociatedBeacons = wclLqmReportedBeacons = 0;
    bzero(wclBeaconInfo, sizeof(wclBeaconInfo));
    disassocIsVoluntary = false;
    joinTimer->setTimeoutMS(30000);
    if (ic->ic_newstate(ic, IEEE80211_S_SCAN, -1)) {
        joinPending = false;
        joinTimer->cancelTimeout();
        ic->ic_wcl_join_requested = false;
        clearWCLPMKSA();
        ic->ic_wcl_enterprise = false;
        ic->ic_wcl_enterprise_mode = IEEE80211_WCL_ENTERPRISE_NONE;
        ic->ic_flags &= ~IEEE80211_F_MFPR;
        explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
        clearWCLSAE(ic);
        clearWCLDerivedCredential();
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

void AirportItlwmSkywalkInterface::resumeWCLJoin()
{
    if (!joinDeferred || isWCLStopping())
        return;
    AirportWCL::JoinRequest join = deferredJoin;
    explicit_bzero(&deferredJoin, sizeof(deferredJoin));
    joinDeferred = joinPending = false;
    joinTimer->cancelTimeout();
    IOReturn status = startWCLJoin(join);
    explicit_bzero(&join, sizeof(join));
    if (status != kIOReturnSuccess) {
        joinPending = true;
        finishWCLJoin(1, 0, status);
    }
}

void AirportItlwmSkywalkInterface::finishWCLJoin(uint16_t status, uint16_t reason, IOReturn driverStatus)
{
    if (!joinPending)
        return;
    AirportWCL::ConnectionEvent event = {};
    event.status = status;
    event.reason = reason;
    memcpy(event.peers[0].bssid, joinBSSID, 6);
    event.peers[0].driverStatus = driverStatus;
    joinPending = false;
    joinDeferred = false;
    explicit_bzero(&deferredJoin, sizeof(deferredJoin));
    joinTimer->cancelTimeout();
    instance->postMessage(this, AirportWCL::ConnectComplete, &event, sizeof(event), true);
    if (status) {
        purgeWCLUserEapol();
        portAuthorized = false;
        updateWCLLinkQuality(true);
        clearWCLDerivedCredential();
        ieee80211com *ic = fHalService->get80211Controller();
        ic->ic_wcl_join_requested = false;
        ic->ic_wcl_peer_is_mlo = false;
        bzero(ic->ic_wcl_peer_mld_addr, sizeof(ic->ic_wcl_peer_mld_addr));
        clearWCLPMKSA();
        ic->ic_wcl_enterprise = false;
        ic->ic_wcl_enterprise_mode = IEEE80211_WCL_ENTERPRISE_NONE;
        ic->ic_flags &= ~IEEE80211_F_MFPR;
        explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
        clearWCLSAE(ic);
    }
}

void AirportItlwmSkywalkInterface::wclJoinTimeout(OSObject *owner, IOTimerEventSource *)
{
    auto self = OSDynamicCast(AirportItlwmSkywalkInterface, owner);
    if (self && !self->isWCLStopping()) {
        self->finishWCLJoin(1, 1004, kIOReturnTimeout);
        self->leaveWCLNetwork();
    }
}

IOReturn AirportItlwmSkywalkInterface::leaveWCLNetwork()
{
    ieee80211com *ic = fHalService->get80211Controller();
#ifdef __PRIVATE_SPI__
    if (instance->bsdInterface) {
        instance->bsdInterface->stopOutputThread();
        instance->bsdInterface->flushOutputQueue();
    }
#endif
    ifq_flush(&ic->ic_if.if_snd);
    purgeWCLUserEapol();
    portAuthorized = false;
    updateWCLLinkQuality(true);
    joinPending = false;
    joinDeferred = false;
    explicit_bzero(&deferredJoin, sizeof(deferredJoin));
    joinTimer->cancelTimeout();
    ic->ic_wcl_join_requested = false;
    ic->ic_wcl_peer_is_mlo = false;
    bzero(ic->ic_wcl_peer_mld_addr, sizeof(ic->ic_wcl_peer_mld_addr));
    wclAssociatedBeacons = wclLqmReportedBeacons = 0;
    wclBssValid = false;
    disassocIsVoluntary = true;
    ic->ic_deauth_reason = IEEE80211_REASON_AUTH_LEAVE;
    if (ic->ic_state > IEEE80211_S_SCAN)
        ieee80211_new_state(ic, IEEE80211_S_SCAN, -1);
    ieee80211_disable_rsn(ic);
    ieee80211_disable_wep(ic);
    explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
    clearWCLSAE(ic);
    clearWCLPMKSA();
    ItlWowRekeyMaterial emptyRekey = {};
    IOReturn rekeyRet = fHalService->setWowRekeyMaterial(emptyRekey);
    if (rekeyRet != kIOReturnSuccess)
        XYLogE("%s: setWowRekeyMaterial(empty) failed=0x%x\n", __FUNCTION__, rekeyRet);
    fWowConfig.rekey = emptyRekey;
    ic->ic_wcl_enterprise = false;
    ic->ic_wcl_enterprise_mode = IEEE80211_WCL_ENTERPRISE_NONE;
    ic->ic_flags &= ~(IEEE80211_F_PSK | IEEE80211_F_DESBSSID |
        IEEE80211_F_MFPR);
    ic->ic_des_esslen = 0;
    bzero(ic->ic_des_essid, sizeof(ic->ic_des_essid));
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::abortWCLJoin()
{
    IOReturn ret = leaveWCLNetwork();
    instance->postMessage(this, AirportWCL::JoinAbortComplete, nullptr, 0, true);
    return ret;
}

void AirportItlwmSkywalkInterface::handleWCLLink(bool up)
{
    if (isWCLStopping())
        return;
    portAuthorized = up;
#if __IO80211_TARGET == __MAC_26_0
    if (up && (fHalService->get80211Controller()->ic_flags & IEEE80211_F_RSNON)) {
        AirportWCL::SupplicantEvent event = {};
        event.version = 1;
        // PostOffice clears WCL's handshake deadline and notifies IO80211RSNDone.
        instance->postMessage(this, AirportWCL::Supplicant,
            &event, sizeof(event), true);
    }
#endif
    if (!up && wclLinkIndicated) {
        AirportWCL::LinkStatusEvent event = {};
        memcpy(event.bssid, joinBSSID, sizeof(event.bssid));
        event.reason = 255;
        wclLinkIndicated = false;
        wclBssValid = false;
        instance->postMessage(this, AirportWCL::LinkStatus, &event, sizeof(event), true);
    }
    if (up && joinPending && firstBeaconNotified)
        finishWCLJoin(0, 0, kIOReturnSuccess);
    updateWCLLinkQuality(true);
}

void AirportItlwmSkywalkInterface::handleWCLEvent(int code, void *data)
{
    if (isWCLStopping())
        return;
    // Firmware initialization runs on systq, outside the native PostOffice gate.
    // Serialize only lifecycle notifications; never run synchronous WCL ioctls here.
    if ((code == IEEE80211_EVT_DRIVER_RESET_BEGIN || code == IEEE80211_EVT_DRIVER_READY ||
         code == IEEE80211_EVT_DRIVER_STOPPED) && !instance->getWorkQueue()->inGate()) {
        if (runWCLCommand(12, reinterpret_cast<void *>(uintptr_t(code))) != kIOReturnSuccess)
            XYLogE("%s: wclCommand runAction failed for evt=%d\n", __FUNCTION__, code);
        return;
    }
    ieee80211com *ic = fHalService->get80211Controller();
    switch (code) {
        case IEEE80211_EVT_COUNTRY_CODE_UPDATE:
            if (data)
                ItlCountryLocale::copyCountryCode(instance->geo_location_cc, static_cast<const char *>(data));
            deferWCLCountryUpdate();
            break;
        case IEEE80211_EVT_DRIVER_RESET_BEGIN: {
            purgeWCLUserEapol();
            portAuthorized = false;
            updateWCLLinkQuality(true);
            if (ic->ic_wcl_mac_reconfig) {
                // Consume at reset entry, not at READY: the READY that follows
                // this restart is the only completion signal, and skipping it
                // left WCL without a driver-available notification.
                AirportWCL::consumeMacReconfiguration(ic->ic_wcl_mac_reconfig, true);
                break;
            }
            uint32_t reset = 0; // Native resetInterfacesBegin.
            instance->postMessage(this, AirportWCL::ResetInterface, &reset, sizeof(reset), true);
            break;
        }
        case IEEE80211_EVT_DRIVER_READY:
        case IEEE80211_EVT_DRIVER_STOPPED: {
            bool ready = code == IEEE80211_EVT_DRIVER_READY;
            if (!ready) {
                purgeWCLUserEapol();
                const bool stillWanted = ic->ic_if.if_flags & IFF_UP;
                if (!scanPending)
                    clearWCLScanResults();
                else if (!scanDeferred || !stillWanted)
                    finishWCLScan(ic->ic_wcl_mac_reconfig ? kIOReturnAborted : kIOReturnOffline);
                if (!joinDeferred || !stillWanted)
                    finishWCLJoin(1, 0, kIOReturnOffline);
                portAuthorized = false;
                updateWCLLinkQuality(true);
                ic->ic_wcl_join_requested = false;
                clearWCLPMKSA();
                ic->ic_wcl_enterprise = false;
                ic->ic_wcl_enterprise_mode = IEEE80211_WCL_ENTERPRISE_NONE;
                ic->ic_flags &= ~IEEE80211_F_MFPR;
                explicit_bzero(ic->ic_psk, sizeof(ic->ic_psk));
                clearWCLSAE(ic);
            }
            // An address application is requested by WCL itself, not a new
            // adapter reset. Replaying firmware-load events here rotates the
            // scan MAC again and recursively restarts the card.
            if (!AirportWCL::consumeMacReconfiguration(ic->ic_wcl_mac_reconfig, ready)) {
                if (ready) {
                    uint32_t reset = 1; // Native resetInterfacesComplete, only after HAL success.
                    instance->postMessage(this, AirportWCL::ResetInterface, &reset, sizeof(reset), true);
                }
                AirportWCL::DriverAvailability event = {};
                event.version = 3;
                event.available = ready;
                event.reason = ready ? 0xe0821803 : 0xe0821804;
                instance->postMessage(this, AirportWCL::DriverAvailable, &event, sizeof(event), true);
                /*
                 * The same message over the interface path is what sets the
                 * controller's own availability record: message 55 there branches
                 * to IO80211ControllerMonitor::setDriverAvailable, which takes the
                 * integer at payload offset 8 and requires the exact 0xf8 length
                 * this struct already has. The WCL route above does not reach it, so
                 * without this second posting the record stays down - and airportd
                 * reads it when it asks the driver for the country code.
                 */
                instance->postMessage(this, AirportWCL::DriverAvailable, &event, sizeof(event), false);
            }
            instance->lidWakeAvailability(ready);
            if (ready) {
                deferWCLCountryUpdate();
                resumeWCLScan();
                resumeWCLJoin();
            }
            break;
        }
        case IEEE80211_EVT_BEACON: {
            auto beacon = static_cast<ieee80211_beacon_event *>(data);
            if (!beacon)
                break;
            // Retain the actual associated beacon, including its advancing TSF.
            // WCL polls BEACON_INFO to distinguish fresh reception from a stale BSS.
            if (assocNotified && (joinPending || portAuthorized) &&
                IEEE80211_ADDR_EQ(beacon->node->ni_bssid, joinBSSID) &&
                beacon->frame && beacon->frame_length >= 36 &&
                beacon->frame_length <= 0x800 &&
                (beacon->frame[0] & 0xfc) == IEEE80211_FC0_SUBTYPE_BEACON) {
                uint32_t length = uint32_t(beacon->frame_length);
                bzero(wclBeaconInfo, sizeof(wclBeaconInfo));
                memcpy(wclBeaconInfo, &length, sizeof(length));
                memcpy(wclBeaconInfo + 4, beacon->frame, length);
                ++wclAssociatedBeacons;
                const uint32_t delta = wclAssociatedBeacons - wclLqmReportedBeacons;
                bool report = delta >= 8;
#if __IO80211_TARGET == __MAC_26_0
                // Publish the first measured pair without waiting for a full LQM interval.
                apple80211_noise_data noise = {};
                if (portAuthorized && (report || !wclLqmReportedBeacons) &&
                    getNOISE(&noise) == kIOReturnSuccess)
                    report = true;
#endif
                // WCL has no legacy LQMData instance at createLQMData().
                // Send the snapshot consumed by WCL instead of legacy 227/229.
                if (portAuthorized && report) {
#if __IO80211_TARGET == __MAC_15_2
                    apple80211_rssi_data rssi = {};
                    wclLqmReportedBeacons = wclAssociatedBeacons;
                    if (getRSSI(&rssi) == kIOReturnSuccess) {
                        AirportWCL::SequoiaLqmUpdate update = {};
                        update.rssiValid = 1;
                        update.rssi = rssi.aggregate_rssi;
                        instance->postMessage(this, AirportWCL::LqmUpdate,
                            &update, sizeof(update), true);
                    }
#else
                    apple80211_rssi_data rssi = {};
#if __IO80211_TARGET == __MAC_26_0
                    getRSSI(&rssi);
#else
                    apple80211_noise_data noise = {};
#endif
                    AirportWCL::LqmBeaconUpdate update;
                    if (AirportWCL::makeBeaconUpdate(delta, update,
                            rssi.aggregate_rssi, noise.aggregate_noise)) {
                        wclLqmReportedBeacons = wclAssociatedBeacons;
                        instance->postMessage(this, AirportWCL::LqmUpdate,
                            &update, sizeof(update), true);
                    }
#endif
                    updateWCLLinkQuality();
                }
            }
            /*
             * Scan results belong to scans. Republishing the associated AP on
             * every one of its beacons - about ten a second - is not something
             * upstream does: it buries the result ring in duplicates and hands
             * WCL the same result over and over. Link quality has its own
             * messages below.
             */
            if (scanPending || joinPending || ic->ic_state == IEEE80211_S_SCAN)
                publishWCLBeacon(beacon->node, beacon->ies, beacon->length);
            if (joinPending && assocNotified && !firstBeaconNotified &&
                IEEE80211_ADDR_EQ(beacon->node->ni_bssid, joinBSSID)) {
                AirportWCL::FirstBeaconEvent event = {};
                memcpy(event.peer.bssid, joinBSSID, 6);
                if (!wclBssValid)
                    break;
                firstBeaconNotified = true;
                AirportWCL::LinkStatusEvent link = {};
                memcpy(link.bssid, joinBSSID, sizeof(link.bssid));
                link.up = 1;
                link.reason = 255;
                wclLinkIndicated = true;
                instance->postMessage(this, AirportWCL::LinkStatus, &link, sizeof(link), true);
                instance->postMessage(this, AirportWCL::FirstBeacon, &event, sizeof(event), true);
                if (portAuthorized) {
                    finishWCLJoin(0, 0, kIOReturnSuccess);
                    updateWCLLinkQuality(true);
                }
            }
            break;
        }
        case IEEE80211_EVT_SCAN_DONE:
            if (scanPending) {
                if (scanDeferred || ic->ic_wcl_scan_restart)
                    break;
                scanCompleted = true;
                scanSource->setTimeoutMS(0);
            }
            break;
        case IEEE80211_EVT_STA_ASSOC_DONE:
            if (joinPending && !assocNotified) {
                AirportWCL::AssociationEvent event = {};
                event.status = ic->ic_assoc_status;
                memcpy(event.bssid, joinBSSID, 6);
                event.mlo = ic->ic_wcl_peer_is_mlo;
                if (event.mlo)
                    memcpy(event.mloData, ic->ic_wcl_peer_mld_addr,
                        sizeof(ic->ic_wcl_peer_mld_addr));
                event.driverStatus = event.status ? kIOReturnError : kIOReturnSuccess;
                assocNotified = !event.status;
                if (assocNotified && ic->ic_wcl_enterprise) {
                    joinTimer->setTimeoutMS(60000);
                }
                instance->postMessage(this, AirportWCL::AssocComplete, &event, sizeof(event), true);
                if (event.status)
                    finishWCLJoin(event.status, 0, kIOReturnError);
            }
            break;
        case IEEE80211_EVT_STA_DEAUTH: {
            if (ic->ic_wcl_enterprise) {
                uint64_t ns;
                absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
                char state[160];
                snprintf(state, sizeof(state),
                    "us=%llu reason=%u port=%u scan=%u awdl=%u suspended=%u",
                    ns / NSEC_PER_USEC, unsigned(ic->ic_deauth_reason), unsigned(portAuthorized),
                    unsigned(scanPending), unsigned(ic->ic_awdl_listener_chan),
                    unsigned(ic->ic_awdl_sta_link_suspended));
                setProperty(joinPending ? "AirportItlwm-EnterpriseJoinDisconnect" :
                    "AirportItlwm-EnterpriseLinkDisconnect", state);
            }
            if (!scanPending)
                clearWCLScanResults();
            // A completed join keeps this flag set until the peer disconnects.
            // WCL must issue the next join rather than reusing the old target.
            ic->ic_wcl_join_requested = false;
            purgeWCLUserEapol();
            portAuthorized = false;
            updateWCLLinkQuality(true);
            AirportWCL::DeauthEvent event = {};
            event.reason = ic->ic_deauth_reason;
            if (ic->ic_bss)
                memcpy(event.bssid, ic->ic_bss->ni_bssid, 6);
            instance->postMessage(this, AirportWCL::Deauth, &event, sizeof(event), true);
            finishWCLJoin(1, event.reason, kIOReturnOffline);
            break;
        }
        default: break;
    }
}

IOReturn AirportItlwmSkywalkInterface::getWCL_VALID_CHANNEL_COUNT(unsigned long *count)
{
    if (!count)
        return kIOReturnBadArgument;
    *count = 0;
    ieee80211com *ic = fHalService->get80211Controller();
    for (unsigned i = 1; i < IEEE80211_CHAN_MAX; ++i)
        if (isset(ic->ic_chan_active, i))
            ++*count;
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setWCL_LINK_STATE_UPDATE(apple80211_wcl_update_link_state *data)
{
    if (!data)
        return kIOReturnBadArgument;
    if (isWCLStopping() || !_fCommandGate)
        return kIOReturnNotReady;
#if __IO80211_TARGET == __MAC_15_2
    const auto bytes = reinterpret_cast<const uint8_t *>(data);
    if (bytes[6]) {
        if (bytes[8])
            setCurrentApAddress(reinterpret_cast<ether_addr *>(data));
        if (bytes[7])
            setLinkState(kIO80211NetworkLinkUp, 0, false, 0);
    } else {
        uint32_t debounce = AirportWCL::read32(bytes + 12);
        setCurrentApAddress(nullptr);
        setLinkState(kIO80211NetworkLinkDown, 0, debounce != 0, debounce);
    }
    IOReturn status = kIOReturnSuccess;
#else
    IOReturn status = IO80211InfraInterface::setWCL_LINK_STATE_UPDATE(data);
#ifdef __PRIVATE_SPI__
    if (status == kIOReturnSuccess) {
        // Native byte 6 is association; byte 7/linkState waits for authorization.
        const auto bytes = reinterpret_cast<const uint8_t *>(data);
        const bool isAssociated = bytes[6] != 0;
        bool doStart = false;
        bool doStop = false;
        auto updateState = [&]() {
            if (isWCLStopping())
                return;
            if (!isAssociated) {
                setWCLNativeLinkReady(false);
                if (instance && instance->bsdInterface &&
                    !(instance->currentStatus & kIONetworkLinkActive))
                    doStop = true;
            } else if (instance && instance->bsdInterface) {
                doStart = true;
                auto ic = fHalService->get80211Controller();
                // Native association can be reported before net80211 enters RUN.
                if (ic && ic->ic_bss && ic->ic_wcl_enterprise &&
                    ic->ic_state >= IEEE80211_S_ASSOC &&
                    IEEE80211_ADDR_EQ(ic->ic_bss->ni_bssid, joinBSSID) &&
                    (!bytes[8] || IEEE80211_ADDR_EQ(bytes, joinBSSID))) {
                    setWCLNativeLinkReady(true);
                    if (wclEapolSource)
                        wclEapolSource->setTimeoutMS(0);
                }
            }
        };
        IOWorkLoop *loop = _fCommandGate ? _fCommandGate->getWorkLoop() : nullptr;
        if (_fCommandGate && (!loop || !loop->inGate())) {
            _fCommandGate->runAction(
                [](OSObject *, void *fn, void *, void *, void *) -> IOReturn {
                    (*static_cast<decltype(updateState) *>(fn))();
                    return kIOReturnSuccess;
                }, &updateState);
        } else {
            updateState();
        }
        if (instance && instance->bsdInterface) {
            if (doStart) {
                instance->bsdInterface->startOutputThread();
            } else if (doStop) {
                instance->bsdInterface->stopOutputThread();
                instance->bsdInterface->flushOutputQueue();
            }
        }
    }
#endif
#endif
    if (status == kIOReturnSuccess)
        updateWCLLinkQuality(true);
    return status;
}

IOReturn AirportItlwmSkywalkInterface::getWCL_BSS_INFO(apple80211_beacon_msg *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return runWCLCommand(5, data);
}

IOReturn AirportItlwmSkywalkInterface::getWCL_EXTENDED_BSS_INFO(apple80211_extended_bss_info *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return runWCLCommand(6, data);
}

IOReturn AirportItlwmSkywalkInterface::copyWCLExtendedBss(void *data)
{
    ieee80211com *ic = fHalService->get80211Controller();
    if (!data || !ic->ic_bss ||
        (ic->ic_state != IEEE80211_S_ASSOC && ic->ic_state != IEEE80211_S_RUN))
        return kIOReturnNotReady;
    static_assert(sizeof(apple80211_rate_set_data) == 0xbc, "Extended BSS rates size");
    static_assert(sizeof(apple80211_mcs_index_set_data) == 0x10, "Extended BSS MCS size");
    auto bytes = static_cast<uint8_t *>(data);
#if __IO80211_TARGET == __MAC_15_2
    bzero(bytes, 0x1e0);
#else
    bzero(bytes, 0x214);
#endif
    auto rates = reinterpret_cast<apple80211_rate_set_data *>(bytes);
    rates->version = APPLE80211_VERSION;
    rates->num_rates = min(size_t(ic->ic_bss->ni_rates.rs_nrates), ARRAY_SIZE(rates->rates));
    for (unsigned i = 0; i < rates->num_rates; ++i) {
        rates->rates[i].version = APPLE80211_VERSION;
        rates->rates[i].rate = ic->ic_bss->ni_rates.rs_rates[i];
    }
    auto mcs = reinterpret_cast<apple80211_mcs_index_set_data *>(bytes + 0xbc);
    mcs->version = APPLE80211_VERSION;
    auto node = ieee80211_mld_active_node(ic);
    memcpy(mcs->mcs_set_map, node->ni_rxmcs, min(sizeof(node->ni_rxmcs), sizeof(mcs->mcs_set_map)));
    apple80211_vht_mcs_index_set_data vht = {};
    vht.version = APPLE80211_VERSION;
    vht.mcs_map = 0xffff;
    if (ic->ic_bss->ni_flags & IEEE80211_NODE_VHT)
        vht.mcs_map = ic->ic_bss->ni_vht_mcsinfo.tx_mcs_map;
    memcpy(bytes + 0xcc, &vht, sizeof(vht));
    // Native updateMCSSet uses version + a 16-bit HE MCS/NSS map (8 bytes).
    uint32_t heVersion = APPLE80211_VERSION;
    uint16_t heMap = 0xffff;
    if (ic->ic_bss->ni_flags & IEEE80211_NODE_HE) {
        bool wide = ic->ic_bss->ni_chw == IEEE80211_CHAN_WIDTH_160;
        heMap = htole16(ieee80211_he_mcs_intersection(
            le16toh(wide ? ic->ic_he_mcs_nss_supp.rx_mcs_160 : ic->ic_he_mcs_nss_supp.rx_mcs_80),
            le16toh(wide ? ic->ic_bss->ni_he_mcs_nss_supp.tx_mcs_160 : ic->ic_bss->ni_he_mcs_nss_supp.tx_mcs_80)));
    }
    memcpy(bytes + 0xd4, &heVersion, sizeof(heVersion));
    memcpy(bytes + 0xd8, &heMap, sizeof(heMap));
    if (ic->ic_flags & IEEE80211_F_RSNON)
#if __IO80211_TARGET == __MAC_15_2
        ieee80211_add_rsn(bytes + 0xdd, ic, ic->ic_bss);
#else
        ieee80211_add_rsn(bytes + 0x113, ic, ic->ic_bss);
#endif
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setWCL_UPDATE_FAST_LANE(apple80211_fastlane *data)
{
    if (!data)
        return kIOReturnBadArgument;
    /*
     * Cisco/Apple Fast Lane: macOS asks the driver to enable it right after
     * the association completes when the AP advertises it (e.g. Aironet 3800).
     * This adapter has no Fast Lane QoS marking, but returning an error here
     * makes WCL treat it as "Update Bss fail" and tear the link down ~0.4 s
     * after LINK_STATE_IS_UP. Accept the request and ignore it.
     */
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::getWCL_LOW_LATENCY_INFO(apple80211_low_latency_info *data)
{
    if (!data)
        return kIOReturnBadArgument;
    // No low-latency or P2P session is implemented by this adapter.
    bzero(data, 4);
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::getWCL_CHANNELS_INFO(apple80211ChannelInfo *data)
{
    if (!data)
        return kIOReturnBadArgument;
    auto info = reinterpret_cast<AirportWCL::ChannelInfo *>(data);
    bzero(info, sizeof(*info));
    ieee80211com *ic = fHalService->get80211Controller();
    for (unsigned i = 1; i <= IEEE80211_CHAN_MAX && info->count < 400; ++i) {
        if (!isset(ic->ic_chan_active, i))
            continue;
        const ieee80211_channel *channel = &ic->ic_channels[i];
        unsigned number = ieee80211_chan2number(ic, channel);
        uint16_t spec = AirportWCL::channelSpec20(number, wclChannelBand(channel));
        if (!spec)
            continue;
        auto &entry = info->channels[info->count++];
        entry.channel = number;
        entry.channelSpec = spec;
        if (IEEE80211_IS_CHAN_6GHZ(channel))
            info->supports6GHz = 1;
        if (channel->ic_flags & IEEE80211_CHAN_DFS)
            entry.flags |= 2;
        if (channel->ic_flags & IEEE80211_CHAN_PASSIVE)
            entry.flags |= 4;
    }
    apple80211_country_code_data country = {};
    if (instance->getCOUNTRY_CODE(static_cast<OSObject *>(this), &country) == kIOReturnSuccess)
        memcpy(info->country, country.cc, 3);
    return info->count ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn AirportItlwmSkywalkInterface::getCHANNELS_INFO(apple80211_channels_info *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return runWCLCommand(13, data);
}

IOReturn AirportItlwmSkywalkInterface::copyWCLChannels(void *data)
{
    auto info = static_cast<AirportWCL::NativeChannelInfo *>(data);
    bzero(info, sizeof(*info));
    info->version = APPLE80211_VERSION;
    ieee80211com *ic = fHalService->get80211Controller();
    apple80211_country_code_data country = {};
    const bool haveCountry =
        instance->getCOUNTRY_CODE(static_cast<OSObject *>(this), &country) == kIOReturnSuccess;
    /*
     * This is the list IO80211AWDLPeerManager::configureValidAWDLChannels() asks for, and the
     * one isValidChannel(apple80211_channels_info*, ...) scans to decide whether AWDL may use
     * a social channel. It is reached only through APPLE80211_IOC_CHANNELS_INFO, which the
     * family issues from the AWDL peer manager and no user client asks en1 for; the STA scan
     * list is APPLE80211_IOC_SUPPORTED_CHANNELS and is built in getSUPPORTED_CHANNELS(), which
     * this filter deliberately does not touch.
     *
     * Leaving a channel out here makes macOS treat it as unavailable to AWDL and fall back to
     * the next social channel. The gate only refuses 149 where the regulatory domain prohibits
     * U-NII-3 (upstream's IL/JP/TR and ETSI tables); see ItlAWDLRegdom.hpp for why CN, which is
     * in neither table, must stay out of it.
     */
    const bool filterForAwdl = haveCountry && !itlAWDL149AllowedFlag();
    unsigned filtered = 0;
    for (unsigned i = 1; i <= IEEE80211_CHAN_MAX; ++i) {
        const ieee80211_channel *channel = &ic->ic_channels[i];
        if (!isset(ic->ic_chan_active, i) || !channel->ic_freq)
            continue;
        const unsigned number = ieee80211_chan2number(ic, channel);
        if (filterForAwdl && !ItlAWDLRegdom::awdlChannelAllowed((const char *)country.cc, number)) {
            filtered++;
            continue;
        }
        AirportWCL::appendChannel(*info, number, wclChannelBand(channel),
            channel->ic_reg_flags & IEEE80211_CHAN_INDOOR_ONLY,
            channel->ic_flags & IEEE80211_CHAN_DFS,
            channel->ic_flags & IEEE80211_CHAN_PASSIVE,
            !(channel->ic_reg_flags & IEEE80211_CHAN_NO_40MHZ) &&
                (IEEE80211_IS_CHAN_HT40(channel) || IEEE80211_IS_CHAN_VHT40(channel)),
            !(channel->ic_reg_flags & IEEE80211_CHAN_NO_80MHZ) &&
                (IEEE80211_IS_CHAN_VHT80(channel) || IEEE80211_IS_CHAN_6GHZ(channel)));
    }
    if (haveCountry)
        memcpy(info->country, country.cc, sizeof(country.cc));
    if (filtered) {
        // Once per country, so a caller that polls the list does not fill the log.
        static char loggedCountry[3] = { 0, 0, 0 };
        if (memcmp(loggedCountry, country.cc, sizeof(loggedCountry))) {
            memcpy(loggedCountry, country.cc, sizeof(loggedCountry));
            IOLog("AirportItlwm: AWDL channel list for %c%c dropped %u channel(s) the AWDL "
                  "regulatory gate refuses; %u channel(s) published\n",
                  country.cc[0], country.cc[1], filtered, info->count);
        }
    }
    return info->count ? kIOReturnSuccess : kIOReturnNotReady;
}

IOReturn AirportItlwmSkywalkInterface::getWCL_TRAFFIC_COUNTERS(apple80211_wcl_traffic_counters *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return runWCLCommand(14, data);
}

IOReturn AirportItlwmSkywalkInterface::copyWCLTrafficCounters(void *data)
{
    ieee80211com *ic = fHalService->get80211Controller();
    uint64_t timestamp;
    absolutetime_to_nanoseconds(mach_absolute_time(), &timestamp);
    const auto counters = AirportWCL::makeTrafficCounters(
        ic->ic_wcl_tx_packets, ic->ic_wcl_rx_packets, timestamp);
    memcpy(data, &counters, sizeof(counters));
    return kIOReturnSuccess;
}

IOReturn AirportItlwmSkywalkInterface::setWCL_SET_SCAN_HOME_AWAY_TIME(scanHomeAndAwayTime *data)
{
    if (!data)
        return kIOReturnBadArgument;
    return runWCLCommand(15, data);
}
#endif

#ifdef AIRPORT_WCL
IOReturn AirportItlwmSkywalkInterface::getBEACON_INFO(apple80211_beacon_info_t *data)
{
    if (!data)
        return kIOReturnNotReady;
    return runWCLCommand(7, data);
}
#endif
