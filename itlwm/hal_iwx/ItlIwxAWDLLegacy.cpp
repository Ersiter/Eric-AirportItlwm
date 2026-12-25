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

// Non-MLD (AX200/AX201/AX210) AWDL implementation. Reference: ForbiddenItlwm 3caa21bc.

bool iwx_awdl_legacy_ba_enabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        enabled = itlAWDLLegacyBaFlag() ? 1 : 0;
    }
    return enabled == 1;
}

bool
iwx_legacy_handle_ready(const struct iwx_softc *sc, uint64_t now)
{
    return sc->sc_awdl_handle_after_us && now >= sc->sc_awdl_handle_after_us &&
        now >= sc->sc_awdl_sched_resume_us && sc->sc_ic.ic_awdl_local_cycle_tu &&
        !sc->sc_awdl_peer_busy && !sc->sc_listener_stop_pending && !sc->sc_p2p_mac &&
        !iwx_awdl_listener_refitting(sc);
}

bool ItlIwx::
iwx_awdl_service_ba(struct ieee80211com *ic)
{
    auto *sc = static_cast<struct iwx_softc *>(IC2IFP(ic)->if_softc);
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!sc->sc_use_mld_api) {
        bool pending = false;
        for (auto &p : sc->sc_legacy_peers)
            if (p.used) {
                for (int tid = IWX_MAX_TID_COUNT - 1; tid >= 0 && p.used; --tid)
                    that->iwx_legacy_ba_step(sc, p, p.requests[tid]);
                for (const auto &r : p.requests)
                    pending |= r.awdl_ba_pending || r.awdl_ba_reply_pending;
            }
        that->iwx_awdl_ba_reply(sc);
        return pending || sc->sc_awdl_dropped.pending();
    }
    that->iwx_awdl_ba_reply(sc);
    return sc->sc_awdl_ba_reply_pending || sc->sc_awdl_dropped.pending();
}

int ItlIwx::
iwx_legacy_ba_peer_add(struct iwx_softc *sc, struct iwx_legacy_peer &p, const uint8_t *peer)
{
    struct iwx_add_sta_cmd cmd;
    uint32_t status = IWX_ADD_STA_SUCCESS;
    const bool wide = sc->sc_listener_width == 80;

    memset(&cmd, 0, sizeof(cmd));
    cmd.sta_id = p.station;
    cmd.station_type = IWX_STA_LINK;
    cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
    IEEE80211_ADDR_COPY(cmd.addr, peer);
    cmd.tid_disable_tx = htole16(0xffff);
    cmd.station_flags = htole32((wide ? IWX_STA_FLG_FAT_EN_80MHZ : IWX_STA_FLG_FAT_EN_20MHZ) |
        IWX_STA_FLG_MIMO_EN_MIMO2 | IWX_STA_FLG_MAX_AGG_SIZE_64K);
    cmd.station_flags_msk = htole32(IWX_STA_FLG_FAT_EN_MSK | IWX_STA_FLG_MIMO_EN_MSK |
        IWX_STA_FLG_MAX_AGG_SIZE_MSK | IWX_STA_FLG_AGG_MPDU_DENS_MSK);
    if (p.ampdu_param >= 0) {
        uint32_t flags = le32toh(cmd.station_flags) &
            ~(IWX_STA_FLG_MAX_AGG_SIZE_MSK | IWX_STA_FLG_AGG_MPDU_DENS_MSK);
        flags |= (p.ampdu_param & 3) << IWX_STA_FLG_MAX_AGG_SIZE_SHIFT;
        flags |= ((p.ampdu_param >> 2) & 7) << IWX_STA_FLG_AGG_MPDU_DENS_SHIFT;
        cmd.station_flags = htole32(flags);
    }
    const int generation = sc->sc_generation;
    int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
    if (generation != sc->sc_generation)
        return ENXIO;
    p.legacy_ba_addsta_status = status;
    if (!err && (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
        err = EIO;
    return err;
}

int ItlIwx::
iwx_legacy_ba_peer_remove(struct iwx_softc *sc, struct iwx_legacy_peer &p)
{
    struct iwx_rm_sta_cmd rm = {};
    /* REMOVE_STA releases the peer's queue and receive sessions. */
    const int generation = sc->sc_generation;
    const int qid = p.qid;
    p.legacy_tx_ba = LegacyTxBa::Idle;
    p.legacy_tx_ba_retry_us = 0;
    memset(p.legacy_tx_ba_target, 0, sizeof(p.legacy_tx_ba_target));
    if (qid >= 0 && sc->txq[qid].queued) {
        const int err = iwx_flush_sta_tids(sc, p.station, 1);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err || sc->txq[qid].queued) {
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return err ? err : EIO;
        }
    }
    rm.sta_id = p.station;
    const int err = iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, 0, sizeof(rm), &rm);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err && qid >= 0) {
        iwx_free_tx_ring(sc, &sc->txq[qid]);
        p.qid = -1;
    }
    if (!err) {
        if (p.legacy_ba_tids && sc->sc_listener_addr_gen == sc->sc_ic.ic_awdl_addr_gen) {
            if (sc->sc_awdl_delba_addr_gen != sc->sc_listener_addr_gen)
                sc->sc_awdl_dropped.clear();
            sc->sc_awdl_delba_addr_gen = sc->sc_listener_addr_gen;
            sc->sc_awdl_dropped.note(p.legacy_ba_peer, p.legacy_ba_tids, iwx_uptime_us());
        }
        p.legacy_ba_peer_added = 0;
        p.legacy_ba_tids = 0;
        p.used = false;
        ++p.epoch;
    }
    return err;
}

void ItlIwx::
iwx_legacy_ba_publish(struct iwx_softc *sc, struct iwx_legacy_peer &p)
{
#ifdef AIRPORT_WCL
    char line[160];
    snprintf(line, sizeof(line),
        "stage=%u addsta=0x%x ba=0x%x sessions=%u refused=%u removed=%u open=0x%x quarantine=%d",
        p.legacy_ba_stage, p.legacy_ba_addsta_status, p.legacy_ba_ba_status,
        p.legacy_ba_sessions, p.legacy_ba_refused, p.legacy_ba_removed,
        p.legacy_ba_tids, p.legacy_ba_quarantine);
    OSString *text = OSString::withCString(line);
    if (text) {
        sc->sc_pcitag->setProperty("AirportItlwm-AWDLLegacyBa", text);
        text->release();
    }
#endif
}

static iwx_add_sta_cmd iwx_legacy_pause_cmd(uint8_t station, bool pause)
{
    struct iwx_add_sta_cmd cmd = {};
    cmd.sta_id = station;
    cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
    cmd.add_modify = IWX_STA_MODE_MODIFY;
    cmd.station_flags = htole32(pause ? IWX_STA_FLG_DISABLE_TX : 0);
    cmd.station_flags_msk = htole32(IWX_STA_FLG_DISABLE_TX);
    return cmd;
}

int ItlIwx::
iwx_legacy_peer_pause(struct iwx_softc *sc, const uint8_t (*away)[IEEE80211_ADDR_LEN], unsigned count)
{
    int error = 0;
    for (auto &p : sc->sc_legacy_peers) {
        if (!p.used || !p.legacy_ba_peer_added || p.legacy_ba_remove)
            continue;
        bool pause = false;
        if (ItlAWDL::legacyPeerPauseAllowed(p.legacy_tx_ba == LegacyTxBa::Active, p.qid,
            p.qid >= 0 ? sc->txq[p.qid].queued : 0))
            for (unsigned i = 0; i < count; ++i)
                pause |= IEEE80211_ADDR_EQ(p.legacy_ba_peer, away[i]);
        if (pause) {
            p.resume_us = 0;
            if (p.paused)
                continue;
            auto cmd = iwx_legacy_pause_cmd(p.station, true);
            const int err = iwx_send_cmd_pdu(sc, IWX_ADD_STA, IWX_CMD_ASYNC, sizeof(cmd), &cmd);
            if (err) {
                error = err;
                continue;
            }
            p.paused = true;
            sc->sc_ic.ic_awdl_peer_pauses++;
        } else if (p.paused && !p.resume_us) {
            // The TX timer cannot sleep for the firmware response.
            p.resume_us = iwx_uptime_us();
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        }
    }
    return error;
}

void ItlIwx::
iwx_legacy_resume(struct iwx_softc *sc, struct iwx_legacy_peer &p)
{
    if (!p.resume_us || p.resume_us > iwx_uptime_us() || p.legacy_ba_remove ||
        !iwx_awdl_listener_is_up(sc) || sc->sc_awdl_peer_busy)
        return;
    const int generation = sc->sc_generation;
    const auto epoch = p.epoch;
    auto cmd = iwx_legacy_pause_cmd(p.station, false);
    uint32_t status = IWX_ADD_STA_SUCCESS;
    sc->sc_awdl_peer_busy = true;
    const int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
    if (generation != sc->sc_generation)
        return;
    sc->sc_awdl_peer_busy = false;
    if (!p.used || !p.legacy_ba_peer_added || p.epoch != epoch || p.legacy_ba_remove)
        return;
    if (!err && (status & IWX_ADD_STA_STATUS_MASK) == IWX_ADD_STA_SUCCESS) {
        p.paused = false;
        p.resume_us = p.resume_failures = 0;
    } else if (++p.resume_failures >= 5) {
        p.resume_us = 0;
        p.legacy_ba_remove = 1;
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    } else {
        p.resume_us = iwx_uptime_us() + 50000;
    }
}

