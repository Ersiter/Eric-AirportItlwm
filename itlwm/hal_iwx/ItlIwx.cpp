// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"
#include <HAL/ItlChannelPolicy.hpp>
#include <HAL/ItlLari.hpp>
#include "ItlIwxRss.inc"
#include <IOKit/network/IONetworkMedium.h>

static bool iwx_resolved_mcc(const char *mcc);

int iwx_debug = 1;

#define super ItlHalService
OSDefineMetaClassAndStructors(ItlIwx, ItlHalService)


#ifdef AIRPORT_WCL
void
iwx_record_diagnostic(struct iwx_softc *sc, const char *event,
    const char *function, int line, int error, uint32_t command,
    int old_state, int next_state,
    const struct iwx_rx_packet *response, uint32_t raw_status)
{
    uint32_t sequence = __sync_add_and_fetch(&sc->sc_diagnostic_sequence, 1);
    struct iwx_diagnostic *record = &sc->sc_diagnostics[(sequence - 1) % 32];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    clock_get_uptime(&record->uptime);
    record->event = event;
    record->function = function;
    record->line = line;
    record->error = error;
    record->command = command;
    record->generation = sc->sc_generation;
    record->flags = sc->sc_flags;
    record->state = old_state >= 0 ? old_state : sc->sc_ic.ic_state;
    record->next_state = next_state >= 0 ? next_state : sc->ns_nstate;
    record->if_flags = sc->sc_ic.ic_if.if_flags;
    record->mac_reconfig = sc->sc_ic.ic_wcl_mac_reconfig;
    record->response_length = response ? iwx_rx_packet_payload_len(response) : 0;
    record->response_flags = response ? response->hdr.group_id : 0;
    record->raw_status = raw_status;
    record->tx_protected = -1;
    record->response_word0 = record->response_word1 = 0;
    if (record->response_length >= sizeof(uint32_t))
        memcpy(&record->response_word0, response->data, sizeof(uint32_t));
    if (record->response_length >= 2 * sizeof(uint32_t))
        memcpy(&record->response_word1, response->data + sizeof(uint32_t), sizeof(uint32_t));
    __atomic_store_n(&record->sequence, sequence, __ATOMIC_RELEASE);
}

void
iwx_publish_diagnostics(struct iwx_softc *sc)
{
    // IRQ producers only write fixed storage; publish properties on the workloop.
    for (unsigned int i = 0; i < 32; i++) {
        const struct iwx_diagnostic *slot = &sc->sc_diagnostics[i];
        uint32_t sequence = __atomic_load_n(&slot->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        struct iwx_diagnostic record = *slot;
        __sync_synchronize();
        if (sequence != __atomic_load_n(&slot->sequence, __ATOMIC_ACQUIRE))
            continue;
        char key[48], value[384];
        uint64_t nanos;
        absolutetime_to_nanoseconds(record.uptime, &nanos);
        snprintf(key, sizeof(key), "AirportItlwm-Diagnostic%02u", i);
        snprintf(value, sizeof(value),
            "seq=%u uptime_us=%llu event=%s source=%s:%d error=%d raw_status=0x%x cmd=0x%08x gen=%d flags=0x%x state=%d next=%d ifflags=0x%x mac_reconfig=%d response_flags=0x%x rxlen=%u txprotected=%d word0=0x%08x word1=0x%08x",
            sequence, nanos / 1000, record.event, record.function, record.line,
            record.error, record.raw_status, record.command, record.generation, record.flags,
            record.state, record.next_state, record.if_flags, record.mac_reconfig,
            record.response_flags, record.response_length,
            record.tx_protected,
            le32toh(record.response_word0), le32toh(record.response_word1));
        sc->sc_pcitag->setProperty(key, value);
        if (sc->sc_ftm.active && record.generation == sc->sc_generation &&
            !strcmp(record.event, "recovery-request"))
            sc->sc_pcitag->setProperty("AirportItlwm-FtmRecovery", value);
    }
    sc->sc_pcitag->setProperty("AirportItlwm-DiagnosticSequence",
        __atomic_load_n(&sc->sc_diagnostic_sequence, __ATOMIC_ACQUIRE), 32);
}

void
iwx_publish_rx_diagnostics(struct iwx_softc *sc)
{
    sc->sc_pcitag->setProperty("AirportItlwm-RxRingCount", sc->rxq.count, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RxBufferBytes",
        (uint64_t)sc->rxq.count * sc->rxq.rb_size, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxBufferSize", sc->rxq.rb_size, 32);
    uint64_t completed[IWX_MAX_RX_QUEUES];
    uint64_t batches[IWX_MAX_RX_QUEUES];
    uint64_t direct = 0, copied = 0, hits = 0, misses = 0;
    for (unsigned q = 0; q < sc->sc_rx_queues; ++q) {
        const auto &ring = iwx_rxq(sc, q);
        completed[q] = ring.completed;
        batches[q] = ring.batches;
        direct += __atomic_load_n(&ring.direct_packets, __ATOMIC_RELAXED);
        copied += __atomic_load_n(&ring.join_copy_bytes, __ATOMIC_RELAXED);
        hits += __atomic_load_n(&ring.refill_hits, __ATOMIC_RELAXED);
        misses += __atomic_load_n(&ring.refill_misses, __ATOMIC_RELAXED);
    }
    sc->sc_pcitag->setProperty("AirportItlwm-RxDirectPackets", direct, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxJoinCopyBytes", copied, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxRefillHits", hits, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxRefillMisses", misses, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxRefillFailures",
        __atomic_load_n(&sc->rxq.refill_failures, __ATOMIC_RELAXED), 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxWorkerBatches", batches,
        (unsigned)(sc->sc_rx_queues * sizeof(*batches)));
    sc->sc_pcitag->setProperty("AirportItlwm-RxQueueCompletions", completed,
        (unsigned)(sc->sc_rx_queues * sizeof(*completed)));
    sc->sc_pcitag->setProperty("AirportItlwm-RxCompleted", sc->sc_rx_completed, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxRefilled", sc->sc_rx_refilled, 64);
    sc->sc_pcitag->setProperty("AirportItlwm-RxLastCompletion",
        sc->sc_rx_last_completion, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RxLastRbid", sc->sc_rx_last_rbid, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RxWrite", sc->rxq.write, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RxBadRbid", sc->sc_rx_bad_rbid, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RxFragments", sc->sc_rx_frag_count, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RxFirstFragmentRbid",
        sc->sc_rx_frag_first_rbid, 32);
}
#endif

void
iwx_schedule_recovery(struct iwx_softc *sc, const char *function, int line)
{
#ifdef AIRPORT_WCL
    iwx_record_diagnostic(sc, "recovery-request", function, line, 0, 0);
#endif
    task_add(systq, &sc->init_task);
}


bool ItlIwx::init()
{
    if (!ItlHalService::init())
        return false;
    /*
     * iwx_softc is held by value. Zero it once at object init, before any
     * start() path can read it (including failures before
     * initWithController()) or store ic_event_handler / boot-arg flags.
     */
    bzero(&com, sizeof(com));
    com.sc_dev.hal = this;
    com.sc_msix = 0;
    return true;
}

bool ItlIwx::attach(IOPCIDevice *device)
{
    com.sc_aux_roc_fail_streak = 0;
    // Commit the kext was built from, so a collected pack names it (scripts/build.sh).
    device->setProperty("AirportItlwm-Commit", GIT_COMMIT);
#ifdef AIRPORT_WCL
    com.sc_diagnostic_sequence = 0;
    bzero(com.sc_diagnostics, sizeof(com.sc_diagnostics));
    bzero(com.sc_cmd_trace, sizeof(com.sc_cmd_trace));
    com.sc_cmd_last_done_us = 0;
    com.sc_cmd_last_latency_us = 0;
    com.sc_cmd_last_done = 0;
    com.sc_cmd_last_done_slot = -1;
    com.sc_cmd_last_done_queued = 0;
    com.sc_rx_completed = 0;
    com.sc_rx_refilled = 0;
    com.sc_rx_last_rbid = 0;
    com.sc_rx_last_completion = 0;
    com.sc_rx_frag_count = 0;
    com.sc_rx_frag_first_rbid = 0;
    com.sc_rx_bad_rbid = 0;
    device->setProperty("AirportItlwm-DiagnosticVersion", 2, 32);
#endif
    com.qfullmsk.reset();
    com.sc_awdl_low_latency = 0;
    com.sc_awdl_coex_mode = itlAWDLCoexMode();
    device->setProperty("AWDLCoexMode", com.sc_awdl_coex_mode, 32);
    com.sc_awdl_ibss_first = itlAWDLIbssFirst();
    device->setProperty("AWDLIBSSFirst", com.sc_awdl_ibss_first);
    com.sc_awdl_ch6_qid = -1;
    com.sc_awdl_aux_end_events = 0;
    com.sc_awdl_aux_end_queued = 0;
    com.sc_awdl_aux_end_maxqueued = 0;
    com.sc_listener_state = IWX_AWDL_LISTENER_DOWN;
    iwx_awdl_roc_reset(&com);
    com.sc_awdl_v14_scan_active = false;
    com.sc_mcc_last_valid = 0;
    com.sc_mcc_profile_synced = 0;
    com.sc_mcc_echo_valid = 0;
    com.sc_mcc_poll_us = 0;
    pci.pa_tag = device;
    pci.workloop = getMainWorkLoop();
    wowSupported = device->hasPCIPowerManagement(
        kPCIPMCPMESupportFromD3Hot) ||
        device->hasPCIPowerManagement(kPCIPMCPMESupportFromD3Cold);
    com.sc_cfg_params = iwx_pci_transport(device);
    if (!com.sc_cfg_params)
        return false;
#ifdef AIRPORT_VTD
    // Reserve the larger queue arena before reading the AX210/BE command table.
    const bool largeQueues = com.sc_cfg_params->device_family >= IWX_DEVICE_FAMILY_AX210;
    if (!prepareDma(device, 36, largeQueues ? 64 : 32, true))
        return false;
    pci.pa_dmat = dmaArena;
#endif
    if (!iwx_attach(&com, &pci)) {
        if (com.sc_ifattach_done) {
            /*
             * iwx_attach() failed after ieee80211_ifattach(): a full
             * teardown (rings/DMA/node tables plus 802.11 state) is needed.
             */
            detach(device);
        } else {
            /*
             * No 802.11 state exists yet; never run ifdetach() on a
             * partially initialized ic. iwx_attach() already freed the
             * rings/DMA through its fail labels.
             */
            XYLogE("attach unwind (ifattach=0)\n");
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
#ifdef ITL_WFD_IWX
    if (com.sc_ic.ic_wfd_source && (com.sc_capaflags & IWX_UCODE_TLV_FLAGS_P2P) &&
        (com.sc_use_mld_api ||
        com.sc_device_family == IWX_DEVICE_FAMILY_22000 || com.sc_device_family == IWX_DEVICE_FAMILY_AX210))
        wfdAttach(device);
#endif
    return true;
}

void ItlIwx::
detach(IOPCIDevice *device)
{
#ifdef ITL_WFD_IWX
    if (displayRadio) wfdDetach();
#endif
#ifdef AIRPORT_VTD
    getMainCommandGate()->runAction(
        [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
            auto that = static_cast<ItlIwx *>(arg0);
            auto pci = static_cast<IOPCIDevice *>(arg1);
            that->dmaDetaching = true;
            that->dmaEpoch++;
            that->com.sc_ic.ic_ac.ac_if.if_flags &= ~(IFF_UP | IFF_RUNNING);
            that->com.sc_ic.ic_state = IEEE80211_S_INIT;
            timeout_del(&that->com.sc_ic.ic_bgscan_timeout);
            that->com.sc_flags |= IWX_FLAG_SHUTDOWN;
            that->com.sc_generation++;
            that->getMainCommandGate()->commandWakeup(&that->com.sc_wow_events);
            for (auto &sync : that->com.sc_rx_sync)
                if (sync.cookie)
                    that->getMainCommandGate()->commandWakeup(&sync.done);
            iwx_drop_pending_tx(&that->com);
            pci->setBusMasterEnable(false);
            that->iwx_disable_irq_sources();
            that->iwx_stop_rx_workers();
            for (unsigned int i = 0; i < nitems(that->com.txq); i++)
                that->iwx_reset_tx_ring(&that->com, &that->com.txq[i]);
            return kIOReturnSuccess;
        }, this, device);
#endif
    struct _ifnet *ifp = &com.sc_ic.ic_ac.ac_if;
    struct iwx_softc *sc = &com;
    sc->sc_flags |= IWX_FLAG_SHUTDOWN;
    sc->sc_generation++;
#ifndef AIRPORT_VTD
    wakeupOn(&sc->sc_wow_events);
    for (auto &sync : sc->sc_rx_sync)
        if (sync.cookie)
            wakeupOn(&sync.done);
    iwx_drop_pending_tx(sc);
    device->setBusMasterEnable(false);
#endif
    releaseAll();
    sc->sc_mld_mac_associated = 0;
    task_del(systq, &sc->mcc_task);
    iwx_setkey_queue_reset(sc);
    sc->sc_ftm.poisoned = true;
    sc->sc_ftm.finish(ItlFtm::End::Restart);
    timeout_del(&sc->sc_ftm_timer);
    timeout_free(&sc->sc_ftm_timer);
    timeout_del(&sc->sc_legacy_timer);
    timeout_free(&sc->sc_legacy_timer);
    timeout_del(&sc->sc_timing_timer);
    timeout_free(&sc->sc_timing_timer);
    sc->sc_timing = {};
    timeout_del(&sc->sc_mld_tpt_timer);
    timeout_free(&sc->sc_mld_tpt_timer);
#ifdef AIRPORT_VTD
    if (sc->sc_taskq_inited) {
        sc->sc_taskq_inited = false;
        taskq_destroy(systq);
        taskq_destroy(com.sc_nswq);
        com.sc_nswq = NULL;
    }
#endif

    for (int txq_i = 0; txq_i < nitems(sc->txq); txq_i++)
        iwx_free_tx_ring(sc, &sc->txq[txq_i]);
    for (auto &ba : sc->sc_rxba_data)
        iwx_clear_reorder_buffer(sc, &ba);
    iwx_free_rx_rings(sc);
    iwx_dma_contig_free(&sc->ict_dma);
    iwx_dma_contig_free(&com.ctxt_info_dma);
#ifdef AIRPORT_VTD
    iwx_ctxt_info_free_fw_img(sc);
    iwx_free_gen3_fw_and_mld_state(sc);
    iwx_fw_info_free(&sc->sc_fw);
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
}

void ItlIwx::
releaseAll()
{
    iwx_release_irq_sources();
    pci.pa_tag = NULL;
    pci.workloop = NULL;
}

void ItlIwx::free()
{
    XYLog("%s\n", __FUNCTION__);
    super::free();
}

ItlDriverInfo *ItlIwx::
getDriverInfo()
{
    return this;
}

ItlDriverController *ItlIwx::
getDriverController()
{
    return this;
}

IOReturn ItlIwx::enable(IONetworkInterface *netif)
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
    struct _ifnet *ifp = &com.sc_ic.ic_ac.ac_if;
    if (ifp->if_flags & IFF_UP)
        return kIOReturnSuccess;
    ifp->if_flags |= IFF_UP;
    if (ifp->if_flags & IFF_RUNNING)
        return kIOReturnSuccess;

    int err = iwx_activate(&com, DVACT_RESUME);
    if (!err)
        err = iwx_activate(&com, DVACT_WAKEUP);
    if (err) {
        ifp->if_flags &= ~IFF_UP;
#ifdef AIRPORT_WCL
        iwx_record_diagnostic(&com, "enable-failed", __FUNCTION__, __LINE__, err, 0);
        iwx_publish_diagnostics(&com);
#endif
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

IOReturn ItlIwx::disable(IONetworkInterface *netif)
{
    XYLog("%s\n", __FUNCTION__);
    struct _ifnet *ifp = &com.sc_ic.ic_ac.ac_if;
    if (!(ifp->if_flags & IFF_UP)) {
        XYLog("%s already in diactivating state\n", __FUNCTION__);
        return kIOReturnSuccess;
    }
    com.sc_scan_zero_mgmt_streak = 0;
    com.sc_ever_heard_rx = 0;
    com.sc_flr_auto_disarmed = 0;
    ifp->if_flags &= ~IFF_UP;
    iwx_activate(&com, DVACT_QUIESCE);
    return kIOReturnSuccess;
}

void ItlIwx::
clearScanningFlags()
{
    iwx_del_task(&com, com.sc_nswq, &com.sc_scan_task);
    iwx_del_task(&com, com.sc_nswq, &com.sc_scan_abort_task);
    if (com.sc_scan_noise) {
        com.sc_scan_noise = false;
        com.sc_noise_next_us = 0;
        com.sc_ic.ic_flags &= ~IEEE80211_F_BGSCAN;
    }
    iwx_scan_state_reset(&com);
    com.sc_flags &= ~(IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN |
                      IWX_FLAG_SCAN_ABORTING);
    if (iwx_awdl_listener_active(&com))
        com.sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    if (iwx_awdl_roc_busy(&com))
        iwx_awdl_roc_reset(&com);
    com.sc_awdl_v14_scan_active = false;
    com.sc_aux_roc_sta = 0;
}

bool ItlIwx::
setCountryCode(const char *countryCode)
{
    if (!iwx_valid_mcc(countryCode))
        return false;

    int s = splnet();
    if (com.sc_mcc_fixed) {
        splx(s);
        return true;
    }
    memcpy(com.sc_mcc_request, countryCode, 2);
    com.sc_mcc_request[2] = '\0';
    com.sc_mcc_source = IWX_MCC_SOURCE_ME;
    com.sc_mcc_request_pending = 1;
    splx(s);
    iwx_add_task(&com, systq, &com.mcc_task);
    return true;
}

IOReturn ItlIwx::
setMulticastList(IOEthernetAddress *addr, int count)
{
    struct ieee80211com *ic = &com.sc_ic;
    struct iwx_mcast_filter_cmd *cmd;
    int len;
    uint8_t addr_count;
    int err;

    if (ic->ic_state != IEEE80211_S_RUN || ic->ic_bss == NULL)
        return kIOReturnError;
    addr_count = count;
    if (count > IWX_MAX_MCAST_FILTERING_ADDRESSES)
        addr_count = 0;
    if (addr == NULL)
        addr_count = 0;
    len = roundup(sizeof(struct iwx_mcast_filter_cmd) + addr_count * ETHER_ADDR_LEN, 4);
    XYLog("%s multicast count=%d bssid=%s\n", __FUNCTION__, count, ether_sprintf(ic->ic_bss->ni_bssid));
    cmd = (struct iwx_mcast_filter_cmd *)malloc(len, 0, M_NOWAIT | M_ZERO);
    if (!cmd)
        return kIOReturnError;
    cmd->pass_all = addr_count == 0;
    cmd->count = addr_count;
    cmd->port_id = 0;
    IEEE80211_ADDR_COPY(cmd->bssid, ic->ic_bss->ni_bssid);
    if (addr_count > 0)
        memcpy(cmd->addr_list,
               addr->bytes, ETHER_ADDR_LEN * cmd->count);
    err = iwx_send_cmd_pdu(&com, IWX_MCAST_FILTER_CMD, IWX_CMD_ASYNC, len,
                     cmd);
    ::free(cmd);
    return err ? kIOReturnError : kIOReturnSuccess;
}

bool
iwx_valid_mcc(const char *mcc)
{
    return mcc && ((mcc[0] == '0' && mcc[1] == '0') ||
        (mcc[0] >= 'A' && mcc[0] <= 'Z' &&
         mcc[1] >= 'A' && mcc[1] <= 'Z'));
}

static bool
iwx_resolved_mcc(const char *mcc)
{
    return iwx_valid_mcc(mcc) && !(mcc[0] == '0' && mcc[1] == '0') &&
        !(mcc[0] == 'Z' && mcc[1] == 'Z');
}

const char *ItlIwx::
getFirmwareVersion()
{
    return com.sc_fwver;
}

const char *ItlIwx::
getFirmwareName()
{
    return com.sc_fwname;
}

UInt32 ItlIwx::
supportedFeatures()
{
    return kIONetworkFeatureMultiPages;
}

const char *ItlIwx::
getFirmwareCountryCode()
{
    return com.sc_fw_mcc;
}

uint32_t ItlIwx::
getTxQueueSize()
{
    return com.sc_device_family >= IWX_DEVICE_FAMILY_AX210 ? IWX_TFD_QUEUE_SIZE_MAX_GEN3 : IWX_DEFAULT_QUEUE_SIZE;
}

int16_t ItlIwx::
getBSSNoise(const struct ieee80211_channel *channel)
{
    auto &ic = com.sc_ic;
    if (!channel) {
        if (ic.ic_state != IEEE80211_S_RUN || !ic.ic_bss)
            return 0;
        channel = ieee80211_mld_active_node(&ic)->ni_chan;
    }
    if (!channel || channel == IEEE80211_CHAN_ANYC)
        return 0;
    const unsigned index = ieee80211_chan2ieee(&ic, channel);
    if (index > IEEE80211_CHAN_MAX)
        return 0;
    const uint64_t sample = __atomic_load_n(&com.sc_noise_sample[index], __ATOMIC_RELAXED);
    const uint64_t age = iwx_uptime_us() - (sample >> 8);
    return sample && age < 60000000 ? -int(sample & 0xff) : 0;
}

bool ItlIwx::
is5GBandSupport()
{
    return com.sc_nvm.sku_cap_band_52GHz_enable;
}

int ItlIwx::
getTxNSS()
{
    const auto *ni = ieee80211_mld_active_node(&com.sc_ic);
    if (ni && (ni->ni_he_tx_nss || ni->ni_he_txrate_kbps))
        return ni->ni_he_tx_nss ? ni->ni_he_tx_nss : 1;
    return ni && iwx_mimo_enabled(&com) && ni->ni_rx_nss > 1 ? 2 : 1;
}

bool ItlIwx::
initWithController(IOEthernetController *controller, IOWorkLoop *workloop,
    IOCommandGate *commandGate)
{
    if (!ItlHalService::initWithController(controller, workloop, commandGate))
        return false;
    memset(&wowConfig, 0, sizeof(wowConfig));
    wowEnabled = false;
    wowSupported = false;
    wowInD3 = false;
    com.sc_wow_events = 0;
    com.sc_sx_target = 0;
    com.sc_wow_resume = nullptr;
    return true;
}

struct ieee80211com *ItlIwx::
get80211Controller()
{
    return &com.sc_ic;
}


#define MUL_NO_OVERFLOW    (1UL << (sizeof(size_t) * 4))

#define    M_CANFAIL    0x0004
void *ItlIwx::
mallocarray(size_t nmemb, size_t size, int type, int flags)
{
    if ((nmemb >= MUL_NO_OVERFLOW || size >= MUL_NO_OVERFLOW) &&
        nmemb > 0 && SIZE_MAX / nmemb < size) {
        if (flags & M_CANFAIL)
            return (NULL);
        panic("mallocarray: overflow %zu * %zu", nmemb, size);
    }
    return (malloc(size * nmemb, type, flags));
}

const uint8_t iwx_nvm_channels_8000[] = {
    /* 2.4 GHz */
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
    /* 5 GHz */
    36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92,
    96, 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
    149, 153, 157, 161, 165, 169, 173, 177, 181
};

static const uint8_t iwx_nvm_channels_uhb[] = {
   /* 2.4 GHz */
   1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
   /* 5 GHz */
   36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80, 84, 88, 92,
   96, 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144,
   149, 153, 157, 161, 165, 169, 173, 177, 181,
   /* 6-7 GHz */
   1, 5, 9, 13, 17, 21, 25, 29, 33, 37, 41, 45, 49, 53, 57, 61, 65, 69,
   73, 77, 81, 85, 89, 93, 97, 101, 105, 109, 113, 117, 121, 125, 129,
   133, 137, 141, 145, 149, 153, 157, 161, 165, 169, 173, 177, 181, 185,
   189, 193, 197, 201, 205, 209, 213, 217, 221, 225, 229, 233
};

#define IWX_NUM_2GHZ_CHANNELS    14
#define IWX_FIRST_2GHZ_HT_MINUS        5
#define IWX_LAST_2GHZ_HT_PLUS        9


/* Map ieee80211_edca_ac categories to firmware Tx FIFO. */
const uint8_t iwx_ac_to_tx_fifo[] = {
    IWX_GEN2_EDCA_TX_FIFO_BE,
    IWX_GEN2_EDCA_TX_FIFO_BK,
    IWX_GEN2_EDCA_TX_FIFO_VI,
    IWX_GEN2_EDCA_TX_FIFO_VO,
};

int ItlIwx::
iwx_tvqm_alloc_txq(struct iwx_softc *sc, int tid, int ssn)
{
    if (sc->sc_tid_data[tid].qid != IWX_INVALID_QUEUE &&
        sc->sc_tid_data[tid].qid < nitems(sc->txq))
        return sc->sc_tid_data[tid].qid;

    const int generation = sc->sc_generation;
    const uint32_t size = iwx_tvqm_queue_size(sc);
    const int queue = iwx_tvqm_enable_txq(sc, tid, ssn, size);
    if (generation != sc->sc_generation)
        return -ENXIO;
    if (queue < 0)
        return queue;
    sc->sc_tid_data[tid].qid = queue;
    return queue;
}

int ItlIwx::
iwx_tvqm_enable_txq(struct iwx_softc *sc, int tid, int ssn, uint32_t size, int sta_id, const iwx_legacy_peer *owner, uint32_t ownerEpoch)
{
#ifdef AIRPORT_VTD
    if (!getMainWorkLoop()->inGate()) {
        struct Request { iwx_softc *sc; int tid; int ssn; uint32_t size; int sta_id;
            const iwx_legacy_peer *owner; uint32_t ownerEpoch;
        } request = {sc, tid, ssn, size, sta_id, owner, ownerEpoch};
        return getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
                auto request = static_cast<Request *>(arg1);
                return static_cast<ItlIwx *>(arg0)->iwx_tvqm_enable_txq(
                    request->sc, request->tid, request->ssn, request->size, request->sta_id,
                    request->owner, request->ownerEpoch);
            }, this, &request);
    }
    if (dmaDetaching)
        return -EINVAL;
    uint64_t epoch = dmaEpoch;
#endif
    if (size < 16 || size > iwx_tvqm_queue_size(sc) || (size & (size - 1)))
        return -EINVAL;
    const auto ownerCurrent = [&]() {
        return !owner || (owner->used && owner->generation == sc->sc_generation &&
            owner->epoch == ownerEpoch && owner->station == sta_id && iwx_awdl_listener_is_up(sc) &&
            !owner->legacy_ba_remove);
    };
    if (!ownerCurrent())
        return -ECANCELED;
    int err, fwqid;
    uint32_t wr_idx;
    size_t resp_len;
    struct iwx_tx_queue_cfg_cmd cmd = {
        .sta_id = (uint8_t)sta_id,
        .tid = (uint8_t)tid,
        .flags = htole16(IWX_TX_QUEUE_CFG_ENABLE_QUEUE),
    };
    struct iwx_rx_packet *pkt;
    struct iwx_tx_queue_cfg_rsp *resp;
    struct iwx_host_cmd hcmd = {
        .resp_pkt_len = sizeof(*pkt) + sizeof(*resp),
        .flags = IWX_CMD_WANT_RESP,
        .id = IWX_SCD_QUEUE_CFG,
    };
    auto ring = new iwx_tx_ring();
    if (!ring)
        return -ENOMEM;
    ring->qid = IWX_INVALID_QUEUE;
    const bool dataQueue = tid < IWX_MAX_TID_COUNT &&
        (sc->sc_use_mld_api || sta_id == IWX_STATION_ID);
    bus_size_t mapSize = (dataQueue || (owner && iwx_awdl_tx_amsdu_enabled())) ?
        kAwdlAmsduMaxMpdu : MCLBYTES;
#ifdef AIRPORT_VTD
    if (sc->sc_use_mld_api && sc->sc_listener_vsta && sta_id == IWX_AWDL_PEER_STA_ID &&
        tid == 0 && iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD) == 6) {
        // The primary vSTA queue can outlive the first (incomplete) peer caps.
        // Reserve space here. The TX path still requires a peer and TLC grant.
        mapSize = IEEE80211_AWDL_MPDU_BULK;
    }
#endif

    // As in iwl_txq_dyn_alloc, retry only DMA allocation, never a submitted ADD.
    for (;;) {
        err = iwx_alloc_tx_ring(sc, ring, size, mapSize);
        if (!err)
            break;
        iwx_free_tx_ring(sc, ring);
        if (err == ENOMEM && mapSize == IEEE80211_AWDL_MPDU_BULK) {
            mapSize = kAwdlAmsduMaxMpdu;
            continue;
        }
        if (err != ENOMEM || size == 16) {
            delete ring;
            return -err;
        }
        size /= 2;
    }

    auto &ledger = sc->sc_mld_resources;
    const auto peerRole = ledger.listenerRole(IWX_LISTENER_MAC_ID);
    const auto peerSta = sc->sc_use_mld_api ? ledger.current<IwxMld::StaHandle>(sta_id) : IwxMld::StaHandle{};
    const bool listenerSta = sc->sc_use_mld_api && ledger.valid(peerSta) &&
        ledger.stas[sta_id].owner == peerRole;
    const bool primaryPeer = listenerSta && sta_id == IWX_AWDL_PEER_STA_ID;
    const bool managed = sc->sc_use_mld_api && ledger.valid(peerSta) &&
        (ledger.stas[sta_id].owner == IwxMld::Role::SoftAp ||
         ledger.stas[sta_id].owner == IwxMld::Role::Wfd ||
         (sta_id == IWX_STATION_ID && ledger.stas[sta_id].owner == IwxMld::Role::Station));
    const auto queueRole = managed ? ledger.stas[sta_id].owner : peerRole;
    const bool stationAdd = managed && queueRole == IwxMld::Role::Station;
    IwxMld::Resources::StationCommand command(ledger, stationAdd);
    const uint32_t queueMask = sc->sc_use_mld_api && sta_id == IWX_STATION_ID ?
        sc->sc_mld_active_sta_mask : (managed || primaryPeer ? 1U << sta_id : 0);
    auto &adds = sc->sc_awdl_pending_adds;
    unsigned addSlot = nitems(adds.rings);
    bool retainRing = false;
    if ((stationAdd && !command.counted) ||
        ((listenerSta || managed) && ledger.check(peerSta, queueRole) != IwxMld::Result::Ok)) {
        err = -EBUSY;
        goto fail;
    }
    if (sc->sc_use_mld_api) {
        const bool trackAdd = managed || sta_id == IWX_AUX_STA_ID || sta_id >= IWX_LISTENER_STA_ID;
        if (trackAdd) {
            addSlot = adds.reserve(ring);
            if (addSlot == nitems(adds.rings)) {
                err = -EBUSY;
                goto fail;
            }
        }
        const int commandGeneration = sc->sc_generation;
        uint16_t assigned = 0, pointer;
        err = iwx_mld_queue_cmd(sc, sta_id == IWX_STATION_ID ? sc->sc_mld_active_sta_mask :
            1U << sta_id, tid, 0, ring->ring_count,
            ring->desc_dma.paddr, ring->bc_tbl.paddr, &assigned, &pointer);
        retainRing = trackAdd && (!err || assigned == UINT16_MAX);
        if (trackAdd && commandGeneration != sc->sc_generation) {
            err = -ENXIO;
            goto fail;
        }

#ifdef AIRPORT_VTD
        if (epoch != dmaEpoch)
            err = ENXIO;
#endif
        if (err) {
            err = -err;
            goto fail;
        }
        fwqid = assigned;
        wr_idx = pointer;
        goto queue_assigned;
    }
    cmd.cb_size = htole32(IWX_TFD_QUEUE_CB_SIZE(ring->ring_count));
    cmd.byte_cnt_addr = htole64(ring->bc_tbl.paddr);
    cmd.tfdq_addr = htole64(ring->desc_dma.paddr);

    hcmd.data[0] = &cmd;
    hcmd.len[0] = sizeof(cmd);

    if (!ownerCurrent()) {
        err = -ECANCELED;
        goto fail;
    }
    err = iwx_send_cmd(sc, &hcmd);
#ifdef AIRPORT_VTD
    if (epoch != dmaEpoch)
        err = ENXIO;
#endif
    if (err) {
        err = -err;
        goto fail;
    }

    pkt = hcmd.resp_pkt;
    if (!pkt || (pkt->hdr.group_id & IWX_CMD_FAILED_MSK)) {
        XYLogE("SCD_QUEUE_CFG command failed\n");
        err = -EIO;
        goto fail;
    }

    resp_len = iwx_rx_packet_payload_len(pkt);
    if (resp_len != sizeof(*resp)) {
        XYLog("SCD_QUEUE_CFG returned %zu bytes, expected %zu bytes\n", resp_len, sizeof(*resp));
        err = -EIO;
        goto fail;
    }

    resp = (struct iwx_tx_queue_cfg_rsp *)pkt->data;
    fwqid = le16toh(resp->queue_number);
    wr_idx = le16toh(resp->write_pointer);
queue_assigned:
    // REMOVE_STA owns a queue already accepted by firmware. A cache eviction
    // during ADD must not free its DMA ring before the station is removed.
    if (owner && (!owner->used || owner->generation != sc->sc_generation ||
        owner->epoch != ownerEpoch || owner->station != sta_id)) {
        err = -ENXIO;
        goto fail;
    }
    if (owner && (iwx_legacy_peer_find(sc, nullptr, fwqid) ||
        fwqid == sc->first_data_qid || fwqid == sc->sc_aux_roc_qid ||
        fwqid == sc->sc_awdl_ch6_qid || fwqid == sc->sc_awdl_listener_data_qid)) {
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        err = -EIO;
        goto fail;
    }
    if (fwqid >= ARRAY_SIZE(sc->txq)) {
        XYLogE("queue index %d unsupported", fwqid);
        err = -EIO;
        goto fail;
    }
    if (sc->txq[fwqid].qid != IWX_INVALID_QUEUE) {
        sc->sc_pcitag->setProperty("AirportItlwm-SCDQueueCollision", fwqid, 32);
        if (!(sc->sc_flags & IWX_FLAG_HW_ERR)) {
            sc->sc_flags |= IWX_FLAG_HW_ERR;
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        }
        err = -EIO;
        goto fail;
    }
    wr_idx &= getTxQueueSize() - 1;
    ring->cur = wr_idx;
    ring->tail = IWX_AGG_SSN_TO_TXQ_IDX(wr_idx, ring->ring_count);
    ring->qid = fwqid;
    if (addSlot < nitems(adds.rings) && !adds.finish(addSlot, ring, false)) {
        err = -ENXIO;
        goto fail;
    }
    memcpy(&sc->txq[fwqid], ring, sizeof(*ring));
    delete ring;
    iwx_free_resp(sc, &hcmd);
    if (primaryPeer || managed) {
        IwxMld::TxqHandle claim = {};
        if (ledger.check(peerSta, queueRole) != IwxMld::Result::Ok ||
            ledger.attachTxq(queueRole, fwqid, queueMask, tid, claim) != IwxMld::Result::Ok) {
            ledger.quarantinePeerQueues(peerSta, queueRole);
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return -EBUSY;
        }
    }
    return fwqid;
fail:
    iwx_free_resp(sc, &hcmd);
    if (adds.finish(addSlot, ring, retainRing) && retainRing) {
        // ADD may have succeeded without a usable QID. Stop DMA before freeing.
        if (listenerSta || managed)
            ledger.quarantinePeerQueues(peerSta, queueRole);
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return err;
    }
    iwx_free_tx_ring(sc, ring);
    delete ring;
    return err;
}

void ItlIwx::
iwx_post_alive(struct iwx_softc *sc)
{

    XYLog("%s\n", __FUNCTION__);
    iwx_ict_reset(sc);

    /*
     * Re-enable all the interrupts, including the RF-Kill one, now that
     * the firmware is alive.
     */
    iwx_enable_interrupts(sc);
}

/*
 * For the high priority TE use a time event type that has similar priority to
 * the FW's action scan priority.
 */
#define IWX_ROC_TE_TYPE_NORMAL IWX_TE_P2P_DEVICE_DISCOVERABLE
#define IWX_ROC_TE_TYPE_MGMT_TX IWX_TE_P2P_CLIENT_ASSOC

int ItlIwx::
iwx_send_time_event_cmd(struct iwx_softc *sc,
                        const struct iwx_time_event_cmd *cmd)
{
    struct iwx_rx_packet *pkt;
    struct iwx_time_event_resp *resp;
    struct iwx_host_cmd hcmd = {
        .resp_pkt_len = sizeof(*pkt) + sizeof(*resp),
        .flags = IWX_CMD_WANT_RESP,
        .id = IWX_TIME_EVENT_CMD,
    };
    uint32_t resp_len;
    int err;

    hcmd.data[0] = cmd;
    hcmd.len[0] = sizeof(*cmd);
    err = iwx_send_cmd(sc, &hcmd);
    if (err)
        return err;

    pkt = hcmd.resp_pkt;
    if (!pkt || (pkt->hdr.group_id & IWX_CMD_FAILED_MSK)) {
        err = EIO;
        goto out;
    }

    resp_len = iwx_rx_packet_payload_len(pkt);
    if (resp_len != sizeof(*resp)) {
        err = EIO;
        goto out;
    }

    resp = (struct iwx_time_event_resp *)pkt->data;
    if (le32toh(resp->status) == 0)
        sc->sc_time_event_uid = le32toh(resp->unique_id);
    else
        err = EIO;
out:
    iwx_free_resp(sc, &hcmd);
    return err;
}

void ItlIwx::
iwx_protect_session(struct iwx_softc *sc, struct iwx_node *in,
                    uint32_t duration, uint32_t max_delay)
{
    struct iwx_time_event_cmd time_cmd;

    /* Do nothing if a time event is already scheduled. */
    if (sc->sc_flags & IWX_FLAG_TE_ACTIVE)
        return;

    memset(&time_cmd, 0, sizeof(time_cmd));

    time_cmd.action = htole32(IWX_FW_CTXT_ACTION_ADD);
    time_cmd.id_and_color =
    htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
    time_cmd.id = htole32(IWX_TE_BSS_STA_AGGRESSIVE_ASSOC);

    time_cmd.apply_time = htole32(0);

    time_cmd.max_frags = IWX_TE_V2_FRAG_NONE;
    time_cmd.max_delay = htole32(max_delay);
    /* TODO: why do we need to interval = bi if it is not periodic? */
    time_cmd.interval = htole32(1);
    time_cmd.duration = htole32(duration);
    time_cmd.repeat = 1;
    time_cmd.policy
    = htole16(IWX_TE_V2_NOTIF_HOST_EVENT_START |
              IWX_TE_V2_NOTIF_HOST_EVENT_END |
              IWX_T2_V2_START_IMMEDIATELY);

    if (iwx_send_time_event_cmd(sc, &time_cmd) == 0)
        sc->sc_flags |= IWX_FLAG_TE_ACTIVE;

    DELAY(100);
}

int ItlIwx::
iwx_schedule_protect_session(struct iwx_softc *sc, struct iwx_node *in,
                    uint32_t duration_tu)
{
    struct iwx_session_prot_cmd cmd = {
        .id_and_color =
            htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color)),
        .action = htole32(IWX_FW_CTXT_ACTION_ADD),
        .duration_tu = htole32(duration_tu),
    };
    int err;

    cmd.conf_id = IWX_SESSION_PROTECT_CONF_ASSOC;

    DPRINTFN(1, ("Add new session protection, duration %d TU\n",
             htole32(cmd.duration_tu)));

    err = iwx_send_cmd_pdu(sc, iwx_cmd_id(IWX_SESSION_PROTECTION_CMD, IWX_MAC_CONF_GROUP, 0), 0, sizeof(cmd), &cmd);
    if (err)
        XYLog("Couldn't send the SESSION_PROTECTION_CMD %d\n", err);
    return err;
}

int ItlIwx::
iwx_cancel_session_protection(struct iwx_softc *sc, struct iwx_node *in)
{
    struct iwx_session_prot_cmd cmd = {
        .id_and_color =
            htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color)),
        .action = htole32(IWX_FW_CTXT_ACTION_REMOVE),
        .conf_id = IWX_SESSION_PROTECT_CONF_ASSOC,
    };
    int err;

    DPRINTFN(1, ("Remove session protection\n"));

    err = iwx_send_cmd_pdu(sc, iwx_cmd_id(IWX_SESSION_PROTECTION_CMD, IWX_MAC_CONF_GROUP, 0), 0, sizeof(cmd), &cmd);
    if (err)
        XYLog("Couldn't send the Cancel SESSION_PROTECTION_CMD %d\n", err);
    return err;
}

