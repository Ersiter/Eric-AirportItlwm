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

#include "ItlIwm.hpp"

#define super ItlHalService
OSDefineMetaClassAndStructors(ItlIwm, ItlHalService)

bool ItlIwm::init()
{
    if (!ItlHalService::init())
        return false;
    /* iwm_softc is held by value; zero it once before any start() path. */
    bzero(&com, sizeof(com));
    com.sc_dev.hal = this;
    com.sc_msix = 0;
    return true;
}

void ItlIwm::
detach(IOPCIDevice *device)
{
#ifdef ITL_WFD_IWM
    if (displayRadio) wfdDetach();
#endif
#ifdef AIRPORT_VTD
    getMainCommandGate()->runAction(
        [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
            auto that = static_cast<ItlIwm *>(arg0);
            auto pci = static_cast<IOPCIDevice *>(arg1);
            that->dmaDetaching = true;
            that->dmaEpoch++;
            that->com.sc_ic.ic_ac.ac_if.if_flags &= ~(IFF_UP | IFF_RUNNING);
            that->com.sc_ic.ic_state = IEEE80211_S_INIT;
            timeout_del(&that->com.sc_ic.ic_bgscan_timeout);
            that->com.sc_flags |= IWM_FLAG_SHUTDOWN;
            that->com.sc_generation++;
            pci->setBusMasterEnable(false);
            auto intr = that->com.ih;
            if (intr && intr->intr)
                intr->intr->disable();
            for (unsigned int i = 0; i < nitems(that->com.txq); i++)
                that->iwm_reset_tx_ring(&that->com, &that->com.txq[i]);
            return kIOReturnSuccess;
        }, this, device);
#endif
    struct _ifnet *ifp = &com.sc_ic.ic_ac.ac_if;
    struct iwm_softc *sc = &com;
#ifdef AIRPORT_VTD
    releaseAll();
    if (sc->sc_taskq_inited) {
        sc->sc_taskq_inited = false;
        taskq_destroy(systq);
        taskq_destroy(com.sc_nswq);
        com.sc_nswq = NULL;
    }
#endif
    
    for (int txq_i = 0; txq_i < nitems(sc->txq); txq_i++)
        iwm_free_tx_ring(sc, &sc->txq[txq_i]);
    iwm_rs_free(sc);
    iwm_free_rx_ring(sc, &sc->rxq);
    iwm_dma_contig_free(&sc->ict_dma);
    iwm_dma_contig_free(&sc->kw_dma);
    iwm_dma_contig_free(&sc->sched_dma);
    iwm_dma_contig_free(&sc->fw_dma);
#ifdef AIRPORT_VTD
    iwm_free_fw_paging(sc);
    iwm_fw_info_free(&sc->sc_fw);
    sc->sc_nvm_ready = false;
#endif
    if (sc->sc_ifattach_done) {
        sc->sc_ifattach_done = false;
        ieee80211_ifdetach(ifp);
    }
#ifndef AIRPORT_VTD
    if (sc->sc_taskq_inited) {
        sc->sc_taskq_inited = false;
        taskq_destroy(systq);
        taskq_destroy(com.sc_nswq);
        com.sc_nswq = NULL;
    }
#endif
#ifdef ITL_WFD_IWM
    if (displayNode) {
        explicit_bzero(displayNode, sizeof(*displayNode));
        ::free(displayNode);
        displayNode = nullptr;
    }
#endif
    releaseAll();
}

bool ItlIwm::
attach(IOPCIDevice *device)
{
    pci.pa_tag = device;
    pci.workloop = getMainWorkLoop();
#ifdef AIRPORT_VTD
    if (!prepareDma(device, 36)) {
        iwm_record_attach_failure("dma", 0);
        return false;
    }
    pci.pa_dmat = dmaArena;
#endif
    if (!iwm_attach(&com, &pci)) {
        if (com.sc_ifattach_done) {
            detach(device);
        } else {
            XYLogE("iwm attach unwind (ifattach=0)\n");
            if (com.sc_taskq_inited) {
                com.sc_taskq_inited = false;
                taskq_destroy(systq);
                taskq_destroy(com.sc_nswq);
                com.sc_nswq = NULL;
            }
            releaseAll();
        }
        return false;
    }
#ifdef ITL_WFD_IWM
    if (com.sc_ic.ic_wfd_source && (com.sc_capaflags & IWM_UCODE_TLV_FLAGS_P2P) &&
        isset(com.sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT))
        wfdAttach(device);
#endif
    return true;
}

