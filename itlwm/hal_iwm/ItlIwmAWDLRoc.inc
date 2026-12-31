// IWM HOT_SPOT_CMD v1, with CHANNEL_CONFIG v2 (ULTRA_HB_CHANNELS).
// The host scheduler owns the slot. Only the AUX time event owns the radio.
struct iwm_awdl_roc_cmd {
    uint32_t mac, action, uid, station;
    iwm_fw_channel_info channel;
    uint8_t address[IEEE80211_ADDR_LEN];
    uint16_t reserved;
    uint32_t applyGP2, maxDelayTU, durationTU;
} __packed;
static_assert(sizeof(iwm_awdl_roc_cmd) == 44, "HOT_SPOT_CMD v1");

static uint64_t iwm_awdl_roc_now()
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

void iwm_awdl_roc::notify(Event event, struct ieee80211com &ic)
{
    // START and even END can precede the synchronous reply carrying the UID.
    if (phase == Submitted) {
        if (earlyCount < nitems(early))
            early[earlyCount++] = event;
        else
            phase = Failed;
        return;
    }
    if (event.uid != uid)
        return;
    if (phase == Canceling && (event.action & IWM_TE_V2_NOTIF_HOST_EVENT_END))
        ended = true;
    if (phase != Waiting && phase != Running)
        return;
    if (!event.status || (event.action & IWM_TE_V2_NOTIF_HOST_EVENT_END)) {
        if (event.action & IWM_TE_V2_NOTIF_HOST_EVENT_END)
            ++ic.ic_awdl_roc_ended;
        else
            ++ic.ic_awdl_roc_not_sched;
        phase = Idle;
    } else if (phase == Waiting && (event.action & IWM_TE_V2_NOTIF_HOST_EVENT_START)) {
        ++ic.ic_awdl_roc_started;
        ic.ic_awdl_roc_delay_us = event.gp2 - startGP2;
        startGP2 = event.gp2;
        phase = Running;
    }
}

void ItlIwm::
iwm_awdl_roc_notify(struct iwm_softc *sc, const struct iwm_time_event_notif *notif)
{
    // A time event can end while its command sleeps. Reconcile the final
    // phase on every exit, including early notifications and command errors.
    IwmAwdlRocExit reconcile{sc, sc->sc_generation};
    auto &roc = sc->sc_awdl_roc;
    if (!roc.busy() || roc.generation != sc->sc_generation)
        return;
    const auto previous = roc.phase;
    roc.notify({le32toh(notif->unique_id), le32toh(notif->action),
                le32toh(notif->status), le32toh(notif->timestamp)}, sc->sc_ic);
    if (previous == iwm_awdl_roc::Running && !roc.busy() && sc->txq[IWM_DQA_AUX_QUEUE].queued)
        roc.phase = iwm_awdl_roc::Draining;
    if (previous != roc.phase && roc.phase == iwm_awdl_roc::Running && sc->sc_ic.ic_awdl_tx_reclaim)
        sc->sc_ic.ic_awdl_tx_reclaim(&sc->sc_ic);
}

bool ItlIwm::
iwm_awdl_roc_allowed(struct iwm_softc *sc, uint8_t chan)
{
    if (sc->sc_device_family != IWM_DEVICE_FAMILY_9000 || !sc->sc_mqrx_supported ||
        !isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT) ||
        !isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_HOTSPOT_SUPPORT) ||
        !isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_ULTRA_HB_CHANNELS) ||
        !isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
        !iwm_awdl_listener_allowed(sc, chan))
        return false;
    const uint16_t flags = sc->sc_awdl_channel_flags[chan];
    const unsigned required = IWM_NVM_CHANNEL_VALID | IWM_NVM_CHANNEL_ACTIVE | IWM_NVM_CHANNEL_WIDE;
    return (flags & required) == required && !(flags & (IWM_NVM_CHANNEL_RADAR | IWM_NVM_CHANNEL_DFS)) &&
        !(sc->sc_ic.ic_channels[chan].ic_flags & IEEE80211_CHAN_PASSIVE);
}