void ItlIwx::
iwx_unprotect_session(struct iwx_softc *sc, struct iwx_node *in)
{
    struct iwx_time_event_cmd time_cmd;

    /* Do nothing if the time event has already ended. */
    if ((sc->sc_flags & IWX_FLAG_TE_ACTIVE) == 0)
        return;

    memset(&time_cmd, 0, sizeof(time_cmd));

    time_cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
    time_cmd.id_and_color =
    htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
    time_cmd.id = htole32(sc->sc_time_event_uid);

    if (iwx_send_time_event_cmd(sc, &time_cmd) == 0)
        sc->sc_flags &= ~IWX_FLAG_TE_ACTIVE;

    DELAY(100);
}

/*
 * NVM read access and content parsing.  We do not support
 * external NVM or writing NVM.
 */

uint8_t ItlIwx::
iwx_fw_valid_tx_ant(struct iwx_softc *sc)
{
    uint8_t tx_ant;

    tx_ant = ((sc->sc_fw_phy_config & IWX_FW_PHY_CFG_TX_CHAIN)
              >> IWX_FW_PHY_CFG_TX_CHAIN_POS);

    if (sc->sc_nvm.valid_tx_ant)
        tx_ant &= sc->sc_nvm.valid_tx_ant;

    return tx_ant;
}

uint8_t ItlIwx::
iwx_fw_valid_rx_ant(struct iwx_softc *sc)
{
    uint8_t rx_ant;

    rx_ant = ((sc->sc_fw_phy_config & IWX_FW_PHY_CFG_RX_CHAIN)
              >> IWX_FW_PHY_CFG_RX_CHAIN_POS);

    if (sc->sc_nvm.valid_rx_ant)
        rx_ant &= sc->sc_nvm.valid_rx_ant;

    return rx_ant;
}

// Intel iwl_get_reg_capa / iwl_nvm_get_regdom_bw_flags, MCC response ABI.
static uint8_t
iwx_mcc_channel_restrictions(uint32_t cap, uint8_t version, bool is_2ghz)
{
    bool allow40, allow80, allow160, allow320 = false;
    bool disable_he, disable_eht = false;
    uint8_t restrictions = 0;

    if (version >= 8) {
        allow40 = true;
        allow80 = cap & (1U << 4);
        allow160 = cap & (1U << 3);
        allow320 = cap & (1U << 16);
        disable_he = cap & (1U << 13);
        disable_eht = cap & (1U << 8);
    } else if (version >= 6) {
        allow40 = cap & (1U << 8);
        allow80 = cap & (1U << 4);
        allow160 = cap & (1U << 3);
        disable_he = cap & (1U << 10);
    } else {
        allow40 = !(cap & (1U << 7));
        allow80 = cap & (1U << 3);
        allow160 = cap & (1U << 2);
        disable_he = cap & (1U << 10);
    }
    if (!is_2ghz) {
        if (!allow40) restrictions |= IEEE80211_CHAN_NO_40MHZ;
        if (!allow80) restrictions |= IEEE80211_CHAN_NO_80MHZ;
        if (!allow160) restrictions |= IEEE80211_CHAN_NO_160MHZ;
        if (!allow320) restrictions |= IEEE80211_CHAN_NO_320MHZ;
    }
    if (disable_he) restrictions |= IEEE80211_CHAN_NO_HE;
    if (disable_eht) restrictions |= IEEE80211_CHAN_NO_EHT;
    if (version >= 10 && !(cap & IWX_MCC_CAP_EHT_PUNCTURING))
        restrictions |= IEEE80211_CHAN_NO_PUNCTURE;
    return restrictions;
}

static const uint8_t *
iwx_channel_numbers(const iwx_softc *sc, int &count)
{
    if (sc->sc_uhb_supported &&
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_PSC_CHAN_SUPPORT) &&
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_BAND_IN_RX_DATA) &&
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER)) {
        count = nitems(iwx_nvm_channels_uhb);
        return iwx_nvm_channels_uhb;
    }
    count = nitems(iwx_nvm_channels_8000);
    return iwx_nvm_channels_8000;
}

static unsigned
iwx_profile_index(int i, uint8_t number)
{
    return i >= int(nitems(iwx_nvm_channels_8000)) ? 181 + (number + 3) / 4 : number;
}

static uint16_t
iwx_profile_flags(const iwx_softc *sc, int i, uint16_t flags)
{
    if (!(flags & IWX_NVM_CHANNEL_VALID) ||
        (i >= IWX_NUM_2GHZ_CHANNELS && i < int(nitems(iwx_nvm_channels_8000)) &&
         !sc->sc_nvm.sku_cap_band_52GHz_enable))
        return 0;
    return flags;
}

void ItlIwx::
iwx_init_channel_map(struct iwx_softc *sc, uint16_t *channel_profile_v3,
uint32_t *channel_profile_v4, int nchan_profile, const char *source, const char *mcc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_nvm_data *data = &sc->sc_nvm;
    int ch_idx;
    struct ieee80211_channel *channel;
    uint32_t ch_flags;
    int is_5ghz, is_6ghz;
    int flags, hw_value;
    int nchan;
    const uint8_t *nvm_channels = iwx_channel_numbers(sc, nchan);
    // LINK v2 carries puncture on older devices. LINK v3+ requires PHY v6.
    const bool hasPuncture = iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD, 6) ||
        iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD) == 2;

    data->vht160_supported = false;
    const uint8_t prevFailedChan = sc->sc_listener_failed_chan;
    memset(sc->sc_chan_nvm_flags, 0, sizeof(sc->sc_chan_nvm_flags));
    for (ch_idx = 0; ch_idx < nchan; ch_idx++) {
        if (ch_idx >= nchan_profile) {
            ch_flags = 0;
        } else if (channel_profile_v4)
            ch_flags = le32_to_cpup(channel_profile_v4 + ch_idx);
        else
            ch_flags = le16_to_cpup(channel_profile_v3 + ch_idx);

        is_6ghz = ch_idx >= int(nitems(iwx_nvm_channels_8000));
        is_5ghz = ch_idx >= IWX_NUM_2GHZ_CHANNELS && !is_6ghz;
        ch_flags = iwx_profile_flags(sc, ch_idx, ch_flags);

        hw_value = nvm_channels[ch_idx];
        const int channel_idx = iwx_profile_index(ch_idx, hw_value);
        channel = &ic->ic_channels[channel_idx];

        if (!(ch_flags & IWX_NVM_CHANNEL_VALID)) {
            channel->ic_freq = 0;
            channel->ic_flags = 0;
            channel->ic_reg_flags = 0;
            continue;
        }
        if (channel_idx > 0 && channel_idx <= IEEE80211_CHAN_MAX) {
            sc->sc_chan_nvm_flags[channel_idx] = (uint16_t)ch_flags;
            if (prevFailedChan == channel_idx && iwx_nvm_allows_ibss(ch_flags, sc->sc_nvm.lar_enabled)) {
                sc->sc_listener_failed_chan = 0;
                sc->sc_listener_failed_home = 0;
            }
        }

        channel->ic_reg_flags = is_6ghz && (ch_flags & IWX_NVM_CHANNEL_320MHZ) ?
            0 : IEEE80211_CHAN_NO_320MHZ;
        if (ch_flags & IWX_NVM_CHANNEL_INDOOR_ONLY) {
            channel->ic_reg_flags |= IEEE80211_CHAN_INDOOR_ONLY;
            if (!is_6ghz && itlAWDLIndoor44(hw_value))
                channel->ic_reg_flags |= IEEE80211_CHAN_AWDL_INDOOR;
        }
        if (!hasPuncture)
            channel->ic_reg_flags |= IEEE80211_CHAN_NO_PUNCTURE;
        if (!(ch_flags & IWX_NVM_CHANNEL_40MHZ))
            channel->ic_reg_flags |= IEEE80211_CHAN_NO_40MHZ;
        if (!(ch_flags & IWX_NVM_CHANNEL_80MHZ))
            channel->ic_reg_flags |= IEEE80211_CHAN_NO_80MHZ;
        if (!(ch_flags & IWX_NVM_CHANNEL_160MHZ))
            channel->ic_reg_flags |= IEEE80211_CHAN_NO_160MHZ;
        else
            data->vht160_supported = true;

        if (is_6ghz) {
            flags = IEEE80211_CHAN_6GHZ;
            channel->ic_flags = IEEE80211_CHAN_OFDM | IEEE80211_CHAN_6GHZ;
        } else if (!is_5ghz) {
            flags = IEEE80211_CHAN_2GHZ;
            channel->ic_flags
                = IEEE80211_CHAN_CCK
                | IEEE80211_CHAN_OFDM
                | IEEE80211_CHAN_DYN
                | IEEE80211_CHAN_2GHZ;
        } else {
            flags = IEEE80211_CHAN_5GHZ;
            channel->ic_flags =
                IEEE80211_CHAN_A;
        }

        if (!(ch_flags & IWX_NVM_CHANNEL_ACTIVE))
            channel->ic_flags |= IEEE80211_CHAN_PASSIVE;

        /*
         * ieee80211_setmode() keeps only VHT|HT channels once the driver is in
         * 11AC/11AX mode, which happens as soon as an HE AP is joined, and
         * iwx_mcc_response() re-runs it after every channel-profile update.
         * 6 GHz channels carry OFDM|6GHZ and, when the NVM allows 40 MHz,
         * HT40 - never HT20 or VHT - so without this they silently leave
         * ic_chan_active and stop being scanned or reported.
         */
        if (is_6ghz || data->sku_cap_11n_enable)
            channel->ic_flags |= IEEE80211_CHAN_HT20;

        if (is_6ghz && (ch_flags & IWX_NVM_CHANNEL_40MHZ)) {
            channel->ic_flags |= IEEE80211_CHAN_HT40U | IEEE80211_CHAN_HT40D;
        } else if (!is_5ghz && (ch_flags & IWX_NVM_CHANNEL_40MHZ)) {
            if (hw_value <= IWX_LAST_2GHZ_HT_PLUS) {
                channel->ic_flags |= IEEE80211_CHAN_HT40U;
            }
            if (hw_value >= IWX_FIRST_2GHZ_HT_MINUS) {
                channel->ic_flags |= IEEE80211_CHAN_HT40D;
            }
        } else if (!is_6ghz && ch_flags & IWX_NVM_CHANNEL_40MHZ) {
            if ((ch_idx - IWX_NUM_2GHZ_CHANNELS) % 2 == 0) {
                channel->ic_flags |= IEEE80211_CHAN_HT40U;
            } else {
                channel->ic_flags |= IEEE80211_CHAN_HT40D;
            }
        }

        if (!is_6ghz && data->sku_cap_11ac_enable) {
            if (ch_flags & IWX_NVM_CHANNEL_80MHZ) {
                channel->ic_flags |= IEEE80211_CHAN_VHT80;
            }
            if (ch_flags & IWX_NVM_CHANNEL_160MHZ) {
                channel->ic_flags |= IEEE80211_CHAN_VHT160;
            }
        }

        if (ch_flags & (IWX_NVM_CHANNEL_RADAR | IWX_NVM_CHANNEL_DFS)) {
            channel->ic_flags |= IEEE80211_CHAN_DFS;
        }

        channel->ic_freq = ieee80211_ieee2mhz(hw_value, flags);

        DPRINTFN(3, ("Ch. %d Flags %x [%sGHz] - No traffic\n",
              hw_value,
              channel->ic_flags,
              IEEE80211_IS_CHAN_6GHZ(channel) ? "6" :
              (!IEEE80211_IS_CHAN_2GHZ(channel)) ? "5.2" : "2.4"));
    }

    /*
     * Publish the country from this profile. sc_fw_mcc still describes the
     * previous response until iwx_mcc_update runs.
     */
    {
        static const uint8_t kShown[] = { 1, 6, 11, 36, 40, 44, 48, 52, 64, 100, 116, 132, 144, 149, 153, 157, 161, 165 };
        char text[512];
        size_t used = snprintf(text, sizeof(text), "%s mcc=%s", source, mcc);
        for (unsigned i = 0; i < nitems(kShown) && used < sizeof(text) - 24; i++) {
            const uint8_t want = kShown[i];
            unsigned found = 0;
            for (ch_idx = 0; ch_idx < nchan && ch_idx < nchan_profile; ch_idx++) {
                if (nvm_channels[ch_idx] != want || ch_idx >= int(nitems(iwx_nvm_channels_8000)))
                    continue;
                const uint32_t raw = channel_profile_v4 ? le32_to_cpup(channel_profile_v4 + ch_idx) :
                    le16_to_cpup(channel_profile_v3 + ch_idx);
                used += snprintf(text + used, sizeof(text) - used, " %u:raw=0x%x,ic=0x%x", want, raw,
                    ic->ic_channels[want].ic_flags);
                found = 1;
                break;
            }
            if (!found)
                used += snprintf(text + used, sizeof(text) - used, " %u:none", want);
        }
        sc->sc_pcitag->setProperty("AirportItlwm-ChanProfile", text);
    }
}

