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

#include "../../AirportItlwm/WCL/WCL.hpp"
#include "ItlIwx.hpp"
#include <HAL/ItlAWDLBootArg.hpp>
#include <HAL/ItlAWDLBulkRx.hpp>
#include <HAL/ItlAWDLLegacyPolicy.hpp>
#include <HAL/AWDLChannels.hpp>
#include <HAL/ItlAWDLRegdom.hpp>
#include <HAL/ItlAWDLRx.hpp>
#include "if_iwxapi86.h"
#include <sys/_task.h>
#include <net80211/ieee80211_priv.h>
#include "ItlIwxAWDLInternal.hpp"

// MLD (BE200 / API92+) AWDL implementation.

// BE200 FW92 asserts 0x200014fc if a second PHY is activated on the
// station's 5 GHz channel. Recompute the same assignment after sleeping commands.
static bool
iwx_awdl_mld_go_phy(struct iwx_softc *sc, uint8_t chan, iwx_phy_ctxt &phy, bool &owned, bool vsta)
{
    auto &ic = sc->sc_ic;
    if (!chan || !iwx_awdl_go_channel_usable(sc, chan) ||
        (iwx_awdl_channel_allows_ibss(sc, chan) && !iwx_awdl_want_ibss(sc) &&
         !iwx_awdl_can_vsta(sc, chan)) ||
        sc->sc_mld_link_updates || sc->sc_mld_emlsr_active ||
        (sc->sc_mld_active_links & (sc->sc_mld_active_links - 1)))
        return false;
    phy = {};
    phy.channel = &ic.ic_channels[chan];
    phy.mld_config_valid = 1;
    owned = chan != iwx_awdl_go_home_channel(sc);
    if (owned) {
        if ((sc->sc_mld_phy_active & (1U << (IWX_NUM_PHY_CTX - 1))) ||
            ((sc->sc_mld_phy_active & 1) && sc->sc_phyctxt[0].channel == phy.channel))
            return false;
        phy.id = IWX_NUM_PHY_CTX - 1;
        iwx_awdl_go_standalone_width(sc, chan, phy.mld_width, phy.mld_center_freq, vsta);
        return true;
    }
    const auto *in = reinterpret_cast<const iwx_node *>(ic.ic_bss);
    const auto &home = sc->sc_phyctxt[0];
    if (sc->sc_mld_primary_link || sc->sc_mld_active_links != 1 ||
        !(sc->sc_mld_link_active & 1) || !(sc->sc_mld_phy_active & 1) ||
        ic.ic_awdl_sta_link_suspended || sc->sc_awdl_sta_data_paused ||
        !iwx_awdl_sta_authorized(ic) || in->in_phyctxt != &home ||
        in->in_ni.ni_chan != phy.channel || home.channel != phy.channel || !home.mld_config_valid)
        return false;
    phy.id = home.id;
    phy.color = home.color;
    iwx_awdl_go_width(sc, phy.mld_width, phy.mld_center_freq, vsta);
    return true;
}

bool iwx_awdl_mld_queues_busy(const struct iwx_softc *sc)
{
    const auto pending = [sc](int qid) { return qid >= 0 && sc->txq[qid].queued; };
    if (pending(sc->sc_awdl_peer_qid) || pending(sc->sc_awdl_peer_llw_qid) ||
        pending(sc->sc_awdl_peer_mgmt_qid) || pending(sc->sc_awdl_listener_data_qid) ||
        pending(sc->sc_awdl_mcast_qid) || pending(sc->sc_aux_roc_qid))
        return true;
    for (const auto &peer : sc->sc_awdl_secondary)
        if (peer.added && (pending(peer.data_qid) || pending(peer.llw_qid) || pending(peer.mgmt_qid)))
            return true;
    return false;
}

static bool
iwx_awdl_mld_phy_matches(struct iwx_softc *sc, uint8_t chan)
{
    iwx_phy_ctxt desired;
    bool owned;
    const auto &live = sc->sc_listener_phy;
    const bool same = iwx_awdl_mld_go_phy(sc, chan, desired, owned, sc->sc_listener_vsta) &&
        owned == sc->sc_listener_phy_owned && live.channel == desired.channel &&
        live.id == desired.id && live.color == desired.color;
    const bool widening = same && owned && iwx_awdl_listener_is_up(sc) &&
        ((live.mld_width == IEEE80211_CHAN_WIDTH_20 && live.mld_center_freq == live.channel->ic_freq &&
            (desired.mld_width == IEEE80211_CHAN_WIDTH_40 || desired.mld_width == IEEE80211_CHAN_WIDTH_80)) ||
         (live.mld_width == IEEE80211_CHAN_WIDTH_40 && desired.mld_width == IEEE80211_CHAN_WIDTH_80 &&
            live.mld_center_freq && live.mld_center_freq == iwx_awdl_pair_center(sc, chan)));
    if (!widening) {
        sc->sc_awdl_widen_since_us = 0;
        return same && live.mld_width == desired.mld_width && live.mld_center_freq == desired.mld_center_freq;
    }

    // ForbiddenItlwm AWDLListenerWidth: opening a wider channel is optional.
    // Keep admitting windows on the valid narrower PHY while data is flowing.
    constexpr uint64_t settleUs = 3000000, quietUs = 2000000;
    const uint64_t now = iwx_uptime_us();
    if (!sc->sc_awdl_widen_since_us)
        sc->sc_awdl_widen_since_us = now;
    const uint64_t last = MAX(sc->sc_listener_last_data_us, sc->sc_awdl_last_uc_rx_us);
    return now - sc->sc_awdl_widen_since_us < settleUs || (last && now - last < quietUs) ||
        sc->sc_ic.ic_awdl_rx_uc_data != sc->sc_awdl_last_uc_rx ||
        sc->sc_awdl_ba_pending || sc->sc_awdl_ba_reply_pending || iwx_awdl_mld_queues_busy(sc);
}

bool iwx_awdl_go_matches_channel(struct iwx_softc *sc, uint8_t chan)
{
    return chan == sc->sc_listener_chan && sc->sc_listener_go &&
        iwx_awdl_role_matches(sc, chan) &&
        iwx_awdl_go_channel_usable(sc, chan) &&
        iwx_awdl_mld_phy_matches(sc, chan);
}

int ItlIwx::
iwx_awdl_ba_apply(struct iwx_softc *sc, uint8_t sta, uint8_t tid, uint16_t ssn, uint16_t winsize,
    int start, uint8_t dialog, uint32_t *reply)
{
    struct iwx_rxba_data *rxba = NULL;
    const uint32_t mask = 1U << sta;
    const int generation = sc->sc_generation;
    for (int i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwx_rxba_data *entry = &sc->sc_rxba_data[i];
        if (entry->baid != IWX_RX_REORDER_DATA_INVALID_BAID &&
            entry->sta_mask == mask && entry->tid == tid) {
            rxba = entry;
            break;
        }
    }
    if (start && (!winsize || winsize > IEEE80211_RX_BA_MAX_WINSZ))
        return EINVAL;
    if (!start && !rxba)
        return 0;
    const uint32_t mac = IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0);
    uint32_t baid = rxba ? rxba->baid : UINT32_MAX;
    auto &ledger = sc->sc_mld_resources;
    const auto owner = ledger.listenerRole(IWX_LISTENER_MAC_ID);
    const auto parent = ledger.current<IwxMld::StaHandle>(sta);
    if (ledger.check(parent, owner) != IwxMld::Result::Ok)
        return EBUSY;
    IwxMld::BaHandle claim = {};
    const auto isolate = [&] {
        if (generation != sc->sc_generation || !ledger.valid(parent))
            return;
        if (ledger.valid(claim))
            ledger.markUncertain(claim, owner);
        ledger.markUncertain(parent, owner);
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    };

    if (rxba) {
        claim = ledger.current<IwxMld::BaHandle>(baid);
        if (ledger.checkPeerBa(parent, owner, claim, tid) != IwxMld::Result::Ok)
            return EBUSY;
        if (start && rxba->awdl_dialog == dialog)
            return rxba->reorder_buf.buf_size == winsize ? 0 : EINVAL;
        if (ledger.beginRelease(claim, owner) != IwxMld::Result::Ok)
            return EBUSY;
        int err = iwx_rx_ba_config(sc, mask, mac, tid, 0, 0, false, baid);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err || ledger.check(parent, owner) != IwxMld::Result::Ok || !ledger.valid(claim)) {
            isolate();
            return err ? err : EBUSY;
        }
        err = iwx_awdl_rx_window_close(sc, sta, tid);
        if (err || ledger.confirmRelease(claim, owner) != IwxMld::Result::Ok) {
            isolate();
            return err ? err : EBUSY;
        }
        if (!start)
            return 0;
    }

    if (sc->sc_rx_ba_sessions >= IWX_MAX_RX_BA_SESSIONS)
        return ENOSPC;

    int err = iwx_rx_ba_config(sc, mask, mac, tid, ssn, winsize, true, baid, reply);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err == ENOSPC)
        return err;
    if (err || ledger.check(parent, owner) != IwxMld::Result::Ok ||
        ledger.attachBa(owner, baid, mask, tid, IwxMld::Direction::Rx, claim) != IwxMld::Result::Ok) {
        isolate();
        return err ? err : EBUSY;
    }
    err = iwx_awdl_rx_window_open(sc, baid, sta, tid, ssn, winsize, dialog);
    if (err) {
        const int rollback = iwx_rx_ba_config(sc, mask, mac, tid, 0, 0, false, baid);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (rollback || ledger.release(claim, owner) != IwxMld::Result::Ok)
            isolate();
        return err;
    }
    return 0;
}

int ItlIwx::
iwx_awdl_secondary_remove(struct iwx_softc *sc, unsigned slot)
{
    auto &peer = sc->sc_awdl_secondary[slot];
    if (!peer.added) {
        peer = {};
        return 0;
    }
    const int generation = sc->sc_generation;
    const int sta = IWX_AWDL_SECONDARY_STA_ID + slot;
    if (iwx_awdl_listener_is_up(sc) && !iwx_awdl_listener_refitting(sc))
        iwx_awdl_note_dropped(sc, sta);
    for (const auto &ba : sc->sc_rxba_data) {
        if (ba.baid == IWX_RX_REORDER_DATA_INVALID_BAID || ba.sta_mask != (1U << sta))
            continue;
        const int err = iwx_awdl_ba_apply(sc, sta, ba.tid, 0, 0, 0);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
    }
    const int tids[] = {0, 6, IWX_MGMT_TID};
    int *const queues[] = {&peer.data_qid, &peer.llw_qid, &peer.mgmt_qid};
    auto &ledger = sc->sc_mld_resources;
    const auto role = ledger.listenerRole(IWX_LISTENER_MAC_ID);
    const auto parent = ledger.current<IwxMld::StaHandle>(sta);
    if (ledger.check(parent, role) != IwxMld::Result::Ok)
        return EBUSY;
    IwxMld::TxqHandle claims[nitems(queues)] = {};
    for (unsigned i = 0; i < nitems(queues); ++i) {
        if (*queues[i] < 0)
            continue;
        claims[i] = ledger.current<IwxMld::TxqHandle>(*queues[i]);
        if (ledger.checkPeerQueue(parent, role, claims[i], tids[i]) != IwxMld::Result::Ok)
            return EBUSY;
    }
    int err = iwx_flush_sta_tids(sc, sta, 0xffff);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err == EBUSY || err == ENOSPC)
        return err;
    if (err) {
        ledger.quarantinePeerQueues(parent, role);
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return err;
    }
    for (unsigned i = 0; i < nitems(queues); i++) {
        int &qid = *queues[i];
        if (qid < 0)
            continue;
        if (qid != claims[i].id ||
            ledger.checkPeerQueue(parent, role, claims[i], tids[i]) != IwxMld::Result::Ok ||
            sc->txq[qid].queued ||
            ledger.beginRelease(claims[i], role) != IwxMld::Result::Ok)
            return EBUSY;
        err = iwx_mld_queue_cmd(sc, 1U << sta, tids[i], 1, 0, 0, 0, nullptr, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err == EBUSY || err == ENOSPC) {
            ledger.rejectRelease(claims[i], role);
            return err;
        }
        if (err || qid != claims[i].id || ledger.check(parent, role) != IwxMld::Result::Ok ||
            ledger.confirmRelease(claims[i], role) != IwxMld::Result::Ok) {
            ledger.quarantinePeerQueues(parent, role);
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return err ? err : EBUSY;
        }
        iwx_free_tx_ring(sc, &sc->txq[qid]);
        qid = -1;
    }
    if (ledger.beginRelease(parent, role) != IwxMld::Result::Ok)
        return EBUSY;
    struct PendingRemoval {
        IwxMld::Resources &resources;
        IwxMld::StaHandle handle;
        IwxMld::Role owner;
        bool confirmed;
        ~PendingRemoval() {
            if (!confirmed && resources.valid(handle))
                resources.markUncertain(handle, owner);
        }
    } removal{ledger, parent, role, false};
    struct iwx_mld_mvm_remove_sta_cmd cmd = {};
    cmd.sta_id = htole32(sta);
    err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
        IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
    if (err || generation != sc->sc_generation)
        return err ? err : ENXIO;
    if (ledger.confirmRelease(parent, role) != IwxMld::Result::Ok) {
        ledger.quarantinePeerQueues(parent, role);
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return EBUSY;
    }
    removal.confirmed = true;
    peer = {};
    ledger.validate();
    if (!iwx_awdl_listener_refitting(sc)) {
        err = iwx_awdl_mld_sync_promisc(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }
    return err;
}