void ItlIwx::
iwx_legacy_tx_ba_request(struct iwx_softc *sc, struct iwx_legacy_peer &p)
{
    const uint64_t now = iwx_uptime_us();
    if ((p.legacy_tx_ba != LegacyTxBa::Idle && p.legacy_tx_ba != LegacyTxBa::Waiting) ||
        now < p.legacy_tx_ba_retry_us)
        return;
    auto *ic = &sc->sc_ic;
    if (!iwx_awdl_tx_ready(ic, sc->sc_listener_chan) || p.paused ||
        sc->txq[sc->sc_aux_roc_qid].queued ||
        (p.qid >= 0 && sc->txq[p.qid].queued))
        return;
    if (sc->sc_legacy_filter.filtered && !sc->sc_legacy_filter.uncertain &&
        p.probe.allowed(now, p.legacy_ba_tids, p.legacy_tx_ba == LegacyTxBa::Waiting) &&
        p.probe.due(now) && (!ic->ic_awdl_ba_tx_ready ||
            ic->ic_awdl_ba_tx_ready(ic, p.legacy_ba_peer, sc->sc_listener_chan))) {
        // Open in the sleepable peer task before the next request, never in TX.
        p.probe.open(now);
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        return;
    }
    if (p.probe.until > now && (sc->sc_legacy_filter.filtered || sc->sc_legacy_filter.uncertain ||
        (ic->ic_awdl_ba_tx_ready && !ic->ic_awdl_ba_tx_ready(ic, p.legacy_ba_peer, sc->sc_listener_chan))))
        return;
    uint8_t frame[sizeof(ieee80211_frame) + 9] = {};
    auto *wh = reinterpret_cast<ieee80211_frame *>(frame);
    wh->i_fc[0] = IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_ACTION;
    IEEE80211_ADDR_COPY(wh->i_addr1, p.legacy_ba_peer);
    IEEE80211_ADDR_COPY(wh->i_addr2, ic->ic_awdl_addr);
    IEEE80211_ADDR_COPY(wh->i_addr3, itlAWDLBssid(ic));
    const uint16_t seq = (ic->ic_awdl_ba_resp_seq++ & 0xfff) << 4;
    LE_WRITE_2(wh->i_seq, seq);
    auto *body = reinterpret_cast<uint8_t *>(wh + 1);
    body[0] = IEEE80211_CATEG_BA;
    body[1] = IEEE80211_ACTION_ADDBA_REQ;
    body[2] = uint8_t(p.legacy_tx_ba_token + 1);
    p.legacy_tx_amsdu_agreed = false;
    const unsigned amsdu = iwx_awdl_tx_amsdu_enabled() ? 1 : 0;
    LE_WRITE_2(body + 3, (kLegacyTxBaWindow << 6) | 2 | amsdu);
    LE_WRITE_2(body + 7, p.sequence << 4);
    if (iwx_awdl_tx_frame(sc, frame, sizeof(frame), sc->sc_aux_roc_qid, sc->sc_listener_chan) == 0) {
        p.legacy_tx_ba_token = body[2];
        if (p.probe.asks < 40)
            ++p.probe.asks;
        p.legacy_tx_ba = LegacyTxBa::Waiting;
        p.legacy_tx_ba_retry_us = now + 1000000;
    }
}

void ItlIwx::
iwx_legacy_tx_ba_rx(struct iwx_softc *sc, struct iwx_legacy_peer &p, const struct ieee80211_frame *wh, size_t len, uint8_t chan)
{
    if (chan == sc->sc_listener_chan && (wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA &&
        !(wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_NODATA) && len > ieee80211_get_hdrlen(wh)) {
        p.probe.lastRx = iwx_uptime_us();
        if (p.probe.until) {
            p.probe.until = 0;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        }
        return;
    }
    if (p.qid < 0 || p.legacy_ba_remove ||
        chan != sc->sc_listener_chan ||
        (wh->i_fc[0] & (IEEE80211_FC0_TYPE_MASK | IEEE80211_FC0_SUBTYPE_MASK)) !=
            (IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_ACTION) ||
        (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) ||
        !IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_ic.ic_awdl_addr) ||
        !IEEE80211_ADDR_EQ(wh->i_addr2, p.legacy_ba_peer))
        return;
    const size_t hdr = ieee80211_get_hdrlen(wh);
    if (len < hdr + 6)
        return;
    const auto *body = reinterpret_cast<const uint8_t *>(wh) + hdr;
    if (body[0] != IEEE80211_CATEG_BA)
        return;
    if (body[1] == IEEE80211_ACTION_DELBA && !(LE_READ_2(body + 2) & 0xf800) &&
        (p.legacy_tx_ba == LegacyTxBa::Active || p.legacy_tx_ba == LegacyTxBa::Enable)) {
        p.legacy_tx_ba = LegacyTxBa::Disable;
    } else if (body[1] == IEEE80211_ACTION_ADDBA_RESP && len >= hdr + 9 &&
        p.legacy_tx_ba == LegacyTxBa::Waiting && body[2] == p.legacy_tx_ba_token &&
        iwx_uptime_us() < p.legacy_tx_ba_retry_us) {
        const unsigned params = LE_READ_2(body + 5);
        if (params & 0x003c)
            return;
        p.probe = {};
        if (LE_READ_2(body + 3) != IEEE80211_STATUS_SUCCESS || !(params & 2)) {
            p.legacy_tx_ba = LegacyTxBa::Idle;
            p.legacy_tx_ba_retry_us = iwx_uptime_us() + 20000000;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            return;
        }
        p.legacy_tx_amsdu_agreed = iwx_awdl_tx_amsdu_enabled() && (params & 1);
        const unsigned window = params >> 6;
        p.legacy_tx_ba_window = window ? MIN(window, kLegacyTxBaWindow) : kLegacyTxBaWindow;
        p.legacy_tx_ba = LegacyTxBa::Enable;
    } else {
        return;
    }
    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
}