int ItlIwx::
iwx_mimo_enabled(struct iwx_softc *sc)
{
   struct ieee80211com *ic = &sc->sc_ic;

   return !sc->sc_nvm.sku_cap_mimo_disable &&
       (ic->ic_userflags & IEEE80211_F_NOMIMO) == 0;
}

void ItlIwx::
iwx_setup_ht_rates(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    uint8_t rx_ant;

    /* TX is supported with the same MCS as RX. */
    ic->ic_tx_mcs_set = IEEE80211_TX_MCS_SET_DEFINED;

    memset(ic->ic_sup_mcs, 0, sizeof(ic->ic_sup_mcs));
    ic->ic_sup_mcs[0] = 0xff;        /* MCS 0-7 */

    if (!iwx_mimo_enabled(sc))
        return;

    rx_ant = iwx_fw_valid_rx_ant(sc);
    if ((rx_ant & IWX_ANT_AB) == IWX_ANT_AB ||
        (rx_ant & IWX_ANT_BC) == IWX_ANT_BC)
        ic->ic_sup_mcs[1] = 0xff;    /* MCS 8-15 */
}

void ItlIwx::
iwx_setup_vht_rates(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    uint8_t rx_ant, tx_ant;
    unsigned int max_ampdu_exponent = IEEE80211_VHTCAP_MAX_AMPDU_1024K;

    if (ic->ic_userflags & IEEE80211_F_NOVHT)
        return;

    /* enable 11ac support */
    ic->ic_flags |= IEEE80211_F_VHTON;

    rx_ant = iwx_num_of_ant(iwx_fw_valid_rx_ant(sc));
    tx_ant = iwx_num_of_ant(iwx_fw_valid_tx_ant(sc));

    ic->ic_vhtcaps = IEEE80211_VHTCAP_SHORT_GI_80 |
    IEEE80211_VHTCAP_RXSTBC_1 |
    IEEE80211_VHTCAP_SU_BEAMFORMEE_CAPABLE |
    3 << IEEE80211_VHTCAP_BEAMFORMEE_STS_SHIFT |
    max_ampdu_exponent << IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT |
    IEEE80211_VHTCAP_MU_BEAMFORMEE_CAPABLE;

    if (sc->sc_nvm.vht160_supported)
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_160MHZ |
                IEEE80211_VHTCAP_SHORT_GI_160;

    if (!iwx_mimo_enabled(sc)) {
        rx_ant = 1;
        tx_ant = 1;
    }

    ic->ic_vhtcaps |= IEEE80211_VHTCAP_RXLDPC;
    if (tx_ant > 1)
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_TXSTBC;
    else
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_TX_ANTENNA_PATTERN;

    ic->ic_vht_rx_mcs_map =
        htole16(IEEE80211_VHT_MCS_SUPPORT_0_9 << 0 |
                IEEE80211_VHT_MCS_SUPPORT_0_9 << 2 |
                IEEE80211_VHT_MCS_NOT_SUPPORTED << 4 |
                IEEE80211_VHT_MCS_NOT_SUPPORTED << 6 |
                IEEE80211_VHT_MCS_NOT_SUPPORTED << 8 |
                IEEE80211_VHT_MCS_NOT_SUPPORTED << 10 |
                IEEE80211_VHT_MCS_NOT_SUPPORTED << 12 |
                IEEE80211_VHT_MCS_NOT_SUPPORTED << 14);
    if (rx_ant == 1) {
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_RX_ANTENNA_PATTERN;
        /* this works because NOT_SUPPORTED == 3 */
        ic->ic_vht_rx_mcs_map |=
            htole16(IEEE80211_VHT_MCS_NOT_SUPPORTED << 2);
    }
    ic->ic_vht_tx_mcs_map = ic->ic_vht_rx_mcs_map;

    ic->ic_vht_tx_highest |=
        htole16(IEEE80211_VHT_EXT_NSS_BW_CAPABLE);
    ic->ic_vht_rx_highest = 0;

    memset(ic->ic_vht_sup_mcs, 0, sizeof(ic->ic_vht_sup_mcs));
    ic->ic_vht_sup_mcs[0] = 0x03FF;        /* MCS 0-9 */

    if (!iwx_mimo_enabled(sc))
        return;

    ic->ic_vht_sup_mcs[1] = 0x03FF;         /* MCS 0-9 */
}

void ItlIwx::
iwx_setup_he_rates(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    ic->ic_eht_cap_valid = 0;
    memset(&ic->ic_eht_cap_elem, 0, sizeof(ic->ic_eht_cap_elem));
    memset(&ic->ic_eht_mcs_nss_supp, 0, sizeof(ic->ic_eht_mcs_nss_supp));
    ic->ic_flags &= ~IEEE80211_F_HEON;
    memset(&ic->ic_he_cap_elem, 0, sizeof(ic->ic_he_cap_elem));
    memset(&ic->ic_he_mcs_nss_supp, 0xff, sizeof(ic->ic_he_mcs_nss_supp));
    memset(ic->ic_ppe_thres, 0, sizeof(ic->ic_ppe_thres));
    uint8_t version = 0;
    ic->ic_mld_emlsr_supported = false;
    if (!sc->sc_use_mld_api) {
        version = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP,
            IWX_STA_HE_CTXT_CMD);
    }
    /* Preinit builds modecaps before media_init enables HT. Requiring HTON
     * here would omit 11ax from the initial capability table permanently.
     * Negotiation still requires HT and QoS on the associated node. */
    if ((!sc->sc_use_mld_api && version != 1 && version != 2) ||
        !sc->sc_nvm.sku_cap_11ax_enable ||
        ic->ic_he_boot == 2 ||
        (ic->ic_userflags & IEEE80211_F_NOVHT))
        return;
    unsigned rx = iwx_num_of_ant(iwx_fw_valid_rx_ant(sc));
    unsigned tx = iwx_num_of_ant(iwx_fw_valid_tx_ant(sc));
    if (!rx || !tx)
        return;
    if (!iwx_mimo_enabled(sc))
        rx = tx = 1;
    /* Conservative station profile: no TWT, OMI, multi-TID or fragmentation. */
    ic->ic_he_cap_elem.mac_cap_info[0] = IEEE80211_HE_MAC_CAP0_HTC_HE;
    ic->ic_he_cap_elem.mac_cap_info[1] = IEEE80211_HE_MAC_CAP1_TF_MAC_PAD_DUR_16US;
    ic->ic_he_cap_elem.mac_cap_info[2] = IEEE80211_HE_MAC_CAP2_32BIT_BA_BITMAP;
    ic->ic_he_cap_elem.mac_cap_info[4] = IEEE80211_HE_MAC_CAP4_AMDSU_IN_AMPDU;
    if (ic->ic_htcaps & IEEE80211_HTCAP_CBW20_40)
        ic->ic_he_cap_elem.phy_cap_info[0] |= IEEE80211_HE_PHY_CAP0_CHANNEL_WIDTH_SET_40MHZ_IN_2G;
    if (sc->sc_nvm.sku_cap_band_52GHz_enable)
        ic->ic_he_cap_elem.phy_cap_info[0] |= IEEE80211_HE_PHY_CAP0_CHANNEL_WIDTH_SET_40MHZ_80MHZ_IN_5G;
    ic->ic_he_cap_elem.phy_cap_info[1] = IEEE80211_HE_PHY_CAP1_DEVICE_CLASS_A |
        IEEE80211_HE_PHY_CAP1_LDPC_CODING_IN_PAYLOAD;
    ic->ic_he_cap_elem.phy_cap_info[2] = IEEE80211_HE_PHY_CAP2_NDP_4x_LTF_AND_3_2US;
    ic->ic_he_cap_elem.phy_cap_info[7] = IEEE80211_HE_PHY_CAP7_HE_SU_MU_PPDU_4XLTF_AND_08_US_GI;
    /* Require 16us padding without advertising an optional PPE field. */
    ic->ic_he_cap_elem.phy_cap_info[9] = IEEE80211_HE_PHY_CAP9_NOMIMAL_PKT_PADDING_16US |
        IEEE80211_HE_PHY_CAP9_RX_FULL_BW_SU_USING_MU_WITH_COMP_SIGB |
        IEEE80211_HE_PHY_CAP9_RX_FULL_BW_SU_USING_MU_WITH_NON_COMP_SIGB;
    ic->ic_he_mcs_nss_supp.rx_mcs_80 = htole16(rx > 1 ? 0xfffa : 0xfffe);
    ic->ic_he_mcs_nss_supp.tx_mcs_80 = htole16(tx > 1 ? 0xfffa : 0xfffe);
    if (sc->sc_nvm.vht160_supported) {
        ic->ic_he_cap_elem.phy_cap_info[0] |= IEEE80211_HE_PHY_CAP0_CHANNEL_WIDTH_SET_160MHZ_IN_5G;
        ic->ic_he_mcs_nss_supp.rx_mcs_160 = ic->ic_he_mcs_nss_supp.rx_mcs_80;
        ic->ic_he_mcs_nss_supp.tx_mcs_160 = ic->ic_he_mcs_nss_supp.tx_mcs_80;
    }
    ic->ic_flags |= IEEE80211_F_HEON;
    if (iwx_fw_supports_eht(sc)) {
        ic->ic_eht_cap_elem.mac_cap_info[0] =
            IEEE80211_EHT_MAC_CAP0_OM_CONTROL;
        ic->ic_eht_cap_elem.phy_cap_info[0] =
            IEEE80211_EHT_PHY_CAP0_242_TONE_RU_GT20MHZ |
            IEEE80211_EHT_PHY_CAP0_NDP_4_EHT_LFT_32_GI;
        unsigned linkSpeed = (pci_conf_read(sc->sc_pct, sc->sc_pcitag,
            sc->sc_cap_off + PCI_PCIE_LCSR) >> 16) & 0x0f;
        bool reduced = IwxBE::reducedCapability(sc->sc_hw_rf_id, sc->sku_id[0]);
        if (sc->sc_uhb_supported &&
            sc->sc_uhb_320_supported &&
            iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_PSC_CHAN_SUPPORT) &&
            IwxBE::supports320(sc->sc_hw_rf_id, sc->sku_id[0],
                sc->sc_integrated, linkSpeed) &&
            iwx_fw_has_api(sc, IWX_UCODE_TLV_API_BAND_IN_RX_DATA) &&
            iwx_fw_has_api(sc, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
            ic->ic_eht_cap_elem.phy_cap_info[0] |=
                IEEE80211_EHT_PHY_CAP0_320MHZ_IN_6GHZ;
        ic->ic_eht_cap_elem.phy_cap_info[5] =
            IEEE80211_EHT_PHY_CAP5_COMMON_NOMINAL_PKT_PAD_16US << 4;
        uint8_t eht_mcs_nss = (uint8_t)((MIN(tx, 15U) << 4) |
            MIN(rx, 15U));
        memset(&ic->ic_eht_mcs_nss_supp, eht_mcs_nss,
            sizeof(ic->ic_eht_mcs_nss_supp));
        if (reduced) {
            memset(&ic->ic_eht_mcs_nss_supp.bw._320, 0,
                sizeof(ic->ic_eht_mcs_nss_supp.bw._320));
            ic->ic_eht_mcs_nss_supp.bw._80.rx_tx_mcs13_max_nss = 0;
            ic->ic_eht_mcs_nss_supp.bw._160.rx_tx_mcs13_max_nss = 0;
        }
        ic->ic_eht_cap_valid = 1;
        ic->ic_mld_emlsr_supported = iwx_fw_supports_mld_emlsr(sc);
    }
    XYLog("Experimental HE enabled: api=%s version=%u rx80=%04x tx80=%04x width-bits=%02x\n",
        sc->sc_use_mld_api ? "MLD" : "legacy", version,
        le16toh(ic->ic_he_mcs_nss_supp.rx_mcs_80),
        le16toh(ic->ic_he_mcs_nss_supp.tx_mcs_80), ic->ic_he_cap_elem.phy_cap_info[0]);
}

int ItlIwx::
iwx_sta_rx_agg(struct iwx_softc *sc, struct ieee80211_node *ni, uint8_t tid,
               uint16_t ssn, uint16_t winsize, int timeout_val, int start)
{
    XYLog("%s start=%d tid=%d ssn=%d winsize=%d\n", __FUNCTION__, start, tid, ssn, winsize);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ni;
    int err, s, generation = sc->sc_generation;
    uint32_t sta_mask = sc->sc_use_mld_api ? sc->sc_mld_active_sta_mask :
        (1U << IWX_STATION_ID);
    struct iwx_rxba_data *rxba = NULL;
    uint32_t baid = UINT32_MAX;

    s = splnet();

    if (!start) {
        // DELBA and RUN teardown can both request removal of the same TID.
        const uint32_t owned = sc->sc_use_mld_api ? sc->sc_mld_sta_mask : sta_mask;
        for (auto &entry : sc->sc_rxba_data) {
            if (entry.baid != IWX_RX_REORDER_DATA_INVALID_BAID && entry.tid == tid &&
                (entry.sta_mask & owned)) {
                rxba = &entry;
                baid = entry.baid;
                sta_mask = entry.sta_mask;
                break;
            }
        }
        if (!rxba) {
            splx(s);
            return 0;
        }
    }

    if (start && (winsize == 0 || winsize > IEEE80211_RX_BA_MAX_WINSZ)) {
        splx(s);
        return EINVAL;
    }
    if (start && sc->sc_rx_ba_sessions >= IWX_MAX_RX_BA_SESSIONS) {
        ieee80211_addba_req_refuse(ic, ni, tid);
        splx(s);
        return ENOSPC;
    }

    const uint32_t mac = IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color);
    err = iwx_rx_ba_config(sc, sta_mask, mac, tid, ssn, winsize, start, baid);
    if (generation != sc->sc_generation) {
        splx(s);
        return ENXIO;
    }
    if (err) {
        if (start)
            ieee80211_addba_req_refuse(ic, ni, tid);
        splx(s);
        return err;
    }

    /* Deaggregation is done in hardware. */
    if (start) {
        rxba = &sc->sc_rxba_data[baid];
        if (rxba->baid != IWX_RX_REORDER_DATA_INVALID_BAID) {
            ieee80211_addba_req_refuse(ic, ni, tid);
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            splx(s);
            return EIO;
        }
        rxba->sta_mask = sta_mask;
        rxba->tid = tid;
        rxba->baid = baid;
        rxba->start_sn = ssn;
        rxba->timeout = timeout_val;
        getmicrouptime(&rxba->last_rx);
        timeout_set(&rxba->session_timer, iwx_rx_ba_session_expired,
                    rxba);
        err = iwx_setup_rx_windows(sc, rxba, ssn, winsize);
        if (err) {
            const int rollback = iwx_rx_ba_config(sc, sta_mask, mac, tid, 0, 0, false, baid);
            if (generation != sc->sc_generation) {
                splx(s);
                return ENXIO;
            }
            ieee80211_addba_req_refuse(ic, ni, tid);
            if (rollback)
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            splx(s);
            return err;
        }
        if (timeout_val != 0) {
            struct ieee80211_rx_ba *ba;
            timeout_add_usec(&rxba->session_timer,
                             timeout_val);
            /* XXX disable net80211's BA timeout handler */
            ba = &ni->ni_rx_ba[tid];
            ba->ba_timeout_val = 0;
        }
    } else {
        err = iwx_sync_rx_queues(sc, rxba);
        if (err) {
            splx(s);
            return err;
        }
        iwx_clear_reorder_buffer(sc, rxba);
    }

    if (start) {
        sc->sc_rx_ba_sessions++;
        ieee80211_addba_req_accept(ic, ni, tid);
    } else if (sc->sc_rx_ba_sessions > 0)
        sc->sc_rx_ba_sessions--;

    splx(s);
    return 0;
}

void ItlIwx::
iwx_mac_ctxt_task(void *arg)
{
    struct iwx_softc *sc = (struct iwx_softc *)arg;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_mac_ctxt_task(arg0);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;

    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    int err, s = splnet();

    if (sc->sc_flags & IWX_FLAG_SHUTDOWN ||
        ic->ic_state != IEEE80211_S_RUN ||
        in->in_phyctxt == NULL) {
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }

    if (sc->sc_use_mld_api) {
        struct iwx_mld_link_config_cmd cmd;
        int changes = IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO |
            IWX_MLD_LINK_CONTEXT_MODIFY_PROTECT_FLAGS |
            IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS |
            IWX_MLD_LINK_CONTEXT_MODIFY_BEACON_TIMING;
        if (in->in_ni.ni_flags & IEEE80211_NODE_HE)
            changes |= IWX_MLD_LINK_CONTEXT_MODIFY_HE_PARAMS;
        if (in->in_ni.ni_flags & IEEE80211_NODE_EHTOP)
            changes |= IWX_MLD_LINK_CONTEXT_MODIFY_EHT_PARAMS;
        memset(&cmd, 0, sizeof(cmd));
        that->iwx_mld_modify_link_fill(sc, in, &cmd, changes,
            !sc->sc_ic.ic_awdl_sta_link_suspended && !!(sc->sc_mld_active_links & 1));
        err = that->iwx_mld_send_link_cfg(sc, &cmd);
    } else
        err = that->iwx_config_he_sta(sc, &in->in_ni);
    if (err) {
        XYLogE("%s context update failed: %d\n",
            sc->sc_use_mld_api ? "MLD link" : "HE", err);
        splx(s);
        return;
    }
    err = that->iwx_mac_ctxt_cmd(sc, in, IWX_FW_CTXT_ACTION_MODIFY, 1);
    if (err) {
        printf("%s: failed to update MAC\n", DEVNAME(sc));
        splx(s);
        return;
    }

    if (!isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_SESSION_PROT_CMD))
        that->iwx_unprotect_session(sc, in);

    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

void ItlIwx::
iwx_chan_ctxt_task(void *arg)
{
    struct iwx_softc *sc = (struct iwx_softc *)arg;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_chan_ctxt_task(arg0);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;

    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    int chains = that->iwx_mimo_enabled(sc) ? 2 : 1;
    int err, s = splnet();

    if (sc->sc_flags & IWX_FLAG_SHUTDOWN ||
        ic->ic_state != IEEE80211_S_RUN ||
        in->in_phyctxt == NULL) {
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }

    auto next = *in->in_phyctxt;
    if (next.mld_config_valid) {
        next.mld_width = in->in_ni.ni_chw;
        const bool eht = in->in_ni.ni_flags & IEEE80211_NODE_EHT;
        next.mld_center_freq = eht ? in->in_ni.ni_eht_center_freq1 : in->in_ni.ni_chan->ic_center_freq1;
        next.mld_puncture = eht ? in->in_ni.ni_eht_puncture : 0;
    }
    err = that->iwx_phy_ctxt_apply(sc, in->in_phyctxt, next, chains, chains, 0);
    if (err) {
        XYLogE("%s: failed to update PHY (error %d)\n",
              __FUNCTION__, err);
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }
    if (that->iwx_bt_station(sc, &in->in_ni)) {
        splx(s);
        return;
    }
    err = that->iwx_rs_init(sc, in, true);
    if (err) {
        XYLogE("%s: could not update rate scaling (error %d)\n",
              __FUNCTION__, err);
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }

    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

void ItlIwx::
iwx_update_chw(struct ieee80211com *ic)
{
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWX_FLAG_STA_ACTIVE))
        that->iwx_add_task(sc, systq, &sc->chan_ctxt_task);
}

void ItlIwx::
iwx_updateprot(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWX_FLAG_STA_ACTIVE))
        that->iwx_add_task(sc, systq, &sc->mac_ctxt_task);
}

void ItlIwx::
iwx_updateslot(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWX_FLAG_STA_ACTIVE))
        that->iwx_add_task(sc, systq, &sc->mac_ctxt_task);
}

void ItlIwx::
iwx_updateedca(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWX_FLAG_STA_ACTIVE))
        that->iwx_add_task(sc, systq, &sc->mac_ctxt_task);
}

void ItlIwx::
iwx_updatedtim(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWX_FLAG_STA_ACTIVE))
        that->iwx_add_task(sc, systq, &sc->mac_ctxt_task);
}


void ItlIwx::
iwx_ba_task(void *arg)
{
    struct iwx_softc *sc = (struct iwx_softc *)arg;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_ba_task(arg0);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;

    struct ieee80211_node *ni = ic->ic_bss;
    struct ieee80211_tx_ba *ba;
    struct iwx_tx_ring *ring;
    int s = splnet();
    int generation = sc->sc_generation;
    int err = 0;
    int qid = 0;
    int tid;

        if (sc->sc_flags & IWX_FLAG_SHUTDOWN || ic->ic_state != IEEE80211_S_RUN ||
        sc->ns_nstate != IEEE80211_S_RUN) {
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }

    for (tid = 0; tid < IWX_MAX_TID_COUNT; tid++) {
        if (sc->sc_flags & IWX_FLAG_SHUTDOWN || ic->ic_state != IEEE80211_S_RUN ||
            sc->ns_nstate != IEEE80211_S_RUN)
            break;
        if (sc->sc_use_mld_api && (sc->ba_rx.stop_tidmask & (1 << tid))) {
            // A new ADDBA can arrive before a queued DELBA is processed.
            sc->ba_rx.stop_tidmask &= ~(1 << tid);
            const int stopError = that->iwx_sta_rx_agg(sc, ni, tid, 0, 0, 0, 0);
            if (generation != sc->sc_generation) {
                splx(s);
                return;
            }
            if (stopError) {
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                splx(s);
                return;
            }
            if (sc->sc_flags & IWX_FLAG_SHUTDOWN || ic->ic_state != IEEE80211_S_RUN ||
                sc->ns_nstate != IEEE80211_S_RUN)
                break;
        }
        if (sc->ba_rx.start_tidmask & (1 << tid)) {
            struct ieee80211_rx_ba *ba = &ni->ni_rx_ba[tid];
            XYLog("%s ba_rx_start tid=%d, ssn=%d\n", __FUNCTION__, tid, ba->ba_winstart);
            int err = that->iwx_sta_rx_agg(sc, ni, tid, ba->ba_winstart,
                                           ba->ba_winsize, ba->ba_timeout_val, 1);
            if (generation != sc->sc_generation) {
                splx(s);
                return;
            }
            if (err) {
                XYLogE("%s ba_rx_start tid=%d err=%d\n", __FUNCTION__, tid, err);
                if (ba->ba_state == IEEE80211_BA_REQUESTED)
                    ieee80211_addba_req_refuse(ic, ni, tid);
            }
            sc->ba_rx.start_tidmask &= ~(1 << tid);
        } else if (sc->ba_rx.stop_tidmask & (1 << tid)) {
            int err = that->iwx_sta_rx_agg(sc, ni, tid, 0, 0, 0, 0);
            if (generation != sc->sc_generation) {
                splx(s);
                return;
            }
            if (err)
                XYLogE("%s ba_rx_stop tid=%d err=%d\n", __FUNCTION__, tid, err);
            sc->ba_rx.stop_tidmask &= ~(1 << tid);
        }
    }

    for (tid = 0; tid < IWX_MAX_TID_COUNT; tid++) {
        if (sc->sc_flags & IWX_FLAG_SHUTDOWN || ic->ic_state != IEEE80211_S_RUN ||
            sc->ns_nstate != IEEE80211_S_RUN)
            break;
        if (sc->ba_tx.start_tidmask & (1 << tid)) {
            err = qid = 0;
            ba = &ni->ni_tx_ba[tid];
            XYLog("%s ba_tx_start tid=%d, ssn=%d\n", __FUNCTION__, tid, ba->ba_winstart);
            bool locked = that->iwx_nic_lock(sc);
            if (!locked) {
                err = -1;
                goto out;
            }
            if ((qid = that->iwx_tvqm_alloc_txq(sc, tid, ba->ba_winstart)) < 0) {
                err = -1;
                goto out;
            }
            ring = &sc->txq[qid];
            /* MLD reuses a data queue; keep the negotiated per-TID SSN. */
            if (!sc->sc_use_mld_api)
                ba->ba_winstart = IWX_AGG_SSN_TO_TXQ_IDX(ring->cur, ring->ring_count);
            ba->ba_winend = (ba->ba_winstart + ba->ba_winsize - 1) & 0xfff;
            ba->ba_timeout_val = 0;
            ieee80211_addba_resp_accept(ic, ni, tid);
            XYLog("%s tx queue alloc succeed qid=%d ssn=%d\n", __FUNCTION__, qid, ba->ba_winstart);
        out:
            if (locked)
                that->iwx_nic_unlock(sc);
            if (generation != sc->sc_generation) {
                splx(s);
                return;
            }
            if (err)
                ieee80211_addba_resp_refuse(ic, ni, tid,
                                            IEEE80211_STATUS_UNSPECIFIED);
            sc->ba_tx.start_tidmask &= ~(1 << tid);
        }
    }

    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

/*
 * This function is called by upper layer when an ADDBA request is received
 * from another STA and before the ADDBA response is sent.
 */
int ItlIwx::
iwx_ampdu_rx_start(struct ieee80211com *ic, struct ieee80211_node *ni,
                   uint8_t tid)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (sc->sc_rx_ba_sessions >= IWX_MAX_RX_BA_SESSIONS ||
        tid >= IWX_MAX_TID_COUNT)
        return ENOSPC;

    if (ic->ic_state != IEEE80211_S_RUN)
        return ENOSPC;

    if (sc->ba_rx.start_tidmask & (1 << tid))
        return EBUSY;

    sc->ba_rx.start_tidmask |= (1 << tid);
    that->iwx_add_task(sc, iwx_ba_task_queue(sc), &sc->ba_task);

    return EBUSY;
}

/*
 * This function is called by upper layer on teardown of an HT-immediate
 * Block Ack agreement (eg. upon receipt of a DELBA frame).
 */
void ItlIwx::
iwx_ampdu_rx_stop(struct ieee80211com *ic, struct ieee80211_node *ni,
                  uint8_t tid)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (tid >= IWX_MAX_TID_COUNT || sc->ba_rx.stop_tidmask & (1 << tid))
        return;

    if (ic->ic_state != IEEE80211_S_RUN)
        return;

    sc->ba_rx.stop_tidmask |= (1 << tid);
    that->iwx_add_task(sc, iwx_ba_task_queue(sc), &sc->ba_task);
}

int ItlIwx::
iwx_ampdu_tx_start(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t tid)
{
    struct ieee80211_tx_ba *ba = &ni->ni_tx_ba[tid];
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    XYLog("%s tid=%d ssn=%d\n", __FUNCTION__, tid, ba->ba_winstart);

    if (tid < 0 || tid >= IWX_MAX_TID_COUNT) {
        XYLog("%s tx agg refused. tid=%d\n", __FUNCTION__, tid);
        return ENOSPC;
    }

    if (sc->ba_tx.start_tidmask & (1 << tid)) {
        XYLog("%s tid %d is pending to agg\n", __FUNCTION__, tid);
        return EBUSY;
    }

    sc->ba_tx.start_tidmask |= (1 << tid);
    that->iwx_add_task(sc, iwx_ba_task_queue(sc), &sc->ba_task);
    return EBUSY;
}