bool
iwx_awdl_peer_retry_pending(struct iwx_softc *sc)
{
    bool pending = sc->sc_awdl_peer_rate_retry_us != 0;
    for (const auto &peer : sc->sc_awdl_secondary)
        pending |= peer.retry_us != 0;
    if (pending && (sc->sc_ic.ic_if.if_flags & IFF_UP))
        sc->sc_ic.ic_if.if_timer = 1;
    return pending;
}

int ItlIwx::
iwx_awdl_secondary_update(struct iwx_softc *sc, unsigned slot)
{
    auto &peer = sc->sc_awdl_secondary[slot];
    if (peer.remove)
        return iwx_awdl_secondary_remove(sc, slot);

    const int generation = sc->sc_generation;
    const int sta = IWX_AWDL_SECONDARY_STA_ID + slot;
    const bool creating = !peer.added;
    if (!peer.added) {
        if (!iwx_awdl_listener_is_up(sc) || !sc->sc_listener_go || !sc->sc_listener_chan ||
            sc->sc_listener_stop_pending ||
            (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
            return EAGAIN;
        bool duplicatePeer = iwx_awdl_peer_addr_invalid(sc, peer.addr) ||
            (sc->sc_awdl_peer_added && IEEE80211_ADDR_EQ(peer.addr, sc->sc_awdl_peer_addr));
        if (!duplicatePeer) {
            for (unsigned otherIdx = 0; otherIdx < nitems(sc->sc_awdl_secondary); otherIdx++) {
                if (otherIdx == slot)
                    continue;
                const auto &other = sc->sc_awdl_secondary[otherIdx];
                if (other.used && other.added && IEEE80211_ADDR_EQ(other.addr, peer.addr)) {
                    duplicatePeer = true;
                    break;
                }
            }
        }
        if (duplicatePeer) {
            peer = {};
            return EEXIST;
        }
        struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(sta);
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        cmd.station_type = htole32(IWX_STA_LINK);
        if (!sc->sc_listener_ibss)
            cmd.assoc_id = htole32(2 + slot);
        cmd.sp_length = htole32(128);
        cmd.tx_ampdu_max_size = htole32(3);
        if (iwx_mimo_enabled(sc))
            cmd.mimo = htole32(1);
        IEEE80211_ADDR_COPY(cmd.peer_mld_address, peer.addr);
        IEEE80211_ADDR_COPY(cmd.peer_link_address, peer.addr);
        iwx_record_sta_config(sc, "awdl-sec", &cmd);
        const int err = iwx_mld_send_sta_cfg(sc, &cmd);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
        peer.added = true;
        sc->sc_mld_resources.observeSta(sc->sc_mld_resources.listenerRole(IWX_LISTENER_MAC_ID),
            sta, IWX_LISTENER_LINK_ID);
        peer.tlc_configured = 0;
        peer.rate_ready = peer.llw_rate_ready = 0;
        iwx_awdl_record_peer(&sc->sc_ic, 2, peer.addr, 0);
        if (!iwx_awdl_listener_refitting(sc)) {
            const int filterError = iwx_awdl_mld_sync_promisc(sc);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (filterError) {
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                return filterError;
            }
        }
    }
    if (!peer.tlc_configured) {
        const int tlcErr = iwx_awdl_configure_tlc(sc, 1U << sta, sta,
            sc->sc_listener_phy.id, nullptr, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        iwx_awdl_peer_retry_schedule(sc, peer.retry_us, tlcErr);
        if (tlcErr)
            iwx_awdl_record_peer(&sc->sc_ic, 3, peer.addr, tlcErr);
        peer.tlc_configured = tlcErr ? 0 : 1;
        peer.rate_ready = peer.llw_rate_ready = 0;
    }
    const int tids[] = {0, 6, IWX_MGMT_TID};
    int *const queues[] = {&peer.data_qid, &peer.llw_qid, &peer.mgmt_qid};
    for (unsigned i = 0; i < nitems(queues); i++) {
        if (tids[i] == 6 && !peer.llw_requested)
            continue;
        if (*queues[i] >= 0)
            continue;
        if (!iwx_nic_lock(sc))
            return EBUSY;
        auto &ledger = sc->sc_mld_resources;
        const auto role = ledger.listenerRole(IWX_LISTENER_MAC_ID);
        const auto parent = ledger.current<IwxMld::StaHandle>(sta);
        if (ledger.check(parent, role) != IwxMld::Result::Ok) {
            iwx_nic_unlock(sc);
            return EBUSY;
        }
        const int qid = iwx_tvqm_enable_txq(sc, tids[i], 0, IWX_DEFAULT_QUEUE_SIZE, sta);
        iwx_nic_unlock(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (qid >= 0) {
            IwxMld::TxqHandle claim = {};
            if (ledger.check(parent, role) != IwxMld::Result::Ok ||
                ledger.attachTxq(role, qid, 1U << sta, tids[i], claim) != IwxMld::Result::Ok) {
                ledger.quarantinePeerQueues(parent, role);
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                return EBUSY;
            }
        }
        if (creating && tids[i] == 0 && (qid == -ENOMEM || qid == -ENOSPC) && !peer.remove) {
            // STA ADD succeeded but no data queue exists. Drop only this
            // incomplete station before trying an idle primary or retrying.
            const auto waiting = peer;
            peer.remove = true;
            const int cleanup = iwx_awdl_secondary_remove(sc, slot);
            if (generation != sc->sc_generation || cleanup)
                return cleanup ? cleanup : ENXIO;
            // Filter sync can sleep after REMOVE made the slot available.
            if (peer.used)
                return 0;
            peer = waiting;
            peer.added = false;
            peer.tlc_configured = 0;
        }
        if (qid < 0)
            return -qid;
        *queues[i] = qid;
    }
    return 0;
}

// Slot zero is the primary. Use the same numbering as the pending BA masks.
bool iwx_awdl_peer_idle(const struct iwx_softc *sc, unsigned slot, uint64_t now, bool neighbor)
{
    const auto *peer = slot ? &sc->sc_awdl_secondary[slot - 1] : nullptr;
    const uint64_t last = peer ? peer->last_use_us : sc->sc_awdl_primary_use_us;
    const uint64_t real = peer ? peer->real_us : sc->sc_awdl_primary_real_us;
    if (!last || now < last || now - last < (neighbor ? 5000000ULL : 500000ULL) ||
        (real && (now < real || now - real < (neighbor ? 30000000ULL : 5000000ULL))))
        return false;
    const uint32_t pending = sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending;
    for (unsigned i = slot; i < nitems(sc->sc_awdl_ba_requests); i += 1 + nitems(sc->sc_awdl_secondary))
        if (pending & (1U << i))
            return false;
    const auto empty = [sc](int qid) { return qid < 0 || !sc->txq[qid].queued; };
    return peer ? empty(peer->data_qid) && empty(peer->llw_qid) && empty(peer->mgmt_qid) :
        empty(sc->sc_awdl_peer_qid) && empty(sc->sc_awdl_peer_llw_qid) &&
        empty(sc->sc_awdl_peer_mgmt_qid);
}

bool iwx_awdl_reclaim_secondary(struct iwx_softc *sc, const struct iwx_awdl_secondary_peer *exclude)
{
    const uint64_t now = iwx_uptime_us();
    iwx_awdl_secondary_peer *oldest = nullptr;
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); ++i) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (!peer.used || &peer == exclude)
            continue;
        if (peer.remove || peer.reclaim)
            return true;
        if (iwx_awdl_peer_idle(sc, i + 1, now, exclude && !exclude->real_us) &&
            (!oldest || peer.last_use_us < oldest->last_use_us))
            oldest = &peer;
    }
    if (!oldest)
        return false;
    oldest->reclaim = true;
    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return true;
}

int ItlIwx::
iwx_awdl_secondary_txq(struct iwx_softc *sc, const uint8_t *addr, bool data, bool lowLatency, bool neighbor)
{
    if (iwx_awdl_peer_addr_invalid(sc, addr) ||
        (sc->sc_awdl_peer_added && IEEE80211_ADDR_EQ(addr, sc->sc_awdl_peer_addr)) ||
        IEEE80211_ADDR_EQ(addr, sc->sc_awdl_peer_target))
        return -EINVAL;
    const uint64_t now = iwx_uptime_us();
    struct iwx_awdl_secondary_peer *freePeer = nullptr;
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary) &&
        IWX_AWDL_SECONDARY_STA_ID + i < (unsigned)sc->sc_capa_num_stations; i++) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (!peer.used) {
            if (!freePeer)
                freePeer = &peer;
        } else if (IEEE80211_ADDR_EQ(peer.addr, addr)) {
            if (neighbor && !peer.added && peer.retry_us)
                return -ECANCELED;
            peer.last_use_us = now;
            if (!neighbor)
                peer.real_us = now;
            if (peer.paused || peer.remove)
                return -EINPROGRESS;
            peer.llw_requested |= lowLatency;
            const int qid = data ? (lowLatency ? peer.llw_qid : peer.data_qid) : peer.mgmt_qid;
            if (qid >= 0)
                return qid;
            if (!peer.retry_us || now >= peer.retry_us)
                task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            return -EINPROGRESS;
        }
    }
    if (freePeer) {
        freePeer->used = true;
        freePeer->data_qid = freePeer->llw_qid = freePeer->mgmt_qid = -1;
        freePeer->llw_requested = lowLatency;
        freePeer->tlc_configured = freePeer->rate_ready = freePeer->llw_rate_ready = 0;
        freePeer->retry_us = 0;
        freePeer->last_use_us = now;
        freePeer->real_us = neighbor ? 0 : now;
        IEEE80211_ADDR_COPY(freePeer->addr, addr);
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    } else if (neighbor) {
        // Do not evict another station or hold up this peer's transport
        // for a background solicitation when all slots are occupied.
        return -ECANCELED;
    } else if (!sc->sc_awdl_peer_busy) {
        iwx_awdl_reclaim_secondary(sc, nullptr);
    }
    return -EINPROGRESS;
}

int ItlIwx::
iwx_mld_p2p_mac_cmd(struct iwx_softc *sc, uint32_t action, bool promisc,
    bool extendedDiscoverability, bool handleAddr)
{
#ifdef ITL_WFD_IWX
    if (action == IWX_FW_CTXT_ACTION_ADD && displayRadio &&
        (wfdReserved(&sc->sc_ic) || wfdYield()))
        return EBUSY;
#endif
    static_assert(offsetof(iwx_mld_mac_config_cmd, p2p_dev) == 36,
        "MLD P2P Device data offset");
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_mld_mac_config_cmd cmd;
    uint32_t filter = IWX_MLD_MAC_CFG_FILTER_ACCEPT_CONTROL_AND_MGMT |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_GRP | IWX_MLD_MAC_CFG_FILTER_ACCEPT_BEACON |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_PROBE_REQ;

    if (promisc)
        filter |= IWX_MLD_MAC_CFG_FILTER_PROMISC;
    memset(&cmd, 0, sizeof(cmd));
    const uint8_t color = sc->sc_sap.awdl_demoted ? sc->sc_sap.awdl_color : 0;
    cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_P2P_MAC_ID, color));
    cmd.action = htole32(action);
    if (action == IWX_FW_CTXT_ACTION_REMOVE)
        return iwx_mld_send_mac_cfg(sc, &cmd);
    cmd.mac_type = htole32(IWX_FW_MAC_TYPE_P2P_DEVICE);
    if (extendedDiscoverability)
        cmd.p2p_dev.is_disc_extended = htole32(1);
    iwx_awdl_p2p_address(ic, extendedDiscoverability || handleAddr, cmd.local_mld_addr);
    if (ic->ic_flags & IEEE80211_F_HEON)
        cmd.nic_not_ack_enabled = htole32(
            (ic->ic_he_cap_elem.mac_cap_info[2] & IEEE80211_HE_MAC_CAP2_ACK_EN) ? 0 : 1);
    cmd.filter_flags = htole32(filter);
    const int generation = sc->sc_generation;
    const int error = iwx_mld_send_mac_cfg(sc, &cmd);
    if (!error && generation == sc->sc_generation)
        sc->sc_pcitag->setProperty("AWDLP2PExtended", extendedDiscoverability);
    return error;
}