void ItlIwx::
iwx_legacy_tx_ba_step(struct iwx_softc *sc, struct iwx_legacy_peer &p)
{
    const int generation = sc->sc_generation;
    const int qid = p.qid;
    const auto state = p.legacy_tx_ba;
    if (state == LegacyTxBa::Idle && p.qid < 0 && iwx_uptime_us() < p.legacy_tx_ba_retry_us)
        return;
    if (!iwx_awdl_listener_is_up(sc) || sc->sc_awdl_peer_busy || p.legacy_ba_remove ||
        p.legacy_ba_quarantine == generation ||
        !iwx_legacy_ready(sc) ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        return;
    if (p.tlc_dirty && qid >= 0) {
        const auto revision = p.caps_revision;
        sc->sc_awdl_peer_busy = true;
        const int error = iwx_rs_init(sc, reinterpret_cast<iwx_node *>(sc->sc_ic.ic_bss), true, true, p.station);
        if (generation != sc->sc_generation)
            return;
        sc->sc_awdl_peer_busy = false;
        if (error)
            return;
        if (revision == p.caps_revision)
            p.tlc_dirty = false;
    }
    if (state == LegacyTxBa::Enable || state == LegacyTxBa::Disable) {
        if (state == LegacyTxBa::Disable && sc->txq[qid].queued)
            return;
        struct iwx_add_sta_cmd cmd = {};
        cmd.sta_id = p.station;
        cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
        cmd.add_modify = IWX_STA_MODE_MODIFY;
        cmd.modify_mask = IWX_STA_MODIFY_TID_DISABLE_TX;
        cmd.tid_disable_tx = htole16(state == LegacyTxBa::Enable ? 0xfffe : 0xffff);
        uint32_t status = IWX_ADD_STA_SUCCESS;
        sc->sc_awdl_peer_busy = true;
        int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
        if (generation != sc->sc_generation)
            return;
        sc->sc_awdl_peer_busy = false;
        if (err || (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS) {
            p.legacy_tx_ba = LegacyTxBa::Unavailable;
            p.legacy_ba_remove = 1;
        } else if (p.legacy_tx_ba == state) {
            p.legacy_tx_ba = state == LegacyTxBa::Enable ? LegacyTxBa::Active : LegacyTxBa::Idle;
            p.legacy_tx_ba_retry_us = 0;
            XYLog("AWDL TX BA %s qid=%d window=%u\n", state == LegacyTxBa::Enable ? "agreed" : "stopped",
                qid, p.legacy_tx_ba_window);
        }
        if (p.legacy_ba_remove || p.legacy_tx_ba == LegacyTxBa::Disable)
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        return;
    }

    static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
    if (qid >= 0 || state == LegacyTxBa::Unavailable ||
        IEEE80211_ADDR_EQ(p.legacy_tx_ba_target, zero))
        return;
    uint8_t peer[IEEE80211_ADDR_LEN];
    IEEE80211_ADDR_COPY(peer, p.legacy_tx_ba_target);
    if (p.legacy_ba_peer_added && !IEEE80211_ADDR_EQ(peer, p.legacy_ba_peer))
        return;
    sc->sc_awdl_peer_busy = true;
    const auto prepare = [&]() -> int {
        if (!p.legacy_ba_peer_added) {
            int err = iwx_legacy_ba_peer_add(sc, p, peer);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            p.legacy_ba_peer_added = 1;
            p.paused = false;
            IEEE80211_ADDR_COPY(p.legacy_ba_peer, peer);
            if (p.legacy_ba_remove || !IEEE80211_ADDR_EQ(peer, p.legacy_tx_ba_target)) {
                p.legacy_ba_remove = 1;
                return ECANCELED;
            }
        }
        if (!iwx_nic_lock(sc))
            return EBUSY;
        const int queue = iwx_tvqm_enable_txq(sc, 0, p.sequence, IWX_DEFAULT_QUEUE_SIZE, p.station, &p, p.epoch);
        iwx_nic_unlock(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (queue < 0)
            return -queue;
        p.qid = queue;
        p.sequence = sc->txq[queue].cur & 0x0fff;
        if (p.legacy_ba_remove)
            return ECANCELED;
        p.legacy_tx_amsdu_limit = 0;
        p.legacy_tx_amsdu_agreed = false;
        const auto revision = p.caps_revision;
        const int error = iwx_rs_init(sc, reinterpret_cast<iwx_node *>(sc->sc_ic.ic_bss), true, true, p.station);
        if (!error && generation == sc->sc_generation && revision == p.caps_revision)
            p.tlc_dirty = false;
        return error;
    };
    const int err = prepare();
    if (generation != sc->sc_generation)
        return;
    sc->sc_awdl_peer_busy = false;
    if (err) {
        if (p.qid < 0 && (err == EBUSY || err == ENOSPC || err == ENOBUFS || err == ENOMEM)) {
            p.legacy_tx_ba_retry_us = iwx_uptime_us() + 1000000;
            return;
        }
        p.legacy_tx_ba = LegacyTxBa::Unavailable;
        if (p.qid >= 0)
            p.legacy_ba_remove = 1;
        XYLog("AWDL TX BA setup failed: %d\n", err);
        if (p.qid < 0 && (err == ETIMEDOUT || err == EWOULDBLOCK || err == EIO))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }
    if (p.legacy_ba_remove)
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
}

void ItlIwx::
iwx_legacy_ba_step(struct iwx_softc *sc, struct iwx_legacy_peer &p, struct iwx_legacy_ba_request &live)
{
    auto r = live;
    const auto epoch = p.epoch;
    const auto revision = live.revision;
    struct RequestCommit {
        iwx_softc *sc;
        iwx_legacy_peer &p;
        iwx_legacy_ba_request &live, &copy;
        uint32_t epoch, revision;
        ~RequestCommit() {
            if (p.used && !p.legacy_ba_remove && p.epoch == epoch && p.generation == sc->sc_generation &&
                live.revision == revision)
                live = copy;
        }
    } commit{sc, p, live, r, epoch, revision};
    const int generation = sc->sc_generation;
    uint8_t peer[IEEE80211_ADDR_LEN];
    int err = 0;

    if (!iwx_awdl_listener_is_up(sc) || sc->sc_awdl_peer_busy ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        return;
    if (p.legacy_ba_remove && (!r.awdl_ba_pending || sc->sc_listener_stop_pending)) {
        /* macOS dropped the peer from its cache: the station goes, and the filter returns to what it was. */
        p.legacy_ba_remove = 0;
        sc->sc_awdl_peer_busy = 1;
        p.legacy_ba_stage = 6;
        err = p.legacy_ba_peer_added ? iwx_legacy_ba_peer_remove(sc, p) : 0;
        if (generation != sc->sc_generation)
            return;
        if (!err) p.used = false;
        sc->sc_awdl_peer_busy = 0;
        if (err) {
            p.legacy_ba_quarantine = generation;
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        } else {
            p.legacy_ba_peer_added = 0;
            p.legacy_ba_tids = 0;
            p.legacy_ba_removed++;
            iwx_awdl_listener_refit(sc);
        }
        iwx_legacy_ba_publish(sc, p);
        return;
    }
    if ((!r.awdl_ba_pending && !r.awdl_ba_reply_pending) || !iwx_legacy_ready(sc))
        return;
    sc->sc_awdl_peer_busy = 1;
    IEEE80211_ADDR_COPY(peer, r.awdl_ba_peer);
    const uint8_t tid = r.awdl_ba_tid;
    const bool start = r.awdl_ba_start;

    if (r.awdl_ba_pending) {
        if (p.legacy_ba_quarantine == generation || sc->sc_capa_num_stations <= p.station) {
            p.legacy_ba_refused++;
            r.awdl_ba_pending = 0;
            err = ENOTSUP;
            goto answer;
        }
        if (!start) {
            if (p.legacy_ba_peer_added && (p.legacy_ba_tids & (1U << tid))) {
                struct iwx_add_sta_cmd cmd;
                uint32_t status = IWX_ADD_STA_SUCCESS;

                memset(&cmd, 0, sizeof(cmd));
                cmd.sta_id = p.station;
                cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
                cmd.add_modify = IWX_STA_MODE_MODIFY;
                cmd.remove_immediate_ba_tid = tid;
                cmd.modify_mask = IWX_STA_MODIFY_REMOVE_BA_TID;
                p.legacy_ba_stage = 5;
                err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
                if (generation != sc->sc_generation)
                    return;
                if (err || (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
                    goto failed;
                p.legacy_ba_tids &= ~(1U << tid);
                p.legacy_ba_removed++;
                if (!p.legacy_ba_tids && p.probe.until)
                    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            }
            r.awdl_ba_pending = 0;
            goto done;
        }
        if (!p.legacy_ba_peer_added) {
            p.legacy_ba_stage = 2;
            err = iwx_legacy_ba_peer_add(sc, p, peer);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto failed;
            p.legacy_ba_peer_added = 1;
            p.paused = false;
            IEEE80211_ADDR_COPY(p.legacy_ba_peer, peer);
            p.legacy_ba_tids = 0;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        }
        if (p.legacy_ba_tids & (1U << tid)) {
            /* A new request for a TID with a session replaces it. */
            struct iwx_add_sta_cmd rmcmd;
            uint32_t rmstatus = IWX_ADD_STA_SUCCESS;

            memset(&rmcmd, 0, sizeof(rmcmd));
            rmcmd.sta_id = p.station;
            rmcmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
            rmcmd.add_modify = IWX_STA_MODE_MODIFY;
            rmcmd.remove_immediate_ba_tid = tid;
            rmcmd.modify_mask = IWX_STA_MODIFY_REMOVE_BA_TID;
            err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(rmcmd), &rmcmd, &rmstatus);
            if (generation != sc->sc_generation)
                return;
            if (err || (rmstatus & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
                goto failed;
            p.legacy_ba_tids &= ~(1U << tid);
        }
        {
            struct iwx_add_sta_cmd cmd;
            uint32_t status = IWX_ADD_STA_SUCCESS;
            const uint16_t window = r.awdl_ba_winsize > 64 ? 64 : r.awdl_ba_winsize;

            memset(&cmd, 0, sizeof(cmd));
            cmd.sta_id = p.station;
            cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
            cmd.add_modify = IWX_STA_MODE_MODIFY;
            cmd.add_immediate_ba_tid = tid;
            cmd.add_immediate_ba_ssn = htole16(r.awdl_ba_ssn);
            cmd.rx_ba_window = htole16(window ? window : 1);
            cmd.modify_mask = IWX_STA_MODIFY_ADD_BA_TID;
            p.legacy_ba_stage = 3;
            err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
            if (generation != sc->sc_generation)
                return;
            p.legacy_ba_ba_status = status;
            if (!err && (status & IWX_ADD_STA_STATUS_MASK) == IWX_ADD_STA_IMMEDIATE_BA_FAILURE) {
                // Firmware has no room for another receive session: decline only this TID
                // so the peer station, existing sessions and TX BA remain usable.
                p.legacy_ba_refused++;
                r.awdl_ba_pending = 0;
                err = ENOSPC;
                goto answer;
            }
            if (err || (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS ||
                !(status & IWX_ADD_STA_BAID_VALID_MASK))
                goto failed;
        }
        p.legacy_ba_tids |= 1U << tid;
        p.legacy_ba_sessions++;
        p.legacy_ba_stage = 4;
        r.awdl_ba_pending = 0;
        goto answer;
    failed:
        /* The peer station goes too, and nothing more is tried until the firmware restarts. */
        p.legacy_ba_quarantine = generation;
        p.legacy_ba_refused++;
        r.awdl_ba_pending = 0;
        if (p.legacy_ba_peer_added) {
            int rmerr = iwx_legacy_ba_peer_remove(sc, p);
            if (generation != sc->sc_generation)
                return;
            if (rmerr)
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            if (!rmerr) {
                // Retain the failed slot's identity so it falls back to single MPDUs for this firmware run.
                p.used = true;
                p.legacy_tx_ba = LegacyTxBa::Unavailable;
                p.legacy_ba_peer_added = 0;
                p.legacy_ba_tids = 0;
                task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            }
        }
        if (!err)
            err = EIO;
    }
answer:
    if (err && r.awdl_ba_reply_pending) {
        r.awdl_ba_reply[sizeof(struct ieee80211_frame) + 3] = IEEE80211_STATUS_REFUSED & 0xff;
        r.awdl_ba_reply[sizeof(struct ieee80211_frame) + 4] = IEEE80211_STATUS_REFUSED >> 8;
        r.awdl_ba_reply[sizeof(struct ieee80211_frame) + 5] &= ~IEEE80211_ADDBA_AMSDU;
    }
done:
    sc->sc_awdl_peer_busy = 0;
    if (live.revision != revision) {
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        return;
    }
    if (r.awdl_ba_reply_pending) {
        struct ieee80211com *ic = &sc->sc_ic;
        const uint8_t chan = sc->sc_listener_chan;
        if (p.paused || !iwx_awdl_listener_is_up(sc) || !chan || !iwx_awdl_tx_ready(ic, chan) ||
            (ic->ic_awdl_ba_tx_ready &&
             !ic->ic_awdl_ba_tx_ready(ic, p.legacy_ba_peer, chan)))
            return;
        const int result = sc->sc_aux_roc_qid > 0 ?
            iwx_awdl_tx_frame(sc, r.awdl_ba_reply, sizeof(r.awdl_ba_reply), sc->sc_aux_roc_qid, chan) : ENXIO;
        if (result == EAGAIN || result == ENOBUFS)
            return;
        if (!result)
            ic->ic_awdl_ba_resp_sent++;
        else
            ic->ic_awdl_ba_resp_err++;
        r.awdl_ba_reply_pending = 0;
    }
    iwx_legacy_ba_publish(sc, p);
}

uint32_t
iwx_awdl_data_rate(struct iwx_softc *sc, uint32_t antenna, uint32_t legacy, bool twoAntennas)
{
    if (sc->sc_use_mld_api)
        return legacy;
    switch (ItlAWDL::legacyDataRateTier(sc->sc_awdl_rate_step, sc->sc_listener_width, twoAntennas)) {
    case ItlAWDL::LegacyDataRateTier::Ofdm24M:
        return legacy;
    case ItlAWDL::LegacyDataRateTier::Ht20Mcs4:
        return IWX_RATE_MCS_HT_MSK | antenna | 4;
    case ItlAWDL::LegacyDataRateTier::Ht20Mcs5:
        return IWX_RATE_MCS_HT_MSK | antenna | 5;
    case ItlAWDL::LegacyDataRateTier::Ht20Mcs7:
        return IWX_RATE_MCS_HT_MSK | antenna | 7;
    case ItlAWDL::LegacyDataRateTier::Vht80Mcs4:
        return IWX_RATE_MCS_VHT_MSK | IWX_RATE_MCS_CHAN_WIDTH_80 | IWX_RATE_MCS_NSS_MSK |
            IWX_RATE_MCS_ANT_AB_MSK | 4;
    case ItlAWDL::LegacyDataRateTier::Vht80Mcs7:
        return IWX_RATE_MCS_VHT_MSK | IWX_RATE_MCS_CHAN_WIDTH_80 | IWX_RATE_MCS_NSS_MSK |
            IWX_RATE_MCS_ANT_AB_MSK | 7;
    }
    return legacy;
}

int ItlIwx::
iwx_legacy_binding_cmd(struct iwx_softc *sc, struct iwx_phy_ctxt *phy,
                       uint32_t action, uint8_t mac, uint8_t second,
                       const iwx_legacy_share *station, bool *refused)
{
    struct iwx_binding_cmd cmd = {};
    cmd.id_and_color = cmd.phy = htole32(station ? station->phy : IWX_FW_CMD_ID_AND_COLOR(phy->id, phy->color));
    cmd.action = htole32(action);
    for (unsigned i = 0; i < nitems(cmd.macs); ++i)
        cmd.macs[i] = htole32(IWX_FW_CTXT_INVALID);
    if (action != IWX_FW_CTXT_ACTION_REMOVE) {
        unsigned index = 0;
        if (station)
            cmd.macs[index++] = htole32(station->mac);
        if (!station || mac)
            cmd.macs[index++] = htole32(IWX_FW_CMD_ID_AND_COLOR(mac, 0));
        if (second)
            cmd.macs[index] = htole32(IWX_FW_CMD_ID_AND_COLOR(second, 0));
    }
    cmd.lmac_id = htole32(station ? station->lmac : iwx_lmac_id(sc, phy->channel));
    uint32_t status = 0;
    const int generation = sc->sc_generation;
    const int err = iwx_send_cmd_pdu_status(sc, IWX_BINDING_CONTEXT_CMD, sizeof(cmd), &cmd, &status);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (refused)
        *refused = !err && status;
    return err ? err : (status ? EIO : 0);
}

int ItlIwx::
iwx_p2p_set_channel(struct iwx_softc *sc, uint8_t chan)
{
    auto *phy = &sc->sc_phyctxt[IWX_P2P_PHY_IDX];
    auto *target = &sc->sc_ic.ic_channels[chan];
    if (phy->channel == target && phy->mld_config_valid && phy->mld_width == IEEE80211_CHAN_WIDTH_20)
        return 0;

    sc->sc_p2p_chan_changes++;
    const uint32_t bands = IEEE80211_CHAN_2GHZ | IEEE80211_CHAN_5GHZ | IEEE80211_CHAN_6GHZ;
    if ((phy->channel->ic_flags & bands) != (target->ic_flags & bands)) {
        sc->sc_p2p_band_changes++;
        if (sc->sc_p2p_bound) {
            const int generation = sc->sc_generation;
            int err = iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_REMOVE, IWX_P2P_MAC_ID);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            sc->sc_p2p_bound = 0;
        }
    }
    auto next = *phy;
    next.channel = target;
    next.mld_config_valid = 1;
    next.mld_width = IEEE80211_CHAN_WIDTH_20;
    next.mld_center_freq = 0;
    const uint8_t chains = iwx_num_of_ant(iwx_fw_valid_rx_ant(sc)) == 1 ? 1 : 2;
    return iwx_phy_ctxt_apply(sc, phy, next, chains, chains, 0);
}

uint8_t
iwx_awdl_legacy_protection_context(struct iwx_softc *sc, uint8_t chan)
{
    auto &ic = sc->sc_ic;
    // Reserving the station's own slots, especially on channel 6, starves AP beacons.
    if (!sc->sc_ic.ic_awdl_legacy_protection || !chan ||
        (ic.ic_state == IEEE80211_S_RUN && ic.ic_bss && ic.ic_bss->ni_chan == &ic.ic_channels[chan]) ||
        iwx_awdl_separate_lmac(sc, chan))
        return 0;
    return chan == ic.ic_awdl_listener_rx_chan ? IWX_AWDL_CH6_MAC_ID : IWX_P2P_MAC_ID;
}

static bool
iwx_awdl_discovery_expired(const iwx_softc *sc, uint64_t now)
{
    return now > sc->sc_awdl_discovery_deadline_us + 250000;
}

int ItlIwx::
iwx_awdl_discovery_window(struct iwx_softc *sc, uint64_t deadline, uint8_t context)
{
    if (!sc->sc_ic.ic_awdl_legacy_protection)
        return ENXIO;
    const uint64_t now = iwx_uptime_us();
    if (sc->sc_awdl_discovery_state) {
        if (sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_CANCELING ||
            !iwx_awdl_discovery_expired(sc, now))
            return EBUSY;
        // A missing START or END does not mean the radio failed. Retire
        // just this session and let the scheduler recalculate after sleep.
        const int generation = sc->sc_generation;
        const uint64_t request = sc->sc_awdl_discovery_request_us;
        const int err = iwx_awdl_discovery_cancel(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err && sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_REQUESTED &&
            sc->sc_awdl_discovery_request_us == request &&
            !(sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN)))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return err ? err : EAGAIN;
    }
    const int generation = sc->sc_generation;
    struct iwx_session_prot_cmd cmd = {};
    cmd.id_and_color = htole32(context);
    cmd.action = htole32(IWX_FW_CTXT_ACTION_ADD);
    cmd.conf_id = htole32(IWX_SESSION_PROTECT_CONF_P2P_GO_NEGOTIATION);
    const uint64_t remainingTU = deadline > now ? (deadline - now) / IEEE80211_DUR_TU : 0;
    const auto window = ItlAWDL::legacyDiscoveryWindow(remainingTU, sc->sc_awdl_discovery_start_delay_tu,
        sc->sc_awdl_low_latency || iwx_awdl_transfer_active(sc, now));
    if (!window.budgetTU)
        return EAGAIN;
    cmd.duration_tu = htole32(window.durationTU);
    sc->sc_awdl_discovery_deadline_us = now + uint64_t(window.budgetTU) * IEEE80211_DUR_TU;
    sc->sc_awdl_discovery_duration_tu = window.durationTU;
    sc->sc_awdl_discovery_request_us = now;
    sc->sc_awdl_discovery_context = context;
    sc->sc_awdl_discovery_start_us = 0;
    sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_REQUESTED;
    const int err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD),
        0, sizeof(cmd), &cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    // Synchronous AX ADD drops the gate. END, stop or a newer request can win.
    if (sc->sc_awdl_discovery_request_us != now ||
        sc->sc_awdl_discovery_state != IWX_AWDL_DISCOVERY_REQUESTED ||
        sc->sc_awdl_discovery_context != context)
        return err ? err : EAGAIN;
    if (err) {
        sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_IDLE;
        sc->sc_awdl_discovery_ready = false;
        sc->sc_aux_roc_resp_err++;
    } else {
        sc->sc_aux_roc_sent++;
    }
    iwx_aux_roc_sync_counters(sc);
    return err;
}

int ItlIwx::
iwx_awdl_discovery_cancel(struct iwx_softc *sc)
{
    const int generation = sc->sc_generation;
    int err;
    if (sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_CANCELING)
        return EBUSY;
    // WAIT_END means REMOVE already succeeded. Keep the grace period
    // for its untagged END but never remove the same session twice.
    if (sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_WAIT_END &&
        iwx_awdl_discovery_expired(sc, iwx_uptime_us()))
        sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_IDLE;
    if (sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_REQUESTED) {
        const uint64_t request = sc->sc_awdl_discovery_request_us;
        sc->sc_awdl_discovery_ready = false;
        sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_CANCELING;
        struct iwx_session_prot_cmd cmd = {};
        cmd.id_and_color = htole32(sc->sc_awdl_discovery_context);
        cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        cmd.conf_id = htole32(IWX_SESSION_PROTECT_CONF_P2P_GO_NEGOTIATION);
        err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD),
            0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        // END can run while REMOVE sleeps. Never close a subsequent window.
        if (sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_CANCELING &&
            request == sc->sc_awdl_discovery_request_us) {
            if (err)
                sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_REQUESTED;
            else
                sc->sc_awdl_discovery_state = iwx_awdl_discovery_expired(sc, iwx_uptime_us()) ?
                    IWX_AWDL_DISCOVERY_IDLE : IWX_AWDL_DISCOVERY_WAIT_END;
        }
        return err;
    }
    return 0;
}

static bool iwx_legacy_can_protect(struct iwx_softc *sc)
{
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    return !sc->sc_p2p_mac && sc->sc_device_family >= IWX_DEVICE_FAMILY_22000 &&
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_SESSION_PROT_CMD) &&
        that->iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD) == 1 &&
        that->iwx_lookup_notif_ver(sc, IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_NOTIF) == 2;
}

// 1 = different primary in the same 80 MHz block, 2 = covered by 160 or 80+80.
static uint8_t iwx_legacy_overlap(struct iwx_softc *sc, uint8_t chan)
{
    auto &ic = sc->sc_ic;
    const auto *ni = ic.ic_bss;
    if (chan < 36 || ic.ic_awdl_sta_link_suspended || iwx_awdl_standalone_roc(sc) ||
        !ni || !ni->ni_chan || ni->ni_chan == IEEE80211_CHAN_ANYC || !IEEE80211_IS_CHAN_5GHZ(ni->ni_chan))
        return 0;
    const unsigned primary = ieee80211_chan2ieee(&ic, ni->ni_chan);
    auto group = [](unsigned c) {
        return c >= 36 && c <= 64 ? 1 : c >= 100 && c <= 128 ? 2 : c >= 149 && c <= 177 ? 3 : 0;
    };
    if (ni->ni_chw == IEEE80211_CHAN_WIDTH_160 && group(chan) && group(chan) == group(primary))
        return 2;
    const int frequency = ic.ic_channels[chan].ic_freq;
    if (ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80 &&
        ((ni->ni_chan->ic_center_freq1 && abs(frequency - ni->ni_chan->ic_center_freq1) <= 30) ||
         (ni->ni_chan->ic_center_freq2 && abs(frequency - ni->ni_chan->ic_center_freq2) <= 30)))
        return 2;
    const unsigned first = chan >= 149 ? 149 : 36;
    return primary != chan && primary >= first && primary < first + 16 && chan < first + 16 ? 1 : 0;
}

bool iwx_legacy_overlap_allowed(struct iwx_softc *sc, uint8_t chan)
{
    if (iwx_legacy_overlap(sc, chan) != 2)
        return true;
    // A 20 MHz listener has to exist before its first protected window can start.
    return sc->sc_ic.ic_awdl_legacy_protection || sc->sc_awdl_handle_after_us ||
        (!iwx_awdl_listener_is_up(sc) && iwx_legacy_can_protect(sc));
}

bool iwx_legacy_wide_allowed(struct iwx_softc *sc, uint8_t chan)
{
    const auto &ic = sc->sc_ic;
    if (ic.ic_awdl_shared_phy && sc->sc_awdl_legacy_share.chan == chan)
        return sc->sc_awdl_legacy_share.width >= IEEE80211_CHAN_WIDTH_80;
    if (!iwx_legacy_overlap(sc, chan))
        return true;
    if (!ic.ic_awdl_legacy_protection || sc->sc_awdl_legacy_sched_gen != sc->sc_generation ||
        sc->sc_listener_chan != chan)
        return false;
    if (sc->sc_listener_width == 80)
        return true;
    // Match Forbidden's overlap widening hold. An active transfer keeps the existing width.
    const uint64_t now = iwx_uptime_us();
    const uint64_t last = MAX(sc->sc_listener_last_data_us, sc->sc_awdl_last_uc_rx_us);
    return now - sc->sc_awdl_legacy_sched_us >= 3000000 && (!last || now - last >= 2000000) &&
        ic.ic_awdl_rx_uc_data == sc->sc_awdl_last_uc_rx;
}

iwx_phy_ctxt
iwx_legacy_listener_phy(struct iwx_softc *sc, uint8_t chan)
{
    auto next = sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    next.channel = &sc->sc_ic.ic_channels[chan];
    next.mld_config_valid = 1;
    iwx_awdl_go_standalone_width(sc, chan, next.mld_width, next.mld_center_freq);
    return next;
}

// The filter follows the station's channel regardless of binding ownership.
static bool iwx_legacy_filtered(struct iwx_softc *sc, uint8_t chan, uint64_t now)
{
    const auto &ic = sc->sc_ic;
    const bool home = !iwx_awdl_standalone_roc(sc) && ic.ic_bss &&
        ic.ic_bss->ni_chan == &ic.ic_channels[chan];
    bool filtered = home;
    for (auto &p : sc->sc_legacy_peers) {
        if (!p.used || p.generation != sc->sc_generation || !p.legacy_ba_peer_added)
            continue;
        filtered = true;
        if (p.legacy_ba_remove || !p.probe.allowed(now, p.legacy_ba_tids, p.legacy_tx_ba == LegacyTxBa::Waiting))
            p.probe.until = 0;
        if (p.probe.until > now)
            return false;
    }
    return filtered;
}

int ItlIwx::
iwx_legacy_listener_mac(struct iwx_softc *sc, uint32_t action, uint8_t chan)
{
    static const uint8_t kAwdlBssid[6] = { 0x00, 0x25, 0x00, 0xff, 0x94, 0x73 };
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_mac_ctx_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    iwx_mac_ctxt_cmd_common(sc, (struct iwx_node *)ic->ic_bss, &cmd, action);
    cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
    cmd.mac_type = htole32(IWX_FW_MAC_TYPE_LISTENER);
    cmd.tsf_id = htole32(IWX_TSF_ID_B);
    /* Peers send unicast AWDL frames to awdl0's address and ACKs are only sent for it. */
    if (ic->ic_awdl_addr_gen)
        IEEE80211_ADDR_COPY(cmd.node_addr, ic->ic_awdl_addr);
    else {
        IEEE80211_ADDR_COPY(cmd.node_addr, ic->ic_myaddr);
        cmd.node_addr[0] |= 0x02;
        cmd.node_addr[5] ^= 0x5a;
    }
    IEEE80211_ADDR_COPY(cmd.bssid_addr, ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : kAwdlBssid);
    /* The mandatory OFDM rates on both bands, CCK on 2.4 GHz only: this channel's band, not the BSS's. */
    cmd.cck_rates = htole32(chan <= 14 ? 0x0f : 0);
    cmd.ofdm_rates = htole32(0x15);
    if (chan > 14) {
        const uint8_t be = iwx_mvm_mac80211_ac_to_ucode_ac(EDCA_AC_BE);
        cmd.ac[be].cw_min = htole16(7);
        cmd.ac[be].cw_max = htole16(63);
        cmd.ac[be].aifsn = 2;
        cmd.ac[be].edca_txop = htole16(4096);
        cmd.qos_flags |= htole32(IWX_MAC_QOS_FLG_UPDATE_EDCA | IWX_MAC_QOS_FLG_TGN);
    }
    auto &filter = sc->sc_legacy_filter;
    const int generation = sc->sc_generation;
    const auto addrGen = ic->ic_awdl_addr_gen;
    const bool filtered = iwx_legacy_filtered(sc, chan, iwx_uptime_us());
    cmd.filter_flags = htole32(filtered ? IWX_MAC_FILTER_ACCEPT_GRP :
        (IWX_MAC_FILTER_IN_PROMISC | IWX_MAC_FILTER_IN_CONTROL_AND_MGMT |
         IWX_MAC_FILTER_ACCEPT_GRP));
    const int err = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err) {
        filter = {filtered, false, 0};
        sc->sc_listener_addr_gen = addrGen;
    } else if (action == IWX_FW_CTXT_ACTION_MODIFY) {
        filter.uncertain = true;
        if (++filter.failures >= 5 || !timeout_add_msec(&sc->sc_legacy_timer, 50))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }
    return err;
}

void ItlIwx::
iwx_legacy_peer_step(struct iwx_softc *sc)
{
    if (sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN | IWX_FLAG_RFKILL))
        return;
    if (iwx_awdl_listener_setting_up(sc) || iwx_awdl_listener_refitting(sc) || sc->sc_awdl_peer_busy) {
        if (!timeout_add_msec(&sc->sc_legacy_timer, 10))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return;
    }
    const int generation = sc->sc_generation;
    for (auto &p : sc->sc_legacy_peers) {
        if (!p.used || p.generation != generation)
            continue;
        iwx_legacy_resume(sc, p);
        for (int tid = IWX_MAX_TID_COUNT - 1; tid >= 0 && p.used && generation == sc->sc_generation; --tid)
            iwx_legacy_ba_step(sc, p, p.requests[tid]);
        if (p.used && generation == sc->sc_generation)
            iwx_legacy_tx_ba_step(sc, p);
        if (generation != sc->sc_generation)
            return;
    }
    const uint64_t now = iwx_uptime_us();
    uint64_t next = 0;
    for (auto &p : sc->sc_legacy_peers) {
        if (!p.used || p.legacy_ba_remove)
            continue;
        if (p.probe.until <= now)
            p.probe.until = 0;
        if (p.probe.until) {
            // The first plain frame can still own the auxiliary queue when the filter opens.
            const uint64_t wake = p.legacy_tx_ba_retry_us > now ? p.probe.until :
                MIN(p.probe.until, now + 10000);
            if (!next || wake < next)
                next = wake;
        }
        if (p.resume_us && (!next || p.resume_us < next))
            next = p.resume_us;
    }
    // The latest deadline is a 250 ms probe. Round up to avoid an early expiry.
    const int delayMs = next > now ? static_cast<int>((next - now + 999) / 1000) : 10;
    if (next && !timeout_add_msec(&sc->sc_legacy_timer, delayMs)) {
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return;
    }
    iwx_legacy_filter_step(sc);
}