void ItlIwx::
iwx_ampdu_tx_stop(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t tid)
{
    struct ieee80211_tx_ba *ba = &ni->ni_tx_ba[tid];
    XYLog("%s tid=%d\n", __FUNCTION__, tid);

    if (ba->ba_state != IEEE80211_BA_AGREED) {
        return;
    }

    ic->ic_stats.is_ht_tx_ba_agreements--;
}

int ItlIwx::
iwx_binding_cmd(struct iwx_softc *sc, struct iwx_node *in, uint32_t action)
{
    if (sc->sc_use_mld_api)
        return 0;
    struct iwx_binding_cmd cmd;
    struct iwx_phy_ctxt *phyctxt = in->in_phyctxt;
    uint32_t mac_id = IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color);
    int i, err, active = (sc->sc_flags & IWX_FLAG_BINDING_ACTIVE);
    uint32_t status;

    if (action == IWX_FW_CTXT_ACTION_ADD && active) {
        XYLog("binding already added\n");
        return 0;
    }
    if (action == IWX_FW_CTXT_ACTION_REMOVE && !active) {
        XYLog("binding already removed\n");
        return 0;
    }

    if (phyctxt == NULL) /* XXX race with iwx_stop() */
        return EINVAL;

    memset(&cmd, 0, sizeof(cmd));

    cmd.id_and_color
    = htole32(IWX_FW_CMD_ID_AND_COLOR(phyctxt->id, phyctxt->color));
    cmd.action = htole32(action);
    cmd.phy = htole32(IWX_FW_CMD_ID_AND_COLOR(phyctxt->id, phyctxt->color));

    cmd.macs[0] = htole32(mac_id);
    for (i = 1; i < IWX_MAX_MACS_IN_BINDING; i++)
        cmd.macs[i] = htole32(IWX_FW_CTXT_INVALID);

    if (IEEE80211_IS_CHAN_2GHZ(phyctxt->channel) ||
        !isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT))
        cmd.lmac_id = htole32(IWX_LMAC_24G_INDEX);
    else
        cmd.lmac_id = htole32(IWX_LMAC_5G_INDEX);

    status = 0;
    err = iwx_send_cmd_pdu_status(sc, IWX_BINDING_CONTEXT_CMD, sizeof(cmd),
                                  &cmd, &status);
    if (err == 0 && status != 0)
        err = EIO;

    return err;
}

static uint8_t
iwx_get_channel_width(struct ieee80211com *ic, struct ieee80211_channel *c)
{
    uint8_t ret = IWX_PHY_VHT_CHANNEL_MODE20;
    if (ic->ic_bss == NULL || ic->ic_state < IEEE80211_S_ASSOC) {
        return ret;
    }
    switch (ic->ic_bss->ni_chw) {
        case IEEE80211_CHAN_WIDTH_20_NOHT:
        case IEEE80211_CHAN_WIDTH_20:
            return IWX_PHY_VHT_CHANNEL_MODE20;
        case IEEE80211_CHAN_WIDTH_40:
            return IWX_PHY_VHT_CHANNEL_MODE40;
        case IEEE80211_CHAN_WIDTH_80:
            return IWX_PHY_VHT_CHANNEL_MODE80;
        case IEEE80211_CHAN_WIDTH_160:
            return IWX_PHY_VHT_CHANNEL_MODE160;
        case IEEE80211_CHAN_WIDTH_320:
            return IWX_PHY_VHT_CHANNEL_MODE320;
        default:
            XYLogE("Invalid channel width=%u\n", ic->ic_bss->ni_chw);
            return ret;
    }
}

static uint8_t
iwx_get_ctrl_pos(struct ieee80211com *ic, struct ieee80211_channel *c)
{
    if (ic->ic_bss == NULL || ic->ic_state < IEEE80211_S_ASSOC || iwx_get_channel_width(ic, c) == IWX_PHY_VHT_CHANNEL_MODE20)
        return IWX_PHY_VHT_CTRL_POS_1_BELOW;

    uint16_t center_freq = ic->ic_bss->ni_eht_center_freq1 ?
        ic->ic_bss->ni_eht_center_freq1 :
        ic->ic_bss->ni_chan->ic_center_freq1;
    signed int offset = ic->ic_bss->ni_chan->ic_freq - center_freq;
    if (offset == 0)
        return IWX_PHY_VHT_CTRL_POS_1_BELOW;
    int distance = abs(offset);
    if (distance < 10 || distance > 150 || (distance - 10) % 20 != 0) {
        XYLogE("Invalid channel definition freq=%d center=%d offset=%d\n",
            ic->ic_bss->ni_chan->ic_freq, center_freq, offset);
        return IWX_PHY_VHT_CTRL_POS_1_BELOW;
    }
    uint8_t position = (distance - 10) / 20;
    position = (position & 3) | ((position & 4) << 1);
    if (offset > 0)
        position |= IWX_PHY_VHT_CTRL_POS_1_ABOVE;
    return position;
}

uint8_t
iwx_phy_context_width(struct ieee80211com *ic, struct iwx_phy_ctxt *ctxt)
{
    if (!ctxt->mld_config_valid)
        return iwx_get_channel_width(ic, ctxt->channel);
    switch (ctxt->mld_width) {
        case IEEE80211_CHAN_WIDTH_40:
            return IWX_PHY_VHT_CHANNEL_MODE40;
        case IEEE80211_CHAN_WIDTH_80:
            return IWX_PHY_VHT_CHANNEL_MODE80;
        case IEEE80211_CHAN_WIDTH_80P80:
        case IEEE80211_CHAN_WIDTH_160:
            return IWX_PHY_VHT_CHANNEL_MODE160;
        case IEEE80211_CHAN_WIDTH_320:
            return IWX_PHY_VHT_CHANNEL_MODE320;
        case IEEE80211_CHAN_WIDTH_20_NOHT:
        case IEEE80211_CHAN_WIDTH_20:
        default:
            return IWX_PHY_VHT_CHANNEL_MODE20;
    }
}

static uint8_t
iwx_phy_context_ctrl_pos(struct ieee80211com *ic, struct iwx_phy_ctxt *ctxt)
{
    struct ieee80211_channel *chan = ctxt->channel;
    uint16_t center_freq;
    int offset, distance;
    uint8_t position;

    if (!ctxt->mld_config_valid)
        return iwx_get_ctrl_pos(ic, chan);
    if (iwx_phy_context_width(ic, ctxt) == IWX_PHY_VHT_CHANNEL_MODE20)
        return IWX_PHY_VHT_CTRL_POS_1_BELOW;
    center_freq = ctxt->mld_center_freq ? ctxt->mld_center_freq :
        chan->ic_center_freq1;
    offset = chan->ic_freq - center_freq;
    if (offset == 0)
        return IWX_PHY_VHT_CTRL_POS_1_BELOW;
    distance = abs(offset);
    if (distance < 10 || distance > 150 || (distance - 10) % 20 != 0)
        return IWX_PHY_VHT_CTRL_POS_1_BELOW;
    position = (distance - 10) / 20;
    position = (position & 3) | ((position & 4) << 1);
    if (offset > 0)
        position |= IWX_PHY_VHT_CTRL_POS_1_ABOVE;
    return position;
}

int ItlIwx::
iwx_phy_ctxt_cmd_v3(struct iwx_softc *sc, struct iwx_phy_ctxt *ctxt,
    uint8_t chains_static, uint8_t chains_dynamic, uint32_t action,
    uint32_t apply_time)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_phy_context_cmd cmd;
    uint8_t active_cnt, idle_cnt;
    struct ieee80211_channel *chan = ctxt->channel;
    memset(&cmd, 0, sizeof(cmd));
    cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(ctxt->id,
                                                       ctxt->color));
    cmd.action = htole32(action);
    cmd.lmac_id = htole32(iwx_lmac_id(sc, chan));

    cmd.ci.band = IEEE80211_IS_CHAN_6GHZ(chan) ? IWX_PHY_BAND_6 :
        IEEE80211_IS_CHAN_2GHZ(chan) ? IWX_PHY_BAND_24 : IWX_PHY_BAND_5;
    cmd.ci.channel = htole32(ieee80211_chan2number(ic, chan));
    cmd.ci.width = iwx_phy_context_width(ic, ctxt);
    cmd.ci.ctrl_pos = iwx_phy_context_ctrl_pos(ic, ctxt);
    if (iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD, 5))
        cmd.secondary_ctrl_chnl_loc = cmd.ci.ctrl_pos ^
            IWX_PHY_VHT_CTRL_POS_1_ABOVE;

    XYLog("%s: 2ghz=%d, channel=%d, channel_width=%d pos=%d chains static=0x%x, dynamic=0x%x, "
          "rx_ant=0x%x, tx_ant=0x%x\n",
          __FUNCTION__,
          cmd.ci.band,
          cmd.ci.channel,
          cmd.ci.width,
          cmd.ci.ctrl_pos,
          chains_static,
          chains_dynamic,
          iwx_fw_valid_rx_ant(sc),
          iwx_fw_valid_tx_ant(sc));

    idle_cnt = chains_static;
    active_cnt = chains_dynamic;

    /* In scenarios where we only ever use a single-stream rates,
     * i.e. legacy 11b/g/a associations, single-stream APs or even
     * static SMPS, enable both chains to get diversity, improving
     * the case where we're far enough from the AP that attenuation
     * between the two antennas is sufficiently different to impact
     * performance.
     */
    if (active_cnt == 1 && iwx_num_of_ant(iwx_fw_valid_rx_ant(sc)) != 1) {
        idle_cnt = 2;
        active_cnt = 2;
    }

    cmd.rxchain_info = htole32(iwx_fw_valid_rx_ant(sc) <<
                               IWX_PHY_RX_CHAIN_VALID_POS);
    cmd.rxchain_info |= htole32(idle_cnt << IWX_PHY_RX_CHAIN_CNT_POS);
    cmd.rxchain_info |= htole32(active_cnt <<
                                IWX_PHY_RX_CHAIN_MIMO_CNT_POS);
    // v4 reserves the word. v5 assigns the low half to SBB and v6 adds
    // the puncture mask in the high half. Do not copy RX chain bits there.
    if (iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD, 4))
        cmd.rxchain_info = 0;
    if (ctxt->mld_config_valid && ctxt->mld_puncture && action != IWX_FW_CTXT_ACTION_REMOVE &&
        iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD, 6)) {
        if (chan->ic_reg_flags & (IEEE80211_CHAN_NO_EHT | IEEE80211_CHAN_NO_PUNCTURE))
            return EACCES;
        cmd.puncture_mask = htole16(ctxt->mld_puncture);
    }
    const int generation = sc->sc_generation;
    int err = iwx_send_cmd_pdu(sc, IWX_PHY_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err || action == IWX_FW_CTXT_ACTION_REMOVE ||
        iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_MLD_RLC_CONFIG_CMD) != 2)
        return err;
    return iwx_send_rlc_v2(sc, ctxt->id, idle_cnt, active_cnt);
}

int ItlIwx::
iwx_send_rlc_v2(struct iwx_softc *sc, uint32_t phy_id, unsigned idle_cnt, unsigned active_cnt)
{
    struct {
        uint32_t phy_id;
        uint32_t rx_chain_info;
        uint32_t rlc_reserved;
        uint32_t sad[4];
        uint8_t flags;
        uint8_t reserved[3];
    } __packed rlc = {};
    static_assert(sizeof(rlc) == 32, "MLD RLC v2 command size");
    rlc.phy_id = htole32(phy_id);
    rlc.rx_chain_info = htole32((iwx_fw_valid_rx_ant(sc) << IWX_PHY_RX_CHAIN_VALID_POS) |
        (idle_cnt << IWX_PHY_RX_CHAIN_CNT_POS) |
        (active_cnt << IWX_PHY_RX_CHAIN_MIMO_CNT_POS));
    return iwx_send_cmd_pdu(sc, iwx_cmd_id(IWX_MLD_RLC_CONFIG_CMD, IWX_DATA_PATH_GROUP, 2),
                          0, sizeof(rlc), &rlc);
}

int ItlIwx::
iwx_phy_ctxt_cmd_uhb(struct iwx_softc *sc, struct iwx_phy_ctxt *ctxt,
    uint8_t chains_static, uint8_t chains_dynamic, uint32_t action,
    uint32_t apply_time)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_phy_context_cmd_uhb cmd;
    uint8_t active_cnt, idle_cnt;
    struct ieee80211_channel *chan = ctxt->channel;
    memset(&cmd, 0, sizeof(cmd));
    cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(ctxt->id,
                                                       ctxt->color));
    cmd.action = htole32(action);
    cmd.apply_time = htole32(apply_time);

    cmd.ci.band = IEEE80211_IS_CHAN_6GHZ(chan) ? IWX_PHY_BAND_6 :
        IEEE80211_IS_CHAN_2GHZ(chan) ? IWX_PHY_BAND_24 : IWX_PHY_BAND_5;
    cmd.ci.channel = htole32(ieee80211_chan2number(ic, chan));
    cmd.ci.width = iwx_phy_context_width(ic, ctxt);
    cmd.ci.ctrl_pos = iwx_phy_context_ctrl_pos(ic, ctxt);

    XYLog("%s: [%s:%s] 2ghz=%d, channel=%d, channel_width=%d pos=%d chains static=0x%x, dynamic=0x%x, "
          "rx_ant=0x%x, tx_ant=0x%x\n",
          __FUNCTION__,
          ic->ic_bss == NULL ? "" : (const char *)ic->ic_bss->ni_essid,
          ic->ic_bss == NULL ? "" : ether_sprintf(ic->ic_bss->ni_bssid),
          cmd.ci.band,
          cmd.ci.channel,
          cmd.ci.width,
          cmd.ci.ctrl_pos,
          chains_static,
          chains_dynamic,
          iwx_fw_valid_rx_ant(sc),
          iwx_fw_valid_tx_ant(sc));

    idle_cnt = chains_static;
    active_cnt = chains_dynamic;

    cmd.rxchain_info = htole32(iwx_fw_valid_rx_ant(sc) <<
                               IWX_PHY_RX_CHAIN_VALID_POS);
    cmd.rxchain_info |= htole32(idle_cnt << IWX_PHY_RX_CHAIN_CNT_POS);
    cmd.rxchain_info |= htole32(active_cnt <<
                                IWX_PHY_RX_CHAIN_MIMO_CNT_POS);
    cmd.txchain_info = htole32(iwx_fw_valid_tx_ant(sc));
    return iwx_send_cmd_pdu(sc, IWX_PHY_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
}

int ItlIwx::
iwx_phy_ctxt_cmd(struct iwx_softc *sc, struct iwx_phy_ctxt *ctxt,
                 uint8_t chains_static, uint8_t chains_dynamic, uint32_t action,
                 uint32_t apply_time)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_phy_context_cmd_v1 cmd;
    uint8_t active_cnt, idle_cnt;
    struct ieee80211_channel *chan = ctxt->channel;

    if (iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP, IWX_PHY_CONTEXT_CMD, 3))
        return iwx_phy_ctxt_cmd_v3(sc, ctxt, chains_static,
                                   chains_dynamic, action, apply_time);

    /*
     * Intel increased the size of the fw_channel_info struct and neglected
     * to bump the phy_context_cmd struct, which contains an fw_channel_info
     * member in the middle.
     * To keep things simple we use a separate function to handle the larger
     * variant of the phy context command.
     */
    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_ULTRA_HB_CHANNELS))
        return iwx_phy_ctxt_cmd_uhb(sc, ctxt, chains_static,
                                    chains_dynamic, action, apply_time);

    memset(&cmd, 0, sizeof(cmd));
    cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(ctxt->id,
                                                       ctxt->color));
    cmd.action = htole32(action);
    cmd.apply_time = htole32(apply_time);

    cmd.ci.band = IEEE80211_IS_CHAN_6GHZ(chan) ? IWX_PHY_BAND_6 :
        IEEE80211_IS_CHAN_2GHZ(chan) ? IWX_PHY_BAND_24 : IWX_PHY_BAND_5;
    cmd.ci.channel = ieee80211_chan2number(ic, chan);
    cmd.ci.width = iwx_phy_context_width(ic, ctxt);
    cmd.ci.ctrl_pos = iwx_phy_context_ctrl_pos(ic, ctxt);

    idle_cnt = chains_static;
    active_cnt = chains_dynamic;
    cmd.rxchain_info = htole32(iwx_fw_valid_rx_ant(sc) <<
                               IWX_PHY_RX_CHAIN_VALID_POS);
    cmd.rxchain_info |= htole32(idle_cnt << IWX_PHY_RX_CHAIN_CNT_POS);
    cmd.rxchain_info |= htole32(active_cnt <<
                                IWX_PHY_RX_CHAIN_MIMO_CNT_POS);
    cmd.txchain_info = htole32(iwx_fw_valid_tx_ant(sc));

    return iwx_send_cmd_pdu(sc, IWX_PHY_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
}


// Apply the new MAC address from ac_enaddr without restarting the firmware
// while no MAC/station context is active (#130).
IOReturn ItlIwx::
applyMacAddress()
{
    IOWorkLoop *loop = getMainWorkLoop();
    IOCommandGate *gate = getMainCommandGate();
    if (!loop || !gate)
        return kIOReturnUnsupported;
    if (!loop->inGate())
        return gate->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                return static_cast<ItlIwx *>(arg0)->applyMacAddress();
            }, this);

    struct iwx_softc *sc = &com;
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    if (!(ifp->if_flags & IFF_RUNNING) || ic->ic_state > IEEE80211_S_SCAN ||
        (sc->sc_flags & (IWX_FLAG_MAC_ACTIVE | IWX_FLAG_STA_ACTIVE |
                         IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN | IWX_FLAG_RFKILL)))
        return kIOReturnUnsupported;

    IEEE80211_ADDR_COPY(ic->ic_myaddr, ((struct arpcom *)ifp)->ac_enaddr);
    return kIOReturnSuccess;
}

void ItlIwx::
iwx_mcc_update(struct iwx_softc *sc, struct iwx_mcc_chub_notif *notif)
{
   struct ieee80211com *ic = &sc->sc_ic;
   struct _ifnet *ifp = IC2IFP(ic);

    snprintf(sc->sc_fw_mcc, sizeof(sc->sc_fw_mcc), "%c%c",
             (le16toh(notif->mcc) & 0xff00) >> 8, le16toh(notif->mcc) & 0xff);
    sc->sc_fw_mcc_int = notif->mcc;
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwareMCC", sc->sc_fw_mcc);
    if (!sc->sc_mcc_fixed && notif->source_id != IWX_MCC_SOURCE_MCC_API &&
        iwx_resolved_mcc(sc->sc_fw_mcc)) {
        memcpy(sc->sc_mcc_last, sc->sc_fw_mcc, sizeof(sc->sc_mcc_last));
        sc->sc_mcc_last_source = notif->source_id;
        sc->sc_mcc_last_valid = 1;
    }

    if (ifp->if_flags & IFF_DEBUG) {
        DPRINTFN(3, ("%s: firmware has detected regulatory domain '%s' "
               "(0x%x)\n", DEVNAME(sc), sc->sc_fw_mcc, le16toh(notif->mcc)));
    }
}

void ItlIwx::
iwx_mac_ctxt_cmd_common(struct iwx_softc *sc, struct iwx_node *in,
                        struct iwx_mac_ctx_cmd *cmd, uint32_t action)
{
#define IWX_EXP2(x)    ((1 << (x)) - 1)    /* CWmin = 2^ECWmin - 1 */
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    int cck_ack_rates, ofdm_ack_rates;
    int i;

    cmd->id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id,
                                                        in->in_color));
    cmd->action = htole32(action);

    if (action == IWX_FW_CTXT_ACTION_REMOVE)
        return;

    if (ic->ic_opmode == IEEE80211_M_MONITOR)
        cmd->mac_type = htole32(IWX_FW_MAC_TYPE_LISTENER);
    else if (ic->ic_opmode == IEEE80211_M_STA)
        cmd->mac_type = htole32(IWX_FW_MAC_TYPE_BSS_STA);
    else
        panic("unsupported operating mode %d\n", ic->ic_opmode);
    cmd->tsf_id = htole32(IWX_TSF_ID_A);

    IEEE80211_ADDR_COPY(cmd->node_addr, ic->ic_myaddr);
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        IEEE80211_ADDR_COPY(cmd->bssid_addr, etherbroadcastaddr);
        return;
    }

    IEEE80211_ADDR_COPY(cmd->bssid_addr, in->in_macaddr);
    iwx_ack_rates(sc, in, &cck_ack_rates, &ofdm_ack_rates);
    cmd->cck_rates = htole32(cck_ack_rates);
    cmd->ofdm_rates = htole32(ofdm_ack_rates);

    cmd->cck_short_preamble
    = htole32((ic->ic_flags & IEEE80211_F_SHPREAMBLE)
              ? IWX_MAC_FLG_SHORT_PREAMBLE : 0);
    cmd->short_slot
    = htole32((ic->ic_flags & IEEE80211_F_SHSLOT)
              ? IWX_MAC_FLG_SHORT_SLOT : 0);

    for (i = 0; i < EDCA_NUM_AC; i++) {
        struct ieee80211_edca_ac_params *ac = &ic->ic_edca_ac[i];
        int txf = iwx_ac_to_tx_fifo[i];
        uint8_t ucode_ac = iwx_mvm_mac80211_ac_to_ucode_ac((enum ieee80211_edca_ac)i);

        cmd->ac[ucode_ac].cw_min = htole16(IWX_EXP2(ac->ac_ecwmin));
        cmd->ac[ucode_ac].cw_max = htole16(IWX_EXP2(ac->ac_ecwmax));
        cmd->ac[ucode_ac].aifsn = ac->ac_aifsn;
        cmd->ac[ucode_ac].fifos_mask = (1 << txf);
        cmd->ac[ucode_ac].edca_txop = htole16(ac->ac_txoplimit * 32);
    }
    if (ni->ni_flags & IEEE80211_NODE_QOS)
        cmd->qos_flags |= htole32(IWX_MAC_QOS_FLG_UPDATE_EDCA);

    if (ni->ni_flags & IEEE80211_NODE_HT) {
        enum ieee80211_htprot htprot =
        (enum ieee80211_htprot)(ni->ni_htop1 & IEEE80211_HTOP1_PROT_MASK);

        /* The fw does not distinguish between ht and fat */
        uint32_t ht_flag = IWX_MAC_PROT_FLG_HT_PROT | IWX_MAC_PROT_FLG_FAT_PROT;

        /*
         * See section 9.23.3.1 of IEEE 80211-2012.
         * Nongreenfield HT STAs Present is not supported.
         */
        switch (htprot) {
            case IEEE80211_HTPROT_NONE:
                break;
            case IEEE80211_HTPROT_NONMEMBER:
            case IEEE80211_HTPROT_NONHT_MIXED:
                cmd->protection_flags = htole32(ht_flag);
                break;
            case IEEE80211_HTPROT_20MHZ:
                /* Protect when channel wider than 20MHz */
                if (ni->ni_chw > IEEE80211_CHAN_WIDTH_20)
                    cmd->protection_flags = htole32(ht_flag);
                break;
            default:
                XYLogE("Illegal protection mode %d\n", htprot);
                break;
        }

    }
    if (ni->ni_chw != IEEE80211_CHAN_WIDTH_20_NOHT)
        cmd->qos_flags |= htole32(IWX_MAC_QOS_FLG_TGN);
    if (ic->ic_flags & IEEE80211_F_USEPROT)
        cmd->protection_flags |= htole32(IWX_MAC_PROT_FLG_TGG_PROTECT);

    cmd->filter_flags = htole32(IWX_MAC_FILTER_ACCEPT_GRP);
#undef IWX_EXP2
}

void ItlIwx::
iwx_mac_ctxt_cmd_fill_sta(struct iwx_softc *sc, struct iwx_node *in,
                          struct iwx_mac_data_sta *sta, int assoc)
{
    struct ieee80211_node *ni = &in->in_ni;
    uint64_t dtim_off;
    uint64_t tsf;

    dtim_off = (uint64_t)ni->ni_dtimcount * ni->ni_intval * IEEE80211_DUR_TU;
    memcpy(&tsf, ni->ni_tstamp, sizeof(tsf));
    tsf = letoh64(tsf);

    sta->is_assoc = htole32(assoc);
    sta->dtim_time = htole32((uint32_t)(ni->ni_rstamp + dtim_off));
    sta->dtim_tsf = htole64(tsf + dtim_off);
    sta->bi = htole32(ni->ni_intval);
    sta->bi_reciprocal = htole32(iwx_reciprocal(ni->ni_intval));
    sta->dtim_interval = htole32(ni->ni_intval * ni->ni_dtimperiod);
    sta->dtim_reciprocal = htole32(iwx_reciprocal(sta->dtim_interval));
    sta->listen_interval = htole32(10);
    sta->assoc_id = htole32(ni->ni_associd);
    sta->assoc_beacon_arrive_time = htole32(ni->ni_rstamp);
}

int ItlIwx::
iwx_mac_ctxt_cmd(struct iwx_softc *sc, struct iwx_node *in, uint32_t action,
                 int assoc)
{
    if (sc->sc_use_mld_api)
        return iwx_mld_mac_ctxt_cmd(sc, in, action, assoc);
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    struct iwx_mac_ctx_cmd cmd;
    int active = (sc->sc_flags & IWX_FLAG_MAC_ACTIVE);

    if (action == IWX_FW_CTXT_ACTION_ADD && active) {
        XYLog("MAC already added\n");
        return 0;
    }
    if (action == IWX_FW_CTXT_ACTION_REMOVE && !active) {
        XYLog("MAC already removed\n");
        return 0;
    }

    memset(&cmd, 0, sizeof(cmd));

    iwx_mac_ctxt_cmd_common(sc, in, &cmd, action);

    if (action == IWX_FW_CTXT_ACTION_REMOVE) {
        return iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0,
                                sizeof(cmd), &cmd);
    }

    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        cmd.filter_flags |= htole32(IWX_MAC_FILTER_IN_PROMISC |
                                    IWX_MAC_FILTER_IN_CONTROL_AND_MGMT |
                                    IWX_MAC_FILTER_ACCEPT_GRP |
                                    IWX_MAC_FILTER_IN_BEACON |
                                    IWX_MAC_FILTER_IN_PROBE_REQUEST |
                                    IWX_MAC_FILTER_IN_CRC32);
    } else if (!assoc || !ni->ni_associd || !ni->ni_dtimperiod)
    /*
     * Allow beacons to pass through as long as we are not
     * associated or we do not have dtim period information.
     */
        cmd.filter_flags |= htole32(IWX_MAC_FILTER_IN_BEACON);
    else
        iwx_mac_ctxt_cmd_fill_sta(sc, in, &cmd.sta, assoc);

    if (ni->ni_flags & IEEE80211_NODE_HE) {
        cmd.filter_flags |= htole32(IWX_MAC_FILTER_IN_11AX);
    }
    // AWDL action frames are not addressed to our BSS.
    if (ic->ic_awdl_action_handler)
        cmd.filter_flags |= htole32(IWX_MAC_FILTER_IN_CONTROL_AND_MGMT);

    return iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
}

