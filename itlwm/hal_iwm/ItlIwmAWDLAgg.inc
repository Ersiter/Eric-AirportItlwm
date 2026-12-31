// One VHT peer on the listener. Management and ordinary data stay on
// the general-purpose station while the peer owns its own BA sequence space.
static bool iwm_awdl_agg_home(const struct iwm_softc *sc)
{
    const auto *bss = sc->sc_ic.ic_bss;
    if (!sc->sc_awdl_shared)
        return sc->sc_awdl_node && sc->sc_awdl_node->in_ni.ni_chw == IEEE80211_CHAN_WIDTH_80 &&
            sc->sc_ic.ic_state != IEEE80211_S_RUN;
    return bss && bss->ni_chw == IEEE80211_CHAN_WIDTH_80 &&
        sc->sc_awdl_node && sc->sc_awdl_node->in_ni.ni_chan == bss->ni_chan;
}

static iwm_awdl_vht iwm_awdl_agg_caps(struct iwm_softc *sc, const uint8_t *peer, int ampdu)
{
    const auto *vht = reinterpret_cast<const ieee80211_ie_vhtcap *>(peer + 38);
    if (!sc->txq[IWM_AWDL_AGG_QUEUE].desc || !peer[37] ||
        vht->ie != IEEE80211_ELEMID_VHT_CAP || vht->len != sizeof(*vht) - 2)
        return {};
    const uint16_t rx = le16toh(vht->supp_mcs.rx_mcs_map);
    const uint16_t tx = le16toh(sc->sc_ic.ic_vht_tx_mcs_map);
    const unsigned rx2 = (rx >> 2) & 3, tx2 = (tx >> 2) & 3;
    if (rx2 == IEEE80211_VHT_MCS_NOT_SUPPORTED || tx2 == IEEE80211_VHT_MCS_NOT_SUPPORTED)
        return {};
    const uint32_t caps = le32toh(vht->vht_cap_info);
    const uint32_t local = sc->sc_ic.ic_vhtcaps;
    const IwmAwdlTxRate::Caps negotiated = {tx, rx, IWM_ANT_AB, true,
        !!(local & caps & IEEE80211_VHTCAP_SHORT_GI_80),
        !!(local & IEEE80211_VHTCAP_RXLDPC), !!(caps & IEEE80211_VHTCAP_RXLDPC),
        !!(local & IEEE80211_VHTCAP_TXSTBC), !!(caps & IEEE80211_VHTCAP_RXSTBC_MASK)};
    const auto initial = [&]() -> iwm_awdl_vht {
    const uint32_t sgi = (caps & sc->sc_ic.ic_vhtcaps & IEEE80211_VHTCAP_SHORT_GI_80) ? RATE_MCS_SGI_MSK : 0;
    const uint32_t limit = (caps & IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK) >>
        IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT;
    return {RATE_MCS_VHT_MSK | RATE_MCS_CHAN_WIDTH_80 | (IWM_ANT_AB << RATE_MCS_ANT_POS) |
            (1U << RATE_VHT_MCS_NSS_POS) | sgi | (7U + MIN(rx2, tx2)),
        IWM_STA_FLG_FAT_EN_80MHZ | IWM_STA_FLG_MIMO_EN_MIMO2 |
            (limit << IWM_STA_FLG_MAX_AGG_SIZE_SHIFT) |
            (uint32_t((ampdu >> 2) & 7) << IWM_STA_FLG_AGG_MPDU_DENS_SHIFT)};
    };
    auto result = initial();
    result.negotiated = negotiated;
    return result;
}

static uint64_t iwm_awdl_agg_now()
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000;
}