void ItlIwx::
iwx_legacy_filter_step(struct iwx_softc *sc)
{
    if (!iwx_awdl_listener_is_up(sc) || !sc->sc_ic.ic_bss || sc->sc_listener_stop_pending ||
        (sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN | IWX_FLAG_RFKILL)))
        return;
    const auto &filter = sc->sc_legacy_filter;
    const auto chan = sc->sc_listener_chan;
    if (filter.uncertain || filter.filtered != iwx_legacy_filtered(sc, chan, iwx_uptime_us())) {
        const int generation = sc->sc_generation;
        sc->sc_awdl_peer_busy = true;
        const int err = iwx_legacy_listener_mac(sc, IWX_FW_CTXT_ACTION_MODIFY, chan);
        if (generation != sc->sc_generation)
            return;
        sc->sc_awdl_peer_busy = false;
        if (err || sc->sc_listener_stop_pending)
            return;
        if (filter.filtered != iwx_legacy_filtered(sc, chan, iwx_uptime_us())) {
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            return;
        }
    }
    if (!filter.filtered) {
        const uint64_t now = iwx_uptime_us();
        for (auto &p : sc->sc_legacy_peers)
            if (p.used && !p.legacy_ba_remove && p.generation == sc->sc_generation && p.probe.until > now)
                iwx_legacy_tx_ba_request(sc, p);
    }
}