int ItlIwx::
iwx_clear_statistics(struct iwx_softc *sc)
{
    struct iwx_statistics_cmd scmd = {
        .flags = htole32(IWX_STATISTICS_FLG_CLEAR)
    };
    // v15 reports operational statistics asynchronously, with an empty command reply.
    return iwx_send_cmd_pdu(sc, IWX_STATISTICS_CMD, 0, sizeof(scmd), &scmd);
}

int ItlIwx::
iwx_update_quotas(struct iwx_softc *sc, struct iwx_node *in, int running)
{
    struct iwx_time_quota_cmd cmd;
    int i, idx, num_active_macs, quota, quota_rem;
    int colors[IWX_MAX_BINDINGS] = { -1, -1, -1, -1, };
    int n_ifs[IWX_MAX_BINDINGS] = {0, };
    uint16_t id;

    memset(&cmd, 0, sizeof(cmd));

    /* currently, PHY ID == binding ID */
    if (in && in->in_phyctxt) {
        id = in->in_phyctxt->id;
        KASSERT(id < IWX_MAX_BINDINGS, "id < IWX_MAX_BINDINGS");
        colors[id] = in->in_phyctxt->color;
        if (running)
            n_ifs[id] = 1;
    }
    if (sc->sc_sap.stack && sc->sc_sap.phy.channel) {
        id = sc->sc_sap.phy.id;
        colors[id] = sc->sc_sap.phy.color;
        n_ifs[id] = sc->sc_sap.active ? 1 : 0;
    }

    /*
     * The FW's scheduling session consists of
     * IWX_MAX_QUOTA fragments. Divide these fragments
     * equally between all the bindings that require quota
     */
    num_active_macs = 0;
    for (i = 0; i < IWX_MAX_BINDINGS; i++) {
        cmd.quotas[i].id_and_color = htole32(IWX_FW_CTXT_INVALID);
        num_active_macs += n_ifs[i];
    }

    quota = 0;
    quota_rem = 0;
    if (num_active_macs) {
        quota = IWX_MAX_QUOTA / num_active_macs;
        quota_rem = IWX_MAX_QUOTA % num_active_macs;
    }

    for (idx = 0, i = 0; i < IWX_MAX_BINDINGS; i++) {
        if (colors[i] < 0)
            continue;

        cmd.quotas[idx].id_and_color =
        htole32(IWX_FW_CMD_ID_AND_COLOR(i, colors[i]));

        if (n_ifs[i] <= 0) {
            cmd.quotas[idx].quota = htole32(0);
            cmd.quotas[idx].max_duration = htole32(0);
        } else {
            cmd.quotas[idx].quota = htole32(quota * n_ifs[i]);
            cmd.quotas[idx].max_duration = htole32(0);
        }
        idx++;
    }

    /* Give the remainder of the session to the first binding */
    cmd.quotas[0].quota = htole32(le32toh(cmd.quotas[0].quota) + quota_rem);

    return iwx_send_cmd_pdu(sc, IWX_TIME_QUOTA_CMD, 0,
                            sizeof(cmd), &cmd);
}

void ItlIwx::
iwx_add_task(struct iwx_softc *sc, struct taskq *taskq, struct task *task)
{
    XYLog("%s %s\n", __FUNCTION__, task->name);
    int s = splnet();

    if (sc->sc_flags & IWX_FLAG_SHUTDOWN) {
        XYLog("%s %s sc->sc_flags & IWX_FLAG_SHUTDOWN\n", __FUNCTION__, task->name);
        splx(s);
        return;
    }

    //    refcnt_take(&sc->task_refs);
    if (!task_add(taskq, task)) {
        //        refcnt_rele_wake(&sc->task_refs);
    }
    splx(s);
}

void ItlIwx::
iwx_del_task(struct iwx_softc *sc, struct taskq *taskq, struct task *task)
{
    XYLog("%s %s\n", __FUNCTION__, task->name);
    if (task_del(taskq, task)) {
        //        refcnt_rele(&sc->task_refs);
    }
}

uint64_t iwx_uptime_us()

{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

int ItlIwx::
iwx_enable_mgmt_queue(struct iwx_softc *sc, int sta_id)
{
    // Other interfaces may already own the first data queue when STA joins.
    const int generation = sc->sc_generation;
    const uint32_t size = iwx_tvqm_queue_size(sc);
    const int qid = iwx_tvqm_enable_txq(sc, IWX_MGMT_TID, 0, size, sta_id);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (qid < 0)
        return -qid;
    sc->first_data_qid = qid;
    // No completion will clear OACTIVE after the old management ring is reset.
    if (sc->qfullmsk.empty())
        ifq_clr_oactive(&sc->sc_ic.ic_if.if_snd);

    return 0;
}

int ItlIwx::
iwx_phy_ctxt_update(struct iwx_softc *sc, struct iwx_phy_ctxt *phyctxt,
                    struct ieee80211_channel *chan, uint8_t chains_static,
                    uint8_t chains_dynamic, uint32_t apply_time)
{
    auto next = *phyctxt;
    next.channel = chan;
    return iwx_phy_ctxt_apply(sc, phyctxt, next, chains_static, chains_dynamic, apply_time);
}

int ItlIwx::
iwx_phy_ctxt_apply(struct iwx_softc *sc, struct iwx_phy_ctxt *phy, struct iwx_phy_ctxt next,
                   uint8_t chains_static, uint8_t chains_dynamic, uint32_t apply_time)
{
    const int generation = sc->sc_generation;
    const uint32_t bands = IEEE80211_CHAN_2GHZ | IEEE80211_CHAN_5GHZ | IEEE80211_CHAN_6GHZ;
    const bool replace = isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_BINDING_CDB_SUPPORT) &&
        (phy->channel->ic_flags & bands) != (next.channel->ic_flags & bands);
    auto send = [&](iwx_phy_ctxt *ctxt, uint32_t action) {
        return iwx_phy_ctxt_cmd(sc, ctxt, chains_static, chains_dynamic, action, apply_time);
    };
    if (replace) {
        int err = send(phy, IWX_FW_CTXT_ACTION_REMOVE);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
    }
    const int err = send(&next, replace ? IWX_FW_CTXT_ACTION_ADD : IWX_FW_CTXT_ACTION_MODIFY);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err) {
        *phy = next;
        return 0;
    }
    if (replace) {
        const int restore = send(phy, IWX_FW_CTXT_ACTION_ADD);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (restore)
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }
    return err;
}

/*
 * Aging and idle timeouts for the different possible scenarios
 * in default configuration
 */
static const uint32_t
iwx_sf_full_timeout_def[IWX_SF_NUM_SCENARIO][IWX_SF_NUM_TIMEOUT_TYPES] = {
    {
        htole32(IWX_SF_SINGLE_UNICAST_AGING_TIMER_DEF),
        htole32(IWX_SF_SINGLE_UNICAST_IDLE_TIMER_DEF)
    },
    {
        htole32(IWX_SF_AGG_UNICAST_AGING_TIMER_DEF),
        htole32(IWX_SF_AGG_UNICAST_IDLE_TIMER_DEF)
    },
    {
        htole32(IWX_SF_MCAST_AGING_TIMER_DEF),
        htole32(IWX_SF_MCAST_IDLE_TIMER_DEF)
    },
    {
        htole32(IWX_SF_BA_AGING_TIMER_DEF),
        htole32(IWX_SF_BA_IDLE_TIMER_DEF)
    },
    {
        htole32(IWX_SF_TX_RE_AGING_TIMER_DEF),
        htole32(IWX_SF_TX_RE_IDLE_TIMER_DEF)
    },
};

/*
 * Aging and idle timeouts for the different possible scenarios
 * in single BSS MAC configuration.
 */
static const uint32_t
iwx_sf_full_timeout[IWX_SF_NUM_SCENARIO][IWX_SF_NUM_TIMEOUT_TYPES] = {
    {
        htole32(IWX_SF_SINGLE_UNICAST_AGING_TIMER),
        htole32(IWX_SF_SINGLE_UNICAST_IDLE_TIMER)
    },
    {
        htole32(IWX_SF_AGG_UNICAST_AGING_TIMER),
        htole32(IWX_SF_AGG_UNICAST_IDLE_TIMER)
    },
    {
        htole32(IWX_SF_MCAST_AGING_TIMER),
        htole32(IWX_SF_MCAST_IDLE_TIMER)
    },
    {
        htole32(IWX_SF_BA_AGING_TIMER),
        htole32(IWX_SF_BA_IDLE_TIMER)
    },
    {
        htole32(IWX_SF_TX_RE_AGING_TIMER),
        htole32(IWX_SF_TX_RE_IDLE_TIMER)
    },
};

void ItlIwx::
iwx_fill_sf_command(struct iwx_softc *sc, struct iwx_sf_cfg_cmd *sf_cmd,
                    struct ieee80211_node *ni)
{
    int i, j, watermark;

    sf_cmd->watermark[IWX_SF_LONG_DELAY_ON] = htole32(IWX_SF_W_MARK_SCAN);

    /*
     * If we are in association flow - check antenna configuration
     * capabilities of the AP station, and choose the watermark accordingly.
     */
    if (ni) {
        if (ni->ni_flags & IEEE80211_NODE_HT || ni->ni_flags & IEEE80211_NODE_VHT || ni->ni_flags & IEEE80211_NODE_HE) {
            if (ni->ni_rxmcs[1] != 0)
                watermark = IWX_SF_W_MARK_MIMO2;
            else
                watermark = IWX_SF_W_MARK_SISO;
        } else {
            watermark = IWX_SF_W_MARK_LEGACY;
        }
        /* default watermark value for unassociated mode. */
    } else {
        watermark = IWX_SF_W_MARK_MIMO2;
    }
    sf_cmd->watermark[IWX_SF_FULL_ON] = htole32(watermark);

    for (i = 0; i < IWX_SF_NUM_SCENARIO; i++) {
        for (j = 0; j < IWX_SF_NUM_TIMEOUT_TYPES; j++) {
            sf_cmd->long_delay_timeouts[i][j] =
            htole32(IWX_SF_LONG_DELAY_AGING_TIMER);
        }
    }

    if (ni) {
        memcpy(sf_cmd->full_on_timeouts, iwx_sf_full_timeout,
               sizeof(iwx_sf_full_timeout));
    } else {
        memcpy(sf_cmd->full_on_timeouts, iwx_sf_full_timeout_def,
               sizeof(iwx_sf_full_timeout_def));
    }

}

int ItlIwx::
iwx_sf_config(struct iwx_softc *sc, int new_state)
{
    if (iwx_fw_has_api(sc, IWX_UCODE_TLV_API_SMART_FIFO_OFFLOAD))
        return 0;
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_sf_cfg_cmd sf_cmd = {
        .state = htole32(new_state),
    };
    int err = 0;

    switch (new_state) {
        case IWX_SF_UNINIT:
        case IWX_SF_INIT_OFF:
            iwx_fill_sf_command(sc, &sf_cmd, NULL);
            break;
        case IWX_SF_FULL_ON:
            iwx_fill_sf_command(sc, &sf_cmd, ic->ic_bss);
            break;
        default:
            return EINVAL;
    }

    err = iwx_send_cmd_pdu(sc, IWX_REPLY_SF_CFG_CMD, IWX_CMD_ASYNC,
                           sizeof(sf_cmd), &sf_cmd);
    return err;
}

int ItlIwx::
iwx_bt_station(struct iwx_softc *sc, const struct ieee80211_node *station)
{
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        return 0;
    const auto mask = ItlBtCoex::primaryMask(station);
    if (sc->sc_bt_primary_mask == mask)
        return 0;
    const int generation = sc->sc_generation;
    ItlBtCoex::Channels cmd = {};
    cmd.primary = htole64(mask);
    const int error = iwx_send_cmd_pdu(sc, IWX_BT_COEX_CI, 0, sizeof(cmd), &cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (error)
        XYLogE("%s: Bluetooth channel inhibition command failed (%d)\n", __FUNCTION__, error);
    else
        sc->sc_bt_primary_mask = mask;
    return 0;
}

int ItlIwx::
iwx_send_bt_init_conf(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_bt_coex_cmd bt_cmd;

    // AX API 89 uses LINK_CONFIG but still reports the MVM Bluetooth profile.
    const bool mldCoex = iwx_lookup_notif_ver(sc, IWX_BT_COEX_GROUP, IWX_BT_COEX_PROFILE_NOTIF) == 1;
    uint32_t modules = IWX_BT_COEX_HIGH_BAND_RET;
    if (mldCoex || isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_BT_MPLUT_SUPPORT))
        modules |= IWX_BT_COEX_MPLUT_ENABLED;
    if (!mldCoex)
        modules |= IWX_BT_COEX_SYNC2SCO_ENABLED;
    if (sc->sc_sap.active && sc->sc_sap.channel <= 14)
        modules |= IWX_BT_COEX_CORUN_ENABLED;
    bt_cmd.mode = htole32(IWX_BT_COEX_NW);
    bt_cmd.enabled_modules = htole32(modules);
    XYLog("%s: mode=%u modules=0x%x\n", __FUNCTION__,
          IWX_BT_COEX_NW, modules);

    return iwx_send_cmd_pdu(sc, IWX_BT_CONFIG, 0, sizeof(bt_cmd),
                            &bt_cmd);
}

int ItlIwx::
iwx_send_soc_conf(struct iwx_softc *sc)
{
   struct iwx_soc_configuration_cmd cmd;
   int err;
   uint32_t cmd_id, flags = 0;

   memset(&cmd, 0, sizeof(cmd));

   /*
    * In VER_1 of this command, the discrete value is considered
    * an integer; In VER_2, it's a bitmask.  Since we have only 2
    * values in VER_1, this is backwards-compatible with VER_2,
    * as long as we don't set any other flag bits.
    */
   if (!sc->sc_integrated)
       flags = IWX_SOC_CONFIG_CMD_FLAGS_DISCRETE;
   else if (sc->sc_ltr_delay != IWX_SOC_FLAGS_LTR_APPLY_DELAY_NONE)
       flags |= u32_encode_bits(sc->sc_ltr_delay, IWX_SOC_FLAGS_LTR_APPLY_DELAY_MASK);
   if (sc->sc_low_latency_xtal &&
       iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC, 2))
       flags |= IWX_SOC_CONFIG_CMD_FLAGS_LOW_LATENCY;
   cmd.flags = htole32(flags);

   cmd.latency = htole32(sc->sc_xtal_latency);

   cmd_id = iwx_cmd_id(IWX_SOC_CONFIGURATION_CMD, IWX_SYSTEM_GROUP, 0);
   err = iwx_send_cmd_pdu(sc, cmd_id, 0, sizeof(cmd), &cmd);
   if (err)
       XYLogE("%s: failed to set soc latency: %d\n", DEVNAME(sc), err);
   return err;
}

struct iwx_mcc_response_view {
    uint32_t status;
    uint16_t mcc;
    uint32_t cap;
    uint16_t time;
    uint16_t geo_info;
    uint8_t source_id;
    uint32_t n_channels;
    const uint32_t *channels;
    bool header_valid;
};

static uint8_t
iwx_mcc_response_version_for_parse(uint8_t response_version)
{
    return response_version == IWX_FW_CMD_VER_UNKNOWN ? 0 : response_version;
}

static int
iwx_parse_mcc_update_response(const struct iwx_rx_packet *pkt,
                              uint8_t response_version, bool v4_supported,
                              struct iwx_mcc_response_view *view)
{
    size_t payload_len;

    if (!pkt || !view)
        return EIO;

    payload_len = iwx_rx_packet_payload_len(pkt);
    if (response_version >= 8) {
        const struct iwx_mcc_update_resp_v8 *resp;
        size_t channels_len;

        if (payload_len < sizeof(*resp))
            return EIO;
        resp = (const struct iwx_mcc_update_resp_v8 *)pkt->data;
        view->header_valid = true;
        view->status = le32toh(resp->status);
        view->mcc = le16toh(resp->mcc);
        view->cap = le32toh(resp->cap);
        view->time = le16toh(resp->time);
        view->geo_info = le16toh(resp->geo_info);
        view->source_id = resp->source_id;
        view->n_channels = le32toh(resp->n_channels);
        channels_len = payload_len - sizeof(*resp);
        if (view->n_channels > channels_len / sizeof(resp->channels[0]) ||
            channels_len != (size_t)view->n_channels * sizeof(resp->channels[0]))
            return EIO;

        view->channels = resp->channels;
        return 0;
    }

    if (v4_supported) {
        const struct iwx_mcc_update_resp *resp;
        size_t channels_len;

        if (payload_len < sizeof(*resp))
            return EIO;
        resp = (const struct iwx_mcc_update_resp *)pkt->data;
        view->header_valid = true;
        view->status = le32toh(resp->status);
        view->mcc = le16toh(resp->mcc);
        view->cap = le16toh(resp->cap);
        view->time = le16toh(resp->time);
        view->geo_info = le16toh(resp->geo_info);
        view->source_id = resp->source_id;
        view->n_channels = le32toh(resp->n_channels);
        channels_len = payload_len - sizeof(*resp);
        if (view->n_channels > channels_len / sizeof(resp->channels[0]) ||
            channels_len != (size_t)view->n_channels * sizeof(resp->channels[0]))
            return EIO;

        view->channels = resp->channels;
        return 0;
    }

    {
        const struct iwx_mcc_update_resp_v3 *resp;
        size_t channels_len;

        if (payload_len < sizeof(*resp))
            return EIO;
        resp = (const struct iwx_mcc_update_resp_v3 *)pkt->data;
        view->header_valid = true;
        view->status = le32toh(resp->status);
        view->mcc = le16toh(resp->mcc);
        view->cap = resp->cap;
        view->time = le16toh(resp->time);
        view->geo_info = le16toh(resp->geo_info);
        view->source_id = resp->source_id;
        view->n_channels = le32toh(resp->n_channels);
        channels_len = payload_len - sizeof(*resp);
        if (view->n_channels > channels_len / sizeof(resp->channels[0]) ||
            channels_len != (size_t)view->n_channels * sizeof(resp->channels[0]))
            return EIO;

        view->channels = resp->channels;
    }
    return 0;
}

static bool
iwx_mcc_profile_changed(uint32_t status)
{
    return status == IWX_MCC_RESP_NEW_CHAN_PROFILE ||
        status == IWX_MCC_RESP_ILLEGAL || status == IWX_MCC_RESP_TEST_MODE_ACTIVE;
}

static bool
iwx_mcc_profile_needs_apply(const iwx_softc *sc, const iwx_mcc_response_view &response)
{
    if (!sc->sc_mcc_profile_synced || iwx_mcc_profile_changed(response.status) ||
        sc->sc_mcc_profile_cap != response.cap || le16toh(sc->sc_fw_mcc_int) != response.mcc)
        return true;

    // Check the effective table even for SAME, including a truncated tail.
    int count;
    const auto *numbers = iwx_channel_numbers(sc, count);
    for (int i = 0; i < count; ++i) {
        const uint16_t flags = unsigned(i) < response.n_channels ?
            iwx_profile_flags(sc, i, le32toh(response.channels[i])) : 0;
        if (sc->sc_chan_nvm_flags[iwx_profile_index(i, numbers[i])] != flags)
            return true;
    }
    return false;
}

static int
iwx_validate_mcc_profile(const iwx_softc *sc, const struct iwx_mcc_response_view *view)
{
    if (!view->n_channels || view->n_channels > IWX_NUM_CHANNELS_V3)
        return EIO;
    int count;
    iwx_channel_numbers(sc, count);
    for (int i = 0; i < count && unsigned(i) < view->n_channels; ++i)
        if (iwx_profile_flags(sc, i, le32toh(view->channels[i])))
            return 0;
    return EIO;
}

int ItlIwx::
iwx_send_update_mcc_cmd(struct iwx_softc *sc, const char *alpha2,
                        uint8_t sourceId, bool manual)
{
    if (!getMainWorkLoop()->inGate())
        return getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *arg2, void *arg3) -> IOReturn {
                const auto request = reinterpret_cast<uintptr_t>(arg3);
                return static_cast<ItlIwx *>(arg0)->iwx_send_update_mcc_cmd(
                    static_cast<struct iwx_softc *>(arg1),
                    static_cast<const char *>(arg2),
                    static_cast<uint8_t>(request), (request >> 8) != 0);
            }, this, sc, const_cast<char *>(alpha2),
            reinterpret_cast<void *>(uintptr_t(sourceId) | (uintptr_t(manual) << 8)));

    if (sc->sc_flags & IWX_FLAG_SHUTDOWN)
        return ENXIO;
    const int generation = sc->sc_generation;
    if (sc->sc_scan_active) {
        int scanErr = iwx_scan_abort(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (scanErr)
            return scanErr;
    }

    XYLog("%s\n", __FUNCTION__);
    struct iwx_mcc_update_cmd mcc_cmd;
    struct iwx_host_cmd hcmd = {
        .data = { &mcc_cmd },
        .flags = IWX_CMD_WANT_RESP,
        .id = IWX_MCC_UPDATE_CMD,
    };
    struct iwx_rx_packet *pkt;
    uint8_t response_version;
    uint8_t parse_version;
    struct iwx_mcc_response_view response{};
    struct iwx_mcc_chub_notif notif = {};
    bool applyProfile = false;
    bool disconnect = false;
    char effectiveMcc[3] = {};
    const bool oem = manual && sourceId == IWX_MCC_SOURCE_MCC_API;
    int err;

    response_version = iwx_lookup_notif_ver(sc, IWX_LONG_GROUP,
                                             IWX_MCC_UPDATE_CMD);
    parse_version = iwx_mcc_response_version_for_parse(response_version);

    memset(&mcc_cmd, 0, sizeof(mcc_cmd));
    mcc_cmd.mcc = htole16(alpha2[0] << 8 | alpha2[1]);
    mcc_cmd.source_id =
        (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
         isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_LAR_MULTI_MCC)) ?
            sourceId : IWX_MCC_SOURCE_OLD_FW;
    if (oem) {
        if (mcc_cmd.source_id != IWX_MCC_SOURCE_MCC_API)
            return EOPNOTSUPP;
        // Intel Netwtw18 larForceMccApi uses this test key in MCC_UPDATE.
        mcc_cmd.key = htole32(0xdeadbee1);
        sc->sc_mcc_oem_attempted = true;
    }

    hcmd.len[0] = sizeof(struct iwx_mcc_update_cmd);
    hcmd.resp_pkt_len = IWX_CMD_RESP_MAX;

    err = iwx_send_cmd(sc, &hcmd);
    if (err) {
        return err;
    }

    pkt = hcmd.resp_pkt;
    if (generation != sc->sc_generation || (sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
        err = ENXIO;
        goto out;
    }
    if (!pkt || (pkt->hdr.group_id & IWX_CMD_FAILED_MSK)) {
        err = EIO;
        goto out;
    }

    err = iwx_parse_mcc_update_response(
        pkt, parse_version,
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_MCC_UPDATE_11AX_SUPPORT),
        &response);
    if (err)
        goto out;

    if (response.mcc == 0)
        response.mcc = 0x3030;
    effectiveMcc[0] = static_cast<char>((response.mcc >> 8) & 0xff);
    effectiveMcc[1] = static_cast<char>(response.mcc & 0xff);

    DPRINTFN(1, ("MCC status=0x%x mcc=0x%x cap=0x%x time=0x%x geo_info=0x%x source_id=0x%d n_channels=%u\n",
             response.status, response.mcc, response.cap, response.time,
             response.geo_info, response.source_id, response.n_channels));

    if (response.status != IWX_MCC_RESP_NEW_CHAN_PROFILE &&
        response.status != IWX_MCC_RESP_SAME_CHAN_PROFILE &&
        response.status != IWX_MCC_RESP_ILLEGAL &&
        response.status != IWX_MCC_RESP_TEST_MODE_ACTIVE) {
        err = manual ? EOPNOTSUPP : EIO;
        goto out;
    }

    if (oem && (response.status != IWX_MCC_RESP_TEST_MODE_ACTIVE ||
        memcmp(effectiveMcc, alpha2, 2) != 0)) {
        err = EOPNOTSUPP;
        goto out;
    }

    err = iwx_validate_mcc_profile(sc, &response);
    if (err) {
        // Test status can be returned without a channel table. Read it back separately.
        if (oem)
            err = 0;
        else if (manual && memcmp(effectiveMcc, alpha2, 2) != 0)
            err = EOPNOTSUPP;
        goto out;
    }

    if (manual && !oem)
        sc->sc_mcc_fixed = response.status != IWX_MCC_RESP_ILLEGAL &&
            response.status != IWX_MCC_RESP_TEST_MODE_ACTIVE &&
            memcmp(effectiveMcc, alpha2, 2) == 0;

    applyProfile = iwx_mcc_profile_needs_apply(sc, response);
    // Revoke old hints and publish the new domain before a deferred scan
    // or disconnect can observe this response.
    sc->sc_ic.ic_awdl_mld_profile = sc->sc_use_mld_api;
    if (sc->sc_ic.ic_awdl_mld_woke) {
        memset(sc->sc_beacon_hint_mcc, 0, sizeof(sc->sc_beacon_hint_mcc));
        sc->sc_ic.ic_awdl_mld_woke = false;
    }
    if (!sc->sc_mcc_profile_synced)
        sc->sc_listener_vsta_failed = 0;
    namespace Policy = ItlChannelPolicy;
    if (Policy::transition({Policy::domainEvent(sc->sc_beacon_hint_mcc[0],
        memcmp(sc->sc_beacon_hint_mcc, effectiveMcc, 2) == 0)},
        {!!sc->sc_use_mld_api, !!sc->sc_mcc_profile_synced}).clearAll) {
        memset(sc->sc_ic.ic_beacon_hint, 0, sizeof(sc->sc_ic.ic_beacon_hint));
        sc->sc_listener_vsta_failed = 0;
        memcpy(sc->sc_beacon_hint_mcc, effectiveMcc, 2);
    }
    notif.mcc = htole16(response.mcc);
    notif.source_id = oem || response.status == IWX_MCC_RESP_TEST_MODE_ACTIVE ?
        IWX_MCC_SOURCE_MCC_API : response.source_id;
    iwx_mcc_update(sc, &notif);
    if (applyProfile) {
        struct ieee80211com *ic = &sc->sc_ic;
        decltype(sc->sc_chan_nvm_flags) oldFlags;
        memcpy(oldFlags, sc->sc_chan_nvm_flags, sizeof(oldFlags));
        iwx_init_channel_map(sc, NULL,
            const_cast<uint32_t *>(response.channels), response.n_channels, "mcc", effectiveMcc);
        for (unsigned i = 1; i <= IEEE80211_CHAN_MAX; i++) {
            if (Policy::transition({Policy::Event::NvmFlagsChanged, i},
                {!!sc->sc_use_mld_api, false, oldFlags[i], sc->sc_chan_nvm_flags[i]}).clearChannel) {
                clrbit(ic->ic_beacon_hint, i);
                if (Policy::social80(i))
                    sc->sc_listener_vsta_failed = 0;
            }
            auto channel = &ic->ic_channels[i];
            if (!channel->ic_freq)
                continue;
            channel->ic_reg_flags |= iwx_mcc_channel_restrictions(response.cap,
                parse_version, IEEE80211_IS_CHAN_2GHZ(channel));
            const unsigned ap20 = IWX_NVM_CHANNEL_WIDE | IWX_NVM_CHANNEL_ALLOW_20MHZ_ACTIVITY;
            if (sc->sc_nvm.lar_enabled && (channel->ic_flags & IEEE80211_CHAN_PASSIVE) &&
                (sc->sc_chan_nvm_flags[i] & ap20) == ap20)
                channel->ic_reg_flags |= IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY;
            if (channel->ic_reg_flags & IEEE80211_CHAN_NO_40MHZ)
                channel->ic_flags &= ~(IEEE80211_CHAN_HT40 | IEEE80211_CHAN_VHT40);
            if (channel->ic_reg_flags & IEEE80211_CHAN_NO_80MHZ)
                channel->ic_flags &= ~IEEE80211_CHAN_VHT80;
            if (channel->ic_reg_flags & IEEE80211_CHAN_NO_160MHZ)
                channel->ic_flags &= ~IEEE80211_CHAN_VHT160;
        }
        ieee80211_channel_init(IC2IFP(ic));
        ieee80211_setmode(ic, static_cast<enum ieee80211_phymode>(ic->ic_curmode));
        sc->sc_mcc_profile_cap = response.cap;
        sc->sc_mcc_profile_synced = 1;
#ifdef AIRPORT_WCL
        ieee80211_ap_block_limits(ic->ic_channels);
        if (sc->sc_sap.active) {
            const auto &ap = ic->ic_channels[sc->sc_sap.channel];
            const auto width = sc->sc_sap.phy.mld_width;
            if (!ieee80211_channel_allows_ap(&ap) ||
                (width >= IEEE80211_CHAN_WIDTH_40 && (ap.ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY)) ||
                (width == IEEE80211_CHAN_WIDTH_40 && (ap.ic_reg_flags & IEEE80211_CHAN_NO_AP_40MHZ)) ||
                (width >= IEEE80211_CHAN_WIDTH_80 && (ap.ic_reg_flags & IEEE80211_CHAN_NO_AP_80MHZ)))
                stopSoftAP();
        }
#endif
        disconnect = ic->ic_state == IEEE80211_S_RUN && !iwx_mld_associated_channel_usable(sc);
        /*
         * A scan asked for while the domain was still unknown was refused, not
         * failed. Now that the domain is in, that request is due - which is the
         * case right after wake, where the framework's first scan lands inside
         * this window and, without this, is never tried again.
         */
        if (sc->sc_scan_lar_deferred) {
            sc->sc_scan_lar_deferred = 0;
            if (ic->ic_state != IEEE80211_S_RUN &&
                (IC2IFP(ic)->if_flags & IFF_UP))
                ieee80211_new_state(ic, IEEE80211_S_SCAN, -1);
        }
        if (disconnect) {
            iwx_del_task(sc, sc->sc_nswq, &sc->mld_link_task);
            int s = splnet();
            sc->sc_mld_link_update_pending = 0;
            sc->sc_mld_disconnect_pending = 0;
            splx(s);
            ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
        }
    }

    {
        char state[192];
        const auto limits = iwx_mcc_channel_restrictions(response.cap, parse_version, false);
        snprintf(state, sizeof(state),
            "v%u mcc=%s source=%u status=%u apply=%u n=%u cap=0x%x noHE=%u noEHT=%u allow320=%u puncture=%s 44=0x%x 149=0x%x",
            parse_version, effectiveMcc, response.source_id, response.status, applyProfile,
            response.n_channels, response.cap, !!(limits & IEEE80211_CHAN_NO_HE),
            !!(limits & IEEE80211_CHAN_NO_EHT), !(limits & IEEE80211_CHAN_NO_320MHZ),
            parse_version < 10 ? "unknown" : limits & IEEE80211_CHAN_NO_PUNCTURE ? "denied" : "allowed",
            sc->sc_chan_nvm_flags[44], sc->sc_chan_nvm_flags[149]);
        sc->sc_pcitag->setProperty("AirportItlwm-MccProfile", state);
    }