static iwm_lq_cmd iwm_awdl_agg_lq(const iwm_awdl_agg &a)
{
    iwm_lq_cmd lq = {};
    lq.sta_id = IWM_AWDL_AGG_STA;
    lq.single_stream_ant_msk = IWM_ANT_A;
    lq.dual_stream_ant_msk = IWM_ANT_AB;
    lq.agg_time_limit = htole16(4000);
    lq.agg_disable_start_th = 3;
    lq.agg_frame_cnt_limit = IwmAwdlAgg::aggFrameLimit(a.window);
    int i = 0;
    for (int mcs = int(a.rate & 15); mcs >= 4; --mcs)
        lq.rs_table[i++] = htole32((a.rate & ~15U) | mcs);
    lq.mimo_delim = i;
    const uint32_t siso = RATE_MCS_VHT_MSK | RATE_MCS_CHAN_WIDTH_80 | (IWM_ANT_A << RATE_MCS_ANT_POS);
    for (int mcs = 7; mcs >= 2; --mcs)
        lq.rs_table[i++] = htole32(siso | mcs);
    for (; i < IWM_LQ_MAX_RETRY_NUM; ++i) {
        const auto idx = i < IWM_LQ_MAX_RETRY_NUM - 2 ? IWL_RATE_24M_INDEX : IWL_RATE_6M_INDEX;
        lq.rs_table[i] = htole32((IWM_ANT_A << RATE_MCS_ANT_POS) | iwl_mvm_mac80211_idx_to_hwrate(idx));
    }
    if (a.rates.limit) {
        const auto table = IwmAwdlTxRate::build(a.negotiated, a.rates.selected);
        lq.mimo_delim = table.mimo;
        for (unsigned i = 0; i < IWM_LQ_MAX_RETRY_NUM; ++i) {
            const auto &r = table.retry[i];
            uint32_t flags = uint32_t(r.antennas) << RATE_MCS_ANT_POS;
            if (r.streams) {
                flags |= RATE_MCS_VHT_MSK | RATE_MCS_CHAN_WIDTH_80 |
                    ((r.streams - 1U) << RATE_VHT_MCS_NSS_POS) | r.mcs;
                if (r.sgi) flags |= RATE_MCS_SGI_MSK;
                if (r.stbc) flags |= RATE_MCS_STBC_MSK;
                if (r.ldpc) flags |= RATE_MCS_LDPC_MSK;
            } else {
                flags |= r.mcs == 24 ? 0x09 : 0x0d;
            }
            lq.rs_table[i] = htole32(flags);
        }
    }
    return lq;
}

int ItlIwm::
iwm_awdl_agg_station(struct iwm_softc *sc, bool add)
{
    auto &a = sc->sc_awdl_agg;
    const int generation = sc->sc_generation;
    if (!add) {
        int err = iwm_awdl_agg_disable(sc);
        if (err)
            return err;
        struct iwm_rm_sta_cmd rm = {};
        rm.sta_id = IWM_AWDL_AGG_STA;
        err = iwm_send_cmd_pdu(sc, IWM_REMOVE_STA, 0, sizeof(rm), &rm);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (!err) {
            XYLog("IWM AWDL BA tid=%u runs=%u sent=%u acked=%u reclaimed=%u rx=%u gaps=%u late=%u\n",
                a.tid, a.runs, a.sent, a.acked, a.reclaimed, a.rxFrames, a.rxGaps, a.rxLate);
            const uint8_t token = a.token;
            a = {};
            a.token = token;
        }
        return err;
    }
    struct iwm_add_sta_cmd cmd = {};
    cmd.sta_id = IWM_AWDL_AGG_STA;
    cmd.station_type = IWM_STA_LINK;
    cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_AWDL_MAC_ID, 0));
    IEEE80211_ADDR_COPY(cmd.addr, sc->sc_awdl_peer_addr);
    cmd.tid_disable_tx = htole16(0xffff);
    cmd.station_flags = htole32(sc->sc_awdl_vht.flags);
    cmd.station_flags_msk = htole32(IWM_STA_FLG_FAT_EN_MSK | IWM_STA_FLG_MIMO_EN_MSK |
        IWM_STA_FLG_MAX_AGG_SIZE_MSK | IWM_STA_FLG_AGG_MPDU_DENS_MSK);
    uint32_t status = IWM_ADD_STA_SUCCESS;
    const auto len = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_STA_TYPE) ?
        sizeof(cmd) : sizeof(struct iwm_add_sta_cmd_v7);
    int err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, len, &cmd, &status);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err || (status & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS)
        return err ? err : EIO;
    a.generation = generation;
    a.tid = sc->sc_awdl_shared ? 7 : 0;
    a.station = true;
    a.rate = sc->sc_awdl_vht.rate;
    IEEE80211_ADDR_COPY(a.peer, cmd.addr);
    return 0;
}