static int
iwx_awdl_mld_go_filter(struct iwx_softc *sc, uint32_t action, bool promisc, bool allowHe,
    bool disassociate = false)
{
    struct ieee80211com *ic = &sc->sc_ic;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    struct iwx_mld_mac_config_cmd cmd = {};
    cmd.id_and_color = htole32(IWX_LISTENER_MAC_ID);
    cmd.action = htole32(action);
    if (action == IWX_FW_CTXT_ACTION_REMOVE)
        return that->iwx_mld_send_mac_cfg(sc, &cmd);

    uint32_t filter = IWX_MLD_MAC_CFG_FILTER_ACCEPT_CONTROL_AND_MGMT |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_GRP |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_BEACON;
    if (!sc->sc_listener_vsta)
        filter |= IWX_MLD_MAC_CFG_FILTER_ACCEPT_PROBE_REQ;
    // PROMISC inhibits hardware unicast ACKs on IBSS and BSS_STA.
    const bool setPromisc = promisc && !sc->sc_listener_ibss && !sc->sc_listener_vsta;
    if (setPromisc)
        filter |= IWX_MLD_MAC_CFG_FILTER_PROMISC;
    cmd.mac_type = htole32(sc->sc_listener_vsta ? IWX_FW_MAC_TYPE_BSS_STA :
        sc->sc_listener_ibss ? IWX_FW_MAC_TYPE_IBSS : IWX_FW_MAC_TYPE_GO);
    if (ic->ic_awdl_addr_gen) {
        IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_awdl_addr);
    } else {
        IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_myaddr);
        cmd.local_mld_addr[0] ^= 0x02;
    }
    cmd.filter_flags = htole32(filter);
    const bool associated = sc->sc_listener_vsta && action == IWX_FW_CTXT_ACTION_MODIFY && !disassociate;
    if (associated) {
        cmd.client.is_assoc = 1;
        cmd.client.assoc_id = htole16(1);
    }
    const bool tryMacHe = allowHe && (sc->sc_listener_ibss || associated) && !sc->sc_awdl_he_disabled;
    if (tryMacHe) {
        cmd.he_support = htole16(1);
        sc->sc_awdl_he_active = true;
    } else if (action == IWX_FW_CTXT_ACTION_ADD) {
        sc->sc_awdl_he_active = false;
    }
    const int generation = sc->sc_generation;
    int error = that->iwx_mld_send_mac_cfg(sc, &cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (error && tryMacHe) {
        iwx_awdl_he_disable(sc, iwx_uptime_us());
        if (sc->sc_pcitag)
            sc->sc_pcitag->setProperty("AWDLHeState", "fallback-mac");
        cmd.he_support = 0;
        error = that->iwx_mld_send_mac_cfg(sc, &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
    }
    if (!error)
        sc->sc_pcitag->setProperty("AWDLGoPromisc", setPromisc);
    return error;
}

bool
iwx_awdl_mld_has_peer(const struct iwx_softc *sc)
{
    if (sc->sc_awdl_peer_added)
        return true;
    for (const auto &peer : sc->sc_awdl_secondary) {
        if (peer.added)
            return true;
    }
    return false;
}

void ItlIwx::
iwx_awdl_sta_coex_task(void *arg)
{
    struct iwx_softc *sc = static_cast<struct iwx_softc *>(arg);
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                ItlIwx::iwx_awdl_sta_coex_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }

    auto *ic = &sc->sc_ic;
    const bool want = sc->sc_awdl_sta_link_want_suspend;
    const int link = sc->sc_mld_primary_link;
    const int generation = sc->sc_generation;
    if (want == ic->ic_awdl_sta_link_suspended || !sc->sc_use_mld_api ||
        sc->sc_mld_link_updates || ic->ic_state != IEEE80211_S_RUN ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) ||
        sc->sc_mld_active_links != (1U << link) ||
        (want && (sc->ns_nstate != IEEE80211_S_RUN || (sc->sc_flags & IWX_FLAG_TXFLUSH) ||
                  !iwx_awdl_can_suspend_sta(sc)))) {
        iwx_awdl_cancel_sta_drain(sc);
        return;
    }

    if (want) {
        // Reclaim requeues this task. Keep the radio and watchdog live until
        // all station queues, including management, are empty under the gate.
        for (int tid = 0; tid <= IWX_MAX_TID_COUNT; ++tid) {
            const uint16_t qid = tid == IWX_MAX_TID_COUNT ?
                sc->first_data_qid : sc->sc_tid_data[tid].qid;
            if (qid < nitems(sc->txq) && sc->txq[qid].queued) {
                sc->sc_flags |= IWX_FLAG_AWDL_DRAIN;
                return;
            }
        }
    }
    if (!that->iwx_nic_lock(sc)) {
        iwx_awdl_cancel_sta_drain(sc);
        return;
    }
    sc->sc_awdl_sta_data_paused = true;
    sc->sc_flags &= ~IWX_FLAG_AWDL_DRAIN;
    const bool registered = ic->ic_awdl_airdrop_active;
    const int err = that->iwx_mld_set_fw_link_active(sc, link, !want);
    if (generation != sc->sc_generation)
        return;
    that->iwx_nic_unlock(sc);
    if (!err)
        ic->ic_awdl_sta_link_suspended = want;
    sc->sc_awdl_sta_data_paused = ic->ic_awdl_sta_link_suspended;
    if (!sc->sc_awdl_sta_data_paused)
        that->iwx_add_task(sc, sc->sc_nswq, &sc->start_task);
#ifdef __PRIVATE_SPI__
    if (!err && !want && !ieee80211_awdl_priority(ic) &&
        ic->ic_if.iface && (ic->ic_if.if_flags & IFF_RUNNING))
        ic->ic_if.iface->signalOutputThread();
#endif
    if (err) {
        XYLogE("%s: AWDL coex STA link %s failed (error %d)\n",
               DEVNAME(sc), want ? "suspend" : "resume", err);
        return;
    }
    // A cancellation can arrive while the link command sleeps.
    if (want != sc->sc_awdl_sta_link_want_suspend)
        that->iwx_add_task(sc, sc->sc_nswq, &sc->sc_awdl_sta_coex_task);
    bool rewidth = false;
    if (want) {
        sc->sc_awdl_sta_link_suspend_cnt++;
        // Re-evaluate overlap only once firmware has deactivated the STA link.
        rewidth = sc->sc_awdl_sta_link_want_suspend && iwx_awdl_coex_rewidth_pending(sc);
        if (rewidth)
            sc->sc_awdl_coex_rewidth_cnt++;
    }
    if (sc->sc_pcitag) {
        sc->sc_pcitag->setProperty("AWDLCoexStaDataPaused", sc->sc_awdl_sta_data_paused);
        sc->sc_pcitag->setProperty("AWDLCoexStaLinkSuspended", want);
        if (want)
            sc->sc_pcitag->setProperty("AWDLCoexLastSuspendReason", registered ? "registered" : "asquic-rx");
        sc->sc_pcitag->setProperty("AWDLCoexStaLinkSuspendCount",
            sc->sc_awdl_sta_link_suspend_cnt, 32);
        if (sc->sc_awdl_coex_rewidth_cnt)
            sc->sc_pcitag->setProperty("AWDLCoexRewidthCount",
                sc->sc_awdl_coex_rewidth_cnt, 32);
    }
    // Restore the overlap limit when the STA returns to the same block.
    if (rewidth || (!want && sc->sc_listener_go && sc->sc_listener_chan &&
        !iwx_awdl_go_matches_channel(sc, sc->sc_listener_chan)))
        that->iwx_add_task(sc, sc->sc_nswq, &sc->sc_awdl_peer_task);
}

int
iwx_awdl_mld_sync_promisc(struct iwx_softc *sc)
{
    if (!sc->sc_use_mld_api || !sc->sc_listener_go)
        return 0;
    const int generation = sc->sc_generation;
    const bool wantGoPromisc = !iwx_awdl_mld_has_peer(sc);
    const bool allowHe = sc->sc_listener_phy.channel &&
        !IEEE80211_IS_CHAN_2GHZ(sc->sc_listener_phy.channel);
    int err = iwx_awdl_mld_go_filter(sc, IWX_FW_CTXT_ACTION_MODIFY, wantGoPromisc, allowHe);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        return err;

    if (sc->sc_p2p_mac && !sc->sc_p2p_handle_addr) {
        const bool staAssociated = sc->sc_ic.ic_state == IEEE80211_S_RUN;
        const bool wantExtDisc = sc->sc_listener_go && !staAssociated;
        if (sc->sc_p2p_promisc || sc->sc_p2p_ext_disc != wantExtDisc ||
            sc->sc_p2p_handle_addr != (wantExtDisc ? 1 : 0)) {
            ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
            err = that->iwx_mld_p2p_mac_cmd(sc, IWX_FW_CTXT_ACTION_MODIFY,
                false, wantExtDisc, wantExtDisc);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            if (sc->sc_p2p_promisc)
                sc->sc_ic.ic_awdl_promisc_changes++;
            sc->sc_p2p_promisc = false;
            sc->sc_p2p_ext_disc = wantExtDisc;
            sc->sc_p2p_handle_addr = wantExtDisc ? 1 : 0;
        }
    }
    return 0;
}

int ItlIwx::
iwx_mld_aux_sta_add(struct iwx_softc *sc, bool discovery)
{
    struct iwx_mld_aux_sta_cmd cmd;
    int err, queue, generation = sc->sc_generation;
    int &qid = discovery ? sc->sc_awdl_ch6_qid : sc->sc_aux_roc_qid;
    if (discovery && qid >= 0)
        return 0;

    /* The station survives a failed queue allocation; do not add it twice. */
    if (!sc->sc_aux_roc_sta) {
        memset(&cmd, 0, sizeof(cmd));
        cmd.sta_id = htole32(IWX_AUX_STA_ID);
        cmd.lmac_id = 0;
        err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_AUX_STA_CMD),
            0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        sc->sc_aux_roc_sta = 1;
    }
    if (!iwx_nic_lock(sc))
        return EBUSY;
    queue = iwx_tvqm_enable_txq(sc, iwx_awdl_aux_tid(sc), 0, IWX_DEFAULT_QUEUE_SIZE,
        IWX_AUX_STA_ID);
    iwx_nic_unlock(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (queue < 0)
        return -queue;

    qid = queue;
    if (!discovery) {
        sc->sc_p2p_queue = 1;
        sc->sc_ic.ic_awdl_roc_qid = queue;
    }
    return 0;
}

namespace {
enum class ListenerMac : uint32_t { Primary = IWX_LISTENER_MAC_ID };
enum class ListenerLink : uint32_t { Primary = IWX_LISTENER_LINK_ID };
enum class ListenerPhy : uint32_t { Unbound = IWX_FW_CTXT_INVALID };

void bindListener(iwx_mld_link_config_cmd &cmd, ListenerLink link, ListenerMac mac, ListenerPhy phy)
{
    cmd.link_id = htole32(uint32_t(link));
    cmd.mac_id = htole32(uint32_t(mac));
    cmd.phy_id = htole32(uint32_t(phy));
}
}