out:
    iwx_free_resp(sc, &hcmd);
    // Refit can sleep. Publish the new country, hints and channel map first.
    if (applyProfile && !disconnect && generation == sc->sc_generation) {
        auto *ic = &sc->sc_ic;
        if (sc->sc_use_mld_api && ic->ic_opmode == IEEE80211_M_STA &&
            ic->ic_state == IEEE80211_S_RUN && sc->ns_nstate == IEEE80211_S_RUN) {
            const int result = iwx_mld_restrict_eht(sc);
            if (result) {
                if (result != ECANCELED && generation == sc->sc_generation) {
                    XYLogE("MCC: could not retain the negotiated PHY (error %d)\n", result);
                    ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
                }
                err = result;
            }
        }
        if (!err && iwx_awdl_listener_is_up(sc))
            iwx_awdl_listener_refit(sc);
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    // airportd drops country notifications until the driver is available.
    if (applyProfile && sc->sc_ic.ic_event_handler) {
        if (sc->sc_driver_ready)
            (*sc->sc_ic.ic_event_handler)(&sc->sc_ic, IEEE80211_EVT_COUNTRY_CODE_UPDATE, NULL);
        else
            sc->sc_mcc_notify_pending = 1;
    }
    return !err && manual && !oem && !sc->sc_mcc_fixed ? EOPNOTSUPP : err;
}

static unsigned
iwx_antenna_gain_config(const ItlLari::Antenna &a, uint8_t version, bool china,
    uint8_t maxRevision, uint8_t (&buffer)[32])
{
    if (!a.source || a.revision > maxRevision)
        return 0;
    uint32_t flags = a.flags;
    unsigned offset = 4, bands = 11;
    switch (version) {
    case 1:
        if (!flags)
            return 0;
        flags &= china ? 3U : 1U;
        bands = 5;
        break;
    case 5:
        flags &= 0x27;
        break;
    case 7:
    case 8:
        if (version == 8)
            bands = 12;
        offset = 8;
        buffer[0] = a.source;
        buffer[1] = a.revision;
        break;
    default:
        return 0;
    }
    flags = htole32(flags);
    memcpy(buffer + offset - 4, &flags, sizeof(flags));
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < bands; ++j) {
            const int gain = a.gain[i][j];
            if (version == 1 && (gain < -16 || gain > (j ? 40 : 24)))
                return 0;
            buffer[offset + i * bands + j] = static_cast<uint8_t>(gain);
        }
    return version == 1 ? 16 : version == 5 ? 28 : 32;
}

static unsigned
iwx_tas_config(const ItlLari::Tas &t, uint8_t version, bool canada,
    uint8_t maxRevision, uint8_t (&buffer)[72])
{
    if (!t.source || t.revision > maxRevision)
        return 0;
    if (version == 5) {
        buffer[0] = t.count;
        for (unsigned i = 0; i < t.count; i++) {
            uint16_t mcc = htole16(t.blocked[i]);
            memcpy(buffer + 2 + 2 * i, &mcc, sizeof(mcc));
        }
        buffer[36] = t.source;
        buffer[37] = t.revision;
        uint32_t flags = htole32(t.selection);
        memcpy(buffer + 40, &flags, sizeof(flags));
        return 44;
    }
    if (version != 4 || !(t.selection & 1))
        return 0;
    buffer[0] = t.count;
    for (unsigned i = 0; i < t.count; i++) {
        uint32_t mcc = htole32(t.blocked[i]);
        memcpy(buffer + 4 + 4 * i, &mcc, sizeof(mcc));
    }
    if (t.revision > 0) {
        buffer[68] = (t.selection >> 1) & 1;
        buffer[69] = (t.selection >> 2) & 1;
        buffer[70] = (t.selection >> 16) & 1;
    }
    if (t.revision > 1 && canada)
        buffer[71] = (t.selection >> 15) & 1;
    return 72;
}

int ItlIwx::
iwx_configure_platform(struct iwx_softc *sc)
{
    const int generation = sc->sc_generation;
    const auto tables = ItlLari::read(sc->sc_pcitag, true);
    const auto send = [&](uint32_t id, const void *buffer, uint16_t length) {
        const int ret = iwx_send_cmd_pdu(sc, id, 0, length, buffer);
        return generation == sc->sc_generation ? ret : ENXIO;
    };
    const auto rf = CSR_HW_RFID_TYPE(sc->sc_hw_rf_id);
    if (rf != IWL_CFG_RF_TYPE_JF1 && rf != IWL_CFG_RF_TYPE_JF2 &&
        iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_SET_PPAG) && tables.antenna.source) {
        uint8_t gain[32] = {};
        const unsigned length = iwx_antenna_gain_config(tables.antenna,
            iwx_lookup_cmd_ver(sc, IWX_PHY_OPS_GROUP, IWX_PER_PLATFORM_ANT_GAIN_CMD),
            iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_PPAG_CHINA_BIOS_SUPPORT),
            sc->sc_ppag_revision[tables.antenna.source - 1], gain);
        if (length) {
            const int ret = send(IWX_WIDE_ID(IWX_PHY_OPS_GROUP, IWX_PER_PLATFORM_ANT_GAIN_CMD),
                gain, length);
            if (ret)
                return ret;
        }
    }
    int error = ItlLari::configurePower(tables.power,
        iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_REDUCE_TX_POWER_CMD),
        iwx_lookup_cmd_ver(sc, IWX_PHY_OPS_GROUP, IWX_PER_CHAIN_LIMIT_OFFSET_CMD),
        [&](bool geo, const void *buffer, uint16_t length) {
            return send(geo ? IWX_WIDE_ID(IWX_PHY_OPS_GROUP, IWX_PER_CHAIN_LIMIT_OFFSET_CMD) :
                IWX_REDUCE_TX_POWER_CMD, buffer, length);
        });
    if (generation != sc->sc_generation)
        return ENXIO;
    sc->sc_pcitag->setProperty("AirportItlwm-SarError", error, 32);
    if (error)
        return error;

    const bool sgom = iwx_lookup_cmd_ver(sc, IWX_REGULATORY_AND_NVM_GROUP,
        IWX_SAR_OFFSET_MAPPING_TABLE_CMD) == 2;
    const auto apVersion = iwx_lookup_cmd_ver(sc, IWX_REGULATORY_AND_NVM_GROUP,
        IWX_MCC_ALLOWED_AP_TYPE_CMD);
    ItlLari::Maps maps = {};
    ItlLari::readMaps(maps, sgom ? tables.power.geoProfiles : 0, apVersion);
    if (maps.hasSar) {
        error = send(IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_SAR_OFFSET_MAPPING_TABLE_CMD),
            &maps.sar, sizeof(maps.sar));
        if (error)
            return error;
    }
    if (tables.tas.source && iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_TAS_CFG)) {
        uint8_t tas[72] = {};
        const unsigned length = iwx_tas_config(tables.tas,
            iwx_lookup_cmd_ver(sc, IWX_REGULATORY_AND_NVM_GROUP, IWX_TAS_CONFIG),
            iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_UHB_CANADA_TAS_SUPPORT),
            sc->sc_tas_revision[tables.tas.source - 1], tas);
        if (length) {
            const int ret = send(IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_TAS_CONFIG),
                tas, length);
            if (generation != sc->sc_generation)
                return ENXIO;
            sc->sc_pcitag->setProperty("AirportItlwm-TasError", ret, 32);
        }
    }
    if (maps.hasAp) {
        // v1 ends in two reserved zero bytes, in place of v2's UNII-9 map.
        const int ret = send(IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_MCC_ALLOWED_AP_TYPE_CMD),
            &maps.ap, apVersion == 1 ? sizeof(maps.ap.uats) + 2 : sizeof(maps.ap));
        if (generation != sc->sc_generation)
            return ENXIO;
        sc->sc_pcitag->setProperty("AirportItlwm-ApTypeError", ret, 32);
    }
    if (sc->sc_nvm.lar_enabled) {
        const int ret = iwx_send_lari_config_cmd(sc, tables);
        if (generation != sc->sc_generation)
            return ENXIO;
        sc->sc_pcitag->setProperty("AirportItlwm-LariError", ret, 32);
    }
    return 0;
}

int ItlIwx::
iwx_send_lari_config_cmd(struct iwx_softc *sc, const ItlLari::Tables &tables)
{
    using namespace ItlLari;
    const uint8_t ver = iwx_lookup_cmd_ver(sc, IWX_REGULATORY_AND_NVM_GROUP, IWX_LARI_CONFIG_CHANGE);
    iwx_lari_config_change_cmd_v15 cmd = {};
    uint16_t size;
    switch (ver) {
    case 6: size = offsetof(iwx_lari_config_change_cmd_v15, edt_bitmap); break;
    case 8: size = offsetof(iwx_lari_config_change_cmd_v15, oem_320mhz_allow_bitmap); break;
    case 12: size = offsetof(iwx_lari_config_change_cmd_v15, oem_11bn_allow_bitmap); break;
    case 14: size = offsetof(iwx_lari_config_change_cmd_v15, oem_supported_dsm_bitmap); break;
    case 15: size = sizeof(cmd); break;
    case 7:
    case 9: size = offsetof(iwx_lari_config_change_cmd_v15, oem_320mhz_allow_bitmap); break;
    case 10: size = offsetof(iwx_lari_config_change_cmd_v15, oem_11be_allow_bitmap); break;
    case 11: size = offsetof(iwx_lari_config_change_cmd_v15, oem_11bn_allow_bitmap); break;
    case 13: size = offsetof(iwx_lari_config_change_cmd_v15, oem_uhb_allow_extension_bitmap); break;
    default: return ENOTSUP;
    }
    const int generation = sc->sc_generation;
    const auto *v = tables.dsm;
    const auto rf = CSR_HW_RFID_TYPE(sc->sc_hw_rf_id);
    const bool hrJf = rf == IWL_CFG_RF_TYPE_HR1 || rf == IWL_CFG_RF_TYPE_HR2 ||
        rf == IWL_CFG_RF_TYPE_JF1 || rf == IWL_CFG_RF_TYPE_JF2;
    const bool raw = ver >= 13 || iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_FW_ACCEPTS_RAW_DSM_TABLE);
    uint32_t unii4 = v[Unii4], active = v[ActiveChannels];
    if (!raw) {
        unii4 &= 0x3f;
        active &= 0x7f;
        if (ver < 9 && !iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_BIOS_OVERRIDE_5G9_FOR_CA))
            unii4 &= 0x0f;
        if (ver < 12 && !iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_BIOS_OVERRIDE_UNII4_US_CA))
            active &= 0x1f;
        if (ver < 8)
            active &= ~(1U << 4);
    }
    cmd.config_bitmap = htole32(tables.config(ver < 13 && hrJf,
        ver < 13 && iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_CHINA_22_REG_SUPPORT)));
    cmd.oem_uhb_allow_bitmap = htole32(v[Enable6E]);
    cmd.oem_11ax_allow_bitmap = htole32(raw ? v[Enable11ax] : v[Enable11ax] & 0xf);
    cmd.oem_unii4_allow_bitmap = htole32(unii4);
    cmd.chan_state_active_bitmap = htole32(active);
    cmd.force_disable_channels_bitmap = htole32(raw ? v[DisableChannels] : v[DisableChannels] & 0x7ff);
    cmd.edt_bitmap = htole32(raw ? v[EnergyThreshold] : v[EnergyThreshold] & 0x7ffff0);
    cmd.oem_320mhz_allow_bitmap = htole32(tables.wbem);
    cmd.oem_11be_allow_bitmap = htole32(v[Enable11be]);
    const iwx_bios_config_hdr header = {tables.source, uint8_t(tables.source == Uefi ? 4 : 0), {}};
    if (ver >= 13) {
        cmd.oem_11bn_allow_bitmap = htole32(v[Enable11bn]);
        cmd.oem_unii9_enable = htole32(v[Unii9]);
    }
    if (ver >= 14) {
        cmd.oem_uhb_allow_extension_bitmap = htole32(v[Regulatory]);
        cmd.wcpe_bitmap = htole32(tables.puncturing);
    }
    // v15 carries the BIOS function-zero answer, not our per-read success mask.
    if (ver == 15)
        cmd.oem_supported_dsm_bitmap = htole32(v[Query]);
    char profile[192];
    snprintf(profile, sizeof(profile),
        "v%u bytes=%u source=%u rev=%u query=0x%x valid=0x%x supported=0x%x config=0x%x wbem=0x%x wcpe=0x%x",
        ver, size, header.table_source, header.table_revision, v[Query], tables.valid,
        le32toh(cmd.oem_supported_dsm_bitmap), le32toh(cmd.config_bitmap),
        size > offsetof(iwx_lari_config_change_cmd_v15, oem_320mhz_allow_bitmap) ? tables.wbem : 0,
        le32toh(cmd.wcpe_bitmap));
    sc->sc_pcitag->setProperty("AirportItlwm-LariProfile", profile);
    const uint32_t watched = (1U << Regulatory) | (1U << ActiveChannels) |
        (1U << DisableChannels) | (1U << Enable11be);
    snprintf(profile, sizeof(profile),
        "missing=0x%x reg4=0x%x active8=0x%x disable9=0x%x be12=0x%x",
        v[Query] & watched & ~tables.valid, v[Regulatory], v[ActiveChannels],
        v[DisableChannels], v[Enable11be]);
    sc->sc_pcitag->setProperty("AirportItlwm-LariDsm", profile);
    // Send the extension before CONFIG_CHANGE triggers the new profile.
    if (tables.has(Regulatory) && iwx_lookup_cmd_ver(sc, IWX_REGULATORY_AND_NVM_GROUP,
        IWX_LARI_CONFIG_EXTENSION) == 1) {
        iwx_lari_config_extension_cmd ext = {};
        ext.dsm_table_hdr = header;
        ext.oem_uhb_allow_extension_bitmap = htole32(v[Regulatory]);
        const int err = iwx_send_cmd_pdu(sc,
            IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_LARI_CONFIG_EXTENSION), 0, sizeof(ext), &ext);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
    }
    const iwx_lari_config_change_cmd_v15 empty = {};
    const bool skip = memcmp(&cmd, &empty, size) == 0;
    sc->sc_pcitag->setProperty("AirportItlwm-LariRequest", skip ? "empty" : "platform");
    if (skip)
        return 0;
    if (ver >= 13)
        cmd.bios_hdr = header;
    if (ver >= 14) {
        cmd.bios_wcpe_hdr.table_source = tables.puncturingSource;
        cmd.bios_wbem_hdr.table_source = tables.wbemSource;
    }
    return iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_LARI_CONFIG_CHANGE),
        0, size, &cmd);
}

int ItlIwx::
iwx_process_mcc_request(struct iwx_softc *sc, const char *alpha2,
                        uint8_t sourceId)
{
    if (!getMainWorkLoop()->inGate())
        return getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *arg2, void *arg3) -> IOReturn {
                return static_cast<ItlIwx *>(arg0)->iwx_process_mcc_request(
                    static_cast<struct iwx_softc *>(arg1),
                    static_cast<const char *>(arg2),
                    static_cast<uint8_t>(reinterpret_cast<uintptr_t>(arg3)));
            }, this, sc, const_cast<char *>(alpha2),
            reinterpret_cast<void *>(uintptr_t(sourceId)));

    if (sc->sc_flags & IWX_FLAG_SHUTDOWN)
        return ENXIO;
    if (!(sc->sc_ic.ic_if.if_flags & IFF_RUNNING))
        return EBUSY;

    if (sc->sc_mcc_fixed)
        return 0;
    // Finish the infrastructure scan or join before refreshing the channel table.
    if ((sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SCAN_ABORTING)) ||
        sc->ns_nstate == IEEE80211_S_AUTH || sc->ns_nstate == IEEE80211_S_ASSOC)
        return EAGAIN;
    // GET_CURRENT uses ZZ as a query, even when a previous country is cached.
    if (sourceId == IWX_MCC_SOURCE_MCC_API || sourceId == IWX_MCC_SOURCE_GET_CURRENT)
        return iwx_send_update_mcc_cmd(sc, "ZZ", IWX_MCC_SOURCE_GET_CURRENT);
    if (!iwx_resolved_mcc(alpha2) && sc->sc_mcc_last_valid) {
        alpha2 = sc->sc_mcc_last;
        sourceId = sc->sc_mcc_last_source;
    }

    if (!sc->sc_nvm.lar_enabled) {
        if (sc->sc_ic.ic_event_handler)
            sc->sc_ic.ic_event_handler(&sc->sc_ic,
                IEEE80211_EVT_COUNTRY_CODE_UPDATE,
                !sc->sc_nvm.lar_enabled && sc->sc_fw_mcc[0] == 'Z' &&
                    sc->sc_fw_mcc[1] == 'Z' ? const_cast<char *>(alpha2) : NULL);
        return 0;
    }

    /*
     * The firmware learns a country from the access points around it, also while the station is up, and only
     * the answer to MCC_UPDATE_CMD hands the host the channel table that goes with it (Linux does the same in
     * iwl_mvm_rx_chub_update_mcc). Dropping the notice left 149-161 passive for as long as the link stayed up,
     * and the AWDL listener with it on 44 or 6. The answer only narrows or opens channels; the link ends
     * only if its own channel is gone (see iwx_send_update_mcc_cmd). The same country is not asked twice
     * within half a minute.
     */
    if (sourceId == IWX_MCC_SOURCE_WIFI && sc->sc_ic.ic_state == IEEE80211_S_RUN) {
        struct timeval now;
        getmicrouptime(&now);
        if (sc->sc_mcc_echo_valid && !memcmp(sc->sc_fw_mcc, alpha2, 2) &&
            memcmp(sc->sc_mcc_echo, alpha2, 2) == 0 &&
            now.tv_sec - sc->sc_mcc_echo_sec < 30)
            return 0;
        const int err = iwx_send_update_mcc_cmd(sc, alpha2, sourceId);
        if (err)
            return err;
        memcpy(sc->sc_mcc_echo, alpha2, 2);
        sc->sc_mcc_echo_sec = now.tv_sec;
        sc->sc_mcc_echo_valid = 1;
        return 0;
    }

    return iwx_send_update_mcc_cmd(sc, alpha2, sourceId);
}

int ItlIwx::
iwx_send_temp_report_ths_cmd(struct iwx_softc *sc)
{
    struct iwx_temp_report_ths_cmd cmd;
    int err;

    /*
     * In order to give responsibility for critical-temperature-kill
     * and TX backoff to FW we need to send an empty temperature
     * reporting command at init time.
     */
    memset(&cmd, 0, sizeof(cmd));

    err = iwx_send_cmd_pdu(sc,
                           IWX_WIDE_ID(IWX_PHY_OPS_GROUP, IWX_TEMP_REPORTING_THRESHOLDS_CMD),
                           0, sizeof(cmd), &cmd);
    if (err)
        XYLogE("%s: TEMP_REPORT_THS_CMD command failed (error %d)\n",
               DEVNAME(sc), err);

    return err;
}

#define TX_FIFO_MAX_NUM            15
#define RX_FIFO_MAX_NUM            2
#define TX_FIFO_INTERNAL_MAX_NUM    6