int ItlIwm::
iwm_awdl_agg_modify(struct iwm_softc *sc, bool enable, bool flagsOnly)
{
    struct iwm_add_sta_cmd cmd = {};
    cmd.sta_id = IWM_AWDL_AGG_STA;
    cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_AWDL_MAC_ID, 0));
    cmd.add_modify = IWM_STA_MODE_MODIFY;
    cmd.station_flags_msk = htole32(IWM_STA_FLG_DISABLE_TX);
    if (flagsOnly) {
        // modify_mask bit 4 removes a BA session. Only the station flag changes here.
        cmd.station_flags = htole32(enable ? 0 : IWM_STA_FLG_DISABLE_TX);
    } else {
        cmd.modify_mask = IWM_STA_MODIFY_QUEUES | IWM_STA_MODIFY_TID_DISABLE_TX;
        cmd.tfd_queue_msk = htole32(enable ? 1U << IWM_AWDL_AGG_QUEUE : 0);
        cmd.tid_disable_tx = htole16(enable ? 0xffff ^ (1U << sc->sc_awdl_agg.tid) : 0xffff);
    }
    uint32_t status = IWM_ADD_STA_SUCCESS;
    const auto len = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_STA_TYPE) ?
        sizeof(cmd) : sizeof(struct iwm_add_sta_cmd_v7);
    const int err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, len, &cmd, &status);
    return err ? err : (status & IWM_ADD_STA_STATUS_MASK) == IWM_ADD_STA_SUCCESS ? 0 : EIO;
}

int ItlIwm::
iwm_awdl_agg_disable(struct iwm_softc *sc)
{
    auto &agg = sc->sc_awdl_agg;
    agg.rates = {};
    if (agg.away.submitted != IwmAwdlAway::None)
        return EBUSY;
    if (agg.station && (agg.away.applied || agg.away.failed)) {
        const int generation = sc->sc_generation;
        const int err = iwm_awdl_agg_modify(sc, true, true);
        if (err || generation != sc->sc_generation)
            return err ? err : ECANCELED;
    }
    agg.away.reset();
    auto &a = sc->sc_awdl_agg;
    a.state = IwmAwdlTxBa::Disable;
    iwm_awdl_coalescing(sc, false);
    a.refillFrames = 0;
    if (a.queue) {
        const auto generation = sc->sc_generation;
        auto &ring = sc->txq[IWM_AWDL_AGG_QUEUE];
        int err = ring.queued ? iwm_flush_tx_path(sc, 1U << IWM_AWDL_AGG_QUEUE) : 0;
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
        err = iwm_awdl_agg_modify(sc, false);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
        struct iwm_scd_txq_cfg_cmd cmd = {};
        cmd.scd_queue = IWM_AWDL_AGG_QUEUE;
        cmd.sta_id = IWM_AWDL_AGG_STA;
        cmd.enable = IWM_SCD_CFG_DISABLE_QUEUE;
        cmd.tid = a.tid;
        err = iwm_send_cmd_pdu(sc, IWM_SCD_QUEUE_CFG, 0, sizeof(cmd), &cmd);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
        a.queue = false;
        iwm_reset_tx_ring(sc, &ring);
        sc->sc_tx_timer[IWM_AWDL_AGG_QUEUE] = 0;
    }
    a.state = IwmAwdlTxBa::Idle;
    sc->sc_ic.ic_awdl_tx_qos = sc->sc_awdl_listener_up && sc->sc_awdl_peer_mimo2 && a.tid != 0;
    a.amsdu = false;
    a.attempts = 0;
    a.retry_us = iwm_awdl_agg_now() + 1000000;
    return 0;
}