int ItlIwx::
iwx_mld_listener_link(struct iwx_softc *sc, uint32_t action, uint32_t changes, uint32_t active)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_mld_link_config_cmd cmd;
    const bool go = sc->sc_listener_go;

    memset(&cmd, 0, sizeof(cmd));
    cmd.action = htole32(action);
    bindListener(cmd, ListenerLink::Primary, ListenerMac::Primary,
        action == IWX_FW_CTXT_ACTION_ADD ? ListenerPhy::Unbound : ListenerPhy(sc->sc_listener_phy.id));
    cmd.spec_link_id = 0;
    /*
     * The beacon interval is fixed for as long as the link exists: macOS changes the synchronization frame period
     * between its power states (110 and 440 TU were both seen on a BE200), and a LINK_CONFIG that carried another
     * value than the link's first one made the UMAC assert (ADVANCED_SYSASSERT 0x3215, data1 = the old value 440,
     * data2 = the new 110, cmd_header 0x309; firmware 92.67ce4588, ForbiddenItlwm-style listener on macOS 15.8.3).
     * So it is taken once, when the listener is set up.
     */
    if (go)
        cmd.bi = htole32(sc->sc_listener_bi);
    if (go)
        cmd.dtim_interval = cmd.bi;
    if (ic->ic_awdl_addr_gen)
        IEEE80211_ADDR_COPY(cmd.local_link_addr, ic->ic_awdl_addr);
    else {
        IEEE80211_ADDR_COPY(cmd.local_link_addr, ic->ic_myaddr);
        cmd.local_link_addr[0] ^= 0x02;
    }
    if (sc->sc_listener_ibss)
        IEEE80211_ADDR_COPY(cmd.ibss_bssid_addr, kAwdlBssid);
    if (action == IWX_FW_CTXT_ACTION_MODIFY) {
        static const uint8_t bz_fifo[] = { 1, 0, 2, 3 };
        cmd.active = htole32(active);
        /*
         * ACK rates as iwl_mld_fill_rates() ends up with them for a link on a band with no basic rates
         * of its own: the mandatory OFDM set (6, 12, 24 Mbit/s), plus the four CCK rates on 2.4 GHz,
         * where the firmware answers a CCK-only sender with them. ForbiddenItlwm's listener does the
         * same (cck 0x0f on 2.4 GHz).
         */
        const bool g24 = sc->sc_listener_phy.channel && IEEE80211_IS_CHAN_2GHZ(sc->sc_listener_phy.channel);
        cmd.cck_rates = htole32(g24 ? 0x0f : 0);
        cmd.ofdm_rates = htole32(0x15);
        cmd.cck_short_preamble = 0;
        cmd.short_slot = htole32(1);
        if (go)
            cmd.qos_flags = htole32(IWX_MAC_QOS_FLG_UPDATE_EDCA | IWX_MAC_QOS_FLG_TGN);
        const auto mode = g24 ? IEEE80211_MODE_11G : IEEE80211_MODE_11A;
        auto acParams = go ? ieee80211_edca_table[mode] : ic->ic_edca_ac;
        for (int i = 0; i < EDCA_NUM_AC; i++) {
            const auto *ac = &acParams[i];
            int txf = bz_fifo[i];
            cmd.ac[txf].cw_min = htole16((1 << ac->ac_ecwmin) - 1);
            cmd.ac[txf].cw_max = htole16((1 << ac->ac_ecwmax) - 1);
            cmd.ac[txf].aifsn = ac->ac_aifsn;
            cmd.ac[txf].fifos_mask = (1 << txf);
            cmd.ac[txf].edca_txop = htole16(ac->ac_txoplimit * 32);
            if (go && !g24 && i == EDCA_AC_BE) {
                /* 5 GHz AWDL AC_BE TXOP burst for SIFS-spaced A-MPDU chains. */
                cmd.ac[txf].cw_min = htole16(7);
                cmd.ac[txf].cw_max = htole16(63);
                cmd.ac[txf].aifsn = 2;
                cmd.ac[txf].edca_txop = htole16(4096);
            }
            if (go && !sc->sc_listener_vsta && i == EDCA_AC_VO)
                cmd.ac[txf].fifos_mask |= 1 << IWX_TX_FIFO_MCAST;
        }
        if (changes & IWX_MLD_LINK_CONTEXT_MODIFY_HE_PARAMS) {
            cmd.htc_trig_based_pkt_ext = 0;
            cmd.frame_time_rts_th = htole16(0x03ff); /* HE RTS threshold disabled */
            cmd.bss_color = 0;
            cmd.flags |= htole32(IWX_MLD_LINK_FLG_BSS_COLOR_DIS);
            cmd.flags_mask |= htole32(IWX_MLD_LINK_FLG_BSS_COLOR_DIS);
        }
        cmd.modify_mask = htole32(changes);
    }
    if (active && (changes & IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE)) {
        char state[768];
        auto phy = &sc->sc_listener_phy;
        auto ni = ic->ic_bss;
        snprintf(state, sizeof(state),
            "uptime_us=%llu gen=%d mac=%u type=%u link=%u phy=%u channel=%u phyflags=0x%x width=%u "
            "homechannel=%u mldlinks=%u fwlinks=0x%x active=0x%x phys=0x%x primary=%u "
            "emlsr=%u enabled=%u blocked=0x%x update=%u flags=0x%x state=%u icflags=0x%x "
            "scan=%u scanpending=%u scanbatch=%u scanbg=%u wclscan=%u rocPending=%d rocRunning=%d "
            "rocUid=%u rocChannel=%u listen=%u cmdver=%u shared=%u color=%u center=%u",
            (unsigned long long)iwx_uptime_us(), sc->sc_generation,
            IWX_LISTENER_MAC_ID, sc->sc_listener_vsta ? IWX_FW_MAC_TYPE_BSS_STA :
                sc->sc_listener_ibss ? IWX_FW_MAC_TYPE_IBSS : go ? IWX_FW_MAC_TYPE_GO : IWX_FW_MAC_TYPE_LISTENER,
            IWX_LISTENER_LINK_ID, phy->id, ieee80211_chan2number(ic, phy->channel),
            phy->channel->ic_flags, phy->mld_width,
            ni && ni->ni_chan != IEEE80211_CHAN_ANYC ? ieee80211_chan2number(ic, ni->ni_chan) : 0,
            ic->ic_mld_link_count, sc->sc_mld_link_active, sc->sc_mld_active_links,
            sc->sc_mld_phy_active, sc->sc_mld_primary_link, sc->sc_mld_emlsr_active,
            sc->sc_mld_emlsr_enabled, sc->sc_mld_emlsr_blocked, sc->sc_mld_link_update_pending,
            sc->sc_flags, ic->ic_state, ic->ic_flags, sc->sc_scan_active,
            sc->sc_scan_batch_pending, sc->sc_scan_batch, sc->sc_scan_bgscan,
            ic->ic_wcl_scan_requested,
            iwx_awdl_roc_pending(sc) || iwx_awdl_roc_start_rejected(sc) || iwx_awdl_roc_canceling(sc),
            iwx_awdl_roc_running(sc) || iwx_awdl_listener_active(sc),
            sc->sc_aux_roc_uid, sc->sc_p2p_roc_chan, iwx_awdl_window_active(sc),
            iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD),
            unsigned(!sc->sc_listener_phy_owned), phy->color, phy->mld_center_freq);
        sc->sc_pcitag->setProperty("AWDLActivationState", state);
        sc->sc_pcitag->setProperty("AWDLActivationLink", &cmd, sizeof(cmd));
    }
    return iwx_mld_send_link_cfg(sc, &cmd);
}

// Port zero is owned by the real Wi-Fi interface even while it is joining.
static int iwx_awdl_vsta_filter(iwx_softc *sc, bool enable)
{
    iwx_mcast_filter_cmd filter = {};
    filter.port_id = 1;
    filter.filter_own = 1;
    filter.pass_all = 1;
    if (enable)
        IEEE80211_ADDR_COPY(filter.bssid, kAwdlBssid);
    return static_cast<ItlIwx *>(sc->sc_dev.hal)->iwx_send_cmd_pdu(sc,
        IWX_MCAST_FILTER_CMD, 0, sizeof(filter), &filter);
}

static int iwx_awdl_vsta_session(iwx_softc *sc, bool start)
{
    iwx_session_prot_cmd protect = {};
    // SESSION_PROTECTION v2 identifies the firmware link, not the MAC.
    protect.id_and_color = htole32(uint32_t(ListenerLink::Primary));
    protect.action = htole32(start ? IWX_FW_CTXT_ACTION_ADD : IWX_FW_CTXT_ACTION_REMOVE);
    protect.conf_id = htole32(IWX_SESSION_PROTECT_CONF_ASSOC);
    protect.duration_tu = htole32(start ? 900 : 0);
    return static_cast<ItlIwx *>(sc->sc_dev.hal)->iwx_send_cmd_pdu(sc,
        IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD), 0, sizeof(protect), &protect);
}

namespace {
enum class ListenerRole { Unavailable, Monitor, VirtualStation, Ibss, GroupOwner };
enum class ListenerPhase { Empty, MacAdded, LinkAdded, Active };
enum class PhyOwnership { Unowned, Adding, Owned };

// Roll back only the contexts created before setup stopped.
[[nodiscard]] int detachListener(ItlIwx &device, iwx_softc *sc, int generation, ListenerPhase phase)
{
    if (generation != sc->sc_generation)
        return ENXIO;
    if (phase == ListenerPhase::Active) {
        const int err = device.iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY,
            IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 0);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
    }
    if (phase >= ListenerPhase::LinkAdded) {
        iwx_mld_link_config_cmd link = {};
        link.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        link.link_id = htole32(uint32_t(ListenerLink::Primary));
        link.phy_id = htole32(uint32_t(ListenerPhy::Unbound));
        const int err = device.iwx_mld_send_link_cfg(sc, &link);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
    }
    if (phase == ListenerPhase::Empty)
        return 0;
    iwx_mld_mac_config_cmd mac = {};
    mac.id_and_color = htole32(uint32_t(ListenerMac::Primary));
    mac.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
    const int err = device.iwx_mld_send_mac_cfg(sc, &mac);
    return generation == sc->sc_generation ? err : ENXIO;
}

[[nodiscard]] ListenerRole listenerRole(const iwx_softc *sc, uint8_t chan)
{
    if (!itlAWDLStandingFlag())
        return ListenerRole::Monitor;
    const bool vsta = iwx_awdl_can_vsta(sc, chan);
    const bool ibssAllowed = !vsta && iwx_awdl_channel_allows_ibss(sc, chan);
    if (ibssAllowed && iwx_awdl_want_ibss(sc))
        return ListenerRole::Ibss;
    if (!sc->sc_use_mld_api)
        return ListenerRole::Monitor;
    if (ibssAllowed || !iwx_awdl_go_channel_usable(sc, chan))
        return ListenerRole::Unavailable;
    return vsta ? ListenerRole::VirtualStation : ListenerRole::GroupOwner;
}

enum class ListenerSta : unsigned {
    Primary = IWX_LISTENER_STA_ID, Broadcast = IWX_AWDL_BCAST_STA_ID,
    Multicast = IWX_AWDL_MCAST_STA_ID, Peer = IWX_AWDL_PEER_STA_ID, Aux = IWX_AUX_STA_ID,
};
enum class ListenerTid : int {
    Data = 0, LowLatency = 6, Management = IWX_MGMT_TID,
};

static_assert(IWX_LISTENER_STA_ID < 32 && IWX_AWDL_BCAST_STA_ID < 32 &&
    IWX_AWDL_MCAST_STA_ID < 32 && IWX_AWDL_PEER_STA_ID < 32 && IWX_AUX_STA_ID < 32,
    "MLD queue station mask is 32 bits");

class ListenerNicLock {
    ItlIwx &device;
    iwx_softc *sc;
public:
    ListenerNicLock(ItlIwx &device, iwx_softc *sc)
        : device(device), sc(device.iwx_nic_lock(sc) ? sc : nullptr) {}
    ListenerNicLock(const ListenerNicLock &) = delete;
    ListenerNicLock &operator=(const ListenerNicLock &) = delete;
    explicit operator bool() const { return sc != nullptr; }
    ~ListenerNicLock() { if (sc) device.iwx_nic_unlock(sc); }
};

// The queue ID belongs to the setup attempt until publication, then to the softc.
struct ListenerQueue {
    ListenerSta station;
    ListenerTid tid;
    int &id;
};

struct ListenerTx {
    ItlIwx &device;
    iwx_softc *sc;
    int generation;

    [[nodiscard]] int add(ListenerQueue queue) const
    {
        if (generation != sc->sc_generation)
            return ENXIO;
        int assigned;
        {
            ListenerNicLock lock(device, sc);
            if (!lock)
                return EBUSY;
            assigned = device.iwx_tvqm_enable_txq(sc, int(queue.tid), 0,
                IWX_DEFAULT_QUEUE_SIZE, int(queue.station));
        }
        if (generation != sc->sc_generation)
            return ENXIO;
        if (assigned < 0)
            return -assigned;
        queue.id = assigned;
        return 0;
    }

    [[nodiscard]] int remove(ListenerQueue queue) const
    {
        if (generation != sc->sc_generation)
            return ENXIO;
        if (queue.id < 0)
            return 0;
        auto &ledger = sc->sc_mld_resources;
        const auto owner = ledger.listenerRole(IWX_LISTENER_MAC_ID);
        const auto parent = ledger.current<IwxMld::StaHandle>(unsigned(queue.station));
        const auto claim = ledger.current<IwxMld::TxqHandle>(queue.id);
        // Setup rollback can run before the listener publishes its stations.
        const bool tracked = queue.station == ListenerSta::Peer ||
            (queue.station != ListenerSta::Aux && (ledger.valid(parent) || ledger.valid(claim)));
        if (sc->txq[queue.id].queued ||
            (tracked && (ledger.checkPeerQueue(parent, owner, claim, unsigned(queue.tid)) != IwxMld::Result::Ok ||
                ledger.beginRelease(claim, owner) != IwxMld::Result::Ok)))
            return EBUSY;
        const int err = device.iwx_mld_queue_cmd(sc, 1U << unsigned(queue.station),
            int(queue.tid), 1, 0, 0, 0, nullptr, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (tracked) {
            if (err == EBUSY || err == ENOSPC) {
                ledger.rejectRelease(claim, owner);
                return err;
            }
            if (err || queue.id != claim.id || ledger.check(parent, owner) != IwxMld::Result::Ok ||
                ledger.confirmRelease(claim, owner) != IwxMld::Result::Ok) {
                ledger.quarantinePeerQueues(parent, owner);
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                return err ? err : EBUSY;
            }
        }
        if (!err) {
            device.iwx_free_tx_ring(sc, &sc->txq[queue.id]);
            queue.id = -1;
        }
        return err;
    }

    [[nodiscard]] int removeStation(ListenerSta station) const
    {
        if (generation != sc->sc_generation)
            return ENXIO;
        auto &ledger = sc->sc_mld_resources;
        const auto owner = ledger.listenerRole(IWX_LISTENER_MAC_ID);
        const auto parent = ledger.current<IwxMld::StaHandle>(unsigned(station));
        const bool tracked = station == ListenerSta::Peer ||
            (station != ListenerSta::Aux && ledger.valid(parent));
        if (tracked && ledger.beginRelease(parent, owner) != IwxMld::Result::Ok)
            return EBUSY;
        iwx_mld_mvm_remove_sta_cmd cmd = {};
        cmd.sta_id = htole32(unsigned(station));
        const int err = device.iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
            IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (!tracked)
            return err;
        if (err == EBUSY || err == ENOSPC) {
            ledger.rejectRelease(parent, owner);
            return err;
        }
        if (err || ledger.confirmRelease(parent, owner) != IwxMld::Result::Ok) {
            ledger.markUncertain(parent, owner);
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return err ? err : EBUSY;
        }
        return 0;
    }
};
}