bool iwx_legacy_station_matches(struct iwx_softc *sc, uint8_t chan, bool shared)
{
    auto &ic = sc->sc_ic;
    const auto *in = reinterpret_cast<const iwx_node *>(ic.ic_bss);
    const auto &owner = sc->sc_awdl_legacy_share;
    if (!chan || !iwx_awdl_sta_authorized(ic) || sc->ns_nstate != IEEE80211_S_RUN ||
        !(sc->sc_flags & IWX_FLAG_BINDING_ACTIVE) || !(sc->sc_flags & IWX_FLAG_STA_ACTIVE) ||
        !in->in_phyctxt || in->in_phyctxt == &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1] ||
        in->in_phyctxt->channel != &ic.ic_channels[chan] || in->in_ni.ni_chan != in->in_phyctxt->channel ||
        in->in_ni.ni_chw > IEEE80211_CHAN_WIDTH_160)
        return false;
    return !shared || (owner.chan == chan && owner.width == in->in_ni.ni_chw &&
        owner.phy == IWX_FW_CMD_ID_AND_COLOR(in->in_phyctxt->id, in->in_phyctxt->color) &&
        owner.mac == IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
}

bool iwx_legacy_needs_refit(struct iwx_softc *sc, uint8_t want)
{
    if (sc->sc_ic.ic_awdl_shared_phy)
        return !iwx_legacy_station_matches(sc, want, true) || iwx_awdl_share_target(sc) != want;
    return want && (iwx_awdl_share_target(sc) == want ||
        iwx_legacy_listener_phy(sc, want).mld_width != sc->sc_ic.ic_awdl_listener_width);
}