int ItlIwx::
iwx_init_hw(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    int err, i, generation = sc->sc_generation;
    sc->sc_mcc_fixed = false;
    sc->sc_mcc_profile_synced = 0;
    sc->sc_mcc_echo_valid = 0;

    err = iwx_preinit(sc);
    if (err) {
        return err;
    }

    err = iwx_prepare_rss(sc);
    if (err)
        return err;
    if (sc->sc_rx_queues > 1) {
        sc->sc_pcitag->removeProperty("AirportItlwm-RssError");
        sc->sc_pcitag->removeProperty("AirportItlwm-RxProbeMask");
        sc->sc_pcitag->removeProperty("AirportItlwm-RxProbePendingDMA");
        sc->sc_pcitag->setProperty("AirportItlwm-RxSharedCauses", sc->sc_rx_shared_mask, 32);
    }
    err = iwx_start_rx_workers();
    if (err) {
        sc->sc_rx_rss_failed = true;
        sc->sc_pcitag->setProperty("AirportItlwm-RssError", err, 32);
        return err;
    }
    sc->sc_pcitag->setProperty("AirportItlwm-RxQueueCount", sc->sc_rx_queues, 32);
#ifdef AIRPORT_WCL
    iwx_publish_rx_diagnostics(sc);
#endif
    err = iwx_start_hw(sc);
    if (err) {
        XYLog("%s: could not initialize hardware\n", DEVNAME(sc));
        return err;
    }

    err = iwx_run_init_mvm_ucode(sc, 0);
    if (err) {
        if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ && err != EPERM && err != ENOTSUP)
            sc->sc_flr_pending = 1;
        return err;
    }

    if (!iwx_nic_lock(sc)) {
        return EBUSY;
    }

    err = iwx_send_tx_ant_cfg(sc, iwx_fw_valid_tx_ant(sc));
    if (err) {
        XYLogE("%s: could not init tx ant config (error %d)\n",
               DEVNAME(sc), err);
        goto err;
    }

    iwx_toggle_tx_ant(sc, &sc->sc_mgmt_last_antenna_idx);

    /*
     * PHY_CONFIGURATION_CMD for SISO diversity devices is sent during the
     * init flow (iwx_run_init_mvm_ucode), like Linux does for unified
     * firmware. Sending it again here triggers a firmware assert on AX101.
     */

    sc->sc_bt_activity = {};
    sc->sc_bt_primary_mask = 0;
    sc->sc_bt_active = false;
    sc->sc_pcitag->removeProperty("AirportItlwm-BtCoexActive");
    err = iwx_send_bt_init_conf(sc);
    if (err) {
        XYLogE("%s: could not init bt coex (error %d)\n",
               DEVNAME(sc), err);
        goto err;
    }

    if (iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_SOC_LATENCY_SUPPORT)) {
        err = iwx_send_soc_conf(sc);
        if (err)
            goto err;
    }

    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_DQA_SUPPORT)){
        err = iwx_send_dqa_cmd(sc);
        if (err)
            goto err;
    }

    /* Add auxiliary station for scanning */
    err = sc->sc_use_mld_api ? 0 : iwx_add_aux_sta(sc);
    if (err) {
        XYLogE("%s: could not add aux station (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }

    for (i = 0; !sc->sc_use_mld_api && i < IWX_NUM_PHY_CTX; i++) {
        // A previous AWDL listener may have left an 80 MHz override on
        // this PHY. Start the new firmware with a clean channel-1 context.
        sc->sc_phyctxt[i] = {};
        sc->sc_phyctxt[i].id = i;
        sc->sc_phyctxt[i].channel = &ic->ic_channels[1];
        err = iwx_phy_ctxt_cmd(sc, &sc->sc_phyctxt[i], 1, 1,
                               IWX_FW_CTXT_ACTION_ADD, 0);
        if (err) {
            XYLogE("%s: could not add phy context %d (error %d)\n",
                   DEVNAME(sc), i, err);
            goto err;
        }
    }

    if (!isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_SET_LTR_GEN2)) {
        err = iwx_config_ltr(sc);
        if (err) {
            XYLogE("%s: PCIe LTR configuration failed (error %d)\n",
                  DEVNAME(sc), err);
            goto err;
        }
    }

    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CT_KILL_BY_FW)) {
        err = iwx_send_temp_report_ths_cmd(sc);
        if (err)
            goto err;
    }

    err = iwx_power_update_device(sc);
    if (err) {
        XYLogE("%s: could not send power command (error %d)\n",
               DEVNAME(sc), err);
        goto err;
    }

    err = iwx_configure_platform(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto err;

    // Check the listener command set once per firmware load, outside TX readiness.
    if (sc->sc_use_mld_api) {
        sc->sc_ic.ic_awdl_ty89 = sc->sc_device_family == IWX_DEVICE_FAMILY_AX210 &&
            CSR_HW_REV_TYPE(sc->sc_hw_rev) == CSR_HW_REV_TYPE(CSR_HW_REV_TYPE_TY) &&
            sc->sc_fw_api == 89;
        static constexpr struct {
            uint8_t group, command, versions[5];
        } required[] = {
#define REQUIRED(name, group, command, ...) {group, command, {__VA_ARGS__}},
#define OPTIONAL(...)
#include "iwx_awdl_fw.def"
#undef OPTIONAL
#undef REQUIRED
        };
        sc->sc_mld_resources.beginEpoch(sc->sc_generation, 8, sc->sc_capa_num_links,
            IWX_NUM_PHY_CTX, sc->sc_capa_num_stations);
        sc->sc_awdl_vsta_supported = sc->sc_capa_num_links > IWX_LISTENER_LINK_ID &&
            sc->sc_capa_num_stations > IWX_AWDL_MCAST_STA_ID;
        for (const auto &rule : required) {
            const auto version = iwx_lookup_cmd_ver(sc, rule.group, rule.command);
            if (!version || !memchr(rule.versions, version, sizeof(rule.versions))) {
                sc->sc_awdl_vsta_supported = false;
                break;
            }
        }
    }

    if (sc->sc_nvm.lar_enabled) {
        char lastMcc[3] = {};
        uint8_t lastSource = IWX_MCC_SOURCE_OLD_FW;
        const bool restoreLastMcc = sc->sc_mcc_last_valid;
        if (restoreLastMcc) {
            memcpy(lastMcc, sc->sc_mcc_last, sizeof(lastMcc));
            lastSource = sc->sc_mcc_last_source;
        }

        char overrideMcc[3];
        const bool hasOverride = itlReadCountryOverride(overrideMcc);

        /*
         * Two steps on every firmware init, in upstream's order: the world
         * domain through GET_CURRENT, which is also how the firmware is told
         * that this driver takes wifi location updates at all, and then the
         * domain it reported last time under the source it reported it under,
         * or the boot argument when one was given. Choosing one of the three
         * skipped the first step after every re-init.
         */
        sc->sc_mcc_poll_us = iwx_uptime_us();
        err = iwx_send_update_mcc_cmd(sc, "ZZ",
            isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
            isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_LAR_MULTI_MCC) ?
                IWX_MCC_SOURCE_GET_CURRENT : IWX_MCC_SOURCE_OLD_FW);
        if (err) {
            XYLogE("%s: could not init LAR (error %d)\n",
                   DEVNAME(sc), err);
            goto err;
        }

        const bool multiMcc = isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
            isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_LAR_MULTI_MCC);
        const bool oem = itlTryOemMcc(multiMcc, true, sc->sc_mcc_oem_attempted);
        if (hasOverride && (oem || memcmp(sc->sc_fw_mcc, overrideMcc, 2) != 0)) {
            const uint8_t source = oem ? IWX_MCC_SOURCE_MCC_API : IWX_MCC_SOURCE_ME;
            err = iwx_send_update_mcc_cmd(sc, overrideMcc, source, true);
            if (oem && !err && generation == sc->sc_generation) {
                err = iwx_send_update_mcc_cmd(sc, "ZZ", IWX_MCC_SOURCE_GET_CURRENT);
                if (!err && memcmp(sc->sc_fw_mcc, overrideMcc, 2) != 0)
                    err = EOPNOTSUPP;
            }
            if (generation != sc->sc_generation) {
                err = ENXIO;
                goto err;
            }
            if (oem && err == EOPNOTSUPP && !iwx_resolved_mcc(sc->sc_fw_mcc)) {
                // Try the regular host MCC request after the OEM command is declined.
                err = iwx_send_update_mcc_cmd(sc, overrideMcc, IWX_MCC_SOURCE_ME, true);
                if (generation != sc->sc_generation) {
                    err = ENXIO;
                    goto err;
                }
            }
            if (err) {
                XYLogE("%s: firmware did not accept itlwm_cc=%s (error %d)\n",
                    DEVNAME(sc), overrideMcc, err);
            }
        }
        if (restoreLastMcc && (!hasOverride || !iwx_resolved_mcc(sc->sc_fw_mcc))) {
            err = iwx_send_update_mcc_cmd(sc, lastMcc, lastSource);
            if (err) {
                XYLogE("%s: could not restore LAR MCC (error %d)\n",
                       DEVNAME(sc), err);
                goto err;
            }
        }
    }

    err = iwx_configure_rss(sc);
    if (!err && sc->sc_rx_queues > 1 && generation == sc->sc_generation) {
        // A successful RSS command only proves Q0 works. Require an echo
        // through every data ring before allowing association and DHCP.
        err = iwx_sync_rx_queues(sc, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        const auto &probe = sc->sc_rx_sync[IWX_MAX_BAID];
        const uint32_t missing = ((1U << sc->sc_rx_queues) - 1) & ~uint32_t(probe.done);
        if (err == EWOULDBLOCK && (probe.done & 1) && missing && !sc->sc_rx_shared_mask) {
            // Q0 delivered the echo. Re-route only the silent causes to
            // that proven vector and require a fresh cookie on every ring.
            uint32_t advanced = 0;
            IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD, ~sc->sc_fh_mask | missing);
            for (unsigned q = 1; q < sc->sc_rx_queues; ++q) {
                if (!(missing & (1U << q)))
                    continue;
                const auto &ring = iwx_rxq(sc, q);
                if (le16toh(*static_cast<volatile uint16_t *>(ring.stat)) != ring.cur)
                    advanced |= 1U << q;
                IWX_WRITE_1(sc, IWX_CSR_MSIX_RX_IVAR(q), IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
            }
            sc->sc_rx_shared_mask = missing;
            IWX_WRITE(sc, IWX_CSR_MSIX_AUTOMASK_ST_AD, missing);
            IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD, ~sc->sc_fh_mask);
            sc->sc_pcitag->setProperty("AirportItlwm-RxProbePendingDMA", advanced, 32);
            sc->sc_pcitag->setProperty("AirportItlwm-RxSharedCauses", missing, 32);
            err = iwx_sync_rx_queues(sc, nullptr);
        }
        if (generation == sc->sc_generation)
            sc->sc_pcitag->setProperty("AirportItlwm-RxProbeMask",
                static_cast<uint32_t>(sc->sc_rx_sync[IWX_MAX_BAID].done), 32);
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err) {
        // The init loop stops DMA and resets the device before retrying Q0.
        sc->sc_rx_rss_failed = true;
        sc->sc_pcitag->setProperty("AirportItlwm-RssError", err, 32);
        goto err;
    }

    sc->sc_pcitag->setProperty("AirportItlwm-RssActive", sc->sc_rx_queues > 1);
    sc->sc_pcitag->setProperty("AirportItlwm-RxSplit", sc->sc_rx_split);

    err = iwx_config_umac_scan(sc);
    if (err) {
        XYLogE("%s: could not configure scan (error %d)\n",
               DEVNAME(sc), err);
        goto err;
    }

    err = iwx_disable_beacon_filter(sc);
    if (err) {
        XYLogE("%s: could not disable beacon filter (error %d)\n",
               DEVNAME(sc), err);
        goto err;
    }

err:
    if (generation == sc->sc_generation)
        iwx_nic_unlock(sc);
    return err;
}

/* Allow multicast from our BSSID. */
int ItlIwx::
iwx_allow_mcast(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    struct iwx_mcast_filter_cmd *cmd;
    size_t size;
    int err;

    size = roundup(sizeof(*cmd), 4);
    cmd = (struct iwx_mcast_filter_cmd *)malloc(size, 0, M_NOWAIT | M_ZERO);
    if (cmd == NULL)
        return ENOMEM;
    cmd->filter_own = 1;
    cmd->port_id = 0;
    cmd->count = 0;
    cmd->pass_all = 1;
    IEEE80211_ADDR_COPY(cmd->bssid, in->in_macaddr);

    err = iwx_send_cmd_pdu(sc, IWX_MCAST_FILTER_CMD,
                           0, size, cmd);
    ::free(cmd);
    return err;
}

int ItlIwx::
iwx_init(struct _ifnet *ifp)
{
    if (!getMainWorkLoop()->inGate()) {
        return getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
                ItlIwx *that = (ItlIwx *)arg0;
                return that->iwx_init((struct _ifnet *)arg1);
            }, this, ifp);
    }

    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    struct ieee80211com *ic = &sc->sc_ic;
    int err, generation;
    int i;

    sc->sc_hw_err_final = 0;
    memset(sc->sc_tid_data, 0, sizeof(sc->sc_tid_data));
    for (i = 0; i < ARRAY_SIZE(sc->sc_tid_data); i++) {
        sc->sc_tid_data[i].qid = IWX_INVALID_QUEUE;
    }

    //    rw_assert_wrlock(&sc->ioctl_rwl);

#ifdef AIRPORT_WCL
    iwx_record_diagnostic(sc, "init-entry", __FUNCTION__, __LINE__, 0, 0);
    iwx_publish_diagnostics(sc);
#endif
    generation = ++sc->sc_generation;
    sc->sc_driver_ready = 0;
    sc->sc_mcc_notify_pending = 0;

    //    KASSERT(sc->task_refs.refs == 0);
    //    refcnt_init(&sc->task_refs);

#ifdef AIRPORT_WCL
    if (ic->ic_event_handler)
        ic->ic_event_handler(ic, IEEE80211_EVT_DRIVER_RESET_BEGIN, NULL);
#endif
    for (int attempt = 0; ; attempt++) {
        const uint32_t flrBefore = sc->sc_pcie_flr_count;
        sc->sc_flags |= IWX_FLAG_INIT_HW;
        err = iwx_init_hw(sc);
        if (generation != sc->sc_generation) {
            return ENXIO;
        }
        sc->sc_flags &= ~IWX_FLAG_INIT_HW;
        if (!err && (sc->sc_flags & IWX_FLAG_HW_ERR))
            err = EIO;
        if (!err) {
            // Keep Q0 for this recovery. A later cold start can probe RSS again.
            sc->sc_rx_rss_failed = false;
            break;
        }
        generation = ++sc->sc_generation;
        // If FLR already ran on this attempt, prefer a clean sw_reset on the next pass.
        if (sc->sc_pcie_flr_count != flrBefore)
            sc->sc_flr_pending = 0;
        iwx_stop_device(sc);
        if (attempt != 0 || err == ENXIO || !(ifp->if_flags & IFF_UP) ||
            (sc->sc_flags & IWX_FLAG_RFKILL) || sc->sc_hw_err_final) {
            return err;
        }
        sc->sc_flags &= ~IWX_FLAG_HW_ERR;
        XYLogE("%s: retrying firmware initialization after error %d\n", DEVNAME(sc), err);
    }

    if (sc->sc_nvm.sku_cap_11n_enable)
        iwx_setup_ht_rates(sc);

    if (sc->sc_nvm.sku_cap_11ac_enable)
        iwx_setup_vht_rates(sc);

    if (sc->sc_nvm.sku_cap_11ax_enable)
        iwx_setup_he_rates(sc);

    ifq_clr_oactive(&ifp->if_snd);
    ifq_flush(&ifp->if_snd);
    ifp->if_flags |= IFF_RUNNING;

    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        ic->ic_bss->ni_chan = ic->ic_des_chan && ic->ic_des_chan != IEEE80211_CHAN_ANYC ?
            ic->ic_des_chan : ic->ic_ibss_chan;
        if (sc->sc_use_mld_api) {
            err = iwx_mld_start_monitor(sc);
            if (err) {
                if (generation == sc->sc_generation)
                    iwx_stop(ifp);
                return err;
            }
        }
        ieee80211_new_state(ic, IEEE80211_S_RUN, -1);
        if (sc->sc_mcc_request_pending)
            iwx_add_task(sc, systq, &sc->mcc_task);
        return 0;
    }

    ieee80211_begin_scan(ifp);

    /*
     * ieee80211_begin_scan() ends up scheduling iwx_newstate_task().
     * Wait until the transition to SCAN state has completed.
     */
    AbsoluteTime deadline;
    clock_interval_to_deadline(1, kSecondScale,
        reinterpret_cast<uint64_t *>(&deadline));
    while (ic->ic_state != IEEE80211_S_SCAN) {
        int result = getMainCommandGate()->commandSleep(&ic->ic_state, deadline, THREAD_UNINT);
        if (generation != sc->sc_generation) {
            return ENXIO;
        }
        if (result != THREAD_AWAKENED && ic->ic_state != IEEE80211_S_SCAN) {
            iwx_stop(ifp);
            int wait_error = (result == THREAD_TIMED_OUT) ? EWOULDBLOCK : EINTR;
            return wait_error;
        }
    }
    if (generation != sc->sc_generation) {
        return ENXIO;
    }

#ifdef AIRPORT_WCL
    if (ic->ic_event_handler) {
        if (sc->sc_mcc_notify_pending) {
            sc->sc_mcc_notify_pending = 0;
            /*
             * The profile was applied inside iwx_init_hw(), before the mode for
             * this interface was settled, so the active-channel mask was built
             * without the 6 GHz entries. Rebuild it now, exactly as the apply
             * path does, so the channel list handed to WCL matches the table
             * the firmware already answered with.
             */
            ieee80211_channel_init(IC2IFP(ic));
            ieee80211_setmode(ic, static_cast<enum ieee80211_phymode>(ic->ic_curmode));
        }
        ic->ic_event_handler(ic, IEEE80211_EVT_DRIVER_READY, NULL);
        sc->sc_driver_ready = 1;
    }
#endif
    if (sc->sc_mcc_request_pending)
        iwx_add_task(sc, systq, &sc->mcc_task);
    return 0;
}

void ItlIwx::
iwx_stop(struct _ifnet *ifp)
{
    if (!getMainWorkLoop()->inGate()) {
        getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
                ItlIwx *that = (ItlIwx *)arg0;
                that->iwx_stop((struct _ifnet *)arg1);
                return kIOReturnSuccess;
            }, this, ifp);
        return;
    }

    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    for (auto &sample : sc->sc_noise_sample)
        __atomic_store_n(&sample, 0, __ATOMIC_RELAXED);
    sc->sc_noise_next_us = 0;
    sc->sc_pcitag->removeProperty("AirportItlwm-NoiseSurvey");
    sc->sc_pcitag->removeProperty("AirportItlwm-NoiseSurveyError");
    if (sc->sc_scan_noise) {
        sc->sc_scan_noise = false;
        sc->sc_ic.ic_flags &= ~IEEE80211_F_BGSCAN;
    }
    const int leaveGeneration = sc->sc_generation;
    iwx_leave_bss(sc);
    if (leaveGeneration != sc->sc_generation && (ifp->if_flags & IFF_RUNNING))
        return;
    if (!sc->sc_flr_pending)
        sc->sc_scan_zero_mgmt_streak = 0;
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    int i, s = splnet();

    //    rw_assert_wrlock(&sc->ioctl_rwl);

#ifdef AIRPORT_WCL
    iwx_record_diagnostic(sc, "stop-entry", __FUNCTION__, __LINE__, 0, 0);
    iwx_publish_diagnostics(sc);
#endif
    sc->sc_flags |= IWX_FLAG_SHUTDOWN; /* Disallow new tasks. */
    sc->sc_flags &= ~(IWX_FLAG_INIT_HW | IWX_FLAG_AWDL_DRAIN);
    timeout_del(&sc->sc_ftm_timer);
    timeout_del(&sc->sc_legacy_timer);
    sc->sc_ftm.poisoned = true;
    sc->sc_ftm.finish(ItlFtm::End::Restart);
    sc->sc_ftm = {};
    sc->sc_mld_resources.endEpoch();
    sc->sc_generation++;
    wowInD3 = false;
    sc->sc_sx_target = 0;
    sc->sc_wow_resume = nullptr;
    sc->sc_ext_cca_request = 0;
    memset(sc->sc_ext_cca_peer, 0, sizeof(sc->sc_ext_cca_peer));
    ic->ic_xflags &= ~IEEE80211_F_EXT_CCA20;
    getMainCommandGate()->commandWakeup(&sc->sc_wow_events);
    for (auto &sync : sc->sc_rx_sync)
        if (sync.cookie)
            getMainCommandGate()->commandWakeup(&sync.done);
    if (sc->sc_monitor.active)
        sc->sc_pcitag->removeProperty("AirportItlwm-AirMonitor");
    sc->sc_monitor = {};
    sc->sc_mld_mac_associated = 0;
    getMainCommandGate()->commandWakeup(&sc->sc_flags);
    getMainCommandGate()->commandWakeup(&sc->sc_uc.uc_intr);
    getMainCommandGate()->commandWakeup(&sc->sc_init_complete);
    getMainCommandGate()->commandWakeup(&ic->ic_state);

    /* Cancel scheduled tasks and let any stale tasks finish up. */
    iwx_del_task(sc, systq, &sc->init_task);
    iwx_setkey_queue_reset(sc);
    task_del(sc->sc_nswq, &sc->sc_awdl_peer_task);
    task_del(sc->sc_nswq, &sc->sc_awdl_sta_coex_task);
    task_del(sc->sc_nswq, &sc->sc_awdl_listen_task);
    iwx_awdl_clear_keys(sc);
    iwx_del_task(sc, sc->sc_nswq, &sc->newstate_task);
    iwx_del_task(sc, sc->sc_nswq, &sc->start_task);
    iwx_drop_pending_tx(sc);
    iwx_del_task(sc, sc->sc_nswq, &sc->mld_link_task);
#ifdef AIRPORT_WCL
    iwx_mld_emlsr_stop(sc);
#endif
    iwx_del_task(sc, sc->sc_nswq, &sc->sc_scan_task);
    iwx_del_task(sc, sc->sc_nswq, &sc->sc_scan_abort_task);
    iwx_del_task(sc, sc->sc_nswq, &sc->sc_sae_join_task);
    sc->sc_sae_join_pending = 0;
    ++sc->sc_sae_join_generation;
    explicit_bzero(sc->sc_sae_join_bssid,
        sizeof(sc->sc_sae_join_bssid));
    ic->ic_sae_defer_active = 0;
#ifdef AIRPORT_WCL
    ++ic->ic_sae_generation;
    explicit_bzero(ic->ic_sae_pt, sizeof(ic->ic_sae_pt));
    explicit_bzero(ic->ic_sae_pwe, sizeof(ic->ic_sae_pwe));
    explicit_bzero(ic->ic_sae_password, sizeof(ic->ic_sae_password));
    ic->ic_sae_password_len = 0;
    ic->ic_sae_pt_valid = ic->ic_sae_pwe_valid = 0;
    ic->ic_xflags &= ~IEEE80211_F_SAE_PWE;
#endif
    iwx_scan_state_reset(sc);
    iwx_del_task(sc, iwx_ba_task_queue(sc), &sc->ba_task);
    iwx_del_task(sc, systq, &sc->mac_ctxt_task);
    iwx_del_task(sc, systq, &sc->chan_ctxt_task);
    iwx_del_task(sc, systq, &sc->mcc_task);
    KASSERT(sc->task_refs.refs >= 1, "sc->task_refs.refs >= 1");
    //    refcnt_finalize(&sc->task_refs, "iwxstop");

    iwx_stop_device(sc);
    sc->sc_awdl_pending_adds.stopped([&](iwx_tx_ring *ring) {
        iwx_free_tx_ring(sc, ring);
        delete ring;
    });

    /* Reset soft state. */

    ifp->if_flags &= ~IFF_RUNNING;
#ifdef AIRPORT_WCL
    // A stopped firmware scan cannot deliver its completion event.
    ic->ic_flags &= ~(IEEE80211_F_BGSCAN | IEEE80211_F_ASCAN);
    ic->ic_wcl_scan_requested = false;
    ic->ic_wcl_scan_active = ic->ic_wcl_scan_restart = false;
    ic->ic_wcl_scan_ssid_length = 0;
    ic->ic_wcl_scan_ssid_list_count = 0;
    if (ic->ic_event_handler)
        ic->ic_event_handler(ic, IEEE80211_EVT_DRIVER_STOPPED, NULL);
#else
    if (ic->ic_wfd_source && ic->ic_wcl_scan_requested) {
        ic->ic_flags &= ~IEEE80211_F_BGSCAN;
        ic->ic_wcl_scan_requested = false;
        ic->ic_wcl_scan_ssid_length = 0;
    }
#endif

    ifq_clr_oactive(&ifp->if_snd);
    ifq_flush(&ifp->if_snd);

    if (in != NULL) {
        in->in_phyctxt = NULL;
        in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20_NOHT;
        IEEE80211_ADDR_COPY(in->in_macaddr, etheranyaddr);
    }

    sc->sc_flags &= ~(IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN |
                      IWX_FLAG_SCAN_ABORTING);
    sc->sc_awdl_v14_scan_active = false;
    if (iwx_awdl_roc_busy(sc))
        iwx_awdl_roc_reset(sc);
    sc->sc_aux_roc_sta = 0;
    sc->sc_p2p_mac = 0;
    sc->sc_p2p_promisc = 0;
    sc->sc_p2p_ext_disc = 0;
    sc->sc_p2p_handle_addr = 0;
    sc->sc_p2p_bound = 0;
    sc->sc_p2p_sta = 0;
    sc->sc_p2p_queue = 0;
    memset(sc->sc_legacy_peers, 0, sizeof(sc->sc_legacy_peers));
    sc->sc_legacy_filter = {};
    sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
    sc->sc_listener_go = 0;
    sc->sc_listener_ibss = false;
    sc->sc_listener_ibss_linked_failed = false;
    sc->sc_listener_vsta = false;
    sc->sc_listener_vsta_failed = 0;
    sc->sc_listener_vsta_home = 0;
    sc->sc_awdl_vsta_supported = false;
    sc->sc_listener_phy_owned = false;
    sc->sc_awdl_he_active = false;
    sc->sc_awdl_peer_he = false;
    memset(sc->sc_awdl_peer_caps, 0, sizeof(sc->sc_awdl_peer_caps));
    sc->sc_awdl_peer_sta_config_dirty = false;
    memset(sc->sc_awdl_peer_ampdu_addr, 0, sizeof(sc->sc_awdl_peer_ampdu_addr));
    sc->sc_awdl_tlc_notif_count = 0;
    sc->sc_awdl_tlc_amsdu_size = 0;
    sc->sc_awdl_tlc_amsdu_enabled = 0;
    sc->sc_awdl_tlc_rate = 0;
    sc->sc_awdl_tx_rate_kbps = 0;
    sc->sc_awdl_tlc_amsdu_valid = false;
    sc->sc_awdl_tlc_amsdu_notifs = 0;
    sc->sc_awdl_amsdu_gate_fw = 0;
    sc->sc_awdl_amsdu_gate_host = 0;
    sc->sc_awdl_amsdu_gate_notready = 0;
    sc->sc_awdl_peer_cache_wipes = 0;
    sc->sc_awdl_mld_tx_ba_notifs = 0;
    sc->sc_awdl_mld_tx_ba_frames = 0;
    sc->sc_awdl_ba_sample = {};
    sc->sc_listener_addr_gen = 0;
    sc->sc_awdl_go_low_latency = false;
    ic->ic_awdl_transfer_busy = false;
    __atomic_store_n(&ic->ic_awdl_priority, false, __ATOMIC_RELEASE);
    __atomic_store_n(&ic->ic_awdl_last_data_us, 0, __ATOMIC_RELAXED);
    ic->ic_awdl_airdrop_active = false;
    ic->ic_awdl_bulk_rx_ms = 0;
    ic->ic_awdl_tx_pending = 0;
    sc->sc_ic.ic_awdl_legacy_protection = false;
    sc->sc_ic.ic_awdl_shared_phy = false;
    sc->sc_ic.ic_awdl_data_social_map = 0;
    sc->sc_ic.ic_awdl_tx_window_end_us = 0;
    sc->sc_awdl_share = {};
    sc->sc_awdl_widen_since_us = 0;
    sc->sc_awdl_rewidth_chan = 0;
    sc->sc_awdl_rebuild_chan = 0;
    sc->sc_awdl_rebuild_addr_gen = 0;
    sc->sc_awdl_legacy_share = {};
    sc->sc_awdl_legacy_sched_gen = 0;
    sc->sc_awdl_handle_after_us = 0;
    sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_IDLE;
    sc->sc_awdl_discovery_ready = false;
    sc->sc_awdl_discovery_deadline_us = 0;

    sc->sc_awdl_uc_tx_attempt_us = 0;
    sc->sc_awdl_last_uc_rx = ic->ic_awdl_rx_uc_data;
    __atomic_store_n(&sc->sc_awdl_scan_resume_us, 0, __ATOMIC_RELAXED);
    sc->sc_awdl_discovery_request_us = sc->sc_awdl_discovery_start_us = 0;
    sc->sc_awdl_discovery_duration_tu = sc->sc_awdl_discovery_start_delay_tu = 0;
    sc->sc_listener_stop_pending = false;
    sc->sc_mld_link_updates = 0;
    sc->sc_ic.ic_awdl_tx_qos = 0;
    sc->sc_ic.ic_awdl_llw_qos = 0;
    sc->sc_listener_candidate = 0;
    sc->sc_listener_last_data_us = 0;
    sc->sc_awdl_sta_data_paused = false;
    sc->sc_ic.ic_awdl_sta_link_suspended = false;
    sc->sc_awdl_sta_link_want_suspend = false;
    sc->sc_awdl_last_uc_rx_us = 0;
    sc->sc_awdl_coex_rewidth_cnt = 0;
    sc->sc_awdl_cdb_separate_lmac = false;
    sc->sc_awdl_peer_added = sc->sc_awdl_peer_busy = 0;
    sc->sc_awdl_peer_paused = false;
    memset(sc->sc_awdl_secondary, 0, sizeof(sc->sc_awdl_secondary));
    sc->sc_awdl_peer_tlc_configured = 0;
    sc->sc_awdl_peer_rate_ready = false;
    sc->sc_awdl_peer_llw_rate_ready = false;
    sc->sc_awdl_peer_rate_chan = 0;
    sc->sc_awdl_peer_rate_width = 0;
    sc->sc_awdl_peer_rate_retry_us = 0;
    sc->sc_awdl_sequences = {};
    sc->sc_awdl_peer_qid = -1;
    sc->sc_awdl_peer_llw_qid = -1;
    sc->sc_awdl_peer_mgmt_qid = -1;
    sc->sc_awdl_listener_data_qid = -1;
    sc->sc_awdl_mcast_qid = -1;
    sc->sc_awdl_encryption_type = 0;
    sc->sc_awdl_peer_error = sc->sc_awdl_peer_llw_error = 0;
    sc->sc_awdl_peer_llw_requested = false;
    sc->sc_awdl_ba_pending = 0;
    sc->sc_awdl_ba_reply_pending = 0;
    sc->sc_awdl_delba_suppressed = 0;
    sc->sc_awdl_primary_use_us = 0;
    sc->sc_awdl_primary_real_us = 0;
    sc->sc_awdl_ba_error = 0;
    memset(sc->sc_awdl_peer_addr, 0, sizeof(sc->sc_awdl_peer_addr));
    memset(sc->sc_awdl_peer_target, 0, sizeof(sc->sc_awdl_peer_target));
    sc->sc_ic.ic_awdl_listener_chan = 0;
    sc->sc_ic.ic_awdl_listener_width = 0;
    sc->sc_ic.ic_awdl_listener_rx_chan = 0;
    sc->sc_ic.ic_awdl_passive_chan = 0;
    sc->sc_ic.ic_awdl_listener_tx_chan = 0;
    sc->sc_ic.ic_awdl_second_chan = 0;
    sc->sc_ic.ic_awdl_second_roc = false;
    sc->sc_ic.ic_awdl_target_5g_chan = 0;
    sc->sc_awdl_ch6_qid = -1;
    sc->sc_ic.ic_awdl_listener_dwell_limit_tu = 0;
    sc->sc_flags &= ~IWX_FLAG_MAC_ACTIVE;
    sc->sc_flags &= ~IWX_FLAG_BINDING_ACTIVE;
    sc->sc_flags &= ~IWX_FLAG_STA_ACTIVE;
    sc->sc_flags &= ~IWX_FLAG_TE_ACTIVE;
    sc->sc_flags &= ~IWX_FLAG_HW_ERR;
    sc->sc_flags &= ~IWX_FLAG_TXFLUSH;

    int activeBa = 0;
    for (const auto &rxba : sc->sc_rxba_data)
        if (rxba.baid != IWX_RX_REORDER_DATA_INVALID_BAID)
            activeBa++;
    sc->sc_rx_ba_sessions = activeBa;
    sc->ba_rx.start_tidmask = 0;
    sc->ba_rx.stop_tidmask = 0;
    sc->ba_tx.start_tidmask = 0;
    sc->ba_tx.stop_tidmask = 0;

    sc->sc_newstate(ic, IEEE80211_S_INIT, -1);
    sc->ns_nstate = IEEE80211_S_INIT;

    for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwx_rxba_data *rxba = &sc->sc_rxba_data[i];
        iwx_clear_reorder_buffer(sc, rxba);
    }

    ifp->if_timer = 0;
    memset(sc->sc_tx_timer, 0, sizeof(sc->sc_tx_timer));
    sc->sc_flags &= ~IWX_FLAG_SHUTDOWN;

    splx(s);
}