int ItlIwx::
iwx_mld_listener_setup(struct iwx_softc *sc, uint8_t chan)
{
#ifdef ITL_WFD_IWX
    if (displayRadio && (wfdReserved(&sc->sc_ic) || wfdYield()))
        return EBUSY;
#endif
    struct ieee80211com *ic = &sc->sc_ic;
    if (sc->sc_sap.active && itlAWDLStandingFlag()) {
        if (!sc->sc_sap.awdl_demoted)
            sc->sc_sap.awdl_color = (sc->sc_sap.awdl_color + 1) & 0xff;
        sc->sc_sap.awdl_demoted = true;
        return iwx_mld_p2p_setup(sc);
    }
    uint32_t stage = 0;
    int err = 0, queue = -1, dataQueue = -1, mcastQueue = -1;
    auto phase = ListenerPhase::Empty;
    auto phyOwnership = PhyOwnership::Unowned;
    bool sta_added = false, bcast_added = false;
    bool mcast_added = false, sf_held = false;
    bool activationDeferred = false;
    bool associated = false, filtered = false, protectedLink = false;
    const auto role = listenerRole(sc, chan);
    if (role == ListenerRole::Unavailable)
        return EAGAIN;
    const bool go = role != ListenerRole::Monitor;
    const bool vsta = role == ListenerRole::VirtualStation;
    const bool ibss = role == ListenerRole::Ibss;
    const bool nonIbss = vsta || role == ListenerRole::GroupOwner;
    const auto initialHome = iwx_awdl_station_channel(sc);
    const bool standalone = vsta && ic->ic_state != IEEE80211_S_RUN;
    const ListenerQueue management { go ? ListenerSta::Broadcast : ListenerSta::Primary,
        go ? ListenerTid::Management : static_cast<ListenerTid>(iwx_awdl_aux_tid(sc)), queue };
    const ListenerQueue data { ListenerSta::Primary,
        vsta ? ListenerTid::Management : ListenerTid::Data, dataQueue };
    const ListenerQueue multicast { ListenerSta::Multicast, ListenerTid::Data, mcastQueue };
    uint32_t addrGen;
    const int generation = sc->sc_generation;
    const ListenerTx tx { *this, sc, generation };
    /*
     * Every command here can sleep across a firmware restart. Commands sent after one went to the freshly
     * booted firmware (no MAC, no PHY context yet): AWDL-9 shows 0x309 error=6 and 0x517 error=35 in INIT
     * right after the first crash, and the firmware died again twice. So each stage first checks that it is
     * still talking to the firmware it started with.
     */
    auto setupStage = [&](uint32_t value) {
        stage = value;
        sc->sc_pcitag->setProperty("AirportItlwm-AWDLSetupStage", value, 32);
    };

    const auto assignmentChanged = [&] {
        return go && (!iwx_awdl_standing_ready(sc) || sc->sc_listener_stop_pending ||
            !iwx_awdl_role_matches(sc, chan) ||
            (vsta && (iwx_awdl_station_channel(sc) != initialHome ||
                standalone != (ic->ic_state != IEEE80211_S_RUN))) ||
            ic->ic_awdl_addr_gen != addrGen || !iwx_awdl_mld_phy_matches(sc, chan));
    };

    const auto virtualStation = [&](bool joined) {
        iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(IWX_LISTENER_STA_ID);
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        cmd.station_type = htole32(IWX_STA_LINK);
        IEEE80211_ADDR_COPY(cmd.peer_mld_address, kAwdlBssid);
        IEEE80211_ADDR_COPY(cmd.peer_link_address, kAwdlBssid);
        cmd.assoc_id = htole32(joined ? 1 : 0);
        cmd.mimo = htole32(joined && iwx_mimo_enabled(sc) ? 1 : 0);
        cmd.ack_enabled = htole32(1);
        cmd.tx_ampdu_max_size = htole32(7);
        cmd.tx_ampdu_spacing = htole32(4);
        if (!joined && iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_STA_EXP_MFP_SUPPORT))
            cmd.mfp = htole32(1);
        iwx_record_sta_config(sc, joined ? "vsta-assoc" : "vsta", &cmd);
        return iwx_mld_send_sta_cfg(sc, &cmd);
    };
    {
        const int topSta = int(go && !vsta ? multicast.station : management.station);
        if (ic->ic_mld_link_count > 2 || sc->sc_capa_num_stations <= topSta ||
            sc->sc_capa_num_links <= IWX_LISTENER_LINK_ID ||
            (go && !vsta && !sc->sc_capa_num_beacons) || !chan)
            return ENOTSUP;
    }

    const uint8_t bcnVer = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP,
        IWX_BEACON_TEMPLATE_CMD);
    if (go && (!ic->ic_awdl_addr_gen || (!vsta && (bcnVer < 13 || bcnVer > 15))))
        return ENOTSUP;
    sc->sc_listener_go = go;
    sc->sc_listener_ibss = ibss;
    sc->sc_listener_vsta = vsta;
    sc->sc_listener_bi = go ? kAwdlGoBeaconInterval : ic->ic_awdl_sync_period_tu;
    setupStage(1);
    IwxMld::PendingPhy pending{sc->sc_mld_resources, vsta ? IwxMld::Role::AwdlVsta :
        go && !ibss ? IwxMld::Role::AwdlGo : IwxMld::Role::AwdlListener, {}, {}};
    if (sc->sc_mld_resources.available<IwxMld::MacHandle>(IWX_LISTENER_MAC_ID) != IwxMld::Result::Ok ||
        sc->sc_mld_resources.available<IwxMld::LinkHandle>(IWX_LISTENER_LINK_ID) != IwxMld::Result::Ok)
        return EBUSY;
    if (go && !iwx_fw_has_api(sc, IWX_UCODE_TLV_API_SMART_FIFO_OFFLOAD)) {
        struct iwx_sf_cfg_cmd cmd = {};
        cmd.state = htole32(IWX_SF_UNINIT);
        iwx_fill_sf_command(sc, &cmd, nullptr);
        err = iwx_send_cmd_pdu(sc, IWX_REPLY_SF_CFG_CMD, 0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        sf_held = true;
    }

    if (generation != sc->sc_generation) {

        err = ENXIO;

        goto fail;

    }
    {
        struct iwx_mld_mac_config_cmd cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.id_and_color = htole32(IWX_LISTENER_MAC_ID);
        cmd.action = htole32(IWX_FW_CTXT_ACTION_ADD);
        cmd.mac_type = htole32(go ? IWX_FW_MAC_TYPE_GO : IWX_FW_MAC_TYPE_LISTENER);
        addrGen = ic->ic_awdl_addr_gen;
        if (ic->ic_awdl_addr_gen)
            IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_awdl_addr);
        else {
            IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_myaddr);
            cmd.local_mld_addr[0] ^= 0x02;
        }
        if (go) {
            const bool allowHe = !IEEE80211_IS_CHAN_2GHZ(&ic->ic_channels[chan]);
            // Re-arm before MAC ADD so link, station and TLC agree. An idle
            // listening tick cannot upgrade a link installed without HE.
            if ((ibss || vsta) && allowHe && !ieee80211_awdl_priority(ic) &&
                !iwx_awdl_mld_has_peer(sc) && iwx_awdl_he_rearm(sc, iwx_uptime_us()))
                sc->sc_pcitag->setProperty("AWDLHeRearms", sc->sc_awdl_he_reattempts, 32);
            err = iwx_awdl_mld_go_filter(sc, IWX_FW_CTXT_ACTION_ADD,
                !iwx_awdl_mld_has_peer(sc), allowHe);
            if (err)
                goto fail;
        } else {
            cmd.filter_flags = htole32(IWX_MLD_MAC_CFG_FILTER_PROMISC |
                IWX_MLD_MAC_CFG_FILTER_ACCEPT_CONTROL_AND_MGMT |
                IWX_MLD_MAC_CFG_FILTER_ACCEPT_BEACON |
                IWX_MLD_MAC_CFG_FILTER_ACCEPT_PROBE_REQ |
                IWX_MLD_MAC_CFG_FILTER_ACCEPT_GRP);
            /* iwl_mld_set_wifi_gen(): a sniffer MAC takes the hardware's capabilities. */
            cmd.he_support = htole16(1);
            cmd.eht_support = htole32(1);
            err = iwx_mld_send_mac_cfg(sc, &cmd);
            if (err)
                goto fail;
        }
        phase = ListenerPhase::MacAdded;
    }
    setupStage(2);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    if ((err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_ADD, 0, 0)) != 0)
        goto fail;
    phase = ListenerPhase::LinkAdded;
    setupStage(3);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    {
        if (go) {
            if (!iwx_awdl_mld_go_phy(sc, chan, sc->sc_listener_phy, sc->sc_listener_phy_owned, vsta)) {
                activationDeferred = true;
                err = EAGAIN;
                goto fail;
            }
        } else {
            auto &phy = sc->sc_listener_phy;
            phy = {};
            phy.channel = &ic->ic_channels[chan];
            phy.id = IWX_NUM_PHY_CTX - 1;
            phy.mld_config_valid = 1;
            phy.mld_width = IEEE80211_CHAN_WIDTH_20;
            phy.mld_center_freq = phy.channel->ic_freq;
            sc->sc_listener_phy_owned = true;
        }
        if (!pending.acquire(sc->sc_listener_phy.id, sc->sc_listener_phy_owned)) {
            err = EBUSY;
            goto fail;
        }
        if (sc->sc_listener_phy_owned) {
            phyOwnership = PhyOwnership::Adding;
            if ((err = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1, IWX_FW_CTXT_ACTION_ADD, 0)) != 0)
                goto fail;
            phyOwnership = PhyOwnership::Owned;
        }
    }
    setupStage(4);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    /*
     * The second PHY receives nothing until its radio link control is set. The
     * station PHY does this inside iwx_phy_ctxt_cmd; the listener PHY was left
     * without it, which is one candidate for a GO whose firmware queue fills and
     * never completes (TxFwSent rises, TxFwOk frozen). Same wire layout as the
     * station path (v2 RLC, 32 bytes). Only send for a dedicated listener PHY.
     */
    if (go && phyOwnership == PhyOwnership::Owned &&
        iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_MLD_RLC_CONFIG_CMD) == 2) {
        const unsigned chains = iwx_num_of_ant(iwx_fw_valid_rx_ant(sc)) > 1 ? 2 : 1;
        err = iwx_send_rlc_v2(sc, sc->sc_listener_phy.id, chains, chains);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        setupStage(4);
    }
    /*
     * Keep the MLD link lifecycle in Linux's order. iwl_mld_assign_vif_chanctx()
     * first sends RATES_INFO while the link is inactive, then activates it with
     * ACTIVE only. iwl_mld_start_ap_ibss() sends the remaining context fields
     * after that activation. Sending a full GO MODIFY while the link is still
     * inactive and then activating it made BZ firmware 92 assert on the rebuild
     * that follows an off-channel scan.
     */
    {
        const uint32_t setup = IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO |
            (go ? 0 : IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS);
        if ((err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, setup, 0)) != 0)
            goto fail;
    }
    setupStage(5);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    if (assignmentChanged()) {
        char result[144];
        snprintf(result, sizeof(result),
            "blocked before LINK_CONFIG state=%d fwState=%d flags=0x%x linkUpdates=%u activeLinks=0x%x",
            ic->ic_state, sc->ns_nstate, sc->sc_flags,
            unsigned(sc->sc_mld_link_updates), unsigned(sc->sc_mld_active_links));
        sc->sc_pcitag->setProperty("AWDLActivationResult", result);
        activationDeferred = true;
        err = EAGAIN;
        goto fail;
    }
    {
        const uint64_t started = iwx_uptime_us();
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY,
            IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 1);
        char result[128];
        snprintf(result, sizeof(result), "gen=%d start_us=%llu elapsed_us=%llu err=%d",
            generation, started, iwx_uptime_us() - started, err);
        sc->sc_pcitag->setProperty("AWDLActivationResult", result);
        if (err)
            goto fail;
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    phase = ListenerPhase::Active;
    if (vsta) {
        if (assignmentChanged()) {
            err = EAGAIN;
            goto fail;
        }
        setupStage(53);
        err = virtualStation(false);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        sta_added = true;
        setupStage(54);
        if ((err = tx.add(data)))
            goto fail;
        if (standalone) {
            err = iwx_awdl_vsta_session(sc, true);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                goto fail;
            protectedLink = true;
        }
    }
    if (go) {
        setupStage(vsta ? 55 : 51);
        const uint32_t baseFull = IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO |
            IWX_MLD_LINK_CONTEXT_MODIFY_PROTECT_FLAGS |
            IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS |
            (vsta ? 0 : IWX_MLD_LINK_CONTEXT_MODIFY_BEACON_TIMING);
        const bool tryHeLink = (ibss || vsta) && !sc->sc_awdl_he_disabled &&
            sc->sc_listener_phy.channel &&
            !IEEE80211_IS_CHAN_2GHZ(sc->sc_listener_phy.channel);
        const uint32_t full = baseFull | (tryHeLink ? IWX_MLD_LINK_CONTEXT_MODIFY_HE_PARAMS : 0);
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, full, 1);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err && tryHeLink) {
            iwx_awdl_he_disable(sc, iwx_uptime_us());
            if (sc->sc_pcitag)
                sc->sc_pcitag->setProperty("AWDLHeState", "fallback-link");
            err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, baseFull, 1);
            if (generation != sc->sc_generation)
                return ENXIO;
        }
        if (err)
            goto fail;
    }
    if (vsta) {
        setupStage(56);
        if (assignmentChanged()) {
            err = EAGAIN;
            goto fail;
        }
        err = iwx_awdl_mld_go_filter(sc, IWX_FW_CTXT_ACTION_MODIFY, false, true);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        associated = true;
        if (protectedLink) {
            err = iwx_awdl_vsta_session(sc, false);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                goto fail;
            protectedLink = false;
        }
        setupStage(57);
        iwx_mac_power_cmd pm = {};
        pm.id_and_color = htole32(IWX_LISTENER_MAC_ID);
        pm.keep_alive_seconds = htole16(25);
        pm.rx_data_timeout = pm.tx_data_timeout = htole32(50000);
        err = iwx_send_mac_power(sc, pm);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        setupStage(58);
        err = iwx_awdl_vsta_filter(sc, true);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        filtered = true;
        setupStage(59);
        err = virtualStation(true);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
    } else if (go) {
        setupStage(52);
        // BE200 FW92 UMAC asserts (0x20100232) at first TBTT (~48ms) if an active IBSS link
        // has no BEACON_TEMPLATE_CMD installed; always install the beacon template.
        err = iwx_awdl_go_beacon(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
    }
    setupStage(6);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    if (!go) {
        struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(IWX_LISTENER_STA_ID);
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        cmd.station_type = htole32(IWX_STA_GENERAL_PURPOSE);
        if (iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_STA_EXP_MFP_SUPPORT))
            cmd.mfp = htole32(1);
        iwx_record_sta_config(sc, "listener-sta", &cmd);
        err = iwx_mld_send_sta_cfg(sc, &cmd);
        if (err)
            goto fail;
        sta_added = true;
    }
    if (go && !vsta) {
        setupStage(12);
        if (generation != sc->sc_generation) {
            err = ENXIO;
            goto fail;
        }
        /*
         * Use Linux's multicast station address and TID 0 for group data on this link.
         */
        static const uint8_t kMcastAddr[IEEE80211_ADDR_LEN] = { 0x03, 0x00, 0x00, 0x00, 0x00, 0x00 };
        struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(IWX_AWDL_MCAST_STA_ID);
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        cmd.station_type = htole32(IWX_STA_MULTICAST);
        IEEE80211_ADDR_COPY(cmd.peer_mld_address, kMcastAddr);
        IEEE80211_ADDR_COPY(cmd.peer_link_address, kMcastAddr);
        iwx_record_sta_config(sc, "awdl-mcast", &cmd);
        err = iwx_mld_send_sta_cfg(sc, &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        mcast_added = true;
    }
    if (mcast_added) {
        setupStage(13);
        if ((err = tx.add(multicast)))
            goto fail;
    }
    if (go) {
        setupStage(11);
        if (generation != sc->sc_generation) {
            err = ENXIO;
            goto fail;
        }
        /* Broadcast management has its own station on the same firmware link. */
        struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(unsigned(management.station));
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        cmd.station_type = htole32(IWX_STA_GENERAL_PURPOSE);
        if (iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_STA_EXP_MFP_SUPPORT))
            cmd.mfp = htole32(1);
        if (ibss) {
            IEEE80211_ADDR_COPY(cmd.peer_mld_address, kAwdlBssid);
            IEEE80211_ADDR_COPY(cmd.peer_link_address, kAwdlBssid);
        } else if (!vsta) {
            memset(cmd.peer_mld_address, 0xff, sizeof(cmd.peer_mld_address));
            memset(cmd.peer_link_address, 0xff, sizeof(cmd.peer_link_address));
        }
        iwx_record_sta_config(sc, "awdl-bcast", &cmd);
        err = iwx_mld_send_sta_cfg(sc, &cmd);
        if (err)
            goto fail;
        bcast_added = true;
    }
    setupStage(7);
    if ((err = tx.add(management)))
        goto fail;
    if (!go) {
        setupStage(9);
        if ((err = tx.add(data)))
            goto fail;
    }
    // Do not attach a separate P2P_DEVICE discovery link to an active MLD GO:
    // SESSION_PROTECTION_CMD (P2P_DEVICE_DISCOV) on IWX_P2P_MAC_ID preempts
    // IWX_LISTENER_MAC_ID and freezes all GO TX queues (unicast/mcast/bcast)
    // for the entire AW window, causing unicast frames to flush after the AW
    // ends with FAIL_LONG_LIMIT (0x83). The GO uses the station PHY at home
    // and its own PHY otherwise.
    /* Apply the traffic registration before publishing the link and queues. */
    setupStage(10);
    err = iwx_awdl_update_low_latency(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    /*
     * iwl_mld_start_ap_ibss() refreshes the PHY from the channel context after
     * the AP is active. Repeat that after all stations and low latency exist,
     * so the GO's second PHY is scheduled with the final channel definition.
     */
    if (go && !vsta && phyOwnership == PhyOwnership::Owned) {
        if (assignmentChanged()) {
            activationDeferred = true;
            err = EAGAIN;
            goto fail;
        }
        err = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1,
            IWX_FW_CTXT_ACTION_MODIFY, 0);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
    }
    if (assignmentChanged()) {
        activationDeferred = true;
        err = EAGAIN;
        goto fail;
    }
    sc->sc_p2p_queue = 1;
    sc->sc_aux_roc_qid = queue;
    sc->sc_awdl_listener_data_qid = dataQueue;
    sc->sc_awdl_mcast_qid = mcastQueue;
    // Keep an active MLD GO on its PHY. Only its AUX management station visits the other band-5 slot.
    {
        const uint8_t other = ItlAWDL::alternate5GHz(chan, iwx_awdl_go_home_channel(sc), ItlAWDL::kSocialMask);
        ic->ic_awdl_second_chan = go && other && iwx_awdl_go_channel_usable(sc, other) ? other : 0;
        ic->ic_awdl_second_roc = ic->ic_awdl_second_chan != 0;
    }
    ic->ic_awdl_passive_chan = go && chan == 44 && iwx_awdl_ctrl_chan(sc, 149) ? 149 : 0;
    if (nonIbss)
        ic->ic_awdl_data_social_map = ItlAWDL::socialBit(chan);
    // Only the standing data link owns peers. Channel 6 stays on AUX ROC.
    ic->ic_awdl_listener_rx_chan = ic->ic_awdl_listener_tx_chan =
        go && isset(ic->ic_chan_active, 6) ? 6 : 0;
    if (go)
        XYLog("AWDL %s primary=%u center=%u mode=%u phy=%u(%s)\n",
            vsta ? "VSTA" : ibss ? "IBSS" : "GO", chan,
            sc->sc_listener_phy.mld_center_freq, iwx_phy_context_width(ic, &sc->sc_listener_phy),
            sc->sc_listener_phy.id, sc->sc_listener_phy_owned ? "own" : "shared");
    ic->ic_awdl_roc_qid = queue;
    sc->sc_listener_chan = chan;
    sc->sc_awdl_peer_rate_chan = chan;
    sc->sc_awdl_peer_rate_width = sc->sc_listener_phy.mld_width;
    ic->ic_awdl_listener_chan = chan;
    ic->ic_awdl_listener_width = sc->sc_listener_phy.mld_width;
    ic->ic_awdl_shared_phy = go && !sc->sc_listener_phy_owned;
    if (ic->ic_awdl_shared_phy)
        sc->sc_awdl_share.lastMoveUs = iwx_uptime_us();
    ic->ic_awdl_announce_home_chan = ic->ic_awdl_shared_phy && chan != 6 ? chan : 0;
    ic->ic_awdl_listener_dwell_limit_tu = 0;
    sc->sc_listener_addr_gen = addrGen;
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    pending.finish();
    {
        auto &resources = sc->sc_mld_resources;
        const auto owner = vsta ? IwxMld::Role::AwdlVsta :
            go && !ibss ? IwxMld::Role::AwdlGo : IwxMld::Role::AwdlListener;
        resources.observeMac(owner, IWX_LISTENER_MAC_ID);
        const unsigned phyId = sc->sc_listener_phy.id;
        if (sc->sc_listener_phy_owned)
            resources.observePhy(owner, phyId);
        resources.observeLink(owner, IWX_LISTENER_LINK_ID, IWX_LISTENER_MAC_ID,
            phyId, true, !sc->sc_listener_phy_owned);
        if (sta_added) resources.observeSta(owner, IWX_LISTENER_STA_ID, IWX_LISTENER_LINK_ID);
        if (bcast_added) resources.observeSta(owner, unsigned(management.station), IWX_LISTENER_LINK_ID);
        if (mcast_added) resources.observeSta(owner, IWX_AWDL_MCAST_STA_ID, IWX_LISTENER_LINK_ID);
        const auto publishQueue = [&](const auto &q) {
            return resources.observeListenerQueue(owner, unsigned(q.station), q.id,
                unsigned(q.tid)) != IwxMld::Result::Ok;
        };
        bool conflict = publishQueue(management);
        conflict |= publishQueue(data);
        conflict |= publishQueue(multicast);
        if (conflict) {
            if (management.id >= 0)
                resources.quarantinePeerQueues(resources.current<IwxMld::StaHandle>(unsigned(management.station)), owner);
            if (data.id >= 0)
                resources.quarantinePeerQueues(resources.current<IwxMld::StaHandle>(unsigned(data.station)), owner);
            if (multicast.id >= 0)
                resources.quarantinePeerQueues(resources.current<IwxMld::StaHandle>(unsigned(multicast.station)), owner);
            resources.stopRole(owner, true);
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return EBUSY;
        }
        resources.validate();
    }
    // The dedicated peer has a TID 0 queue and can allocate TID 6 for LLW.
    ic->ic_awdl_tx_qos = 1;
    ic->ic_awdl_llw_qos = itlAWDLLlwFlag();
    setupStage(0);

    static const uint8_t noPeer[IEEE80211_ADDR_LEN] = {};
    // A width rebuild discards the station ID, not the cached peer capabilities.
    if (go && sc->sc_awdl_delba_addr_gen == ic->ic_awdl_addr_gen &&
        IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, noPeer)) {
        const uint64_t now = iwx_uptime_us();
        for (const auto &lost : sc->sc_awdl_dropped.entry)
            if (lost.tids && now - lost.sinceUS < ItlAWDL::DroppedSessions::kLifetimeUS &&
                IEEE80211_ADDR_EQ(lost.addr, sc->sc_awdl_peer_ampdu_addr)) {
                IEEE80211_ADDR_COPY(sc->sc_awdl_peer_target, lost.addr);
                break;
            }
    }
    if (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, noPeer))
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return 0;
fail:
    if (generation != sc->sc_generation)
        return ENXIO;
    sc->sc_listener_phy_owned = false;
    ic->ic_awdl_listener_stage = (uint8_t)stage;
    ic->ic_awdl_listener_code = err;
    if (ic->ic_awdl_ty89 && vsta && err)
        __sync_bool_compare_and_swap(&ic->ic_awdl_ty_first_failure, 0, (stage << 16) | (err & 0xffff));
    if (vsta && (err == EBUSY || err == EAGAIN || err == ENXIO || err == ENOMEM || err == ENOBUFS ||
        sc->sc_listener_stop_pending || iwx_awdl_station_channel(sc) != initialHome))
        activationDeferred = true;
    if (go && err && generation == sc->sc_generation && !activationDeferred && !(sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
        // A failed optional primary must leave the social listener available.
        const bool linked = ibss && (ic->ic_state == IEEE80211_S_RUN || sc->sc_mld_active_links);
        if (vsta) {
            if (sc->sc_listener_vsta_home != initialHome)
                sc->sc_listener_vsta_failed = 0;
            sc->sc_listener_vsta_home = initialHome;
            sc->sc_listener_vsta_failed |= ItlAWDL::socialBit(chan);
            XYLog("AWDL virtual station failed stage=%u err=%d, reselecting listener\n", stage, err);
        } else if (linked && ItlAWDL::socialBit(chan)) {
            sc->sc_listener_ibss_linked_failed = true;
            XYLog("AWDL IBSS linked setup failed stage=%u err=%d, deferring IBSS\n", stage, err);
        } else if (linked || nonIbss || stage == 5 || stage == 51 || stage == 52) {
            sc->sc_listener_failed_chan = chan;
            sc->sc_listener_failed_home = iwx_awdl_station_channel(sc);
        }
    }
    if (generation == sc->sc_generation &&
        !(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        if (phyOwnership == PhyOwnership::Adding) {
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return err;
        }
        int cleanup = 0;
        if (generation == sc->sc_generation &&
            sc->sc_p2p_mac && sc->sc_p2p_ext_disc) {
            cleanup = iwx_mld_p2p_mac_cmd(sc, IWX_FW_CTXT_ACTION_MODIFY,
                sc->sc_p2p_promisc, false);
            if (generation != sc->sc_generation)
                return err;
            if (!cleanup) {
                sc->sc_p2p_ext_disc = 0;
                sc->sc_p2p_handle_addr = 0;
            }
        }
        if (!cleanup)
            cleanup = tx.remove(management);
        if (!cleanup && protectedLink && generation == sc->sc_generation)
            cleanup = iwx_awdl_vsta_session(sc, false);
        if (!cleanup && filtered && generation == sc->sc_generation)
            cleanup = iwx_awdl_vsta_filter(sc, false);
        if (!cleanup && associated && generation == sc->sc_generation)
            cleanup = iwx_awdl_mld_go_filter(sc, IWX_FW_CTXT_ACTION_MODIFY, false, false, true);
        if (!cleanup)
            cleanup = tx.remove(data);
        if (!cleanup)
            cleanup = tx.remove(multicast);
        if (!cleanup && bcast_added)
            cleanup = tx.removeStation(management.station);
        if (!cleanup && mcast_added)
            cleanup = tx.removeStation(multicast.station);
        if (!cleanup && sta_added)
            cleanup = tx.removeStation(data.station);
        if (!cleanup)
            cleanup = detachListener(*this, sc, generation, phase);
        if (!cleanup && generation == sc->sc_generation && phyOwnership == PhyOwnership::Owned)
            cleanup = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1,
                IWX_FW_CTXT_ACTION_REMOVE, 0);
        if (!cleanup && sf_held && generation == sc->sc_generation) {
            struct iwx_sf_cfg_cmd cmd = {};
            const bool running = ic->ic_state == IEEE80211_S_RUN;
            cmd.state = htole32(running ? IWX_SF_FULL_ON : IWX_SF_INIT_OFF);
            iwx_fill_sf_command(sc, &cmd, running ? ic->ic_bss : nullptr);
            cleanup = iwx_send_cmd_pdu(sc, IWX_REPLY_SF_CFG_CMD, 0, sizeof(cmd), &cmd);
        }
        if (cleanup && generation == sc->sc_generation) {
            XYLogE("%s: listener cleanup failed %d\n", DEVNAME(sc), cleanup);
            pending.finish();
            // Successful rollback publishes nothing. Quarantine possible survivors
            // of incomplete cleanup until the existing recovery changes generation.
            auto &resources = sc->sc_mld_resources;
            const auto owner = vsta ? IwxMld::Role::AwdlVsta :
                go && !ibss ? IwxMld::Role::AwdlGo : IwxMld::Role::AwdlListener;
            if (phase != ListenerPhase::Empty)
                resources.observeMac(owner, IWX_LISTENER_MAC_ID);
            if (phyOwnership != PhyOwnership::Unowned)
                resources.observePhy(owner, sc->sc_listener_phy.id);
            if (phase == ListenerPhase::LinkAdded || phase == ListenerPhase::Active) {
                const bool active = phase == ListenerPhase::Active;
                resources.observeLink(owner, IWX_LISTENER_LINK_ID, IWX_LISTENER_MAC_ID,
                    active ? sc->sc_listener_phy.id : resources.maxPhys, active,
                    phyOwnership == PhyOwnership::Unowned && active);
                if (sta_added) resources.observeSta(owner, IWX_LISTENER_STA_ID, IWX_LISTENER_LINK_ID);
                if (bcast_added) resources.observeSta(owner, unsigned(management.station), IWX_LISTENER_LINK_ID);
                if (mcast_added) resources.observeSta(owner, IWX_AWDL_MCAST_STA_ID, IWX_LISTENER_LINK_ID);
                const auto quarantineQueue = [&](const auto &q) {
                    if (q.id < 0)
                        return;
                    resources.observeListenerQueue(owner, unsigned(q.station), q.id, unsigned(q.tid));
                    resources.quarantinePeerQueues(resources.current<IwxMld::StaHandle>(unsigned(q.station)), owner);
                };
                quarantineQueue(management);
                quarantineQueue(data);
                quarantineQueue(multicast);
            }
            resources.stopRole(owner, true);
            resources.fail(IwxMld::Op::Observe, IwxMld::Result::Uncertain);
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        } else if (activationDeferred && generation == sc->sc_generation) {
            // SoftAP restoration can call setup without charging a listener attempt.
            if (sc->sc_listener_tries)
                sc->sc_listener_tries--;
            ic->ic_awdl_listener_tries = sc->sc_listener_tries;

        }
    }
    if (generation == sc->sc_generation) {
        sc->sc_listener_go = 0;
        sc->sc_listener_ibss = false;
        sc->sc_listener_vsta = false;
    }
    return err;
}