static void iwx_legacy_publish_channel(struct iwx_softc *sc, uint8_t chan, uint8_t width)
{
    auto &ic = sc->sc_ic;
    sc->sc_listener_chan = ic.ic_awdl_listener_chan = chan;
    ic.ic_awdl_listener_width = width;
    sc->sc_listener_width = width == IEEE80211_CHAN_WIDTH_80 ? 80 : 20;
    sc->sc_awdl_rate_step = 0;
    sc->sc_awdl_rate_ok = sc->sc_awdl_rate_fail = 0;
    sc->sc_awdl_peer_rate_ready = sc->sc_awdl_peer_llw_rate_ready = false;
    sc->sc_awdl_peer_tlc_configured = 0;
    sc->sc_awdl_peer_rate_chan = chan;
    sc->sc_awdl_peer_rate_width = sc->sc_listener_width;
}

// Both MACs move together. PHY 2 remains configured but unbound while the
// station lends its binding, so a refused move can restore the original set.
int ItlIwx::
iwx_legacy_move(struct iwx_softc *sc, uint8_t target, bool safety)
{
    const bool share = target != 0;
    auto &ic = sc->sc_ic;
    auto &station = sc->sc_awdl_legacy_share;
    auto *own = &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    const int generation = sc->sc_generation;
    const auto handle = ic.ic_awdl_legacy_protection ? IWX_P2P_MAC_ID : 0;
    if (share) {
        if (!iwx_legacy_station_matches(sc, target, false))
            return EAGAIN;
        const auto *in = reinterpret_cast<const iwx_node *>(ic.ic_bss);
        station.phy = IWX_FW_CMD_ID_AND_COLOR(in->in_phyctxt->id, in->in_phyctxt->color);
        station.mac = IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color);
        station.lmac = iwx_lmac_id(sc, in->in_phyctxt->channel);
        station.chan = target;
        station.width = in->in_ni.ni_chw;
    }
    const uint8_t chan = share ? station.chan : ieee80211_chan2ieee(&ic, own->channel);
    bool refused = false;
    auto bind = [&](bool onStation, bool attach) {
        if (onStation)
            return iwx_legacy_binding_cmd(sc, own, IWX_FW_CTXT_ACTION_MODIFY,
                attach ? IWX_LISTENER_MAC_ID : 0, attach ? handle : 0, &station, &refused);
        return iwx_legacy_binding_cmd(sc, own, attach ? IWX_FW_CTXT_ACTION_ADD : IWX_FW_CTXT_ACTION_REMOVE,
            IWX_LISTENER_MAC_ID, handle, nullptr, &refused);
    };
    auto uncertain = [&](int err) {
        if (generation == sc->sc_generation) {
            station.failed = true;
            sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
            sc->sc_listener_stop_pending = true;
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        }
        return err;
    };

    int err = bind(!share, false);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err) {
        if (share && (!iwx_legacy_station_matches(sc, target, true) || sc->sc_listener_stop_pending)) {
            const int restore = bind(false, true);
            return restore ? uncertain(restore) : EAGAIN;
        }
        err = bind(share, true);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err && refused) {
            const int restore = bind(!share, true);
            if (restore)
                return uncertain(restore);
            refused = true;
        }
    }
    if (err) {
        if (!refused || safety)
            return uncertain(err);
        station.failed = true;
        return err;
    }
    // Publish the binding before any follow-up command drops the gate. A
    // concurrent disconnect must now release it using the saved station ID.
    ic.ic_awdl_shared_phy = share;
    if (share && !iwx_legacy_station_matches(sc, target, true)) {
        sc->sc_listener_stop_pending = true;
        return EAGAIN;
    }
    err = iwx_legacy_listener_mac(sc, IWX_FW_CTXT_ACTION_MODIFY, chan);
    if (err)
        return uncertain(err);
    if (share && !iwx_legacy_station_matches(sc, target, true)) {
        sc->sc_listener_stop_pending = true;
        return EAGAIN;
    }
    ic.ic_awdl_second_chan = ic.ic_awdl_target_5g_chan = ic.ic_awdl_listen_chan = 0;
    const auto width = share ? iwx_legacy_listener_phy(sc, chan).mld_width : own->mld_width;
    iwx_legacy_publish_channel(sc, chan, width);
    return 0;
}