void ItlIwm::
iwm_awdl_agg_action(struct iwm_softc *sc, bool teardown)
{
    auto &a = sc->sc_awdl_agg;
    auto *ic = &sc->sc_ic;
    if (teardown ? (a.state != IwmAwdlTxBa::Active && a.state != IwmAwdlTxBa::Enable) :
        (a.state != IwmAwdlTxBa::Idle && a.state != IwmAwdlTxBa::Waiting))
        return;
    const auto now = iwm_awdl_agg_now();
    if ((!teardown && now < a.retry_us) || (ic->ic_awdl_ba_tx_ready &&
        !ic->ic_awdl_ba_tx_ready(ic, a.peer, sc->sc_awdl_listener_chan)))
        return;
    uint8_t bytes[sizeof(ieee80211_frame) + 9] = {};
    auto *wh = reinterpret_cast<ieee80211_frame *>(bytes);
    wh->i_fc[0] = IEEE80211_FC0_SUBTYPE_ACTION;
    IEEE80211_ADDR_COPY(wh->i_addr1, a.peer);
    IEEE80211_ADDR_COPY(wh->i_addr2, ic->ic_awdl_addr);
    IEEE80211_ADDR_COPY(wh->i_addr3, itlAWDLBssid(ic));
    const uint16_t seq = (ic->ic_awdl_ba_resp_seq++ & 0xfff) << 4;
    LE_WRITE_2(wh->i_seq, seq);
    auto *body = bytes + sizeof(*wh);
    body[0] = IEEE80211_CATEG_BA;
    if (teardown) {
        body[1] = IEEE80211_ACTION_DELBA;
        LE_WRITE_2(body + 2, (a.tid << 12) | 0x0800);
        LE_WRITE_2(body + 4, 37); // Originator no longer uses this agreement.
        iwm_awdl_tx(ic, sc->sc_awdl_listener_chan, bytes, sizeof(*wh) + 6);
        return;
    }
    body[1] = IEEE80211_ACTION_ADDBA_REQ;
    body[2] = a.token == 255 ? 1 : a.token + 1;
    LE_WRITE_2(body + 3, (IWM_FRAME_LIMIT << 6) | (a.tid << 2) | 2 |
        (ic->ic_awdl_tx_amsdu_limit ? 1 : 0));
    LE_WRITE_2(body + 7, a.sequence << 4);
    if (!iwm_awdl_tx(ic, sc->sc_awdl_listener_chan, bytes, sizeof(bytes))) {
        a.state = IwmAwdlTxBa::Waiting;
        a.token = body[2];
        a.response_end_us = now + 1000000;
        a.retry_us = a.attempts < 4 ? now + 300000 : a.response_end_us;
        if (a.attempts < 4)
            ++a.attempts;
    }
}

void ItlIwm::
iwm_awdl_agg_rx(struct iwm_softc *sc, const struct ieee80211_frame *wh, size_t length, int channel)
{
    auto &a = sc->sc_awdl_agg;
    const auto hdr = ieee80211_get_hdrlen(wh);
    if (a.generation != sc->sc_generation || channel != sc->sc_awdl_listener_chan ||
        !sc->sc_awdl_listener_active || length < hdr + 6 || (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) ||
        !IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_ic.ic_awdl_addr) || !IEEE80211_ADDR_EQ(wh->i_addr2, a.peer))
        return;
    const auto *body = reinterpret_cast<const uint8_t *>(wh) + hdr;
    if (body[0] != IEEE80211_CATEG_BA)
        return;
    if (body[1] == IEEE80211_ACTION_DELBA &&
        (LE_READ_2(body + 2) & 0xf800) == (a.tid << 12) &&
        (a.state == IwmAwdlTxBa::Active || a.state == IwmAwdlTxBa::Enable)) {
        a.state = IwmAwdlTxBa::Disable;
        iwm_awdl_coalescing(sc, false);
        a.refillFrames = 0;
    } else if (body[1] == IEEE80211_ACTION_ADDBA_RESP && length >= hdr + 9 &&
        a.state == IwmAwdlTxBa::Waiting && body[2] == a.token && iwm_awdl_agg_now() < a.response_end_us) {
        const unsigned params = LE_READ_2(body + 5);
        if (((params >> 2) & 15) != a.tid)
            return;
        if (LE_READ_2(body + 3) != IEEE80211_STATUS_SUCCESS || !(params & 2)) {
            a.state = IwmAwdlTxBa::Idle;
            a.retry_us = iwm_awdl_agg_now() + 20000000;
            return;
        }
        a.window = (params >> 6) ? MIN(params >> 6, IWM_FRAME_LIMIT) : IWM_FRAME_LIMIT;
        a.amsdu = (params & 1) && sc->sc_ic.ic_awdl_tx_amsdu_limit;
        a.state = IwmAwdlTxBa::Enable;
    } else
        return;
    iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
}