int ItlIwx::
iwx_awdl_mld_standing_stop(struct iwx_softc *sc, bool restoreStation, bool notifyBa)
{
    if (!sc->sc_listener_go)
        return 0;
    if (iwx_awdl_listener_setting_up(sc) || iwx_awdl_listener_refitting(sc) ||
        iwx_awdl_roc_preparing(sc) || iwx_awdl_roc_canceling(sc) || sc->sc_awdl_peer_busy)
        return EBUSY;

    const int generation = sc->sc_generation;
    if (iwx_awdl_roc_is_ch6(sc)) {
        const int err = iwx_mld_roc_cancel(sc);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
    }
    sc->sc_awdl_delba_suppressed = 0;
    if (notifyBa)
        iwx_awdl_note_dropped(sc);
    sc->sc_listener_state = IWX_AWDL_LISTENER_REFITTING;
    sc->sc_ic.ic_awdl_listen_chan = 0;
    sc->sc_ic.ic_awdl_listener_chan = 0;
    sc->sc_ic.ic_awdl_announce_home_chan = 0;
    if (sc->sc_ic.ic_awdl_shared_phy) {
        sc->sc_ic.ic_awdl_shared_phy = false;
        sc->sc_awdl_share.lastMoveUs = iwx_uptime_us();
    }
    sc->sc_ic.ic_awdl_second_chan = 0;
    sc->sc_ic.ic_awdl_second_roc = false;
    sc->sc_ic.ic_awdl_listener_width = 0;
    sc->sc_ic.ic_awdl_listener_dwell_limit_tu = 0;

    const ListenerTx tx { *this, sc, generation };
    const auto stop = [&]() -> int {
        int err = iwx_mld_roc_cancel(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        if (sc->sc_aux_roc_sta) {
            err = iwx_flush_sta_tids(sc, IWX_AUX_STA_ID, 0xffff);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            if ((err = tx.remove({ListenerSta::Aux, static_cast<ListenerTid>(iwx_awdl_aux_tid(sc)),
                                  sc->sc_awdl_ch6_qid})) ||
                (err = tx.removeStation(ListenerSta::Aux)))
                return err;
            if (generation != sc->sc_generation)
                return ENXIO;
            sc->sc_aux_roc_sta = 0;
        }
        for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
            if (!sc->sc_awdl_secondary[i].used)
                continue;
            err = iwx_awdl_secondary_remove(sc, i);
            if (err || generation != sc->sc_generation)
                return err ? err : ENXIO;
        }
        const int stations[] = {IWX_AWDL_PEER_STA_ID, IWX_AWDL_BCAST_STA_ID,
            sc->sc_listener_vsta ? IWX_LISTENER_STA_ID : IWX_AWDL_MCAST_STA_ID};
        for (int sta : stations) {
            if (sta == IWX_AWDL_PEER_STA_ID && !sc->sc_awdl_peer_added)
                continue;
            err = iwx_flush_sta_tids(sc, sta, 0xffff);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
        }
        if (sc->sc_awdl_peer_added) {
            for (const auto &ba : sc->sc_rxba_data) {
                if (ba.baid == IWX_RX_REORDER_DATA_INVALID_BAID ||
                    ba.sta_mask != (1U << IWX_AWDL_PEER_STA_ID))
                    continue;
                err = iwx_awdl_ba_apply(sc, IWX_AWDL_PEER_STA_ID, ba.tid, 0, 0, 0);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (err)
                    return err;
            }
            if ((err = tx.remove({ListenerSta::Peer, ListenerTid::Data, sc->sc_awdl_peer_qid})) ||
                (err = tx.remove({ListenerSta::Peer, ListenerTid::Management, sc->sc_awdl_peer_mgmt_qid})) ||
                (err = tx.remove({ListenerSta::Peer, ListenerTid::LowLatency, sc->sc_awdl_peer_llw_qid})) ||
                (err = tx.removeStation(ListenerSta::Peer)))
                return err;
            if (generation != sc->sc_generation)
                return ENXIO;
        }
        if ((err = tx.remove({ListenerSta::Broadcast, ListenerTid::Management, sc->sc_aux_roc_qid})) ||
            (err = tx.removeStation(ListenerSta::Broadcast)))
            return err;
        if (generation != sc->sc_generation)
            return ENXIO;
        if (sc->sc_listener_vsta) {
            if ((err = iwx_awdl_vsta_filter(sc, false)))
                return err;
            if (generation != sc->sc_generation)
                return ENXIO;
            if ((err = iwx_awdl_mld_go_filter(sc, IWX_FW_CTXT_ACTION_MODIFY, false, false, true)))
                return err;
            if (generation != sc->sc_generation)
                return ENXIO;
            if ((err = tx.remove({ListenerSta::Primary, ListenerTid::Management, sc->sc_awdl_listener_data_qid})) ||
                (err = tx.removeStation(ListenerSta::Primary)))
                return err;
        } else if ((err = tx.remove({ListenerSta::Multicast, ListenerTid::Data, sc->sc_awdl_mcast_qid})) ||
            (err = tx.removeStation(ListenerSta::Multicast)))
            return err;
        if (generation != sc->sc_generation)
            return ENXIO;
        err = detachListener(*this, sc, generation, ListenerPhase::Active);
        if (err)
            return err;
        if (sc->sc_p2p_mac && sc->sc_p2p_ext_disc) {
            err = iwx_mld_p2p_mac_cmd(sc, IWX_FW_CTXT_ACTION_MODIFY,
                sc->sc_p2p_promisc, false);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            sc->sc_p2p_ext_disc = 0;
            sc->sc_p2p_handle_addr = 0;
        }
        if (!sc->sc_listener_phy_owned)
            return 0;
        auto &resources = sc->sc_mld_resources;
        const auto owner = resources.listenerRole(IWX_LISTENER_MAC_ID);
        const auto phy = resources.current<IwxMld::PhyHandle>(sc->sc_listener_phy.id);
        if (resources.modifyPhy(phy, owner) != IwxMld::Result::Ok) return EBUSY;
        return iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);
    };
    int err = stop();
    if (generation != sc->sc_generation)
        return ENXIO;
    sc->sc_mld_resources.stopRole(sc->sc_mld_resources.listenerRole(IWX_LISTENER_MAC_ID), err != 0);
    if (!err)
        err = sc->sc_mld_resources.drainStation([&](unsigned i) {
            return iwx_phy_ctxt_cmd(sc, &sc->sc_phyctxt[i], 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);
        });
    if (!err && sc->sc_listener_go && !iwx_fw_has_api(sc, IWX_UCODE_TLV_API_SMART_FIFO_OFFLOAD)) {
        struct iwx_sf_cfg_cmd cmd = {};
        cmd.state = htole32(restoreStation ? IWX_SF_FULL_ON : IWX_SF_INIT_OFF);
        iwx_fill_sf_command(sc, &cmd, restoreStation ? sc->sc_ic.ic_bss : nullptr);
        err = iwx_send_cmd_pdu(sc, IWX_REPLY_SF_CFG_CMD, 0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
    }
    if (err) {
        sc->sc_ic.ic_awdl_listener_code = err;
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return err;
    }

    sc->sc_p2p_queue = 0;
    sc->sc_ic.ic_awdl_roc_qid = -1;
    sc->sc_ic.ic_awdl_listener_rx_chan = sc->sc_ic.ic_awdl_listener_tx_chan = 0;
    sc->sc_ic.ic_awdl_passive_chan = 0;
    sc->sc_ic.ic_awdl_target_5g_chan = 0;
    sc->sc_ic.ic_awdl_tx_qos = 0;
    sc->sc_ic.ic_awdl_llw_qos = 0;
    sc->sc_listener_chan = 0;
    sc->sc_awdl_widen_since_us = 0;
    sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
    if (sc->sc_listener_addr_gen != sc->sc_ic.ic_awdl_addr_gen) {
        memset(sc->sc_awdl_peer_caps, 0, sizeof(sc->sc_awdl_peer_caps));
        memset(sc->sc_awdl_peer_ampdu_addr, 0, sizeof(sc->sc_awdl_peer_ampdu_addr));
    }
    sc->sc_awdl_peer_sta_config_dirty = false;
    sc->sc_listener_addr_gen = 0;
    sc->sc_awdl_go_low_latency = false;
    sc->sc_awdl_peer_rate_chan = 0;
    sc->sc_awdl_peer_rate_width = 0;
    sc->sc_awdl_peer_rate_ready = false;
    sc->sc_awdl_peer_llw_rate_ready = false;
    for (auto &peer : sc->sc_awdl_secondary)
        peer.rate_ready = peer.llw_rate_ready = 0;
    sc->sc_listener_candidate = 0;
    sc->sc_listener_go = false;
    sc->sc_listener_ibss = false;
    sc->sc_listener_vsta = false;
    sc->sc_listener_phy_owned = false;
    iwx_awdl_sync_sta_data_pause(sc, iwx_uptime_us());
    if (restoreStation)
        iwx_mld_roc_unblock_emlsr(sc);
    sc->sc_listener_tries = 0;

    sc->sc_awdl_peer_added = sc->sc_awdl_peer_tlc_configured = 0;
    sc->sc_awdl_peer_paused = false;
    sc->sc_awdl_he_active = false;
    sc->sc_awdl_tlc_notif_count = 0;
    sc->sc_awdl_tlc_amsdu_valid = false;
    sc->sc_awdl_tlc_amsdu_size = 0;
    sc->sc_awdl_tlc_amsdu_enabled = 0;
    sc->sc_awdl_tlc_rate = 0;
    sc->sc_awdl_tx_rate_kbps = 0;
    sc->sc_awdl_ba_sample.airtime = {};
    sc->sc_awdl_ba_sample.he = {};
    sc->sc_awdl_peer_rate_ready = false;
    sc->sc_awdl_peer_llw_rate_ready = false;
    sc->sc_awdl_peer_rate_chan = 0;
    sc->sc_awdl_peer_error = sc->sc_awdl_peer_llw_error = 0;
    sc->sc_awdl_peer_llw_requested = false;
    sc->sc_awdl_ba_pending = sc->sc_awdl_ba_reply_pending = 0;
    sc->sc_awdl_primary_use_us = 0;
    sc->sc_awdl_primary_real_us = 0;
    memset(sc->sc_awdl_peer_addr, 0, sizeof(sc->sc_awdl_peer_addr));
    memset(sc->sc_awdl_peer_target, 0, sizeof(sc->sc_awdl_peer_target));
    return 0;
}