void ItlIwx::
iwx_legacy_listener_refit(struct iwx_softc *sc, uint8_t requested)
{
    auto *ic = &sc->sc_ic;
    const int generation = sc->sc_generation;
    int err = 0;
    if (!ic->ic_bss || sc->sc_awdl_peer_busy || sc->sc_listener_stop_pending)
        return;
    if (sc->sc_awdl_discovery_state) {
        if (iwx_awdl_discovery_expired(sc, iwx_uptime_us())) {
            err = iwx_awdl_discovery_cancel(sc);
            if (err && err != EBUSY && generation == sc->sc_generation) {
                ic->ic_awdl_listener_code = err;
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            }
        }
        return;
    }
    auto *phy = &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    const uint8_t want = requested ? iwx_awdl_listener_pick(sc, requested) :
        iwx_awdl_listener_pick(sc, 0, ic->ic_awdl_listener_rx_chan == 6);
    if (requested && (!want || (requested != ic->ic_awdl_second_chan &&
        requested != sc->sc_listener_chan) || iwx_legacy_any(sc)))
        return;

    const bool shared = ic->ic_awdl_shared_phy;
    const bool safety = shared && (!iwx_legacy_station_matches(sc, sc->sc_listener_chan, true) ||
        sc->sc_awdl_legacy_share.failed);
    const bool share = !safety && want && iwx_awdl_share_target(sc) == want;
    if (share != shared) {
        if (sc->sc_awdl_handle_after_us || sc->txq[sc->sc_aux_roc_qid].queued || !iwx_legacy_peers_idle(sc))
            return;
        const auto pending = sc->ns_nstate;
        sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
        err = iwx_legacy_move(sc, share ? want : 0, safety);
        if (generation != sc->sc_generation)
            return;
        ic->ic_awdl_listener_code = err;
        if (!iwx_awdl_listener_setting_up(sc))
            return;
        sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
        if (pending != sc->ns_nstate)
            iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
        if (sc->sc_listener_stop_pending)
            iwx_awdl_stop(ic);
        return;
    }
    if (!want || (!shared && IEEE80211_IS_CHAN_2GHZ(phy->channel) != IEEE80211_IS_CHAN_2GHZ(&ic->ic_channels[want]))) {
        iwx_legacy_listener_release(sc, LegacyRelease::Retune);
        return;
    }
    const auto next = iwx_legacy_listener_phy(sc, want);
    const auto old = *phy;
    const bool change = !shared && (want != sc->sc_listener_chan || next.mld_width != old.mld_width);
    if (change && (sc->txq[sc->sc_aux_roc_qid].queued ||
        !iwx_legacy_peers_idle(sc)))
        return;
    const auto state = sc->sc_listener_state;
    const auto pending = sc->ns_nstate;
    sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
    if (change) {
        err = iwx_phy_ctxt_apply(sc, phy, next, 1, 1, 0);
        if (generation != sc->sc_generation)
            return;
    }
    if (!err) {
        err = iwx_legacy_listener_mac(sc, IWX_FW_CTXT_ACTION_MODIFY, want);
        if (err && change && generation == sc->sc_generation) {
            const int restore = iwx_phy_ctxt_apply(sc, phy, old, 1, 1, 0);
            if (restore && generation == sc->sc_generation)
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        }
    }
    if (generation != sc->sc_generation)
        return;
    sc->sc_listener_state = change ? IWX_AWDL_LISTENER_UP_IDLE : state;
    ic->ic_awdl_listener_code = err;
    if (pending != sc->ns_nstate)
        iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
    if (!err && change) {
        ic->ic_awdl_second_chan = requested ? sc->sc_listener_chan : 0;
        if (sc->sc_awdl_handle_after_us)
            sc->sc_awdl_handle_after_us = iwx_uptime_us() + kAwdlSchedSettleUS;
        iwx_legacy_publish_channel(sc, want, phy->mld_width);
    }
    if (sc->sc_listener_stop_pending)
        iwx_awdl_stop(ic);
}

bool iwx_legacy_peers_idle(struct iwx_softc *sc)
{
    if (!iwx_legacy_any(sc))
        return true;
    for (auto &p : sc->sc_legacy_peers)
        if (p.used)
            p.legacy_ba_remove = 1;
    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return false;
}

static bool iwx_legacy_uncertain(int err)
{
    return err == EWOULDBLOCK || err == ETIMEDOUT || err == EINTR;
}

int ItlIwx::
iwx_legacy_awdl_context(struct iwx_softc *sc, struct iwx_phy_ctxt *phy, uint8_t id, bool shared)
{
    const int generation = sc->sc_generation;
    struct iwx_mac_ctx_cmd mac = {};
    mac.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(id, 0));
    mac.action = htole32(IWX_FW_CTXT_ACTION_ADD);
    mac.mac_type = htole32(IWX_FW_MAC_TYPE_P2P_DEVICE);
    mac.tsf_id = htole32(IWX_TSF_ID_B);
    IEEE80211_ADDR_COPY(mac.node_addr, sc->sc_ic.ic_myaddr);
    mac.node_addr[0] |= 0x02;
    mac.node_addr[5] ^= shared ? 0xa5 : 0x3c;
    memset(mac.bssid_addr, 0xff, sizeof(mac.bssid_addr));
    mac.ofdm_rates = htole32(0x15);
    if (IEEE80211_IS_CHAN_2GHZ(phy->channel))
        mac.cck_rates = htole32(0x0f);
    if (!shared)
        mac.filter_flags = htole32(IWX_MAC_FILTER_IN_PROMISC | IWX_MAC_FILTER_IN_CONTROL_AND_MGMT |
            IWX_MAC_FILTER_ACCEPT_GRP);
    int err = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(mac), &mac);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err) {
        if (iwx_legacy_uncertain(err))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return err;
    }

    err = shared ? iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_MODIFY, IWX_LISTENER_MAC_ID, id) :
        iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_ADD, id);
    if (err && generation == sc->sc_generation) {
        if (iwx_legacy_uncertain(err))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        else
            iwx_legacy_awdl_unbind(sc, phy, id, false);
    }
    return err;
}

int ItlIwx::
iwx_legacy_awdl_unbind(struct iwx_softc *sc, struct iwx_phy_ctxt *phy, uint8_t id, bool bound)
{
    const int generation = sc->sc_generation;
    int err = 0;
    if (bound)
        err = id == IWX_P2P_MAC_ID ?
            iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_MODIFY, IWX_LISTENER_MAC_ID) :
            iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_REMOVE, id);
    if (!err) {
        struct iwx_mac_ctx_cmd mac = {};
        mac.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(id, 0));
        mac.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        err = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(mac), &mac);
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    return err;
}

int ItlIwx::
iwx_legacy_awdl_queue(struct iwx_softc *sc, struct iwx_phy_ctxt *phy, uint8_t mac,
                      uint8_t station, int &queue)
{
    const int generation = sc->sc_generation;
    struct iwx_add_sta_cmd cmd = {};
    cmd.sta_id = station;
    cmd.station_type = IWX_STA_GENERAL_PURPOSE;
    cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(mac, 0));
    memset(cmd.addr, 0xff, sizeof(cmd.addr));
    cmd.tid_disable_tx = htole16(0xffff);
    cmd.station_flags = htole32(IWX_STA_FLG_FAT_EN_20MHZ | IWX_STA_FLG_MIMO_EN_SISO);
    cmd.station_flags_msk = htole32(IWX_STA_FLG_FAT_EN_MSK | IWX_STA_FLG_MIMO_EN_MSK);
    uint32_t status = IWX_ADD_STA_SUCCESS;
    int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err || (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS) {
        if (iwx_legacy_uncertain(err))
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        else
            iwx_legacy_awdl_unbind(sc, phy, mac, true);
        return err ? err : EIO;
    }
    int qid = -EBUSY;
    if (iwx_nic_lock(sc)) {
        qid = iwx_tvqm_enable_txq(sc, IWX_MGMT_TID, 0, IWX_DEFAULT_QUEUE_SIZE, station);
        iwx_nic_unlock(sc);
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    if (qid < 0) {
        if (iwx_legacy_uncertain(-qid)) {
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return -qid;
        }
        struct iwx_rm_sta_cmd remove = {};
        remove.sta_id = station;
        err = iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, 0, sizeof(remove), &remove);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        else
            iwx_legacy_awdl_unbind(sc, phy, mac, true);
        return -qid;
    }
    queue = qid;
    return 0;
}