void ItlIwm::
iwm_awdl_agg_task(struct iwm_softc *sc)
{
    auto &a = sc->sc_awdl_agg;
    const int generation = sc->sc_generation;
    if (!a.station || a.busy || a.generation != generation ||
        (a.state != IwmAwdlTxBa::Enable && a.state != IwmAwdlTxBa::Disable &&
         a.state != IwmAwdlTxBa::Active) ||
        (sc->sc_flags & (IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR)))
        return;
    a.busy = true;
    int err = 0;
    if (a.state == IwmAwdlTxBa::Active &&
        (!iwm_awdl_agg_home(sc) || !sc->sc_awdl_peer_valid ||
         !IEEE80211_ADDR_EQ(a.peer, sc->sc_awdl_peer_addr) || sc->sc_awdl_stopping))
        a.state = IwmAwdlTxBa::Disable;
    if (a.state == IwmAwdlTxBa::Active) {
        const auto peer = a.identity();
        while (a.state == IwmAwdlTxBa::Active && a.away.needed() != IwmAwdlAway::None) {
            if (a.away.needed() == IwmAwdlAway::Disable) {
                a.state = IwmAwdlTxBa::Disable;
                break;
            }
            auto ticket = a.away.begin(generation, peer);
            err = iwm_awdl_agg_modify(sc, ticket.action == IwmAwdlAway::Resume, true);
            if (!a.away.complete(ticket, sc->sc_generation, a.identity(), !err, iwm_awdl_agg_now()))
                return;
            if (err || !iwm_awdl_agg_home(sc) || sc->sc_awdl_stopping)
                a.state = IwmAwdlTxBa::Disable;
        }
        if (a.state == IwmAwdlTxBa::Active && a.rates.pending() && !a.away.blocked()) {
            auto lq = iwm_awdl_agg_lq(a);
            err = iwl_mvm_send_lq_cmd(sc, &lq);
            if (generation != sc->sc_generation || peer != a.identity())
                return;
            if (err)
                a.state = IwmAwdlTxBa::Disable;
            else
                a.rates.applied();
        }
    }
    if (a.state == IwmAwdlTxBa::Enable && sc->sc_awdl_listener_active && iwm_awdl_agg_home(sc)) {
        if (!iwm_nic_lock(sc))
            err = EBUSY;
        else {
            err = iwm_enable_txq(sc, IWM_AWDL_AGG_STA, IWM_AWDL_AGG_QUEUE,
                iwm_ac_to_tx_fifo[EDCA_AC_VO], a.sequence, a.tid, 1);
            iwm_nic_unlock(sc);
            if (generation != sc->sc_generation)
                return;
            a.queue = !err;
        }
        if (err == EWOULDBLOCK || err == ETIMEDOUT || err == EINTR) {
            a.state = IwmAwdlTxBa::Disable;
            a.busy = false;
            IWM_RESTART(sc, "awdl-agg-queue-unknown", err, IWM_AWDL_AGG_QUEUE);
            return;
        }
        if (!err && a.state == IwmAwdlTxBa::Enable)
            err = iwm_awdl_agg_modify(sc, true);
        if (generation != sc->sc_generation)
            return;
        if (!err && a.state == IwmAwdlTxBa::Enable) {
            a.owner = this;
            a.negotiated = sc->sc_awdl_vht.negotiated;
            a.rates.reset(a.negotiated);
            auto lq = iwm_awdl_agg_lq(a);
            err = iwl_mvm_send_lq_cmd(sc, &lq);
            if (generation != sc->sc_generation)
                return;
        }
        if (!err && a.state == IwmAwdlTxBa::Enable) {
            a.state = IwmAwdlTxBa::Active;
            iwm_awdl_coalescing(sc, sc->sc_ic.ic_awdl_airdrop_active);
            sc->sc_ic.ic_awdl_tx_qos = 1;
            XYLog("IWM AWDL TX BA active q=%d tid=%d window=%u rate=0x%x\n",
                IWM_AWDL_AGG_QUEUE, a.tid, a.window, a.rate);
        }
    }
    if (a.state != IwmAwdlTxBa::Active) {
        if (err)
            iwm_awdl_agg_action(sc, true);
        const int cleanup = iwm_awdl_agg_disable(sc);
        if (generation != sc->sc_generation)
            return;
        if (cleanup)
            IWM_RESTART(sc, "awdl-agg-disable", cleanup, IWM_AWDL_AGG_QUEUE);
        if (err)
            IWM_DIAG(sc, "awdl-agg-enable", err, IWM_AWDL_AGG_QUEUE);
    }
    a.busy = false;
}