int ItlIwx::
iwx_ioctl(struct _ifnet *ifp, u_long cmd, caddr_t data)
{
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    int s, err = 0, generation = sc->sc_generation;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    /*
     * Prevent processes from entering this function while another
     * process is tsleep'ing in it.
     */
    //    err = rw_enter(&sc->ioctl_rwl, RW_WRITE | RW_INTR);
    if (err == 0 && generation != sc->sc_generation) {
        //        rw_exit(&sc->ioctl_rwl);
        return ENXIO;
    }
    if (err)
        return err;
    s = splnet();

    switch (cmd) {
        case SIOCSIFADDR:
            ifp->if_flags |= IFF_UP;
            /* FALLTHROUGH */
        case SIOCSIFFLAGS:
            if (ifp->if_flags & IFF_UP) {
                if (!(ifp->if_flags & IFF_RUNNING)) {
                    err = that->iwx_init(ifp);
                }
            } else {
                if (ifp->if_flags & IFF_RUNNING)
                    that->iwx_stop(ifp);
            }
            break;

        default:
            err = ieee80211_ioctl(ifp, cmd, data);
    }

    if (err == ENETRESET) {
        err = 0;
        if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) ==
            (IFF_UP | IFF_RUNNING)) {
            that->iwx_stop(ifp);
            err = that->iwx_init(ifp);
        }
    }

    splx(s);
    //    rw_exit(&sc->ioctl_rwl);

    return err;
}

#if NBPFILTER > 0
void ItlIwx::
iwx_radiotap_attach(struct iwx_softc *sc)
{
    bpfattach(&sc->sc_drvbpf, &sc->sc_ic.ic_if, DLT_IEEE802_11_RADIO,
              sizeof (struct ieee80211_frame) + IEEE80211_RADIOTAP_HDRLEN);

    sc->sc_rxtap_len = sizeof sc->sc_rxtapu;
    sc->sc_rxtap.wr_ihdr.it_len = htole16(sc->sc_rxtap_len);
    sc->sc_rxtap.wr_ihdr.it_present = htole32(IWX_RX_RADIOTAP_PRESENT);

    sc->sc_txtap_len = sizeof sc->sc_txtapu;
    sc->sc_txtap.wt_ihdr.it_len = htole16(sc->sc_txtap_len);
    sc->sc_txtap.wt_ihdr.it_present = htole32(IWX_TX_RADIOTAP_PRESENT);
}
#endif

void ItlIwx::
iwx_mcc_task(void *arg)
{
    auto sc = static_cast<struct iwx_softc *>(arg);
    auto that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwx_mcc_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct _ifnet *ifp = &sc->sc_ic.ic_if;
    char mcc[3];
    uint8_t sourceId;
    int s = splnet();
    if ((sc->sc_flags & IWX_FLAG_SHUTDOWN) || !sc->sc_mcc_request_pending ||
        !(ifp->if_flags & IFF_RUNNING)) {
        splx(s);
        return;
    }
    memcpy(mcc, sc->sc_mcc_request, sizeof(mcc));
    sourceId = sc->sc_mcc_source;
    sc->sc_mcc_request_pending = 0;
    splx(s);

    int err = that->iwx_process_mcc_request(sc, mcc, sourceId);
    if (err) {
        s = splnet();
        const bool deferred = err == EAGAIN || (sc->sc_flags & IWX_FLAG_SHUTDOWN) ||
            !(ifp->if_flags & IFF_RUNNING);
        if (deferred && !sc->sc_mcc_request_pending) {
            memcpy(sc->sc_mcc_request, mcc, sizeof(mcc));
            sc->sc_mcc_source = sourceId;
            sc->sc_mcc_request_pending = 1;
        }
        splx(s);
        if (err != EAGAIN)
            XYLogE("%s: could not update LAR MCC (error %d)\n",
                  DEVNAME(sc), err);
    }

    s = splnet();
    bool pending = sc->sc_mcc_request_pending &&
        !(sc->sc_flags & IWX_FLAG_SHUTDOWN);
    splx(s);
    if (pending && err != EAGAIN)
        that->iwx_add_task(sc, systq, &sc->mcc_task);
}

void ItlIwx::
iwx_init_task(void *arg1)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)arg1;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    int generation = sc->sc_generation;
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg2, void *, void *) -> IOReturn {
                if (static_cast<struct iwx_softc *>(arg0)->sc_generation !=
                    *static_cast<int *>(arg2))
                    return kIOReturnAborted;
                iwx_init_task(arg0);
                return kIOReturnSuccess;
            }, arg1, &generation);
        return;
    }
    struct _ifnet *ifp = &sc->sc_ic.ic_if;

    int s = splnet();
    int fatal = (sc->sc_flags & IWX_FLAG_RFKILL);
    if (sc->sc_flags & IWX_FLAG_HW_ERR) {
        /*
         * A hardware error stopped the device. Linux restarts the hardware after one as well, and leaving it
         * down meant airportd brought it back only after a minute or more (issue #4: every cold boot lost
         * Wi-Fi for 55-90 s, and AutoJoin missed its chance). Overheating stays down; so does a device that
         * keeps failing: more than three restarts within a minute.
         */
        uint32_t now = (uint32_t)(iwx_uptime_us() / 1000000);
        unsigned recent = 0;
        for (unsigned k = 0; k < nitems(sc->sc_hw_err_restarts); k++)
            if (sc->sc_hw_err_restarts[k] && now - sc->sc_hw_err_restarts[k] < 60)
                recent++;
        if (sc->sc_hw_err_final || recent >= 3) {
            fatal = 1;
        } else {
            memmove(sc->sc_hw_err_restarts, sc->sc_hw_err_restarts + 1, sizeof(sc->sc_hw_err_restarts) - sizeof(uint32_t));
            sc->sc_hw_err_restarts[nitems(sc->sc_hw_err_restarts) - 1] = now ? now : 1;
        }
    }
#ifdef AIRPORT_WCL
    iwx_record_diagnostic(sc, "recovery-execute", __FUNCTION__, __LINE__, fatal ? 1 : 0, 0);
    iwx_publish_diagnostics(sc);
#endif

    //    rw_enter_write(&sc->ioctl_rwl);
    if (generation != sc->sc_generation) {
        //        rw_exit(&sc->ioctl_rwl);
        splx(s);
        return;
    }

    if (!fatal && (sc->sc_flags & IWX_FLAG_HW_ERR))
        iwx_awdl_note_dropped(sc);
    // A fault during auxiliary MLD ROC backs off only the auxiliary visits.
    // Association, normal wake and a fault on an unrelated GO stay out of this budget.
    const bool scheduled = sc->sc_use_mld_api ?
        iwx_awdl_roc_busy(sc) && iwx_awdl_roc_is_ch6(sc) : sc->sc_awdl_discovery_request_us != 0;
    if (!fatal && (sc->sc_flags & IWX_FLAG_HW_ERR) && scheduled) {
        auto action = sc->sc_awdl_sched_faults.onNewGeneration(true, true, iwx_uptime_us(),
            &sc->sc_awdl_sched_resume_us);
        if (action == ItlAWDL::SchedGenAction::Stop)
            sc->sc_awdl_sched_resume_us = UINT64_MAX;
        if (action == ItlAWDL::SchedGenAction::Pause || action == ItlAWDL::SchedGenAction::Stop)
            XYLogE("AWDL auxiliary scheduling paused after %u firmware faults, resume_us=%llu\n",
                sc->sc_awdl_sched_faults.faults, sc->sc_awdl_sched_resume_us);
    }
    if (ifp->if_flags & IFF_RUNNING)
        that->iwx_stop(ifp);
    else
        sc->sc_flags &= ~IWX_FLAG_HW_ERR;

    if (!fatal && (ifp->if_flags & (IFF_UP | IFF_RUNNING)) == IFF_UP)
#ifdef AIRPORT_WCL
    {
        int error = that->iwx_init(ifp);
        if (error && error != ENXIO && !(ifp->if_flags & IFF_RUNNING)) {
            sc->sc_ic.ic_wcl_mac_reconfig = false;
            ifp->if_flags &= ~IFF_UP;
            if (sc->sc_ic.ic_event_handler)
                sc->sc_ic.ic_event_handler(&sc->sc_ic, IEEE80211_EVT_DRIVER_STOPPED, NULL);
        }
    }
#else
        that->iwx_init(ifp);
#endif

    //    rw_exit(&sc->ioctl_rwl);
    splx(s);
}

int ItlIwx::
iwx_resume(struct iwx_softc *sc)
{
    pcireg_t reg;

    /* Clear device-specific "PCI retry timeout" register (41h). */
    reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag, 0x40);
    pci_conf_write(sc->sc_pct, sc->sc_pcitag, 0x40, reg & ~0xff00);

    if (!sc->sc_msix) {
        /* Hardware bug workaround. */
        reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag,
                            PCI_COMMAND_STATUS_REG);
        if (reg & PCI_COMMAND_INTERRUPT_DISABLE)
            reg &= ~PCI_COMMAND_INTERRUPT_DISABLE;
        pci_conf_write(sc->sc_pct, sc->sc_pcitag,
                       PCI_COMMAND_STATUS_REG, reg);
    }

    int err = iwx_prepare_card_hw(sc);
    if (err == 0 && sc->sc_msix)
        iwx_conf_msix_hw(sc, 1);

    iwx_enable_rfkill_int(sc);
    iwx_check_rfkill(sc);

    return err;
}

int ItlIwx::
iwx_activate(struct iwx_softc *sc, int act)
{
    struct _ifnet *ifp = &sc->sc_ic.ic_if;

    switch (act) {
        case DVACT_QUIESCE:
            /* Also cancel a firmware load that has not reached IFF_RUNNING. */
            iwx_stop(ifp);
            break;
        case DVACT_RESUME:
            return iwx_resume(sc);
        case DVACT_WAKEUP:
            if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) != IFF_UP)
                break;
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            break;
    }
    return 0;
}

void ItlIwx::observeTiming(const uint8_t *peer)
{
    if (!getMainWorkLoop()->inGate()) {
        getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
            static_cast<ItlIwx *>(owner)->observeTiming(static_cast<const uint8_t *>(arg));
            return kIOReturnSuccess;
        }, const_cast<uint8_t *>(peer));
        return;
    }
    auto *sc = &com;
    auto &session = sc->sc_timing;
    if (session.configuring) {
        if (!peer)
            session.cancel = true;
        return;
    }
    if (!peer && !session.active)
        return;
    if (!(sc->sc_ic.ic_if.if_flags & IFF_RUNNING) ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        if (session.active) {
            timeout_del(&sc->sc_timing_timer);
            session = {};
            sc->sc_pcitag->setProperty("AirportItlwm-Timing", "radio down");
            sc->sc_pcitag->removeProperty("AirportItlwm-TimingSample");
        }
        return;
    }

    IwxTiming::Command cmd = {};
    if (peer) {
        if (!iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_TIME_SYNC_BOTH_FTM_TM) ||
            iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_FTM_CALIBRATED) ||
            iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IwxTiming::Config) != 1)
            return;
        // Earlier images omit the legacy notification versions from the TLV.
        for (uint8_t id = IwxTiming::Receive; id <= IwxTiming::Confirm; ++id) {
            const auto ver = iwx_lookup_notif_ver(sc, IWX_LEGACY_GROUP, id);
            if (ver != 1 && ver != IWX_FW_CMD_VER_UNKNOWN)
                return;
        }
        // A second request cannot take over the firmware's only timing slot.
        if (session.active)
            return;
        cmd.protocols[0] = 3; // TM and FTM
        memcpy(cmd.peer, peer, 6);
        sc->sc_pcitag->removeProperty("AirportItlwm-TimingSample");
    } else {
        timeout_del(&sc->sc_timing_timer);
        memcpy(cmd.peer, session.peer, 6);
    }

    const int generation = sc->sc_generation;
    session.active = false;
    session.configuring = true;
    const int error = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IwxTiming::Config),
        0, sizeof(cmd), &cmd);
    // commandSleep drops the gate. A reset invalidates the command and the peer.
    if (generation != sc->sc_generation || !session.configuring)
        return;
    const bool cancel = session.cancel;
    const auto frames = session.frames, matched = session.matched;
    session = {};
    if (!peer || error) {
        char status[104];
        snprintf(status, sizeof(status), "%s error=%d frames=%u matched=%u",
                 peer ? "enable" : "disable", error, frames, matched);
        sc->sc_pcitag->setProperty("AirportItlwm-Timing", status);
        return;
    }

    memcpy(session.peer, cmd.peer, 6);
    session.generation = generation;
    session.deadline = iwx_uptime_us() + IwxTiming::WindowMs * 1000ULL;
    session.active = true;
    if (cancel || !timeout_add_msec(&sc->sc_timing_timer, IwxTiming::WindowMs)) {
        observeTiming(nullptr);
        return;
    }
    sc->sc_pcitag->setProperty("AirportItlwm-Timing", "observing");
}

void ItlIwx::iwx_timing_timeout(void *arg)
{
    auto *sc = static_cast<iwx_softc *>(arg);
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    that->getMainCommandGate()->runAction([](OSObject *owner, void *, void *, void *, void *) -> IOReturn {
        auto *driver = static_cast<ItlIwx *>(owner);
        const auto &s = driver->com.sc_timing;
        if (s.active && iwx_uptime_us() >= s.deadline)
            driver->observeTiming(nullptr);
        return kIOReturnSuccess;
    });
}

void ItlIwx::iwx_timing_notification(struct iwx_softc *sc, struct iwx_rx_packet *pkt)
{
    IwxTiming::Sample sample;
    auto &session = sc->sc_timing;
    if (!session.consume(pkt->data, iwx_rx_packet_payload_len(pkt),
                         pkt->hdr.cmd == IwxTiming::Confirm, sc->sc_generation, iwx_uptime_us(), sample))
        return;
    char status[176];
    snprintf(status, sizeof(status), "gen=%u %s %s ticks10ns=%llu,%llu maxError10ns=%u,%u matched=%u",
             sc->sc_generation, sample.ftm ? "FTM" : "TM", sample.tx ? "TX-T1/T4" : "RX-T2/T3",
             sample.first, sample.second, sample.firstError, sample.secondError, session.matched);
    sc->sc_pcitag->setProperty("AirportItlwm-TimingSample", status);
}

ItlFtm::Capabilities ItlIwx::ftmCapabilities()
{
    auto *sc = &com;
    ItlFtm::Capabilities caps = {};
    caps.initiator = iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_FTM_CALIBRATED);
    caps.requestVersion = iwx_lookup_cmd_ver(sc, ItlFtm::LocationGroup, ItlFtm::RangeRequest);
    caps.responseVersion = iwx_lookup_notif_ver(sc, ItlFtm::LocationGroup, ItlFtm::RangeResponse);
    caps.rttAccuracy = iwx_fw_has_api(sc, IWX_UCODE_TLV_API_FTM_RTT_ACCURACY);
    caps.secureLtf = iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_SECURE_LTF_SUPPORT);
    return caps;
}

int ItlIwx::setFtmKey(const ItlFtm::PeerKey &key)
{
    if (!getMainWorkLoop()->inGate())
        return getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
            return static_cast<ItlIwx *>(owner)->setFtmKey(*static_cast<const ItlFtm::PeerKey *>(arg));
        }, const_cast<ItlFtm::PeerKey *>(&key));
    return com.sc_ftm.setKey(key, ftmCapabilities(), com.sc_generation);
}

int ItlIwx::startFtm(const ItlFtm::Request &request, ItlFtm::Completion completion, void *context)
{
    if (!getMainWorkLoop()->inGate()) {
        struct Call { const ItlFtm::Request &request; ItlFtm::Completion completion; void *context; } call{request, completion, context};
        return getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
            auto &call = *static_cast<Call *>(arg);
            return static_cast<ItlIwx *>(owner)->startFtm(call.request, call.completion, call.context);
        }, &call);
    }
    auto *sc = &com;
    auto *ic = &sc->sc_ic;
    if (!(ic->ic_if.if_flags & IFF_RUNNING) || sc->sc_scan_active ||
        iwx_awdl_listener_refitting(sc) || iwx_awdl_listener_setting_up(sc) ||
        sc->sc_listener_stop_pending || (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN |
        IWX_FLAG_SCAN_ABORTING | IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        return EBUSY;
    if (!request.count || request.count > ItlFtm::MaxPeers)
        return EINVAL;
    unsigned ap = request.count;
    if (ic->ic_state == IEEE80211_S_RUN && ic->ic_bss) {
        for (unsigned i = 0; i < request.count; ++i) {
            if (!memcmp(request.peers[i].address, ic->ic_bss->ni_bssid, 6)) {
                ap = i;
                break;
            }
        }
    }
    uint8_t staId = IWX_STATION_ID;
    if (ap < request.count) {
        // The associated AP shares PMF counters with STA traffic.
        if (request.peers[ap].protection != ItlFtm::Protection::None) return ENOTSUP;
        if (!(sc->sc_flags & IWX_FLAG_STA_ACTIVE) || iwx_awdl_window_active(sc) ||
            sc->sc_awdl_discovery_ready) return EBUSY;
        if (sc->sc_use_mld_api) {
            // ic_bss is link slot zero, even when another link is primary.
            staId = sc->sc_mld_sta_ids[0];
            if (staId >= 32 || !(sc->sc_mld_active_sta_mask & (1U << staId))) return EBUSY;
        }
    }
    const uint8_t channel = request.peers[0].channel;
    uint8_t channelIndex = channel;
    const bool awdl = ap == request.count && iwx_awdl_listener_is_up(sc);
    const bool roc = iwx_awdl_roc_busy(sc);
    const auto caps = ftmCapabilities();
    auto radioRequest = request;
    const uint64_t now = iwx_uptime_us();
    if (awdl) {
        if ((roc && (!iwx_awdl_roc_running(sc) || sc->sc_p2p_roc_chan != channel)) ||
            !iwx_awdl_tx_ready(ic, channel))
            return EBUSY;
        // Use only the TX grant already held by AWDL. The native timeout is an upper bound.
        uint64_t deadline = 0;
        if (roc)
            deadline = sc->sc_p2p_start_us + uint64_t(sc->sc_p2p_dwell_tu) * IEEE80211_DUR_TU;
        else if (sc->sc_awdl_discovery_ready)
            deadline = sc->sc_awdl_discovery_deadline_us;
        if (deadline) {
            const uint64_t reserve = 3 * IEEE80211_DUR_TU;
            if (deadline <= now + reserve)
                return EBUSY;
            const uint64_t quantum = caps.requestVersion == 5 ? 100 : 1;
            const uint64_t budget = (deadline - now - reserve) / (1000 * quantum) * quantum;
            if (!budget)
                return EBUSY;
            if (radioRequest.timeoutMs > budget)
                radioRequest.timeoutMs = uint32_t(budget);
        }
    } else {
        if (roc || ic->ic_state != IEEE80211_S_RUN || sc->ns_nstate != IEEE80211_S_RUN ||
            !ic->ic_bss || !ic->ic_bss->ni_chan || ic->ic_bss->ni_chan == IEEE80211_CHAN_ANYC ||
            channel != ieee80211_chan2number(ic, ic->ic_bss->ni_chan))
            return EBUSY;
        channelIndex = ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan);
        memcpy(radioRequest.bssid, ic->ic_bss->ni_bssid, 6);
    }
    const auto *source = awdl ? ic->ic_awdl_addr : ic->ic_myaddr;
    if (!request.useRadioSource && memcmp(source, request.source, 6)) return EINVAL;
    if (!isset(ic->ic_chan_active, channelIndex)) return EBUSY;
    const auto &chan = ic->ic_channels[channelIndex];
    const uint8_t band = IEEE80211_IS_CHAN_2GHZ(&chan) ? 1 : IEEE80211_IS_CHAN_6GHZ(&chan) ? 2 : 0;
    for (unsigned i = 0; i < request.count; ++i) {
        if (request.peers[i].channel != channel) return EBUSY;
        if (request.peers[i].band != band) return EINVAL;
    }
    if (request.useRadioSource)
        memcpy(radioRequest.source, source, 6);
    ItlFtm::Command command;
    size_t length;
    auto &session = sc->sc_ftm;
    int error = session.begin(radioRequest, caps, sc->sc_generation, now,
        completion, context, command, length);
    if (error) return error;
    if (ap < request.count) {
        if (caps.requestVersion == 13)
            command.v13.ap[ap].sta_id = staId;
        else if (caps.requestVersion >= 14)
            command.v14.ap[ap].sta_id = staId;
    }
    const int generation = sc->sc_generation;
    const uint8_t token = session.token;
    uint32_t status = 0;
    error = iwx_send_cmd_pdu_status(sc, IWX_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeRequest),
        length, &command, &status);
    ItlFtm::erase(&command, sizeof(command));
    if (generation != sc->sc_generation) return ENXIO;
    ItlFtm::End deferred;
    if (const int result = session.submitted(generation, token, error, status, deferred))
        return result;
    if (deferred != ItlFtm::End::None)
        return abortFtm(request.cookie, deferred);
    const uint64_t afterCommand = iwx_uptime_us();
    if (session.matches(generation, token) && session.ending == ItlFtm::End::None) {
        if (!timeout_add_msec(&sc->sc_ftm_timer, session.remainingMs(afterCommand))) {
            abortFtm(request.cookie, ItlFtm::End::Failed);
            return ENOMEM;
        }
    }
    return 0;
}

int ItlIwx::cancelFtm(uint64_t cookie)
{
    return abortFtm(cookie, ItlFtm::End::Cancelled);
}

int ItlIwx::abortFtm(uint64_t cookie, ItlFtm::End end)
{
    if (!getMainWorkLoop()->inGate())
        return getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *reason, void *, void *) -> IOReturn {
            return static_cast<ItlIwx *>(owner)->abortFtm(*static_cast<uint64_t *>(arg), *static_cast<ItlFtm::End *>(reason));
        }, &cookie, &end);
    auto *sc = &com;
    auto &session = sc->sc_ftm;
    if (!session.startAbort(cookie, end)) return ENOENT;
    if (session.submitting) return 0;
    const int generation = sc->sc_generation;
    const uint8_t token = session.token;
    const uint8_t command[4] = {token, 0, 0, 0};
    timeout_del(&sc->sc_ftm_timer);
    const int error = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeAbort),
        0, sizeof(command), command);
    if (generation != sc->sc_generation) return ENXIO;
    session.aborted(generation, token, error);
    return error;
}

void ItlIwx::iwx_ftm_timeout(void *arg)
{
    auto *sc = static_cast<iwx_softc *>(arg);
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    that->getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
        auto *sc = static_cast<iwx_softc *>(arg);
        auto &session = sc->sc_ftm;
        if (!session.expired(sc->sc_generation, iwx_uptime_us()))
            return kIOReturnSuccess;
        static_cast<ItlIwx *>(owner)->abortFtm(session.request.cookie, ItlFtm::End::Timeout);
        return kIOReturnSuccess;
    }, sc);
}

void ItlIwx::iwx_ftm_response(struct iwx_softc *sc, struct iwx_rx_packet *packet)
{
    auto &session = sc->sc_ftm;
    ItlFtm::Event event;
    if (session.receive(packet->data, iwx_rx_packet_payload_len(packet), sc->sc_generation, event)) return;
    if (event.end != ItlFtm::End::None)
        timeout_del(&sc->sc_ftm_timer);
    session.deliver(event);
}