void ItlIwm::
iwm_record_attach_failure(const char *stage, int error)
{
    IOService *provider = getController()->getProvider();
    if (!provider || provider->getProperty("AirportItlwm-IWMAttachFailure"))
        return;
    char detail[96];
    snprintf(detail, sizeof(detail), "%s error=%d (0x%x)", stage, error, (unsigned)error);
    provider->setProperty("AirportItlwm-IWMAttachFailure", detail);
}

void ItlIwm::
free()
{
    XYLog("%s\n", __FUNCTION__);
    super::free();
}

void ItlIwm::
releaseAll()
{
    XYLog("%s\n", __FUNCTION__);
    pci_intr_handle *intrHandler = com.ih;
    if (com.sc_ftm_timer) {
        com.sc_ftm.poisoned = true;
        com.sc_ftm.finish(ItlFtm::End::Restart);
        timeout_del(&com.sc_ftm_timer);
        timeout_free(&com.sc_ftm_timer);
    }
    if (com.sc_calib_to) {
        timeout_del(&com.sc_calib_to);
        timeout_free(&com.sc_calib_to);
    }
    if (com.sc_led_blink_to) {
        timeout_del(&com.sc_led_blink_to);
        timeout_free(&com.sc_led_blink_to);
    }
    if (com.sc_restart_to) {
        timeout_del(&com.sc_restart_to);
        timeout_free(&com.sc_restart_to);
    }
    if (intrHandler) {
        if (intrHandler->intr && intrHandler->workloop) {
//            intrHandler->intr->disable();
            intrHandler->workloop->removeEventSource(intrHandler->intr);
            intrHandler->intr->release();
        }
        intrHandler->intr = NULL;
        intrHandler->workloop = NULL;
        intrHandler->arg = NULL;
        intrHandler->dev = NULL;
        intrHandler->func = NULL;
        intrHandler->release();
        com.ih = NULL;
    }
    pci.pa_tag = NULL;
    pci.workloop = NULL;
}

IOReturn ItlIwm::
enable(IONetworkInterface *netif)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    struct _ifnet *ifp = &com.sc_ic.ic_ac.ac_if;
    com.sc_enable_calls++;
    if (com.sc_pcitag) {
        com.sc_pcitag->setProperty("AirportItlwm-EnableCalls", com.sc_enable_calls, 32);
        com.sc_pcitag->setProperty("AirportItlwm-LastIfUpClear",
            com.sc_last_ifup_clear ? com.sc_last_ifup_clear : "none");
    }
    if (ifp->if_flags & IFF_UP)
        return kIOReturnSuccess;
    ifp->if_flags |= IFF_UP;
    if (ifp->if_flags & IFF_RUNNING)
        return kIOReturnSuccess;

    int err = iwm_activate(&com, DVACT_RESUME);
    if (!err)
        err = iwm_activate(&com, DVACT_WAKEUP);
    if (err) {
        ifp->if_flags &= ~IFF_UP;
        com.sc_last_ifup_clear = "ItlIwm::enable:prepare-failed";
        IWM_DIAG(&com, "enable-failed", err, 0);
        iwm_publish_diagnostics(&com);
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

IOReturn ItlIwm::
disable(IONetworkInterface *netif)
{
    struct _ifnet *ifp = &com.sc_ic.ic_ac.ac_if;
    com.sc_disable_calls++;
    com.sc_last_ifup_clear = "ItlIwm::disable";
    if (com.sc_pcitag) {
        com.sc_pcitag->setProperty("AirportItlwm-DisableCalls", com.sc_disable_calls, 32);
        com.sc_pcitag->setProperty("AirportItlwm-LastIfUpClear", com.sc_last_ifup_clear);
    }
    if (!(ifp->if_flags & IFF_UP)) {
        XYLog("%s already in diactivating state\n", __FUNCTION__);
        return kIOReturnSuccess;
    }
    ifp->if_flags &= ~IFF_UP;
    iwm_activate(&com, DVACT_QUIESCE);
    return kIOReturnSuccess;
}

IOReturn ItlIwm::
applyMacAddress()
{
    IOWorkLoop *loop = getMainWorkLoop();
    IOCommandGate *gate = getMainCommandGate();
    if (!loop || !gate)
        return kIOReturnUnsupported;
    if (!loop->inGate())
        return gate->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                return static_cast<ItlIwm *>(arg0)->applyMacAddress();
            }, this);

    struct iwm_softc *sc = &com;
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    /*
     * Sync ic_myaddr here: iwm_mac_ctxt_cmd_common() programs node_addr
     * from it on the next MAC context, and iwm_resume() copies ac_enaddr.
     * A live context must not be rewritten underneath the firmware, so the
     * restart decision stays with V2.
     */
    if (!(ifp->if_flags & IFF_RUNNING) || ic->ic_state > IEEE80211_S_SCAN ||
        (sc->sc_flags & (IWM_FLAG_MAC_ACTIVE | IWM_FLAG_STA_ACTIVE |
            IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN | IWM_FLAG_HW_ERR |
            IWM_FLAG_SHUTDOWN | IWM_FLAG_RFKILL)))
        return kIOReturnUnsupported;

    IEEE80211_ADDR_COPY(ic->ic_myaddr, ((struct arpcom *)ifp)->ac_enaddr);
    return kIOReturnSuccess;
}