#include "IwmAwdlRefill.hpp"

static uint16_t iwm_awdl_headroom(const iwm_softc *sc)
{
    return IwmAwdlAgg::queueHeadroom(sc->sc_awdl_agg.window, IWM_TX_RING_COUNT,
        sc->txq[IWM_AWDL_AGG_QUEUE].queued);
}

void ItlIwm::
iwm_awdl_coalescing(iwm_softc *sc, bool bulk)
{
    static_assert(IWM_HOST_INT_TIMEOUT_DEF == IwmAwdlAgg::normalTimeout, "IWM default");
    static_assert((IWM_HOST_INT_OPER_MODE & 0xff) == 0, "byte write must preserve mode");
    const auto &a = sc->sc_awdl_agg;
    const bool active = IwmAwdlAgg::activeBulkBa(bulk, a.state == IwmAwdlTxBa::Active && a.queue,
        a.generation == sc->sc_generation, sc->sc_awdl_stopping) &&
        sc->sc_awdl_peer_valid && IEEE80211_ADDR_EQ(a.peer, sc->sc_awdl_peer_addr);
    const auto action = IwmAwdlAgg::coalescingTransition(sc->sc_awdl_coalescing, active,
        sc->sc_awdl_coalescing_ready);
    if (action.writeRegister)
        IWM_WRITE_1(sc, IWM_CSR_INT_COALESCING, action.targetValue);
}

static iwm_softc *iwm_awdl_refill_owner(ieee80211com *ic)
{
    return ic->ic_awdl_tx_ready == ItlIwm::iwm_awdl_tx_ready ?
        static_cast<iwm_softc *>(IC2IFP(ic)->if_softc) : nullptr;
}

void IwmAwdlAgg::activityChanged(ieee80211com *ic)
{
    if (auto *sc = iwm_awdl_refill_owner(ic))
        ItlIwm::iwm_awdl_activity_changed(sc);
}

void ItlIwm::
iwm_awdl_activity_changed(iwm_softc *sc)
{
    auto *hal = static_cast<ItlIwm *>(sc->sc_dev.hal);
    hal->getMainWorkLoop()->runAction([](OSObject *, void *arg, void *, void *, void *) -> IOReturn {
        auto *device = static_cast<iwm_softc *>(arg);
        ItlIwm::iwm_awdl_coalescing(device, device->sc_ic.ic_awdl_airdrop_active);
        return kIOReturnSuccess;
    }, hal, sc);
}

bool IwmAwdlAgg::wake(ieee80211com *ic, unsigned channel, uint64_t slot, bool stalled)
{
    auto *sc = iwm_awdl_refill_owner(ic);
    if (!sc || !sc->sc_awdl_agg.completingBa)
        return stalled;
    auto &a = sc->sc_awdl_agg;
    // The BA handler matched STA8, peer, TID and q22 before reclaim.
    // The timer hook has checked pending data and the live slot.
    const auto decision = shouldRefillAfterBa({
        a.state == IwmAwdlTxBa::Active,
        sc->sc_awdl_peer_valid && IEEE80211_ADDR_EQ(a.peer, sc->sc_awdl_peer_addr),
        a.generation == sc->sc_generation, true, a.queue,
        !!ItlIwm::iwm_awdl_tx_ready(ic, channel), a.busy || a.away.blocked(), sc->sc_awdl_roc.busy(),
        sc->sc_awdl_stopping || a.refilling, true, a.completingBa, iwm_awdl_headroom(sc)});
    if (!decision.passes)
        return false;
    const bool scheduled = a.refillFrames && a.refillSlot == slot;
    a.refillSlot = slot;
    a.refillFrames = scheduled ? MAX(a.refillFrames, decision.frames) : decision.frames;
    return !scheduled || stalled;
}

const uint8_t *iwm_awdl_slot_peer(struct ieee80211com *ic)
{
    auto *sc = iwm_awdl_refill_owner(ic);
    if (!sc || sc->sc_awdl_stopping)
        return nullptr;
    auto &a = sc->sc_awdl_agg;
    if (a.state == IwmAwdlTxBa::Active && a.generation == sc->sc_generation &&
        !iwm_awdl_agg_home(sc)) {
        a.rates = {};
        a.state = IwmAwdlTxBa::Disable;
        a.owner->iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
        return nullptr;
    }
    return a.state == IwmAwdlTxBa::Active && a.generation == sc->sc_generation &&
        a.queue && a.station && sc->sc_awdl_peer_valid &&
        IEEE80211_ADDR_EQ(a.peer, sc->sc_awdl_peer_addr) ? a.peer : nullptr;
}