void
iwx_awdl_listener_rates(struct iwx_softc *sc, uint8_t chan)
{
    const uint8_t width = chan ? sc->sc_listener_phy.mld_width : 0;
    sc->sc_ic.ic_awdl_listener_chan = chan;
    sc->sc_ic.ic_awdl_listener_width = width;
    if (chan && sc->sc_awdl_peer_rate_chan == chan && sc->sc_awdl_peer_rate_width == width)
        return;
    sc->sc_awdl_ba_sample.airtime = {};
    sc->sc_awdl_ba_sample.he.legacy_acks = 0;
    sc->sc_awdl_peer_rate_ready = sc->sc_awdl_peer_llw_rate_ready = false;
    sc->sc_awdl_peer_tlc_configured = 0;
    for (auto &peer : sc->sc_awdl_secondary) {
        peer.rate_ready = peer.llw_rate_ready = 0;
        peer.tlc_configured = 0;
    }
    sc->sc_awdl_peer_rate_chan = chan;
    sc->sc_awdl_peer_rate_width = width;
}

int ItlIwx::
iwx_mld_p2p_stop(struct iwx_softc *sc)
{
    if (iwx_awdl_listener_is_up(sc))
        return 0;

    // AUTH and GO setup stop the ROC before releasing its cached firmware resources.
    const int generation = sc->sc_generation;
    const int qid = sc->sc_aux_roc_qid;
    if (sc->sc_p2p_queue && qid >= 0) {
        int err = iwx_flush_sta_tids(sc, IWX_AUX_STA_ID, 0xffff);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        if (sc->txq[qid].queued)
            return EBUSY;
        err = iwx_mld_queue_cmd(sc, 1U << IWX_AUX_STA_ID, iwx_awdl_aux_tid(sc),
            1, 0, 0, 0, nullptr, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        iwx_free_tx_ring(sc, &sc->txq[qid]);
        sc->sc_aux_roc_qid = sc->sc_ic.ic_awdl_roc_qid = -1;
        sc->sc_p2p_queue = 0;
    }
    if (sc->sc_aux_roc_sta) {
        struct iwx_mld_mvm_remove_sta_cmd cmd = {};
        cmd.sta_id = htole32(IWX_AUX_STA_ID);
        const int err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
            IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        sc->sc_aux_roc_sta = 0;
    }
    if (sc->sc_p2p_mac) {
        const int err = iwx_mld_p2p_mac_cmd(sc, IWX_FW_CTXT_ACTION_REMOVE, false, false);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        sc->sc_p2p_mac = sc->sc_p2p_promisc = sc->sc_p2p_ext_disc = sc->sc_p2p_handle_addr = 0;
        sc->sc_p2p_addr_gen = 0;
    }
    sc->sc_p2p_roc_chan = 0;
    return 0;
}

int ItlIwx::
iwx_mld_roc_cmd(struct iwx_softc *sc, uint32_t action, uint32_t duration_tu,
    uint32_t max_delay_tu)
{
    struct ieee80211com *ic = &sc->sc_ic;
    const uint8_t chan = sc->sc_p2p_roc_chan;
    struct iwx_mld_roc_req_v6 req;
    int version = iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_MLD_ROC_CMD);
    /* iwl_mvm_roc_add_cmd(): firmware older than ROC_CMD v6 takes the v5 layout (this one reports v4). */
    size_t size = (version == IWX_FW_CMD_VER_UNKNOWN || version < 6) ?
        sizeof(struct iwx_mld_roc_req_v5) : sizeof(req);

    memset(&req, 0, sizeof(req));
    req.action = htole32(action);
    req.activity = htole32(sc->sc_mld_roc_activity);
    req.sta_id = htole32(IWX_AUX_STA_ID);
    if (action == IWX_FW_CTXT_ACTION_ADD) {
        const struct ieee80211_channel *c = &ic->ic_channels[chan];

        req.channel_info.channel = htole32(ieee80211_chan2number(ic, c));
        req.channel_info.band = IEEE80211_IS_CHAN_2GHZ(c) ? IWX_PHY_BAND_24 :
            IEEE80211_IS_CHAN_6GHZ(c) ? IWX_PHY_BAND_6 : IWX_PHY_BAND_5;
        req.channel_info.width = IWX_PHY_VHT_CHANNEL_MODE20;
        if (iwx_awdl_roc_is_ch6(sc))
            iwx_awdl_p2p_address(ic, true, req.node_addr);
        else if (ic->ic_awdl_addr_gen)
            IEEE80211_ADDR_COPY(req.node_addr, ic->ic_awdl_addr);
        else {
            IEEE80211_ADDR_COPY(req.node_addr, ic->ic_myaddr);
            req.node_addr[0] ^= 0x02;
        }
        req.max_delay = htole32(max_delay_tu);
        req.duration = htole32(duration_tu);
    }
    const uint32_t id = IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_ROC_CMD);
    if (action == IWX_FW_CTXT_ACTION_ADD)
        return iwx_send_cmd_pdu(sc, id, IWX_CMD_ASYNC, size, &req);

    // A successful REMOVE response fences notifications for this activity.
    struct iwx_host_cmd cmd = {};
    cmd.id = id;
    cmd.len[0] = size;
    cmd.data[0] = &req;
    cmd.flags = IWX_CMD_WANT_RESP;
    cmd.resp_pkt_len = IWX_CMD_RESP_MAX;
    int err = iwx_send_cmd(sc, &cmd);
    if (err)
        return err;
    if (!cmd.resp_pkt || (cmd.resp_pkt->hdr.group_id & IWX_CMD_FAILED_MSK))
        err = EIO;
    iwx_free_resp(sc, &cmd);
    return err;
}