int ItlIwx::
iwx_legacy_listener_release(struct iwx_softc *sc, LegacyRelease mode)
{
    const bool auxiliaryOnly = mode == LegacyRelease::SharePhy;
    auto &ic = sc->sc_ic;
    const bool aux = sc->sc_awdl_ch6_qid >= 0;
    if (auxiliaryOnly && !aux)
        return 0;
    if (sc->sc_awdl_peer_busy || (sc->sc_awdl_discovery_state &&
        (!auxiliaryOnly || sc->sc_awdl_discovery_context == IWX_AWDL_CH6_MAC_ID)))
        return EBUSY;
    if (auxiliaryOnly && ic.ic_awdl_listen_chan == ic.ic_awdl_listener_rx_chan)
        return EBUSY;
    if (mode != LegacyRelease::Stop && ((aux && sc->txq[sc->sc_awdl_ch6_qid].queued) ||
        (!auxiliaryOnly && sc->txq[sc->sc_aux_roc_qid].queued)))
        return EBUSY;
    if (!auxiliaryOnly && !iwx_legacy_peers_idle(sc))
        return EBUSY;

    const int generation = sc->sc_generation;
    const auto state = sc->sc_listener_state;
    const auto next = sc->ns_nstate;
    sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
    auto remove = [&](int &queue, uint8_t station) {
        if (sc->txq[queue].queued) {
            int flush = iwx_flush_sta_tids(sc, station, 0xffff);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (flush || sc->txq[queue].queued) {
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                return flush ? flush : EIO;
            }
        }
        struct iwx_rm_sta_cmd cmd = {};
        cmd.sta_id = station;
        int err = iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, 0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return err;
        }
        iwx_free_tx_ring(sc, &sc->txq[queue]);
        queue = -1;
        return 0;
    };
    int err = 0;
    if (aux) {
        err = remove(sc->sc_awdl_ch6_qid, IWX_AWDL_CH6_STA_ID);
        if (!err)
            err = iwx_legacy_awdl_unbind(sc, &sc->sc_phyctxt[IWX_P2P_PHY_IDX], IWX_AWDL_CH6_MAC_ID, true);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (!err)
            ic.ic_awdl_listener_tx_chan = ic.ic_awdl_listener_rx_chan = 0;
    }
    if (!err && !auxiliaryOnly) {
        auto *phy = &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
        err = remove(sc->sc_aux_roc_qid, IWX_LISTENER_STA_ID);
        const bool shared = ic.ic_awdl_shared_phy;
        if (!err && shared) {
            err = iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_MODIFY, 0, 0, &sc->sc_awdl_legacy_share);
            if (err && generation == sc->sc_generation)
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        }
        if (!err && ic.ic_awdl_legacy_protection)
            err = iwx_legacy_awdl_unbind(sc, phy, IWX_P2P_MAC_ID, !shared);
        if (!err)
            err = iwx_legacy_awdl_unbind(sc, phy, IWX_LISTENER_MAC_ID, !shared);
        if (generation != sc->sc_generation)
            return ENXIO;
    }
    if (!err && auxiliaryOnly) {
        sc->sc_listener_state = state;
    } else {
        // After a failed REMOVE, recovery owns the remaining firmware resources.
        sc->sc_p2p_queue = sc->sc_aux_roc_qid >= 0;
        if (err)
            sc->sc_listener_stop_pending = true;
        timeout_del(&sc->sc_legacy_timer);
        if (!err) {
            ic.ic_awdl_shared_phy = false;
            if (sc->sc_awdl_legacy_share.leaving && next == sc->ns_nstate)
                iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
            sc->sc_awdl_legacy_share.leaving = false;
        }
        sc->sc_awdl_legacy_sched_gen = 0;
        sc->sc_legacy_filter = {};
        sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
        sc->sc_listener_chan = sc->sc_listener_width = 0;
        sc->sc_ic.ic_awdl_legacy_protection = sc->sc_awdl_cdb_separate_lmac = false;
        sc->sc_awdl_handle_after_us = 0;
        ic.ic_awdl_listener_chan = ic.ic_awdl_listen_chan = ic.ic_awdl_target_5g_chan = 0;
        ic.ic_awdl_listener_rx_chan = ic.ic_awdl_listener_tx_chan = 0;
        ic.ic_awdl_second_chan = 0;
        ic.ic_awdl_listener_dwell_limit_tu = ic.ic_awdl_listener_width = 0;
        ic.ic_awdl_roc_qid = -1;
    }
    if (sc->ns_nstate != next)
        iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
    return err;
}

int ItlIwx::
iwx_legacy_listener_setup(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    struct iwx_phy_ctxt *phy = &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    const int generation = sc->sc_generation;
    int queue = -1;
    if (!in || !ic->ic_bss->ni_chan || !ic->ic_awdl_addr_gen ||
        (ic->ic_state == IEEE80211_S_RUN && !in->in_phyctxt) || sc->sc_p2p_queue)
        return EAGAIN;
    if (sc->sc_capa_num_stations <= IWX_LISTENER_STA_ID || in->in_phyctxt == phy ||
        !isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_DYNAMIC_QUOTA))
        return ENOTSUP;
    const bool protection = iwx_legacy_can_protect(sc);
    const bool aux6 = protection && !sc->sc_sap.stack &&
        in->in_phyctxt != &sc->sc_phyctxt[IWX_P2P_PHY_IDX] &&
        isset(ic->ic_chan_active, 6);
    uint8_t dataTarget;
    const uint8_t chan = iwx_awdl_listener_pick(sc, 0, aux6, &dataTarget);
    if (!chan)
        return ENOTSUP;
    const auto next = iwx_legacy_listener_phy(sc, chan);
    uint8_t stage = 1;
    int err = iwx_phy_ctxt_apply(sc, phy, next, 1, 1, 0);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    stage = 2;
    err = iwx_legacy_listener_mac(sc, IWX_FW_CTXT_ACTION_ADD, chan);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    stage = 3;
    err = iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_ADD, IWX_LISTENER_MAC_ID);
    if (err) {
        if (generation == sc->sc_generation && !iwx_legacy_uncertain(err))
            iwx_legacy_awdl_unbind(sc, phy, IWX_LISTENER_MAC_ID, false);
        goto fail;
    }
    stage = 4;
    err = iwx_legacy_awdl_queue(sc, phy, IWX_LISTENER_MAC_ID, IWX_LISTENER_STA_ID, queue);
    if (err)
        goto fail;
    sc->sc_p2p_queue = 1;
    sc->sc_aux_roc_qid = queue;
    ic->ic_awdl_roc_qid = queue;
    iwx_legacy_publish_channel(sc, chan, phy->mld_width);
    ic->ic_awdl_target_5g_chan = chan == 6 ? dataTarget : 0;
    sc->sc_awdl_handle_after_us = protection ? iwx_uptime_us() + kAwdlSchedSettleUS : 0;
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    ic->ic_awdl_listener_stage = 0;
    ic->ic_awdl_listener_code = 0;
    return 0;
fail:
    if (generation != sc->sc_generation)
        return ENXIO;
    if (stage <= 3 && iwx_legacy_uncertain(err))
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    ic->ic_awdl_listener_stage = (uint8_t)stage;
    ic->ic_awdl_listener_code = err;
    return err;
}

int ItlIwx::
iwx_legacy_protection_setup(struct iwx_softc *sc)
{
    const int generation = sc->sc_generation;
    auto *ic = &sc->sc_ic;
    auto *phy = &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    const auto chan = sc->sc_listener_chan;
    const auto next = sc->ns_nstate;
    sc->sc_awdl_handle_after_us = 0;
    sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
    int err = iwx_legacy_awdl_context(sc, phy, IWX_P2P_MAC_ID, true);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err) {
        sc->sc_ic.ic_awdl_legacy_protection = true;
        const bool listenerSeparateLmac = iwx_awdl_separate_lmac(sc, chan);
        sc->sc_awdl_cdb_separate_lmac = listenerSeparateLmac;
        if (sc->sc_pcitag)
            sc->sc_pcitag->setProperty("AWDLCdbSeparateLmac", listenerSeparateLmac);
        ic->ic_awdl_listener_dwell_limit_tu = iwx_awdl_legacy_protection_context(sc, chan) ? ItlAWDL::legacyDiscoveryMaxTU : 0;
        struct iwx_phy_ctxt *six = &sc->sc_phyctxt[IWX_P2P_PHY_IDX];
        const auto *in = reinterpret_cast<const iwx_node *>(ic->ic_bss);
        if (chan != 6 && !sc->sc_sap.stack && in && in->in_phyctxt != six &&
            isset(ic->ic_chan_active, 6) && !sc->sc_listener_stop_pending && next == sc->ns_nstate) {
            err = iwx_p2p_set_channel(sc, 6);
            if (!err && generation == sc->sc_generation)
                err = iwx_legacy_awdl_context(sc, six, IWX_AWDL_CH6_MAC_ID, false);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (!err) {
                err = iwx_legacy_awdl_queue(sc, six, IWX_AWDL_CH6_MAC_ID, IWX_AWDL_CH6_STA_ID,
                    sc->sc_awdl_ch6_qid);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (!err)
                    ic->ic_awdl_listener_rx_chan = ic->ic_awdl_listener_tx_chan = 6;
            }
        }
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        XYLogE("AWDL protection context setup (%d)\n", err);
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    if (sc->sc_listener_stop_pending)
        iwx_awdl_stop(ic);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (next != sc->ns_nstate)
        iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
    // Commands slept across the original window. Re-evaluate the next live plan.
    return err ? err : EAGAIN;
}