uint64_t iwm_awdl_slot(struct ieee80211com *ic, uint64_t now, unsigned current,
    unsigned following, uint64_t boundary)
{
    auto *sc = iwm_awdl_refill_owner(ic);
    auto &a = sc->sc_awdl_agg;
    const auto deadline = a.away.schedule(now, sc->sc_awdl_listener_chan, current, following, boundary);
    if (a.away.needed() != IwmAwdlAway::None || (a.rates.pending() && !a.away.blocked()))
        a.owner->iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
    return deadline;
}

IwmAwdlRocExit::~IwmAwdlRocExit()
{
    if (generation != sc->sc_generation)
        return;
    auto &a = sc->sc_awdl_agg;
    const auto &r = sc->sc_awdl_roc;
    if (a.state != IwmAwdlTxBa::Active || a.generation != generation)
        return;
    const bool foreign = (r.phase == iwm_awdl_roc::Waiting || r.phase == iwm_awdl_roc::Running) &&
        r.channel && r.channel != sc->sc_awdl_listener_chan && !r.ended;
    a.away.roc(iwm_awdl_agg_now(), foreign);
    if (a.away.needed() != IwmAwdlAway::None)
        a.owner->iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
}

void IwmAwdlAgg::beginPass(ieee80211com *ic, uint64_t slot)
{
    if (auto *sc = iwm_awdl_refill_owner(ic)) {
        auto &a = sc->sc_awdl_agg;
        a.refilling = a.refillFrames && a.refillSlot == slot &&
            a.generation == sc->sc_generation && a.state == IwmAwdlTxBa::Active;
    }
}

void IwmAwdlAgg::endPass(ieee80211com *ic)
{
    if (auto *sc = iwm_awdl_refill_owner(ic)) {
        sc->sc_awdl_agg.refilling = false;
        sc->sc_awdl_agg.refillFrames = 0;
    }
}

void IwmAwdlAgg::cancel(ieee80211com *ic)
{
    if (auto *sc = iwm_awdl_refill_owner(ic)) {
        sc->sc_awdl_agg.refillFrames = 0;
        ItlIwm::iwm_awdl_coalescing(sc, false);
        auto &agg = sc->sc_awdl_agg;
        if (agg.state == IwmAwdlTxBa::Active && agg.generation == sc->sc_generation) {
            agg.away.slot(iwm_awdl_agg_now(), false, 0);
            if (agg.away.needed() == IwmAwdlAway::Resume)
                agg.owner->iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
        }
    }
}

void ItlIwm::
iwm_awdl_agg_reclaim(struct iwm_softc *sc, uint16_t ssn, bool ba)
{
    auto &a = sc->sc_awdl_agg;
    auto &ring = sc->txq[IWM_AWDL_AGG_QUEUE];
    const auto next = IWM_AGG_SSN_TO_TXQ_IDX(ssn);
    if (!a.queue || a.generation != sc->sc_generation || next == ring.tail ||
        !iwm_txq_advance_valid(&ring, next) || ring.data[ring.tail].sta_id != IWM_AWDL_AGG_STA)
        return;
    const auto queued = ring.queued;
    iwm_ampdu_txq_advance(sc, &ring, next);
    const uint32_t before = a.reclaimed;
    a.reclaimed += queued - ring.queued;
    if (!before || (a.reclaimed >> 12) != (before >> 12))
        XYLog("IWM AWDL reclaim tid=%u ssn=%u runs=%u sent=%u acked=%u reclaimed=%u queued=%u\n",
            a.tid, ssn, a.runs, a.sent, a.acked, a.reclaimed, ring.queued);
    sc->sc_tx_timer[IWM_AWDL_AGG_QUEUE] = ring.queued ? 15 : 0;
    if (sc->sc_ic.ic_awdl_tx_reclaim && queued > ring.queued) {
        a.completingBa = ba ? queued - ring.queued : 0;
        sc->sc_ic.ic_awdl_tx_reclaim(&sc->sc_ic);
        a.completingBa = 0;
    }
}