void ItlIwx::
iwx_mld_roc_notif(struct iwx_softc *sc, struct iwx_rx_packet *pkt)
{
    const struct iwx_mld_roc_notif *notif;

    if (iwx_rx_packet_payload_len(pkt) < sizeof(*notif))
        return;
    notif = (const struct iwx_mld_roc_notif *)pkt->data;
    if (le32toh(notif->activity) != sc->sc_mld_roc_activity ||
        !iwx_awdl_roc_busy(sc) || sc->sc_awdl_roc_kind == IWX_AWDL_ROC_AUX_TE ||
        iwx_awdl_roc_preparing(sc))
        return;
    const bool start = le32toh(notif->started) != 0;
    if (iwx_awdl_roc_canceling(sc)) {
        // An END can retire the firmware activity even if REMOVE fails.
        if (!start)
            sc->sc_p2p_roc_chan = 0;
        return;
    }
    const int status = le32toh(notif->success) ? 0 : EIO;
    if (!start && !iwx_awdl_roc_running(sc)) {
        if (!iwx_awdl_roc_start_rejected(sc)) {
            ++sc->sc_aux_roc_not_sched;
            ++sc->sc_p2p_start_fail;
        }
        iwx_awdl_roc_reset(sc);
        iwx_aux_roc_sync_counters(sc);
        return;
    }
    if (start && !iwx_awdl_roc_pending(sc))
        return;

    const auto kind = sc->sc_awdl_roc_kind;
    iwx_p2p_roc_event(sc, status, start);
    // Lift the EMLSR ROC block once idle discovery returns the radio.
    if (!start && !iwx_awdl_listener_is_up(sc) &&
        !iwx_awdl_has_discovered_peer(&sc->sc_ic) && !sc->sc_awdl_low_latency)
        iwx_mld_roc_unblock_emlsr(sc);
    // Fence a rejected START until END or a successful REMOVE.
    if (start && status) {
        sc->sc_awdl_roc_kind = kind;
        sc->sc_awdl_roc_state = IWX_AWDL_ROC_START_REJECTED;
        sc->sc_p2p_wait = kP2pRocWaitLimit;
    }
}

int ItlIwx::
iwx_mld_roc_cancel(struct iwx_softc *sc)
{
    if (iwx_awdl_roc_canceling(sc) || iwx_awdl_roc_preparing(sc))
        return EBUSY;
    if (!iwx_awdl_roc_busy(sc))
        return 0;

    const int generation = sc->sc_generation;
    sc->sc_awdl_roc_state = IWX_AWDL_ROC_CANCELING;
    sc->sc_p2p_wait = 0;
    const auto cancelling = sc->sc_mld_resources.roc;
    const int err = iwx_mld_roc_cmd(sc, IWX_FW_CTXT_ACTION_REMOVE, 0, 0);
    if (sc->sc_mld_resources.roc.serial && cancelling.serial != sc->sc_mld_resources.roc.serial)
        return ENXIO;
    if (generation != sc->sc_generation)
        return ENXIO;
    const bool removeFailed = err && sc->sc_p2p_roc_chan;
    if (removeFailed) {
        sc->sc_aux_roc_resp_err++;
        iwx_aux_roc_sync_counters(sc);
        if (++sc->sc_mld_roc_cancel_fails < 3) {
            sc->sc_awdl_roc_state = IWX_AWDL_ROC_START_REJECTED;
            return err;
        }
    }
    // Reuse the channel-change drain before admitting TX in the next ROC.
    sc->sc_p2p_roc_chan = 0;
    iwx_awdl_roc_reset(sc);
    if (!iwx_awdl_window_active(sc))
        sc->sc_ic.ic_awdl_listen_chan = 0;
    if (removeFailed) {
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return err;
    }
    return 0;
}