int ItlIwm::
iwm_awdl_roc_command(struct iwm_softc *sc, bool add, uint32_t gp2)
{
    IwmAwdlRocExit reconcile{sc, sc->sc_generation};
    auto &roc = sc->sc_awdl_roc;
    const int generation = sc->sc_generation;
    iwm_awdl_roc_cmd cmd = {};
    cmd.mac = htole32(IWM_MAC_INDEX_AUX);
    cmd.action = htole32(add ? IWM_FW_CTXT_ACTION_ADD : IWM_FW_CTXT_ACTION_REMOVE);
    cmd.station = htole32(IWM_AUX_STA_ID);
    if (add) {
        cmd.channel.channel = htole32(roc.channel);
        cmd.channel.band = roc.channel == 6 ? IWM_PHY_BAND_24 : IWM_PHY_BAND_5;
        IEEE80211_ADDR_COPY(cmd.address, sc->sc_ic.ic_awdl_addr);
        cmd.applyGP2 = htole32(gp2);
        cmd.maxDelayTU = htole32(8);
        cmd.durationTU = htole32(roc.durationUS / IEEE80211_DUR_TU);
    } else {
        cmd.uid = htole32(roc.uid);
    }

    struct iwm_host_cmd request = {};
    uint32_t reply[2] = {};
    request.id = IWM_HOT_SPOT_CMD;
    request.flags = IWM_CMD_WANT_RESP;
    request.len[0] = sizeof(cmd);
    request.data[0] = &cmd;
    request.resp_pkt_len = sizeof(iwm_rx_packet) + sizeof(reply);
    int err = iwm_send_cmd(sc, &request);
    auto *packet = request.resp_pkt;
    if (!err) {
        if (!packet || (packet->hdr.flags & IWM_CMD_FAILED_MSK) ||
            iwm_rx_packet_payload_len(packet) != sizeof(reply))
            err = EIO;
        else
            memcpy(reply, packet->data, sizeof(reply));
    }
    if (packet)
        iwm_free_resp(sc, &request);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (add) {
        if (err || reply[1])
            ++sc->sc_ic.ic_awdl_roc_resp_err;
        else
            ++sc->sc_ic.ic_awdl_roc_sent;
    }
    if (sc->sc_awdl_stopping)
        iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
    if (sc->sc_newstate_pending)
        iwm_add_task(sc, sc->sc_nswq, &sc->newstate_task);
    if (add && (err == ENOSPC || err == ENOMEM)) {
        roc = {};
        return err;
    }
    if (!add && roc.ended) {
        roc = {};
        return 0;
    }
    if (err || roc.phase == iwm_awdl_roc::Failed || (!add && reply[1])) {
        roc.phase = iwm_awdl_roc::Failed;
        IWM_RESTART(sc, "awdl-roc-command", err ? err : EIO, roc.channel);
        return err ? err : EIO;
    }
    if (!add || reply[1]) {
        roc.phase = iwm_awdl_roc::Idle;
        return add ? EBUSY : 0;
    }
    roc.uid = le32toh(reply[0]);
    roc.phase = iwm_awdl_roc::Waiting;
    for (unsigned i = 0; i < roc.earlyCount; i++)
        roc.notify(roc.early[i], sc->sc_ic);
    return roc.busy() ? 0 : EAGAIN;
}

int ItlIwm::
iwm_awdl_roc_stop(struct iwm_softc *sc)
{
    IwmAwdlRocExit reconcile{sc, sc->sc_generation};
    auto &roc = sc->sc_awdl_roc;
    if (!roc.busy() || roc.generation != sc->sc_generation)
        return 0;
    if (roc.phase == iwm_awdl_roc::Submitted || roc.phase == iwm_awdl_roc::Canceling)
        return EBUSY;
    if (roc.phase == iwm_awdl_roc::Failed)
        return EIO;
    const bool cancel = roc.phase != iwm_awdl_roc::Draining;
    const int generation = sc->sc_generation;
    if (sc->txq[IWM_DQA_AUX_QUEUE].queued) {
        roc.phase = iwm_awdl_roc::Canceling;
        const int err = iwm_flush_tx_path(sc, 1U << IWM_DQA_AUX_QUEUE);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (sc->sc_awdl_stopping)
            iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
        if (sc->sc_newstate_pending)
            iwm_add_task(sc, sc->sc_nswq, &sc->newstate_task);
        if (err || sc->txq[IWM_DQA_AUX_QUEUE].queued) {
            roc.phase = iwm_awdl_roc::Failed;
            IWM_RESTART(sc, "awdl-roc-drain", err ? err : EIO, roc.channel);
            return err ? err : EIO;
        }
    }
    if (!cancel || roc.ended) {
        roc = {};
        return 0;
    }
    roc.phase = iwm_awdl_roc::Canceling;
    return iwm_awdl_roc_command(sc, false, 0);
}