struct ieee80211com *ItlIwm::
get80211Controller()
{
    return &com.sc_ic;
}

ItlDriverInfo *ItlIwm::
getDriverInfo()
{
    return this;
}

ItlDriverController *ItlIwm::
getDriverController()
{
    return this;
}

void ItlIwm::
clearScanningFlags()
{
    iwm_del_task(&com, com.sc_nswq, &com.sc_scan_abort_task);
    com.sc_flags &= ~(IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN);
}

IOReturn ItlIwm::
setMulticastList(IOEthernetAddress *addr, int count)
{
    struct ieee80211com *ic = &com.sc_ic;
    struct iwm_mcast_filter_cmd *cmd;
    int len;
    uint8_t addr_count;
    int err;
    
    if (ic->ic_state != IEEE80211_S_RUN || ic->ic_bss == NULL)
        return kIOReturnError;
    addr_count = count;
    if (count > IWM_MAX_MCAST_FILTERING_ADDRESSES)
        addr_count = 0;
    if (addr == NULL)
        addr_count = 0;
    len = roundup(sizeof(struct iwm_mcast_filter_cmd) + addr_count * ETHER_ADDR_LEN, 4);
    XYLog("%s multicast count=%d bssid=%s\n", __FUNCTION__, count, ether_sprintf(ic->ic_bss->ni_bssid));
    cmd = (struct iwm_mcast_filter_cmd *)malloc(len, 0, 0);
    if (!cmd)
        return kIOReturnError;
    cmd->pass_all = addr_count == 0;
    cmd->count = addr_count;
    cmd->port_id = 0;
    IEEE80211_ADDR_COPY(cmd->bssid, ic->ic_bss->ni_bssid);
    if (addr_count > 0)
        memcpy(cmd->addr_list,
               addr->bytes, ETHER_ADDR_LEN * cmd->count);
    err = iwm_send_cmd_pdu(&com, IWM_MCAST_FILTER_CMD, IWM_CMD_ASYNC, len,
                     cmd);
    ::free(cmd);
    return err ? kIOReturnError : kIOReturnSuccess;
}

const char *ItlIwm::
getFirmwareVersion()
{
    return com.sc_fwver;
}

const char *ItlIwm::
getFirmwareName()
{
    return com.sc_fwname;
}

UInt32 ItlIwm::
supportedFeatures()
{
    return kIONetworkFeatureMultiPages;
}

const char *ItlIwm::
getFirmwareCountryCode()
{
    return com.sc_fw_mcc;
}

uint32_t ItlIwm::
getTxQueueSize()
{
    return IWM_TX_RING_COUNT;
}

int16_t ItlIwm::
getBSSNoise(const struct ieee80211_channel *channel)
{
    auto &ic = com.sc_ic;
    if (ic.ic_state != IEEE80211_S_RUN || !ic.ic_bss ||
        (channel && channel != ic.ic_bss->ni_chan))
        return 0;
    const int noise = com.sc_noise;
    return noise < 0 && noise > -127 ? noise : 0;
}

bool ItlIwm::
is5GBandSupport()
{
    return com.sc_nvm.sku_cap_band_52GHz_enable;
}

int ItlIwm::
getTxNSS()
{
    return iwm_mimo_enabled(&com) &&
    (com.sc_ic.ic_bss != NULL && com.sc_ic.ic_bss->ni_rx_nss > 1) ?
    2 : 1;
}