int ItlIwm::
iwm_awdl_roc_start(struct iwm_softc *sc, uint8_t chan, uint16_t dwellTU)
{
    auto &ic = sc->sc_ic;
    IwmAwdlRocExit reconcile{sc, sc->sc_generation};
    auto &roc = sc->sc_awdl_roc;
    const auto *bss = ic.ic_bss;
    if (!sc->sc_awdl_shared || !sc->sc_awdl_listener_up || !ic.ic_awdl_addr_gen ||
        !iwm_awdl_share_home(sc, sc->sc_awdl_listener_chan) ||
        chan == sc->sc_awdl_listener_chan || !iwm_awdl_roc_allowed(sc, chan))
        return ENOTSUP;
    if (!iwm_awdl_radio_ready(sc) || (sc->sc_flags & IWM_FLAG_TE_ACTIVE) ||
        sc->sc_awdl_stopping || sc->sc_awdl_setting_up || sc->sc_ftm.active ||
        sc->sc_sap.stack)
        return EBUSY;
    if (roc.busy()) {
        if (iwm_awdl_roc_now() >= roc.deadline) {
            const int err = iwm_awdl_roc_stop(sc);
            return err ? err : EAGAIN;
        }
        return roc.channel == chan && (roc.phase == iwm_awdl_roc::Waiting ||
            roc.phase == iwm_awdl_roc::Running) ? 0 : EBUSY;
    }
    if (sc->txq[IWM_DQA_AUX_QUEUE].queued)
        return EBUSY;
    const unsigned duration = MIN(unsigned(dwellTU), 76U);
    if (duration < 8 || unsigned(bss->ni_intval) * bss->ni_dtimperiod < duration + 20)
        return EAGAIN;
    if (!iwm_nic_lock(sc))
        return EBUSY;
    const uint32_t gp2 = iwm_read_prph(sc, IWM_DEVICE_SYSTEM_TIME_REG);
    iwm_nic_unlock(sc);
    if (gp2 == UINT32_MAX)
        return EIO;
    roc = {};
    roc.phase = iwm_awdl_roc::Submitted;
    roc.channel = chan;
    roc.generation = sc->sc_generation;
    roc.startGP2 = gp2;
    roc.durationUS = duration * IEEE80211_DUR_TU;
    roc.deadline = iwm_awdl_roc_now() + uint64_t(duration) * IEEE80211_DUR_TU;
    const int err = iwm_awdl_roc_command(sc, true, gp2);
    if (err)
        return err;
    if (!iwm_awdl_radio_ready(sc) || sc->sc_awdl_stopping || !sc->sc_awdl_listener_up ||
        !iwm_awdl_share_home(sc, sc->sc_awdl_listener_chan) ||
        sc->sc_awdl_addr_gen != ic.ic_awdl_addr_gen || iwm_awdl_roc_now() >= roc.deadline) {
        const int cancel = iwm_awdl_roc_stop(sc);
        return cancel ? cancel : EAGAIN;
    }
    return 0;
}

bool ItlIwm::
iwm_awdl_roc_ready(struct iwm_softc *sc, uint8_t chan, uint32_t lifetime)
{
    const auto &roc = sc->sc_awdl_roc;
    const auto &ic = sc->sc_ic;
    const uint32_t needed = lifetime + 2000;
    if (roc.phase != iwm_awdl_roc::Running || roc.generation != sc->sc_generation ||
        roc.channel != chan || !sc->sc_awdl_shared || !sc->sc_awdl_listener_up ||
        sc->sc_awdl_stopping || sc->sc_awdl_setting_up || (sc->sc_flags & IWM_FLAG_TE_ACTIVE) ||
        sc->sc_awdl_addr_gen != ic.ic_awdl_addr_gen || ic.ic_state != IEEE80211_S_RUN ||
        !iwm_awdl_share_home(sc, sc->sc_awdl_listener_chan) ||
        !iwm_awdl_radio_ready(sc) || !iwm_awdl_roc_allowed(sc, chan) ||
        sc->txq[IWM_DQA_AUX_QUEUE].queued || iwm_awdl_roc_now() + needed >= roc.deadline ||
        !iwm_nic_lock(sc))
        return false;
    const uint32_t gp2 = iwm_read_prph(sc, IWM_DEVICE_SYSTEM_TIME_REG);
    iwm_nic_unlock(sc);
    // GP2 wraps every 2^32 microseconds. Compare the elapsed interval, not absolute timestamps.
    return gp2 != UINT32_MAX && roc.durationUS > needed && gp2 - roc.startGP2 < roc.durationUS - needed;
}

int ItlIwm::
iwm_awdl_roc_tx(struct iwm_softc *sc, uint8_t chan, const uint8_t *frame, size_t len)
{
    if (len > MCLBYTES)
        return EMSGSIZE;
    const auto *wh = reinterpret_cast<const ieee80211_frame *>(frame);
    if (len < ieee80211_get_hdrlen(wh))
        return EINVAL;
    if (ieee80211_has_qos(wh) && (ieee80211_get_qos(wh) & IEEE80211_QOS_AMSDU))
        return ENOTSUP;
    mbuf_t packet;
    if (mbuf_gethdr(MBUF_DONTWAIT, MBUF_TYPE_DATA, &packet))
        return ENOMEM;
    if (len > mbuf_get_mhlen() && (mbuf_mclget(MBUF_DONTWAIT, MBUF_TYPE_DATA, &packet) ||
        !(mbuf_flags(packet) & MBUF_EXT))) {
        mbuf_freem(packet);
        return ENOMEM;
    }
    memcpy(mbuf_data(packet), frame, len);
    mbuf_setlen(packet, len);
    mbuf_pkthdr_setlen(packet, len);
    auto &ic = sc->sc_ic;
    auto *ni = ieee80211_ref_node(&sc->sc_awdl_node->in_ni);
    const int err = iwm_tx(sc, packet, ni, EDCA_AC_BE, nullptr, chan);
    if (err) {
        ieee80211_release_node(&ic, ni);
        if (err != EAGAIN)
            ic.ic_awdl_tx_err++;
        return err;
    }
    ic.ic_awdl_tx_sent++;
    return 0;
}
