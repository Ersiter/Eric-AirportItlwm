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
/*    $OpenBSD: if_iwx.c,v 1.45 2020/10/11 07:05:28 mpi Exp $    */

/*
 * Copyright (c) 2014, 2016 genua gmbh <info@genua.de>
 *   Author: Stefan Sperling <stsp@openbsd.org>
 * Copyright (c) 2014 Fixup Software Ltd.
 * Copyright (c) 2017, 2019, 2020 Stefan Sperling <stsp@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

/*-
 * Based on BSD-licensed source modules in the Linux iwlwifi driver,
 * which were used as the reference documentation for this implementation.
 *
 ******************************************************************************
 *
 * This file is provided under a dual BSD/GPLv2 license.  When using or
 * redistributing this file, you may do so under either license.
 *
 * GPL LICENSE SUMMARY
 *
 * Copyright(c) 2017 Intel Deutschland GmbH
 * Copyright(c) 2018 - 2019 Intel Corporation
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of version 2 of the GNU General Public License as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * BSD LICENSE
 *
 * Copyright(c) 2017 Intel Deutschland GmbH
 * Copyright(c) 2018 - 2019 Intel Corporation
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *  * Neither the name Intel Corporation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 *****************************************************************************
 */

/*-
 * Copyright (c) 2007-2010 Damien Bergamini <damien.bergamini@free.fr>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#ifdef AIRPORT_WCL
#include "../../AirportItlwm/WCL/WCL.hpp"
#endif
#include "ItlIwx.hpp"
#include <HAL/ItlAWDLBootArg.hpp>
#include <HAL/ItlAWDLBulkRx.hpp>
#include <HAL/AWDLChannels.hpp>
#include <HAL/ItlAWDLRegdom.hpp>
#include <HAL/ItlAWDLRx.hpp>
#include "if_iwxapi86.h"

#include <sys/_task.h>
#include <net80211/ieee80211_priv.h>

#include "ItlIwxAWDLInternal.hpp"

static const uint8_t iwx_awdl_zero_addr[IEEE80211_ADDR_LEN] = {};
static constexpr uint8_t kAwdlBssid[IEEE80211_ADDR_LEN] = { 0x00, 0x25, 0x00, 0xff, 0x94, 0x73 };

static void iwx_awdl_listen_kick(struct iwx_softc *);
static bool iwx_awdl_dedicated_transfer(const ieee80211com &, uint64_t);
static bool iwx_awdl_go_want_low_latency(struct iwx_softc *, uint64_t);
static bool iwx_awdl_recent_data(const struct iwx_softc *, uint64_t);
static int iwx_awdl_mld_sync_promisc(struct iwx_softc *);

static iwx_legacy_peer *iwx_legacy_reserve(struct iwx_softc *sc, const uint8_t *address)
{
    if (auto *p = iwx_legacy_peer_find(sc, address))
        return p;
    // Infrastructure, AUX, monitor, P2P and channel-6/listener resources stay reserved.
    for (unsigned id = 0; id < nitems(sc->sc_legacy_peers) && id < sc->sc_capa_num_stations && id <= IWX_TX_RES_GET_RA(UINT8_MAX); ++id) {
        if (id == IWX_STATION_ID || id == IWX_AUX_STA_ID || id == IWX_MONITOR_STA_ID ||
            id == IWX_P2P_STA_ID || id == IWX_AWDL_CH6_STA_ID || id == IWX_LISTENER_STA_ID)
            continue;
        if (sc->sc_sap.stack && (id == IWX_SAP_BCAST_STA_ID || id == IWX_SAP_MCAST_STA_ID ||
            (id >= IWX_SAP_CLIENT_STA_BASE && id < IWX_SAP_CLIENT_STA_BASE + IWX_SAP_CLIENT_MAX)))
            continue;
        auto &p = sc->sc_legacy_peers[id];
        if (p.used)
            continue;
        p = {};
        p.used = true;
        p.station = id;
        p.qid = -1;
        p.generation = sc->sc_generation;
        p.epoch = ++sc->sc_legacy_peer_epoch;
        p.legacy_ba_quarantine = -1;
        p.ampdu_param = -1;
        IEEE80211_ADDR_COPY(p.legacy_ba_peer, address);
        return &p;
    }
    return nullptr;
}

static bool iwx_awdl_promisc_enabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        int v;
        enabled = itlAWDLBootFlag("-itlawdlpromisc") ? 1 : 0;
    }
    return enabled == 1;
}

static bool iwx_awdl_listener_enabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        int v;
        enabled = itlAWDLBootFlag("-itlawdllistener") ? 1 : 0;
    }
    return enabled == 1;
}

/*
 * -itlawdllegacyba and -itlawdlcoexbatx enable legacy listener Block Ack.
 * Transmit aggregation also requires the AX TVQM queue and compressed BA notification.
 */
bool iwx_awdl_legacy_ba_enabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        enabled = itlAWDLLegacyBaFlag() ? 1 : 0;
    }
    return enabled == 1;
}

bool iwx_awdl_tx_amsdu_enabled()
{
    return itlAWDLBootFlag("-itlawdlamsdutx");
}

static bool iwx_awdl_multipeer_enabled()
{
    return itlAWDLBootFlag("-itlawdlmultipeer");
}

static bool iwx_p2p_listen_enabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        int v;
        enabled = itlAWDLBootFlag("-itlawdlp2p") ? 1 : 0;
    }
    return enabled == 1;
}

bool iwx_awdl_standalone_roc(const struct iwx_softc *sc)
{
    const auto state = sc->sc_ic.ic_state;
    const auto next = sc->ns_nstate;
#ifdef AIRPORT_WCL
    // IFF_RUNNING precedes the initial SCAN. Listener setup can otherwise
    // consume the queued INIT -> SCAN transition while iwx_init waits for it.
    if (state == IEEE80211_S_INIT && sc->sc_ic.ic_event_handler && !sc->sc_driver_ready)
        return false;
#endif
    return (sc->sc_ic.ic_if.if_flags & IFF_RUNNING) &&
        (state == IEEE80211_S_INIT || state == IEEE80211_S_SCAN) &&
        (next == IEEE80211_S_INIT || next == IEEE80211_S_SCAN);
}

static bool iwx_awdl_sta_authorized(const struct ieee80211com &ic)
{
    return ic.ic_state == IEEE80211_S_RUN && ic.ic_bss &&
        (!(ic.ic_flags & IEEE80211_F_RSNON) || ic.ic_bss->ni_port_valid);
}

static bool iwx_awdl_standing_ready(const struct iwx_softc *sc)
{
    const auto &ic = sc->sc_ic;
    if (sc->sc_scan_active ||
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SCAN_ABORTING |
                         IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        return false;
    if (iwx_awdl_standalone_roc(sc))
        return (!sc->sc_nvm.lar_enabled || sc->sc_mcc_profile_synced) &&
            !(sc->sc_flags & (IWX_FLAG_MAC_ACTIVE | IWX_FLAG_STA_ACTIVE)) && !sc->sc_mld_phy_active;
    return iwx_awdl_sta_authorized(ic) && sc->ns_nstate == IEEE80211_S_RUN &&
        (sc->sc_flags & IWX_FLAG_STA_ACTIVE);
}

/* UID reserved for the AWDL listen scan; see iwx_awdl_listen. */
int ItlIwx::
iwx_scan(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    int err;
    if (sc->sc_ftm.commandPending()) return EBUSY;
    ItlFtm::RadioScope radio(sc->sc_ftm);
    const int ftmGeneration = sc->sc_generation;
    if (sc->sc_ftm.active) cancelFtm(sc->sc_ftm.request.cookie);
    if (ftmGeneration != sc->sc_generation) return ENXIO;


    sc->sc_scan_lar_deferred = 0;
    if (sc->sc_flags & IWX_FLAG_SCAN_ABORTING)
        return EBUSY;
    /*
     * Upstream refuses to scan until the firmware has returned an MCC
     * regdomain, because scanning before LAR settles can crash it. The flag is
     * cleared at every hardware init, so this covers the window after a reset
     * as well as the first boot.
     */
    if (sc->sc_nvm.lar_enabled && !sc->sc_mcc_profile_synced) {
#ifdef AIRPORT_WCL
        iwx_record_diagnostic(sc, "scan-blocked-lar", __FUNCTION__, 0, EBUSY, 0);
#endif
        sc->sc_scan_lar_deferred = 1;
        return EBUSY;
    }
    const int generation = sc->sc_generation;
    err = iwx_awdl_listen_abort(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        return err;
    if (sc->sc_flags & IWX_FLAG_BGSCAN) {
        err = iwx_scan_abort(sc);
        if (err) {
            XYLogE("%s: could not abort background scan\n",
                  DEVNAME(sc));
            return err;
        }
    }

    // Scanning shares the GO's radio budget; AUTH owns the later resource handover.
    err = iwx_umac_scan(sc, 0);
    /*
     * A request with no channel left to scan is an empty scan, not a fault:
     * mac80211 completes a scan the driver cannot start as aborted and goes on,
     * and so does a batch that finds nothing after the first. Restarting the
     * firmware for it, as every other error here does, took the interface away
     * from the join that was waiting behind the scan.
     */
    const bool nothingToScan = err == ENOENT;
    if (err && !nothingToScan) {
        XYLog("%s: could not initiate scan\n", DEVNAME(sc));
        return err;
    }

    /*
     * The current mode might have been fixed during association.
     * Ensure all channels get scanned.
     */
    if (IFM_MODE(ic->ic_media.ifm_cur->ifm_media) == IFM_AUTO)
        ieee80211_setmode(ic, IEEE80211_MODE_AUTO);

    sc->sc_flags |= IWX_FLAG_SCANNING;
    if (ifp->if_flags & IFF_DEBUG)
        XYLogE("%s: %s -> %s\n", ifp->if_xname,
              ieee80211_state_name[ic->ic_state],
              ieee80211_state_name[IEEE80211_S_SCAN]);
    if ((sc->sc_flags & IWX_FLAG_BGSCAN) == 0) {
        ieee80211_set_link_state(ic, LINK_STATE_DOWN);
        ieee80211_node_cleanup(ic, ic->ic_bss);
    }
    ic->ic_state = IEEE80211_S_SCAN;
    getMainCommandGate()->commandWakeup(&ic->ic_state); /* wake iwx_init() */
    if (nothingToScan)
        iwx_endscan(sc, IWX_SCAN_OFFLOAD_COMPLETED, false);

    return 0;
}

int ItlIwx::
iwx_bgscan(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    int err;
    if (sc->sc_ftm.commandPending()) return EBUSY;
    ItlFtm::RadioScope radio(sc->sc_ftm);
    const int ftmGeneration = sc->sc_generation;
    if (sc->sc_ftm.active) that->cancelFtm(sc->sc_ftm.request.cookie);
    if (ftmGeneration != sc->sc_generation) return ENXIO;


    const uint64_t bgNow = iwx_uptime_us();
    const bool awdlBusy = !ic->ic_wcl_join_requested &&
        (iwx_awdl_transfer_active(sc, bgNow) || ic->ic_awdl_tx_pending);
    if ((sc->sc_flags & IWX_FLAG_SCAN_ABORTING) || iwx_awdl_listener_setting_up(sc) ||
        iwx_awdl_ch6_roc_preparing(sc) || awdlBusy) {
        ic->ic_flags &= ~IEEE80211_F_DISABLE_BG_AUTO_CONNECT;
        return EBUSY;
    }
    if (sc->sc_flags & IWX_FLAG_SCANNING)
        return 0;

    const int generation = sc->sc_generation;
    err = that->iwx_awdl_listen_abort(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        return err;
    /*
     * Keep an active GO while scanning. Linux marks the scan fast-balance and
     * RESPECT_P2P_GO in the firmware request, which schedules off-channel
     * visits without tearing down the GO's beacon and TIM engine.
     */
    err = that->iwx_umac_scan(sc, 1);
    if (err) {
        XYLog("%s: could not initiate scan\n", DEVNAME(sc));
        return err;
    }

    sc->sc_flags |= IWX_FLAG_BGSCAN;
    return 0;
}

/*
 * AWDL listen. Uses the firmware scan engine as a short, passive visit to one
 * channel (the AWDL social channel) while staying associated: the same
 * off-channel mechanism a background scan uses, but with uid 1 so its
 * completion is told apart from net80211 scans in iwx_notif_intr,
 * and without IWX_FLAG_SCANNING/BGSCAN so net80211 never sees it.
 * Frames received off-channel reach ieee80211_inputm as usual.
 */
// Recent AWDL submissions with their channel and firmware queue.
static void
iwx_awdl_record_tx(struct ieee80211com *ic, uint8_t chan, int qid, const uint8_t *frame, size_t len,
    uint32_t token, uint8_t sta, uint8_t tid, uint8_t phy, uint32_t rate)
{
    uint32_t n = __sync_add_and_fetch(&ic->ic_awdl_tx_record_count, 1);
    struct ieee80211_awdl_tx_record *record = &ic->ic_awdl_tx_records[(n - 1) % IEEE80211_AWDL_TX_RECORDS];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    clock_get_uptime(&record->rx_uptime);
    record->len = (uint16_t)(len > 0xffff ? 0xffff : len);
    record->chan = chan;
    record->qid = (uint8_t)(qid < 0 || qid > 0xff ? 0xff : qid);
    record->saved = (uint8_t)(len < IEEE80211_AWDL_TX_RECORD_BYTES ? len : IEEE80211_AWDL_TX_RECORD_BYTES);
    record->sta_id = sta;
    record->tid = tid;
    record->phy_id = phy;
    record->token = token;
    record->rate = rate;
    memcpy(record->frame, frame, record->saved);
    __atomic_store_n(&record->sequence, n, __ATOMIC_RELEASE);
}

void
iwx_awdl_record_completion(struct iwx_softc *sc, int qid, int statusSlot, int freed, int statusFrame,
    const struct iwx_tx_resp *response, uint16_t responseStatus)
{
    auto *ic = &sc->sc_ic;
    if (qid < 0 || qid >= (int)nitems(sc->txq))
        return;
    const bool attributed = statusSlot >= 0;
    const auto *slot = &sc->txq[qid].data[statusFrame];
    const auto *txd = slot->m ? slot : nullptr;
    uint32_t n = __sync_add_and_fetch(&ic->ic_awdl_tx_completion_count, 1);
    auto *record = &ic->ic_awdl_tx_completions[(n - 1) % IEEE80211_AWDL_TX_COMPLETIONS];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    record->queued_us = txd ? txd->awdl_queued_us : 0;
    record->done_us = iwx_uptime_us();
    record->cmd_rate = txd ? txd->awdl_cmd_rate : 0;
    record->initial_rate = le32toh(response->initial_rate);
    record->tlc_info = response->tlc_info;
    record->token = txd ? txd->awdl_token : 0;
    record->generation = txd ? txd->awdl_generation : -1;
    record->completion_generation = sc->sc_generation;
    record->qid = (uint16_t)qid;
    record->status_slot = (uint16_t)(statusSlot < 0 ? 0xffff : statusSlot);
    record->freed = (uint16_t)MIN(freed, 0xffff);
    record->frame_count = response->frame_count;
    record->seq = txd ? txd->awdl_seq : 0;
    record->byte_count = le16toh(response->byte_cnt);
    record->status = responseStatus;
    record->failure_frame = response->failure_frame;
    record->failure_rts = response->failure_rts;
    record->expected_tid = txd ? txd->awdl_tid : 0xff;
    record->reported_tid = response->ra_tid & 0x0f;
    record->expected_sta = txd ? txd->awdl_sta_id : 0xff;
    record->reported_sta = response->ra_tid >> 4;
    record->phy_id = txd ? txd->awdl_phy_id : 0;
    record->channel = txd ? txd->awdl_channel : 0;
    record->acked = attributed && (sc->sc_use_mld_api ?
        (responseStatus & IWX_TX_STATUS_MSK) == IWX_TX_STATUS_SUCCESS :
        iwx_tx_status_is_acked(responseStatus));
    record->attributed = attributed;
    record->frame_type = txd ? txd->awdl_fc0 : 0;
    record->frame_control1 = txd ? txd->awdl_fc1 : 0;
    if (txd && (sc->txq[qid].cmd || sc->txq[qid].cmd_pages)) {
        const size_t txSize = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
            sizeof(struct iwx_tx_cmd_gen3) : sizeof(struct iwx_tx_cmd_gen2);
        const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(
            iwx_tx_cmd_slot(&sc->txq[qid], statusFrame)->data + txSize);
        IEEE80211_ADDR_COPY(record->addr1, wh->i_addr1);
        IEEE80211_ADDR_COPY(record->addr2, wh->i_addr2);
        if (sc->sc_use_mld_api && IEEE80211_IS_MULTICAST(wh->i_addr1))
            record->acked = false;
    } else {
        memset(record->addr1, 0, sizeof(record->addr1));
        memset(record->addr2, 0, sizeof(record->addr2));
    }
    if (attributed && !iwx_tx_status_is_acked(responseStatus)) {
        __atomic_store_n(&ic->ic_awdl_tx_completion_fail_last, responseStatus, __ATOMIC_RELAXED);
        __sync_add_and_fetch(&ic->ic_awdl_tx_completion_fail_count, 1);
    }
    if ((record->expected_sta != 0xff &&
         (record->expected_sta & 0xf) != record->reported_sta) ||
        (record->expected_tid != 0xff &&
         !iwx_awdl_tid_matches(sc->sc_use_mld_api, record->expected_tid, record->reported_tid)))
        __sync_add_and_fetch(&ic->ic_awdl_tx_completion_mismatch_count, 1);
    __atomic_store_n(&record->sequence, n, __ATOMIC_RELEASE);
}

/* event: 1 the stack asked, 2 success, 3 failure, 4 refusal because the listener sits on another channel. */
static void
iwx_awdl_record_listen(struct ieee80211com *ic, uint8_t chan, uint8_t event, int err, uint32_t stage)
{
    uint32_t n = __sync_add_and_fetch(&ic->ic_awdl_listen_record_count, 1);
    if (n > IEEE80211_AWDL_LISTEN_RECORDS)
        return;
    struct ieee80211_awdl_listen_record *record = &ic->ic_awdl_listen_records[n - 1];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    clock_get_uptime(&record->rx_uptime);
    record->chan = chan;
    struct ieee80211_node *ni = ic->ic_bss;
    record->home_chan = ni && ni->ni_chan && ni->ni_chan != IEEE80211_CHAN_ANYC ?
        (uint8_t)ieee80211_chan2ieee(ic, ni->ni_chan) : 0;
    record->width = ni ? (uint8_t)ni->ni_chw : 0;
    record->event = event;
    record->err = err;
    record->stage = stage;
    __atomic_store_n(&record->sequence, n, __ATOMIC_RELEASE);
}

/* Rolling ring of the last unicast frames and the reason each one did or did not go (see ieee80211_var.h). */
static void
iwx_awdl_record_uc(struct ieee80211com *ic, uint8_t chan, int qid, const uint8_t *frame, size_t len, uint8_t result)
{
    uint32_t n = __sync_add_and_fetch(&ic->ic_awdl_uc_record_count, 1);
    struct ieee80211_awdl_uc_record *record = &ic->ic_awdl_uc_records[(n - 1) % IEEE80211_AWDL_UC_RECORDS];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    clock_get_uptime(&record->rx_uptime);
    record->len = (uint16_t)(len > 0xffff ? 0xffff : len);
    record->chan = chan;
    record->qid = (uint8_t)(qid < 0 || qid > 0xff ? 0xff : qid);
    record->result = result;
    record->saved = (uint8_t)(len < IEEE80211_AWDL_UC_RECORD_BYTES ? len : IEEE80211_AWDL_UC_RECORD_BYTES);
    memcpy(record->frame, frame, record->saved);
    __atomic_store_n(&record->sequence, n, __ATOMIC_RELEASE);
}

static void
iwx_awdl_record_peer(struct ieee80211com *ic, uint8_t event, const uint8_t *addr, int err)
{
    static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
    /*
     * A peer task with no target still runs through its bookkeeping path.
     * Recording that empty target as a peer made the diagnostic counters
     * claim discovery activity and obscured the real radio gap.
     */
    if (!addr || IEEE80211_ADDR_EQ(addr, zero))
        return;
    uint32_t n = __sync_add_and_fetch(&ic->ic_awdl_peer_record_count, 1);
    struct ieee80211_awdl_peer_record *record =
        &ic->ic_awdl_peer_records[(n - 1) % IEEE80211_AWDL_PEER_RECORDS];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    clock_get_uptime(&record->rx_uptime);
    record->event = event;
    if (addr)
        IEEE80211_ADDR_COPY(record->addr, addr);
    else
        memset(record->addr, 0, sizeof(record->addr));
    record->err = err;
    __atomic_store_n(&record->sequence, n, __ATOMIC_RELEASE);
}

static iwx_phy_ctxt iwx_legacy_listener_phy(struct iwx_softc *, uint8_t);
static uint8_t iwx_awdl_listener_pick(struct iwx_softc *sc, uint8_t only = 0, bool aux6 = false,
    uint8_t *dataTarget = nullptr);
static constexpr uint16_t kAwdlGoBeaconInterval = 100;
static constexpr unsigned kSmartFifoOffload = 68; // IWL_UCODE_TLV_API_SMART_FIFO_OFFLOAD

static bool iwx_awdl_channel_allows_ibss(const struct iwx_softc *sc, uint8_t chan);

uint8_t iwx_awdl_go_home_channel(struct iwx_softc *sc)
{
    auto &ic = sc->sc_ic;
    const auto *ni = ic.ic_bss;
    if (ic.ic_state != IEEE80211_S_RUN || sc->sc_mld_primary_link != 0 || !ni || !ni->ni_chan ||
        ni->ni_chan == IEEE80211_CHAN_ANYC)
        return 0;
    const uint8_t primary = ieee80211_chan2ieee(&ic, ni->ni_chan);
    if (IEEE80211_IS_CHAN_2GHZ(ni->ni_chan))
        return primary == 6 ? primary : 0;
    if (IEEE80211_IS_CHAN_5GHZ(ni->ni_chan)) {
        // Apple AWDL social 5 GHz channels are strictly 149 and 44; non-social
        // Wi-Fi channels (e.g. ch36) never trigger peer AirDrop migration.
        if (primary != 149 && primary != 44)
            return 0;
        if (sc->sc_use_mld_api && !iwx_awdl_channel_allows_ibss(sc, primary))
            return 0;
        return primary;
    }
    return 0;
}

/* A GO can use the home primary or a contiguous block inside the station PHY. */
static void iwx_awdl_go_width(struct iwx_softc *sc, uint8_t &width, uint16_t &center)
{
    const auto *in = reinterpret_cast<const struct iwx_node *>(sc->sc_ic.ic_bss);
    const auto *home = in->in_phyctxt;
    const struct ieee80211_channel *primary = in->in_ni.ni_chan;
    width = IEEE80211_CHAN_WIDTH_20;
    center = primary->ic_freq;
    if (!IEEE80211_IS_CHAN_5GHZ(primary) || !home || home->channel != primary || !home->mld_config_valid)
        return;
    int homeWidth;
    switch (home->mld_width) {
    case IEEE80211_CHAN_WIDTH_160: homeWidth = 160; break;
    case IEEE80211_CHAN_WIDTH_80: homeWidth = 80; break;
    case IEEE80211_CHAN_WIDTH_40: homeWidth = 40; break;
    default: return;
    }
    const int homeCenter = home->mld_center_freq ? home->mld_center_freq : primary->ic_center_freq1;
    const int first = homeCenter - homeWidth / 2 + 10;
    const int offset = primary->ic_freq - first;
    if (offset < 0 || offset >= homeWidth || offset % 20)
        return;
    static constexpr struct { int mhz; uint8_t width; uint8_t prohibited; } candidates[] = {
        {160, IEEE80211_CHAN_WIDTH_160, IEEE80211_CHAN_NO_160MHZ},
        {80, IEEE80211_CHAN_WIDTH_80, IEEE80211_CHAN_NO_80MHZ},
        {40, IEEE80211_CHAN_WIDTH_40, IEEE80211_CHAN_NO_40MHZ},
    };
    auto &ic = sc->sc_ic;
    for (const auto &candidate : candidates) {
        if (candidate.mhz > homeWidth ||
            (candidate.mhz == 160 && !(ic.ic_vhtcaps & IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_MASK)))
            continue;
        const int start = first + (offset / candidate.mhz) * candidate.mhz;
        const unsigned mask = ((1U << (candidate.mhz / 20)) - 1) << ((start - first) / 20);
        if (in->in_ni.ni_eht_puncture & mask)
            continue;
        bool usable = true;
        for (int freq = start; freq < start + candidate.mhz; freq += 20) {
            const unsigned number = ieee80211_mhz2ieee(freq, IEEE80211_CHAN_5GHZ);
            const unsigned index = ieee80211_ieee2chanidx(&ic, number, IEEE80211_CHAN_5GHZ);
            if (!index || !isset(ic.ic_chan_active, index) ||
                (ic.ic_channels[index].ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC)) ||
                ((ic.ic_channels[index].ic_flags & IEEE80211_CHAN_PASSIVE) && !isset(ic.ic_beacon_hint, index)) ||
                (ic.ic_channels[index].ic_reg_flags & candidate.prohibited)) {
                usable = false;
                break;
            }
        }
        if (usable) {
            width = candidate.width;
            center = start + candidate.mhz / 2 - 10;
            return;
        }
    }
}

// ForbiddenItlwm 235714b: settle the listener before adding the scheduler handles.
static constexpr uint64_t kAwdlSchedSettleUS = 3000000ULL;

static bool
iwx_legacy_handle_ready(const struct iwx_softc *sc, uint64_t now)
{
    return sc->sc_awdl_handle_after_us && now >= sc->sc_awdl_handle_after_us &&
        now >= sc->sc_awdl_sched_resume_us && sc->sc_ic.ic_awdl_local_cycle_tu &&
        !sc->sc_awdl_peer_busy && !sc->sc_listener_stop_pending && !sc->sc_p2p_mac &&
        !iwx_awdl_listener_refitting(sc);
}

static bool iwx_awdl_separate_lmac(struct iwx_softc *, uint8_t);

static constexpr uint16_t kIWXAWDLDiscoveryMaxTU = 128;
static constexpr uint16_t kIWXAWDLDiscoveryLightMaxTU = 64;

static uint8_t iwx_5g_unii_band(uint8_t chan)
{
    if (chan >= 36 && chan <= 48)
        return 1;
    if (chan >= 52 && chan <= 64)
        return 2;
    if (chan >= 100 && chan <= 144)
        return 3;
    if (chan >= 149 && chan <= 177)
        return 4;
    return 0;
}

static bool iwx_awdl_go_channel_usable(const struct iwx_softc *sc, uint8_t chan)
{
    const ieee80211com &ic = sc->sc_ic;
    if (!ItlAWDL::socialBit(chan) || !ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, chan))
        return false;
    if (sc->sc_use_mld_api && sc->sc_listener_failed_chan == chan)
        return false;
    if (sc->sc_use_mld_api && itlAWDLStandingFlag() && !iwx_awdl_channel_allows_ibss(sc, chan))
        return false;
    const auto &c = ic.ic_channels[chan];
    return c.ic_freq && c.ic_flags && isset(ic.ic_chan_active, chan) &&
        !(c.ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC)) &&
        (!(c.ic_flags & IEEE80211_CHAN_PASSIVE) || isset(ic.ic_beacon_hint, chan));
}

static uint8_t iwx_awdl_discovery_target(const struct iwx_softc *sc)
{
    if (!ItlAWDL::commonSocialMap(ItlAWDL::kSocial44, sc->sc_ic.ic_awdl_peer_social_map))
        return 0;
    return !iwx_awdl_go_channel_usable(sc, 149) && iwx_awdl_go_channel_usable(sc, 44) ? 44 : 0;
}

static void iwx_awdl_go_standalone_width(struct iwx_softc *sc, uint8_t chan,
    uint8_t &width, uint16_t &center)
{
    auto &ic = sc->sc_ic;
    width = IEEE80211_CHAN_WIDTH_20;
    center = chan && chan <= IEEE80211_CHAN_MAX ? ic.ic_channels[chan].ic_freq : 0;
    if (chan != 149 && chan != 44)
        return;
    if (!(ic.ic_channels[chan].ic_flags & IEEE80211_CHAN_VHT80))
        return;
    static constexpr uint8_t kBlock149[] = {149, 153, 157, 161};
    static constexpr uint8_t kBlock44[] = {36, 40, 44, 48};
    const auto &block = chan == 149 ? kBlock149 : kBlock44;
    for (const uint8_t c : block) {
        const auto &entry = ic.ic_channels[c];
        if (!entry.ic_freq || !entry.ic_flags || (entry.ic_reg_flags & IEEE80211_CHAN_NO_80MHZ))
            return;
        if (!sc->sc_use_mld_api && (!isset(ic.ic_chan_active, c) ||
            (entry.ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC)) ||
            ((entry.ic_flags & IEEE80211_CHAN_PASSIVE) && !isset(ic.ic_beacon_hint, c))))
            return;
    }
    /*
     * ForbiddenItlwm Overlap 1 & 2 rule (AWDLListenerWidth.hpp, #26 / #113 / PR #21):
     * When STA is active on a different primary channel inside the same 80 MHz block
     * (e.g. STA ch 36 vs AWDL ch 44) or at 160 MHz covering the same 160 MHz group,
     * an 80 MHz standing listener starves RX in firmware dual-PHY coexistence.
     * Keep it steadily at 20 MHz (no dynamic 20<->80 flapping) unless STA link is
     * suspended (-itlawdlcoex), disconnected, on the same primary, or outside the block.
     */
    if (!sc->sc_ic.ic_awdl_sta_link_suspended &&
        ic.ic_state == IEEE80211_S_RUN && ic.ic_bss &&
        ic.ic_bss->ni_chan && ic.ic_bss->ni_chan != IEEE80211_CHAN_ANYC &&
        IEEE80211_IS_CHAN_5GHZ(ic.ic_bss->ni_chan)) {
        const uint8_t staChan = ieee80211_chan2number(&ic, ic.ic_bss->ni_chan);
        const bool sta160 = ic.ic_bss->ni_chw == IEEE80211_CHAN_WIDTH_160;
        const bool same160Group = sta160 &&
            ((chan == 44 && staChan >= 36 && staChan <= 64) ||
             (chan == 149 && staChan >= 149 && staChan <= 177));
        if (same160Group)
            return;
        if (staChan != chan && memchr(block, staChan, sizeof(block)))
            return;
    }
    width = IEEE80211_CHAN_WIDTH_80;
    center = (ic.ic_channels[block[0]].ic_freq + ic.ic_channels[block[nitems(block) - 1]].ic_freq) / 2;
}

static bool iwx_awdl_channel_allows_ibss(const struct iwx_softc *sc, uint8_t chan)
{
    return chan > 0 && chan <= IEEE80211_CHAN_MAX &&
        (sc->sc_chan_nvm_flags[chan] & IWX_NVM_CHANNEL_IBSS) != 0;
}

static bool iwx_awdl_want_ibss(const struct iwx_softc *sc)
{
    return sc->sc_use_mld_api &&
        !((sc->sc_ic.ic_state == IEEE80211_S_RUN || sc->sc_mld_active_links) &&
          sc->sc_listener_ibss_linked_failed);
}

// A channel without the NVM IBSS bit may still carry peer sync frames.
// Recheck the active regulatory profile when the receive window opens.
static bool
iwx_awdl_ctrl_chan(const struct iwx_softc *sc, uint8_t chan)
{
    if (chan <= 14 || chan > IEEE80211_CHAN_MAX || chan == sc->sc_listener_chan)
        return false;
    const auto *c = &sc->sc_ic.ic_channels[chan];
    return IEEE80211_IS_CHAN_5GHZ(c) && isset(sc->sc_ic.ic_chan_active, chan) &&
        !(c->ic_flags & IEEE80211_CHAN_DFS) && ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, chan) &&
        !iwx_awdl_channel_allows_ibss(sc, chan);
}

static bool iwx_awdl_go_matches_channel(struct iwx_softc *sc, uint8_t chan)
{
    const bool wantIbss = iwx_awdl_want_ibss(sc) && iwx_awdl_channel_allows_ibss(sc, chan);
    if (!chan || chan != sc->sc_listener_chan || !iwx_awdl_go_channel_usable(sc, chan) ||
        sc->sc_listener_ibss != wantIbss)
        return false;
    const bool hasDiscovery = sc->sc_awdl_discovery_stage == 2;
    const bool privateDiscovery = sc->sc_listener_phy_owned &&
        sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id;
    uint8_t width;
    uint16_t center;
    if (chan != iwx_awdl_go_home_channel(sc)) {
        if (!sc->sc_listener_phy_owned || (hasDiscovery && !privateDiscovery))
            return false;
        iwx_awdl_go_standalone_width(sc, chan, width, center);
        return width == sc->sc_listener_phy.mld_width &&
            center == sc->sc_listener_phy.mld_center_freq;
    }
    const auto *in = sc->sc_ic.ic_state == IEEE80211_S_RUN && sc->sc_ic.ic_bss ?
        reinterpret_cast<const struct iwx_node *>(sc->sc_ic.ic_bss) : nullptr;
    const bool hasHomePhy = in && in->in_phyctxt && in->in_phyctxt->channel &&
        ieee80211_chan2ieee(&sc->sc_ic, in->in_phyctxt->channel) == chan;
    if (hasHomePhy) {
        if (sc->sc_listener_phy_owned || sc->sc_listener_phy.id != in->in_phyctxt->id)
            return false;
    } else if (!sc->sc_listener_phy_owned) {
        return false;
    }
    iwx_awdl_go_width(sc, width, center);
    return (!hasDiscovery || !privateDiscovery) && width == sc->sc_listener_phy.mld_width &&
        center == sc->sc_listener_phy.mld_center_freq;
}

uint8_t ItlIwx::
iwx_awdl_standing_channel(struct iwx_softc *sc, uint8_t preferred)
{
    auto &ic = sc->sc_ic;
    const uint8_t home = iwx_awdl_go_home_channel(sc);
    uint8_t local = 0;
    for (uint8_t channel : ItlAWDL::kSocialChannels)
        if (iwx_awdl_go_channel_usable(sc, channel))
            local |= ItlAWDL::socialBit(channel);

    const uint8_t common = ItlAWDL::commonSocialMap(local, ic.ic_awdl_peer_social_map);
    const auto &slots = ic.ic_awdl_peer_channel_slots;
    // An AUX ROC has no data station. Promote a confirmed peer channel through
    // the normal GO rebuild, retaining the settle and queue-drain checks.
    if (ic.ic_awdl_second_roc && ic.ic_awdl_live_5g && ic.ic_awdl_live_5g == ic.ic_awdl_second_chan &&
        (common & ic.ic_awdl_peer_5g_visits & ItlAWDL::socialBit(ic.ic_awdl_live_5g)))
        return ic.ic_awdl_live_5g;
    const uint8_t data = ItlAWDL::peer5GHz(common, slots, sc->sc_listener_chan,
        home ? home : preferred, ic.ic_awdl_peer_5g_visits, ic.ic_awdl_pick_5g, ic.ic_awdl_live_5g);
    if (!data)
        return (common & ItlAWDL::kSocial6) ? 6 : 0;

    // AUX on 6 carries management only. With no shared data slot, use a
    // real IBSS for Bonjour and the first directed exchange, still offering 44.
    // A peer naming 44 again clears discovery_data, even for an infra entry.
    if (sc->sc_use_mld_api && data == 44 && !(local & ItlAWDL::kSocial149) &&
        (common & ItlAWDL::kSocial6) && ic.ic_awdl_discovery_data &&
        (sc->sc_listener_chan != 44 || (!sc->sc_awdl_ba_pending &&
         !sc->sc_awdl_ba_reply_pending && !iwx_awdl_recent_data(sc, iwx_uptime_us()))))
        return 6;

    // Without a new exchange, keep offering 44 across idle plan changes.
    if (data == 44 && !(local & ItlAWDL::kSocial149) && (common & ItlAWDL::kSocial6) &&
        !ic.ic_awdl_peer_cycle_tu && !slots[1] &&
        (sc->sc_listener_chan != data || !iwx_awdl_recent_data(sc, iwx_uptime_us())))
        return 6;
    return data;
}

// Keep formatting and IORegistry allocation out of the aggregate and BA paths.
static void
iwx_awdl_publish_tx_stats(struct iwx_softc *sc, uint64_t now)
{
    auto &s = sc->sc_awdl_ba_sample;
    if (!sc->sc_pcitag || !s.handed || now / 1000000 == s.published_us / 1000000)
        return;
    char state[320];
    snprintf(state, sizeof(state), "handed=%llu qid=%d depth=%u busy=0x%x err=0x%x",
        s.handed, s.qid, s.depth, sc->sc_ic.ic_awdl_tx_busy, sc->sc_ic.ic_awdl_tx_err);
    sc->sc_pcitag->setProperty("AWDLGoTxState", state);
    snprintf(state, sizeof(state), "fw=%u host=%u notready=%u", sc->sc_awdl_amsdu_gate_fw,
        sc->sc_awdl_amsdu_gate_host, sc->sc_awdl_amsdu_gate_notready);
    sc->sc_pcitag->setProperty("AWDLAmsduGate", state);
    snprintf(state, sizeof(state), "notifs=%llu frames=%llu last_done=%u",
        sc->sc_awdl_mld_tx_ba_notifs, sc->sc_awdl_mld_tx_ba_frames, s.last_done);
    sc->sc_pcitag->setProperty("AWDLMldTxBa", state);
#ifdef DEBUG
    // As in ForbiddenItlwm b10baf3, use the last BA rate in this interval.
    // TLC updates alone can still say HE20 after the radio moves to HE80.
    if (now - s.rate_us >= 1000000)
        s.rate = 0;
    const uint32_t bw = (s.rate & IWX_RATE_MCS_CHAN_WIDTH_MSK) >> IWX_RATE_MCS_CHAN_WIDTH_POS;
    const uint32_t mode = s.rate & IWX_RATE_MCS_MOD_TYPE_MSK;
    const bool mcs = mode >= IWX_RATE_MCS_HT_MSK && mode <= IWX_RATE_MCS_EHT_MSK;
    char key[32];
    snprintf(key, sizeof(key), "AWDLBaSample%02u", unsigned(now / 1000000 % 30));
    snprintf(state, sizeof(state),
        "us=%llu dt=%llu ch=%u reports=%u txed=%u done=%u retries=%u peak=%u empty=%u rate=0x%x bw=%u mcs=%u nss=%u "
        "rxData=%u rxAmpdu=%u rxBaid=%u rxRate=0x%x",
        now, s.published_us ? now - s.published_us : 0, s.reports ? s.channel : 0,
        s.reports, s.sent, s.acked, s.retries, s.peak, s.empty, s.rate,
        s.rate && bw <= 4 ? 20U << bw : 0, mcs ? s.rate & IWX_RATE_MCS_CODE_MSK : 0,
        mcs ? ((s.rate & IWX_RATE_MCS_NSS_MSK) >> IWX_RATE_MCS_NSS_POS) + 1 : 0,
        s.rx_data, s.rx_ampdu, s.rx_baid, s.rx_rate);
    sc->sc_pcitag->setProperty(key, state);
    s.rx_data = s.rx_ampdu = s.rx_baid = s.rx_rate = 0;
#endif
    s.published_us = now;
    s.reports = s.sent = s.acked = s.retries = s.rate = s.peak = s.empty = 0;
}

/* The AWDL TX queues as the driver sees them (index, queued, whether the TX watchdog is armed) and the listener's flags. */
int
iwx_awdl_dump(struct ieee80211com *ic, char *buf, size_t len)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    const struct { const char *name; int qid; } queues[] = {
        { "mgmt", sc->sc_aux_roc_qid }, { "data", sc->sc_awdl_listener_data_qid },
        { "mcast", sc->sc_awdl_mcast_qid },
        { "ch6mgmt", sc->sc_awdl_ch6_qid },
        { "peer", sc->sc_awdl_peer_qid }, { "peerllw", sc->sc_awdl_peer_llw_qid },
        { "peermgmt", sc->sc_awdl_peer_mgmt_qid },
        { "sec0data", sc->sc_awdl_secondary[0].data_qid },
        { "sec0llw", sc->sc_awdl_secondary[0].llw_qid },
        { "sec0mgmt", sc->sc_awdl_secondary[0].mgmt_qid },
        { "sec1data", sc->sc_awdl_secondary[1].data_qid },
        { "sec1llw", sc->sc_awdl_secondary[1].llw_qid },
        { "sec1mgmt", sc->sc_awdl_secondary[1].mgmt_qid },
    };
    const uint64_t now = iwx_uptime_us();
    if (sc->sc_use_mld_api)
        iwx_awdl_publish_tx_stats(sc, now);
    const auto retryMs = [now](uint64_t retryUS) {
        return retryUS > now ? (retryUS - now + 999) / 1000 : 0;
    };
    const char *mode = !iwx_awdl_listener_is_up(sc) ? "none" : sc->sc_listener_ibss ? "ibss" : sc->sc_listener_go ? "go" : "listener";
    char rxba[56] = {};
    if (sc->sc_use_mld_api) {
        const iwx_reorder_buffer *window = nullptr;
        for (const auto &ba : sc->sc_rxba_data) {
            if (ba.baid != IWX_RX_REORDER_DATA_INVALID_BAID && ba.tid == 0 &&
                ba.sta_mask == (1U << IWX_AWDL_PEER_STA_ID)) {
                window = &ba.reorder_buf;
                break;
            }
        }
        snprintf(rxba, sizeof(rxba), "primary_rxba0=%u valid=%d head=%u ",
            window ? window->buf_size : 0, window ? window->valid : 0, window ? window->head_sn : 0);
    }
    size_t used = snprintf(buf, len,
        "up=%d mode=%s chan=%u scan_gen=%u scanning=%u %srefit=%d retry=%d peer_added=%d roc_promisc=%d "
        "rate_chan=%u rate_width=%u center_mhz=%u peer_tlc=%d peer_rate_ready=%d llw_rate_ready=%d "
        "sec0_tlc=%d sec0_ready=%d sec1_tlc=%d sec1_ready=%d "
        "ba_apply=%u ba_reply=%u ba_err=%d peer_retry_ms=%llu sec0_retry_ms=%llu sec1_retry_ms=%llu",
        iwx_awdl_listener_is_up(sc), mode,
        sc->sc_listener_chan, sc->sc_scan_generation, sc->sc_scan_active, rxba,
        iwx_awdl_listener_refitting(sc), 0,
        sc->sc_awdl_peer_added, sc->sc_p2p_promisc, sc->sc_awdl_peer_rate_chan,
        sc->sc_awdl_peer_rate_width,
        sc->sc_use_mld_api && sc->sc_listener_chan ? sc->sc_listener_phy.mld_center_freq : 0,
        sc->sc_awdl_peer_tlc_configured, sc->sc_awdl_peer_rate_ready, sc->sc_awdl_peer_llw_rate_ready,
        sc->sc_awdl_secondary[0].tlc_configured,
        sc->sc_awdl_secondary[0].rate_ready,
        sc->sc_awdl_secondary[1].tlc_configured, sc->sc_awdl_secondary[1].rate_ready,
        !!sc->sc_awdl_ba_pending, !!sc->sc_awdl_ba_reply_pending, sc->sc_awdl_ba_error,
        (unsigned long long)retryMs(sc->sc_awdl_peer_rate_retry_us),
        (unsigned long long)retryMs(sc->sc_awdl_secondary[0].retry_us),
        (unsigned long long)retryMs(sc->sc_awdl_secondary[1].retry_us));
    for (unsigned i = 0; i < nitems(queues) && used < len; i++) {
        const int qid = queues[i].qid;
        if (qid <= 0 || qid >= (int)nitems(sc->txq)) {
            used += snprintf(buf + used, len - used, " %s=-", queues[i].name);
            continue;
        }
        const struct iwx_tx_ring *ring = &sc->txq[qid];
        used += snprintf(buf + used, len - used, " %s=q%d:cur%d,n%d,t%d", queues[i].name, qid, ring->cur,
            ring->queued, sc->sc_tx_timer[qid]);
    }
    return (int)used;
}

int ItlIwx::
iwx_awdl_listen(struct ieee80211com *ic, uint8_t chan, uint16_t dwell_tu)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);

    if (sc->sc_sap.stack && !sc->sc_sap.active)
        return EBUSY;
    const uint64_t deadline = iwx_uptime_us() + uint64_t(dwell_tu) * IEEE80211_DUR_TU;
    /*
     * A transient HE error used to cost the rest of the session: HE stayed latched off and
     * every later link came up VHT 20 MHz. Re-arm between transfers only, so a re-arm can
     * never reconfigure HE in the middle of one, and only after the quiet period inside
     * iwx_awdl_he_rearm(); a real HE fault still exhausts kAwdlHeRearmMax and stays off.
     */
    if (!sc->sc_awdl_peer_added && iwx_awdl_he_rearm(sc, iwx_uptime_us()) && sc->sc_pcitag)
        sc->sc_pcitag->setProperty("AWDLHeRearms", sc->sc_awdl_he_reattempts, 32);
    iwx_awdl_record_listen(ic, chan, 1, 0, 0);
    const auto failStage = [ic](uint8_t stage, int code) {
        ic->ic_awdl_listener_stage = stage;
        ic->ic_awdl_listener_code = code;
    };
    if (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SHUTDOWN |
                        IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) {
        // Stage 8: hard gate (scan/shutdown/hw error/radio off); never bypassed.
        failStage(8, EBUSY);
        return EBUSY;
    }
    if (iwx_awdl_roc_preparing(sc) || sc->sc_listener_stop_pending) {
        // Stage 9: a previous ROC is still being prepared or torn down.
        failStage(9, EBUSY);
        return EBUSY;
    }
    /* iwx_p2p_roc does its own busy check, with recovery from a lost notification. */
    if ((iwx_awdl_window_active(sc) && !iwx_p2p_listen_enabled()) ||
        ((ic->ic_state != IEEE80211_S_RUN || sc->ns_nstate != IEEE80211_S_RUN) &&
         !iwx_awdl_standalone_roc(sc)) ||
        (ic->ic_flags & IEEE80211_F_BGSCAN)) {
        const bool bgscan = !!(ic->ic_flags & IEEE80211_F_BGSCAN);
        const bool notRunning = ic->ic_state != IEEE80211_S_RUN ||
            sc->ns_nstate != IEEE80211_S_RUN;
        // Stage 10: station not RUN, 11: background scan, 12: another listen window holds the radio.
        failStage(bgscan ? 11 : notRunning ? 10 : 12, EBUSY);
        if (!bgscan)
            iwx_awdl_listen_kick(sc);
        return EBUSY;
    }
    // As in ForbiddenItlwm, re-read an unresolved domain when firmware sends no country notice.
    const uint64_t pollNow = iwx_uptime_us();
    if (ic->ic_state == IEEE80211_S_RUN && sc->sc_driver_ready && sc->sc_nvm.lar_enabled &&
        iwx_awdl_listener_is_up(sc) && !sc->sc_mcc_fixed &&
        (!sc->sc_fw_mcc[0] || !memcmp(sc->sc_fw_mcc, "00", 2) || !memcmp(sc->sc_fw_mcc, "ZZ", 2)) &&
        pollNow - sc->sc_mcc_poll_us >= 30000000ULL) {
        const int s = splnet();
        const bool pending = sc->sc_mcc_request_pending;
        if (!pending) {
            memcpy(sc->sc_mcc_request, "ZZ", sizeof(sc->sc_mcc_request));
            sc->sc_mcc_source =
                isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_WIFI_MCC_UPDATE) ||
                isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_LAR_MULTI_MCC) ?
                    IWX_MCC_SOURCE_GET_CURRENT : IWX_MCC_SOURCE_OLD_FW;
            sc->sc_mcc_request_pending = 1;
            sc->sc_mcc_poll_us = pollNow;
        }
        splx(s);
        if (!pending)
            that->iwx_add_task(sc, systq, &sc->mcc_task);
    }
#ifdef AIRPORT_WCL
    if (ic->ic_wcl_scan_requested) {
        const uint64_t gateNow = iwx_uptime_us();
        const bool discovery = !sc->sc_scan_active &&
            iwx_awdl_standalone_roc(sc) && ic->ic_awdl_want_data && ic->ic_awdl_peer_cycle_tu &&
            gateNow < __atomic_load_n(&sc->sc_awdl_scan_resume_us, __ATOMIC_RELAXED);
        const bool active = iwx_awdl_listener_is_up(sc) &&
            (iwx_awdl_transfer_active(sc, gateNow) ||
             (ic->ic_state == IEEE80211_S_RUN && ic->ic_awdl_tx_pending));
        if (ic->ic_wcl_join_requested || (!discovery && !active)) {
            // Stage 13: a host scan request owns the window and the ask-hold gate refused.
            failStage(13, EBUSY);
            return EBUSY;
        }
    }
#endif
    if (chan == 0 || chan > IEEE80211_CHAN_MAX || ic->ic_channels[chan].ic_flags == 0)
        return EINVAL;
    if (IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[chan])) {
        const uint8_t txVersion = that->iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_TX_CMD);
        if (!sc->sc_use_mld_api || !iwx_p2p_listen_enabled() || txVersion <= 8 ||
            txVersion == IWX_FW_CMD_VER_UNKNOWN)
            return ENOTSUP;
        if (!isset(ic->ic_chan_active, chan) ||
            (ic->ic_channels[chan].ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_PASSIVE | IEEE80211_CHAN_NOADHOC)) ||
            (ic->ic_channels[chan].ic_reg_flags & IEEE80211_CHAN_NO_HE))
            return EACCES;
    }
    if (sc->sc_ftm.commandPending()) return EBUSY;
    ItlFtm::RadioScope radio(sc->sc_ftm);
    const int ftmGeneration = sc->sc_generation;
    if (sc->sc_ftm.active) {
        const auto &peer = sc->sc_ftm.request.peers[0];
        const auto *next = &ic->ic_channels[chan];
        if (peer.channel != ieee80211_chan2number(ic, next) ||
            (peer.band == IWX_PHY_BAND_6) != !!IEEE80211_IS_CHAN_6GHZ(next))
            that->cancelFtm(sc->sc_ftm.request.cookie);
    }
    if (ftmGeneration != sc->sc_generation) return ENXIO;
    int err;
    const bool passive = chan == ic->ic_awdl_passive_chan;
    if (passive && !iwx_awdl_ctrl_chan(sc, chan))
        return EACCES;
    const bool second = ic->ic_awdl_second_roc && chan == ic->ic_awdl_second_chan;
    if (second && (!ic->ic_awdl_dual_plan || !iwx_awdl_go_channel_usable(sc, chan) || chan == iwx_awdl_go_home_channel(sc) ||
        iwx_awdl_transfer_active(sc, iwx_uptime_us())))
        return EBUSY;
    const bool auxChan = chan == ic->ic_awdl_listener_tx_chan || passive || second ||
        (itlAWDL149RocFlag() && iwx_awdl_ctrl_chan(sc, chan));
    if (sc->sc_use_mld_api && sc->sc_listener_go && iwx_awdl_listener_is_up(sc) &&
        chan != sc->sc_listener_chan && auxChan) {
        if (iwx_awdl_listener_refitting(sc) || iwx_awdl_ch6_roc_preparing(sc) || sc->sc_listener_stop_pending ||
            !iwx_awdl_standing_ready(sc))
            return EBUSY;
        if (!iwx_awdl_roc_is_ch6(sc)) {
            const int generation = sc->sc_generation;
            err = that->iwx_awdl_discovery_cancel(sc);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            if (!iwx_awdl_listener_is_up(sc) || iwx_awdl_listener_refitting(sc) ||
                !sc->sc_listener_go || sc->sc_listener_stop_pending)
                return EBUSY;
            sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
        }
        const int generation = sc->sc_generation;
        const uint16_t ch6Dwell = MIN(dwell_tu, (uint16_t)32);
        err = that->iwx_p2p_roc(sc, chan, ch6Dwell, IWX_AWDL_ROC_CH6_COEX);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (sc->sc_listener_stop_pending) {
            sc->sc_listener_stop_pending = false;
            that->iwx_awdl_stop(ic);
            return err ? err : EAGAIN;
        }
        if (sc->ns_nstate != ic->ic_state)
            that->iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
        if (!err)
            ic->ic_awdl_listen_chan = chan;
        return err;
    }
    if (iwx_awdl_roc_is_ch6(sc)) {
        err = that->iwx_mld_roc_cancel(sc);
        if (err)
            return err;
    }
    const bool standing = sc->sc_use_mld_api ?
        itlAWDLStandingFlag() : iwx_awdl_listener_enabled();
    if (sc->sc_use_mld_api) {
        memset(ic->ic_awdl_listener_why, standing ? 0 : 0x40, sizeof(ic->ic_awdl_listener_why));
        ic->ic_awdl_listener_station = ic->ic_state == IEEE80211_S_RUN && ic->ic_bss ?
            ieee80211_chan2number(ic, ic->ic_bss->ni_chan) : 0;
        const uint8_t announce = iwx_awdl_go_home_channel(sc);
        const bool onHome = iwx_awdl_listener_is_up(sc) ?
            (sc->sc_listener_chan == announce) :
            (that->iwx_awdl_standing_channel(sc, chan) == announce);
        ic->ic_awdl_announce_home_chan = announce && announce != 6 && onHome ? announce : 0;
    } else {
        ic->ic_awdl_announce_home_chan = 0;
    }
    if (standing) {
        if (iwx_awdl_listener_setting_up(sc) || sc->sc_listener_stop_pending ||
            (!sc->sc_use_mld_api && iwx_awdl_roc_busy(sc))) {
            // Stage 14: this request raced an in-flight listener bring-up.
            failStage(14, EBUSY);
            return EBUSY;
        }
        /*
         * A failed or externally torn-down standing listener must be rebuilt
         * while AWDL remains active. The old two-attempt-per-boot limit left
         * every later AW window with up=0 after one station transition.
         */
        if (!iwx_awdl_standing_ready(sc))
            return EBUSY;
        if (!iwx_awdl_listener_is_up(sc)) {
            uint8_t target = 0;
            if (sc->sc_use_mld_api) {
                target = that->iwx_awdl_standing_channel(sc, chan);
                const bool offHome = target != iwx_awdl_go_home_channel(sc);
                if (!target)
                    goto roc;
                if (!ic->ic_awdl_addr_gen || sc->sc_mld_link_updates)
                    return EAGAIN;
                if (iwx_awdl_roc_busy(sc)) {
                    err = that->iwx_awdl_listen_abort(sc);
                    if (err)
                        return err;
                    if (!iwx_awdl_standing_ready(sc) || that->iwx_awdl_standing_channel(sc, chan) != target)
                        return EAGAIN;
                }
                if (offHome && ic->ic_state == IEEE80211_S_RUN) {
                    // iwlmld blocks EMLSR before assigning a second channel context to P2P.
                    const int generation = sc->sc_generation;
                    that->iwx_mld_roc_block_emlsr(sc);
                    if (generation != sc->sc_generation)
                        return ENXIO;
                }
                if (sc->sc_mld_emlsr_active || sc->sc_mld_link_updates ||
                    __builtin_popcount((unsigned)sc->sc_mld_active_links) > 1)
                    return EAGAIN;
            }
            if (sc->sc_use_mld_api) {
                const int generation = sc->sc_generation;
                const auto expectedState = sc->ns_nstate;
                sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
                // Release the AUX station and queue before the GO allocates its own.
                err = that->iwx_mld_p2p_stop(sc);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (!err && sc->ns_nstate == expectedState && iwx_awdl_standing_ready(sc) &&
                    !sc->sc_listener_stop_pending &&
                    that->iwx_awdl_standing_channel(sc, chan) == target) {

                    sc->sc_listener_tries++;
                    ic->ic_awdl_listener_tries = sc->sc_listener_tries;
                    err = that->iwx_mld_listener_setup(sc, target);
                } else if (!err) {
                    err = EAGAIN;
                }
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (iwx_awdl_listener_setting_up(sc))
                    sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
                if (sc->sc_listener_stop_pending) {
                    sc->sc_listener_stop_pending = false;
                    that->iwx_awdl_stop(ic);
                    if (generation != sc->sc_generation)
                        return ENXIO;
                }
                if (sc->ns_nstate != expectedState) {
                    that->iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
                    return EAGAIN;
                }
                if (!err && !iwx_awdl_listener_is_up(sc))
                    return EAGAIN;
            } else {
                const int generation = sc->sc_generation;
                const auto expectedState = sc->ns_nstate;
                sc->sc_listener_tries++;
                ic->ic_awdl_listener_tries = sc->sc_listener_tries;
                sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
                err = that->iwx_legacy_listener_setup(sc);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (iwx_awdl_listener_setting_up(sc))
                    sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
                if (sc->sc_listener_stop_pending) {
                    sc->sc_listener_stop_pending = false;
                    iwx_awdl_stop(ic);
                    if (generation != sc->sc_generation)
                        return ENXIO;
                    if (!err)
                        err = EAGAIN;
                }
                if (sc->ns_nstate != expectedState) {
                    that->iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
                    return EAGAIN;
                }
            }
            if (err) {
                sc->sc_awdl_listen_fail++;
                ic->ic_awdl_listener_code = err;
                // Setup can sleep across a firmware restart; do not start ROC from that failed call.
                return err;
            }
        }
        if (iwx_awdl_listener_is_up(sc)) {
            if (!iwx_awdl_standing_ready(sc))
                return EBUSY;
            const uint8_t target = sc->sc_use_mld_api ? that->iwx_awdl_standing_channel(sc) : 0;
            if (sc->sc_use_mld_api && !iwx_awdl_listener_refitting(sc)) {
                if (sc->sc_listener_go && sc->sc_listener_chan == 6)
                    ic->ic_awdl_target_5g_chan = iwx_awdl_discovery_target(sc);
                if (sc->sc_listener_candidate != target)
                    sc->sc_listener_candidate = 0;
                const bool addrChanged = ic->ic_awdl_addr_gen &&
                    sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen;
                const bool retarget = addrChanged || (sc->sc_listener_go &&
                    !iwx_awdl_go_matches_channel(sc, target));
                if (retarget)
                    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            } else if (!sc->sc_use_mld_api) {
                uint8_t data;
                auto want = iwx_awdl_listener_pick(sc, 0, ic->ic_awdl_listener_rx_chan == 6, &data);
                // The first call can retune and yield. Its retry must stay on the same plan entry.
                const bool visit = ic->ic_awdl_dual_plan && ic->ic_awdl_second_chan &&
                    (chan == ic->ic_awdl_second_chan || chan == sc->sc_listener_chan) &&
                    (want == 44 || want == 149) && chan != want;
                if (visit)
                    want = chan;
                if (want != sc->sc_listener_chan || sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen ||
                    iwx_legacy_listener_phy(sc, want).mld_width != ic->ic_awdl_listener_width) {
                    that->iwx_awdl_listener_refit(sc, visit ? chan : 0);
                    return EAGAIN;
                }
                ic->ic_awdl_target_5g_chan = want == 6 ? data : 0;
                if (iwx_legacy_handle_ready(sc, iwx_uptime_us()))
                    return that->iwx_legacy_protection_setup(sc);
            }
            if (sc->sc_listener_go && !target)
                return EAGAIN;
            const bool receiveOnly = chan == ic->ic_awdl_listener_rx_chan;
            if (iwx_awdl_listener_refitting(sc) || (!receiveOnly && chan != sc->sc_listener_chan) ||
                (sc->sc_listener_go && !iwx_awdl_go_matches_channel(sc, chan))) {
                iwx_awdl_record_listen(ic, chan, 4, EBUSY, sc->sc_listener_chan);
                return EBUSY;
            }
            const uint8_t context = sc->sc_use_mld_api ? IWX_AWDL_DISCOVERY_LINK_ID :
                iwx_awdl_legacy_protection_context(sc, chan);
            if (!receiveOnly && sc->sc_ic.ic_awdl_legacy_protection) {
                const bool separate = iwx_awdl_separate_lmac(sc, chan);
                ic->ic_awdl_listener_dwell_limit_tu = context ? kIWXAWDLDiscoveryMaxTU : 0;
                if (sc->sc_awdl_cdb_separate_lmac != separate && sc->sc_pcitag)
                    sc->sc_pcitag->setProperty("AWDLCdbSeparateLmac", separate);
                sc->sc_awdl_cdb_separate_lmac = separate;
            }
            if (sc->sc_use_mld_api ? sc->sc_awdl_discovery_stage == 2 : context != 0) {
                err = that->iwx_awdl_discovery_window(sc, deadline, context);
                if (err && (!sc->sc_use_mld_api ||
                    (sc->sc_listener_phy_owned && sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id))) {
                    iwx_awdl_record_listen(ic, chan, 4, err, sc->sc_listener_chan);
                    return err;
                }
            }
            iwx_awdl_sync_sta_data_pause(sc, iwx_uptime_us());
            ic->ic_awdl_listen_chan = chan;
            sc->sc_listener_state = IWX_AWDL_LISTENER_UP_ACTIVE;
            iwx_awdl_record_listen(ic, chan, 2, 0, 0);
            that->iwx_awdl_ba_reply(sc);
            return 0;
        }
    }
roc:
    // Standalone MLD ROC cannot receive the group data needed for discovery.
    if (standing && sc->sc_use_mld_api) {
        failStage(15, EAGAIN);
        return EAGAIN;
    }

    if (iwx_p2p_listen_enabled()) {
        err = that->iwx_p2p_roc(sc, chan, dwell_tu);
        if (!err)
            ic->ic_awdl_listen_chan = chan;
        iwx_awdl_record_listen(ic, chan, err ? 3 : 2, err, 0);
        return err;
    }
    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_HOTSPOT_SUPPORT)) {
        /* Scan dwells only pass beacons (A/B tested), so remain on channel. */
        if (iwx_awdl_roc_busy(sc)) {
            failStage(17, EBUSY);
            return EBUSY;
        }
        err = that->iwx_aux_roc(sc, chan, dwell_tu);
        if (err)
            sc->sc_awdl_listen_fail++;
        else
            ic->ic_awdl_listen_chan = chan;
        return err;
    }
    if (that->iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC) != 14) {
        iwx_awdl_record_listen(ic, chan, 3, ENOTSUP, 0);
        return ENOTSUP;
    }
    err = that->iwx_awdl_listen_v14(sc, chan, dwell_tu);
    if (err) {
        sc->sc_awdl_listen_fail++;
        iwx_awdl_record_listen(ic, chan, 3, err, 0);
        return err;
    }
    ic->ic_awdl_listen_chan = chan;
    sc->sc_awdl_listen_count++;
    return 0;
}

int ItlIwx::
iwx_awdl_ba_apply(struct iwx_softc *sc, uint8_t sta, uint8_t tid, uint16_t ssn, uint16_t winsize,
    int start, uint8_t dialog)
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
    if (iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD) != 2)
        return ENOTSUP;

    auto removeSession = [&]() {
        struct iwx_mld_rx_baid_cfg_cmd cmd = {};
        cmd.action = htole32(IWX_MLD_RX_BAID_REMOVE);
        cmd.remove.sta_id_mask = htole32(mask);
        cmd.remove.tid = htole32(tid);
        return iwx_send_cmd_pdu(sc,
            IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD),
            0, sizeof(cmd), &cmd);
    };

    if (rxba) {
        if (start && rxba->awdl_dialog == dialog)
            return rxba->reorder_buf.buf_size == winsize ? 0 : EINVAL;
        int err = removeSession();
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        iwx_clear_reorder_buffer(sc, rxba);
        if (sc->sc_rx_ba_sessions > 0)
            sc->sc_rx_ba_sessions--;
        if (!start)
            return 0;
    } else if (!start) {
        return 0;
    }

    if (sc->sc_rx_ba_sessions >= IWX_MAX_RX_BA_SESSIONS)
        return ENOSPC;

    struct iwx_mld_rx_baid_cfg_cmd cmd = {};
    cmd.action = htole32(IWX_MLD_RX_BAID_ADD);
    cmd.alloc.sta_id_mask = htole32(mask);
    cmd.alloc.tid = tid;
    cmd.alloc.ssn = htole16(ssn);
    cmd.alloc.win_size = htole16(winsize);

    uint32_t baid = UINT32_MAX;
    int err = iwx_send_cmd_pdu_status(sc,
        IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD),
        sizeof(cmd), &cmd, &baid);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        return err;
    if (baid >= nitems(sc->sc_rxba_data))
        return EIO;
    if (sc->sc_rxba_data[baid].baid != IWX_RX_REORDER_DATA_INVALID_BAID) {
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return EIO;
    }

    rxba = &sc->sc_rxba_data[baid];
    rxba->sta_mask = mask;
    rxba->tid = tid;
    rxba->baid = baid;
    rxba->start_sn = ssn;
    rxba->awdl_dialog = dialog;
    rxba->timeout = 0;
    getmicrouptime(&rxba->last_rx);
    timeout_set(&rxba->session_timer, iwx_rx_ba_session_expired, rxba);
    timeout_set(&rxba->reorder_buf.reorder_timer, iwx_reorder_timer_expired, &rxba->reorder_buf);
    iwx_init_reorder_buffer(&rxba->reorder_buf, ssn, winsize);
    sc->sc_rx_ba_sessions++;
    return 0;
}

// Snapshot confirmed recipient agreements before firmware station IDs can be reused.
void
iwx_awdl_note_dropped(struct iwx_softc *sc, int onlySta)
{
    if (!sc->sc_use_mld_api || !sc->sc_listener_go ||
        sc->sc_listener_addr_gen != sc->sc_ic.ic_awdl_addr_gen)
        return;
    if (sc->sc_awdl_delba_addr_gen != sc->sc_listener_addr_gen)
        sc->sc_awdl_dropped.clear();
    sc->sc_awdl_delba_addr_gen = sc->sc_listener_addr_gen;
    const uint64_t now = iwx_uptime_us();
    for (const auto &ba : sc->sc_rxba_data) {
        if (ba.baid == IWX_RX_REORDER_DATA_INVALID_BAID || ba.tid >= IWX_MAX_TID_COUNT)
            continue;
        for (unsigned slot = 0; slot <= nitems(sc->sc_awdl_secondary); ++slot) {
            const unsigned sta = slot ? IWX_AWDL_SECONDARY_STA_ID + slot - 1 : IWX_AWDL_PEER_STA_ID;
            if (ba.sta_mask != (1U << sta) || (onlySta >= 0 && sta != unsigned(onlySta)))
                continue;
            const unsigned index = ba.tid * (1 + nitems(sc->sc_awdl_secondary)) + slot;
            const auto &r = sc->sc_awdl_ba_requests[index];
            const auto *addr = slot ? sc->sc_awdl_secondary[slot - 1].addr : sc->sc_awdl_peer_addr;
            if (r.start && IEEE80211_ADDR_EQ(r.peer, addr) &&
                r.reply[sizeof(ieee80211_frame) + 2] == ba.awdl_dialog &&
                !((sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending) & (1U << index)))
                sc->sc_awdl_dropped.note(addr, uint8_t(1U << ba.tid), now);
        }
    }
}

void
iwx_awdl_missing_ba(struct iwx_softc *sc, const uint8_t *peer, uint8_t tid)
{
    if (tid >= IWX_MAX_TID_COUNT ||
        sc->sc_listener_addr_gen != sc->sc_ic.ic_awdl_addr_gen)
        return;
    if (!sc->sc_use_mld_api) {
        if (!iwx_awdl_legacy_ba_enabled() || !iwx_awdl_listener_is_up(sc))
            return;
        if (const auto *legacy = iwx_legacy_peer_find(sc, peer)) {
            if ((legacy->legacy_ba_peer_added && (legacy->legacy_ba_tids & (1U << tid))) ||
                legacy->requests[tid].awdl_ba_pending ||
                legacy->requests[tid].awdl_ba_reply_pending)
                return;
        }
        if (sc->sc_awdl_delba_addr_gen != sc->sc_listener_addr_gen)
            sc->sc_awdl_dropped.clear();
        sc->sc_awdl_delba_addr_gen = sc->sc_listener_addr_gen;
        sc->sc_awdl_dropped.note(peer, uint8_t(1U << tid), iwx_uptime_us());
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        return;
    }
    if (!sc->sc_listener_go || !iwx_awdl_listener_active(sc))
        return;
    const uint8_t sta = iwx_awdl_peer_station(sc, peer);
    if (sta == 0xff)
        return;
    const unsigned slot = sta == IWX_AWDL_PEER_STA_ID ? 0 : 1 + sta - IWX_AWDL_SECONDARY_STA_ID;
    const unsigned index = tid * (1 + nitems(sc->sc_awdl_secondary)) + slot;
    const uint32_t bit = 1U << index;
    auto &r = sc->sc_awdl_ba_requests[index];
    if (((sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending) & bit) ||
        ((sc->sc_awdl_delba_suppressed & bit) && IEEE80211_ADDR_EQ(r.peer, peer)))
        return;
    for (const auto &ba : sc->sc_rxba_data)
        if (ba.baid != IWX_RX_REORDER_DATA_INVALID_BAID && ba.sta_mask == (1U << sta) && ba.tid == tid)
            return;
    if (sc->sc_awdl_delba_addr_gen != sc->sc_listener_addr_gen)
        sc->sc_awdl_dropped.clear();
    IEEE80211_ADDR_COPY(r.peer, peer);
    sc->sc_awdl_delba_addr_gen = sc->sc_listener_addr_gen;
    sc->sc_awdl_delba_suppressed |= bit;
    sc->sc_awdl_dropped.note(peer, uint8_t(1U << tid), iwx_uptime_us());
    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
}

int ItlIwx::
iwx_awdl_rx_ba(struct ieee80211com *ic, const uint8_t *peer, uint8_t tid,
    uint16_t ssn, uint16_t winsize, int start, const uint8_t *reply, uint8_t chan)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    if (!sc->sc_use_mld_api) {
        if (!iwx_legacy_ready(sc) || tid >= IWX_MAX_TID_COUNT)
            return ENOTSUP;
        sc->sc_awdl_dropped.cancel(peer, tid);
        auto *p = start ? iwx_legacy_reserve(sc, peer) : iwx_legacy_peer_find(sc, peer);
        if (!p)
            return start ? ENOSPC : 0;
        auto &r = p->requests[tid];
        ++r.revision;
        r.awdl_ba_tid = tid;
        r.awdl_ba_ssn = ssn;
        r.awdl_ba_winsize = winsize;
        r.awdl_ba_start = start;
        r.awdl_ba_pending = 1;
        IEEE80211_ADDR_COPY(r.awdl_ba_peer, peer);
        r.awdl_ba_reply_pending = start && reply;
        if (r.awdl_ba_reply_pending) {
            memcpy(r.awdl_ba_reply, reply, sizeof(r.awdl_ba_reply));
            r.awdl_ba_reply_chan = chan;
        }
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        return EAGAIN;
    }
    if (tid >= IWX_MAX_TID_COUNT)
        return ENOTSUP;
    sc->sc_awdl_dropped.cancel(peer, tid);
    // A fresh ADDBA or peer DELBA supersedes our notice even if the
    // peer moved to another slot during listener setup.
    for (unsigned slot = 0; slot <= nitems(sc->sc_awdl_secondary); ++slot) {
        const unsigned index = tid * (1 + nitems(sc->sc_awdl_secondary)) + slot;
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_ba_requests[index].peer, peer)) {
            sc->sc_awdl_delba_suppressed &= ~(1U << index);
        }
    }
    if (!iwx_awdl_listener_is_up(sc) || iwx_awdl_listener_refitting(sc) ||
        sc->sc_capa_num_stations <= IWX_AWDL_PEER_STA_ID)
        return ENOTSUP;
    bool secondary = false;
    if (sc->sc_listener_go && iwx_awdl_multipeer_enabled() &&
        sc->sc_capa_num_stations > IWX_AWDL_SECONDARY_STA_ID) {
        secondary = (sc->sc_awdl_peer_added && !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr)) ||
            (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, iwx_awdl_zero_addr) &&
             !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_target));
        for (const auto &other : sc->sc_awdl_secondary)
            if (other.used && IEEE80211_ADDR_EQ(other.addr, peer))
                secondary = true;
    }
    if (start && sc->sc_awdl_peer_busy && !secondary &&
        !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_target))
        return EBUSY;
    unsigned slot = 0;
    if (secondary) {
        if (start)
            that->iwx_awdl_secondary_txq(sc, peer, false, false);
        for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); ++i) {
            const auto &other = sc->sc_awdl_secondary[i];
            if (other.used && !other.remove && IEEE80211_ADDR_EQ(other.addr, peer)) {
                slot = i + 1;
                break;
            }
        }
        if (!slot)
            return start ? ENOSPC : 0;
    }
    static_assert(nitems(sc->sc_awdl_ba_requests) <= 32, "AWDL BA mask capacity");
    const unsigned index = tid * (1 + nitems(sc->sc_awdl_secondary)) + slot;
    const uint32_t bit = 1U << index;
    auto &r = sc->sc_awdl_ba_requests[index];
    if (((sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending) & bit) &&
        !IEEE80211_ADDR_EQ(r.peer, peer))
        return EBUSY;
    if (!start && iwx_awdl_peer_station(sc, peer) == 0xff) {
        sc->sc_awdl_ba_pending &= ~bit;
        sc->sc_awdl_ba_reply_pending &= ~bit;
        return 0;
    }
    if (start && !secondary && !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, peer)) {
        IEEE80211_ADDR_COPY(sc->sc_awdl_peer_target, peer);
        sc->sc_awdl_peer_error = 0;
    }
    if (start)
        sc->sc_listener_last_data_us = iwx_uptime_us();
    sc->sc_awdl_delba_suppressed &= ~bit;
    ++r.revision;
    IEEE80211_ADDR_COPY(r.peer, peer);
    r.ssn = ssn;
    r.winsize = winsize;
    r.start = start;
    r.chan = chan;
    sc->sc_awdl_ba_error = 0;
    sc->sc_awdl_ba_pending |= bit;
    sc->sc_awdl_ba_reply_pending &= ~bit;
    if (start && reply) {
        memcpy(r.reply, reply, sizeof(r.reply));
        sc->sc_awdl_ba_reply_pending |= bit;
    }
    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return EAGAIN;
}

static void
iwx_awdl_listen_kick(struct iwx_softc *sc)
{
    if (!sc->sc_awdl_peer_added ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        return;
    if (iwx_awdl_listener_is_up(sc) || iwx_awdl_listener_refitting(sc) ||
        sc->sc_listener_stop_pending)
        return;
    task_add(sc->sc_nswq, &sc->sc_awdl_listen_task);
}

void ItlIwx::
iwx_awdl_listen_rebuild_task(void *arg)
{
    auto *sc = static_cast<struct iwx_softc *>(arg);
    auto *that = container_of(sc, ItlIwx, com);
    IOWorkLoop *loop = that->getMainWorkLoop();
    if (!loop)
        return;
    if (!loop->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
                ItlIwx::iwx_awdl_listen_rebuild_task(arg1);
                return kIOReturnSuccess;
            }, that, sc);
        return;
    }

    struct ieee80211com *ic = &sc->sc_ic;
    if (iwx_awdl_listener_is_up(sc) || !ic->ic_awdl_listen || sc->sc_listener_stop_pending ||
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SHUTDOWN |
            IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        return;
    uint8_t target = that->iwx_awdl_standing_channel(sc, ic->ic_awdl_listen_chan);
    // Width teardown removes every station. Only the live dedicated transfer
    // can reopen without a peer, and only on a currently usable data channel.
    if (!sc->sc_awdl_peer_added &&
        (!ic->ic_awdl_sta_link_suspended || !sc->sc_awdl_sta_link_want_suspend ||
         !ic->ic_awdl_local_cycle_tu || !iwx_awdl_dedicated_transfer(*ic, iwx_uptime_us()) ||
         (target != 44 && target != 149)))
        return;
    if (!target)
        target = sc->sc_listener_chan;
    if (!target)
        target = iwx_awdl_go_home_channel(sc);
    if (!target) {
        iwx_awdl_record_listen(ic, 0, 4, EAGAIN, 15);
        return;
    }
    const uint16_t dwell = ic->ic_awdl_listener_dwell_limit_tu ?
        ic->ic_awdl_listener_dwell_limit_tu : 100;
    const int err = ic->ic_awdl_listen(ic, target, dwell);
    if (err)
        iwx_awdl_record_listen(ic, target, 4, err, 15);
}

int
iwx_awdl_tx_ready(struct ieee80211com *ic, uint8_t chan)
{
    auto *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;

    if (!iwx_awdl_listener_is_up(sc))
        iwx_awdl_listen_kick(sc);
    const bool ch6Roc = sc->sc_use_mld_api && iwx_awdl_roc_is_ch6(sc);
    const bool ch6Busy = sc->sc_use_mld_api &&
        (iwx_awdl_roc_is_ch6(sc) || iwx_awdl_ch6_roc_preparing(sc));
    const uint8_t context = iwx_awdl_legacy_protection_context(sc, chan);
    if (context && context != sc->sc_awdl_discovery_context)
        return 0;
    const bool protectedWindow = !ch6Roc && (context ||
        (sc->sc_awdl_discovery_stage == 2 && sc->sc_listener_phy_owned &&
         sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id));
    const bool secondaryChannel = ieee80211_awdl_management_only(ic, chan);
    if (ch6Busy && !secondaryChannel)
        return 0;
    const bool standingWindow = iwx_awdl_listener_tx_window(sc, chan);
    const bool rocWindow = iwx_awdl_roc_running(sc) && chan == sc->sc_p2p_roc_chan;
    return chan && (chan != ic->ic_awdl_listener_rx_chan || secondaryChannel) &&
        sc->sc_p2p_queue && (standingWindow || rocWindow) &&
        (!ch6Roc || (rocWindow && secondaryChannel && iwx_uptime_us() + 3 * IEEE80211_DUR_TU <
            sc->sc_p2p_start_us + uint64_t(sc->sc_p2p_dwell_tu) * IEEE80211_DUR_TU)) &&
        (!protectedWindow || (sc->sc_awdl_discovery_ready &&
            iwx_uptime_us() + 3 * IEEE80211_DUR_TU < sc->sc_awdl_discovery_deadline_us)) &&
        ic->ic_awdl_listen_chan == chan &&
        ((ic->ic_state == IEEE80211_S_RUN && sc->ns_nstate == IEEE80211_S_RUN) ||
         iwx_awdl_standalone_roc(sc)) &&
        !(sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SHUTDOWN |
            IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) &&
        (!iwx_awdl_listener_is_up(sc) || (!iwx_awdl_listener_refitting(sc) &&
            (sc->sc_listener_chan == chan || secondaryChannel)));
}

int ItlIwx::
iwx_awdl_peer_pause(struct ieee80211com *ic, const uint8_t (*away)[IEEE80211_ADDR_LEN], unsigned count)
{
    auto *sc = static_cast<struct iwx_softc *>(IC2IFP(ic)->if_softc);
    auto *that = container_of(sc, ItlIwx, com);
    if ((sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN | IWX_FLAG_RFKILL)) ||
        (!iwx_awdl_listener_is_up(sc) && !iwx_awdl_listener_refitting(sc) && !iwx_awdl_listener_setting_up(sc)))
        return ENOTSUP;
    if (sc->sc_awdl_peer_busy || iwx_awdl_listener_refitting(sc) || iwx_awdl_listener_setting_up(sc))
        return EBUSY;
    const auto pausePeer = [&](const uint8_t *peer, int sta, bool &paused, bool allowPause = true) {
        bool pause = false;
        if (allowPause)
            for (unsigned i = 0; i < count; i++)
                pause |= IEEE80211_ADDR_EQ(peer, away[i]);
        if (pause == paused)
            return 0;

        int error;
        if (sc->sc_use_mld_api) {
            const uint32_t cmd[] = {htole32(sta), htole32(pause)};
            error = that->iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, kIWXStationDisableTxCmd),
                IWX_CMD_ASYNC, sizeof(cmd), cmd);
        } else {
            struct iwx_add_sta_cmd cmd = {};
            cmd.sta_id = sta;
            cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_LISTENER_MAC_ID, 0));
            cmd.add_modify = IWX_STA_MODE_MODIFY;
            cmd.station_flags = htole32(pause ? IWX_STA_FLG_DISABLE_TX : 0);
            cmd.station_flags_msk = htole32(IWX_STA_FLG_DISABLE_TX);
            error = that->iwx_send_cmd_pdu(sc, IWX_ADD_STA, IWX_CMD_ASYNC, sizeof(cmd), &cmd);
        }
        if (!error) {
            paused = pause;
            if (pause)
                ic->ic_awdl_peer_pauses++;
        }
        return error;
    };

    int error = 0;
    if (!sc->sc_use_mld_api) {
        for (auto &p : sc->sc_legacy_peers) {
            if (!p.used || !p.legacy_ba_peer_added || p.legacy_ba_remove)
                continue;
            // Only pause pre-MLD peers while an active TX BA queue has frames in flight;
            // pausing during discovery/handshake blocks single-frame replies and ADDBA.
            const bool allowPause = p.legacy_tx_ba == LegacyTxBa::Active &&
                p.qid >= 0 && sc->txq[p.qid].queued > 0;
            const int result = pausePeer(p.legacy_ba_peer, p.station, p.paused, allowPause);
            if (result)
                error = result;
        }
    } else if (sc->sc_awdl_peer_added) {
        error = pausePeer(sc->sc_awdl_peer_addr, IWX_AWDL_PEER_STA_ID, sc->sc_awdl_peer_paused);
    }
    for (unsigned i = 0; sc->sc_use_mld_api && i < nitems(sc->sc_awdl_secondary); i++) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (!peer.added || peer.remove)
            continue;
        const int result = pausePeer(peer.addr, IWX_AWDL_SECONDARY_STA_ID + i, peer.paused);
        if (result)
            error = result;
    }
    return error;
}

bool ItlIwx::
iwx_awdl_service_ba(struct ieee80211com *ic)
{
    auto *sc = static_cast<struct iwx_softc *>(IC2IFP(ic)->if_softc);
    auto *that = container_of(sc, ItlIwx, com);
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

void ItlIwx::
iwx_awdl_ba_reply(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    const uint8_t chan = ic->ic_awdl_listen_chan;
    const bool ch6 = sc->sc_use_mld_api && sc->sc_listener_go &&
        chan != sc->sc_listener_chan && ieee80211_awdl_management_only(ic, chan);
    const bool goChan = sc->sc_use_mld_api && sc->sc_listener_go &&
        iwx_awdl_listener_is_up(sc) && chan == sc->sc_listener_chan;
    const bool legacyChan = !sc->sc_use_mld_api &&
        iwx_awdl_listener_is_up(sc) && chan == sc->sc_listener_chan;
    if (ic->ic_awdl_addr_gen != sc->sc_awdl_delba_addr_gen) {
        sc->sc_awdl_dropped.clear();
        sc->sc_awdl_delba_suppressed = 0;
    }
    uint32_t ready = sc->sc_use_mld_api ? (sc->sc_awdl_ba_reply_pending & ~sc->sc_awdl_ba_pending) : 0;
    if ((!ready && !sc->sc_awdl_dropped.pending()) || sc->sc_awdl_peer_busy ||
        !chan || !iwx_awdl_tx_ready(ic, chan))
        return;
    while (ready) {
        const unsigned index = 31U - __builtin_clz(ready);
        const uint32_t bit = 1U << index;
        ready &= ~bit;
        const auto &r = sc->sc_awdl_ba_requests[index];
        const uint8_t sta = iwx_awdl_peer_station(sc, r.peer);
        if (sta == 0xff) {
            sc->sc_awdl_ba_reply_pending &= ~bit;
            continue;
        }
        const auto *peer = sta == IWX_AWDL_PEER_STA_ID ? nullptr :
            &sc->sc_awdl_secondary[sta - IWX_AWDL_SECONDARY_STA_ID];
        // GO management frames use the shared queue, including peer BA responses.
        const int qid = ch6 ? (iwx_awdl_roc_is_ch6(sc) ? sc->sc_awdl_ch6_qid : -1) :
            goChan ? sc->sc_aux_roc_qid : peer ? peer->mgmt_qid : sc->sc_awdl_peer_mgmt_qid;
        if (qid < 0 || sc->txq[qid].queued || (ch6 && r.chan != chan) ||
            (!ch6 && !goChan && (peer ? peer->paused : sc->sc_awdl_peer_paused)) ||
            (ic->ic_awdl_ba_tx_ready && !ic->ic_awdl_ba_tx_ready(ic, r.peer, chan)))
            continue;
        int err = iwx_awdl_tx_frame(sc, r.reply, sizeof(r.reply), qid, chan);
        if (err == ENOBUFS || err == EAGAIN)
            continue;
        sc->sc_awdl_ba_reply_pending &= ~bit;
        if (err)
            ic->ic_awdl_ba_resp_err++;
        else
            ic->ic_awdl_ba_resp_sent++;
    }
    // Like mac80211, notify the originator as recipient (initiator bit
    // clear). Only the peer may initiate a new receive agreement.
    auto &dropped = sc->sc_awdl_dropped;
    if (!dropped.pending() || (!goChan && !legacyChan) ||
        sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen ||
        !ic->ic_awdl_ba_tx_ready)
        return;
    const int qid = sc->sc_aux_roc_qid;
    if (qid < 0 || sc->txq[qid].queued)
        return;
    const auto open = [&](const uint8_t *addr, uint8_t tid) {
        if (!sc->sc_use_mld_api) {
            const auto *p = iwx_legacy_peer_find(sc, addr);
            return p && p->legacy_ba_peer_added && (p->legacy_ba_tids & (1U << tid)) != 0;
        }
        const uint8_t sta = iwx_awdl_peer_station(sc, addr);
        if (sta == 0xff)
            return false;
        for (const auto &ba : sc->sc_rxba_data)
            if (ba.baid != IWX_RX_REORDER_DATA_INVALID_BAID && ba.sta_mask == (1U << sta) && ba.tid == tid)
                return true;
        return false;
    };
    const auto awake = [&](const uint8_t *addr) { return ic->ic_awdl_ba_tx_ready(ic, addr, chan); };
    ItlAWDL::DroppedSessions::Entry *entry;
    uint8_t tid;
    const uint64_t now = iwx_uptime_us();
    if (!dropped.next(now, open, awake, &entry, &tid))
        return;
    uint8_t frame[sizeof(ieee80211_frame) + 6] = {};
    auto *wh = reinterpret_cast<ieee80211_frame *>(frame);
    wh->i_fc[0] = IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_ACTION;
    IEEE80211_ADDR_COPY(wh->i_addr1, entry->addr);
    IEEE80211_ADDR_COPY(wh->i_addr2, ic->ic_awdl_addr);
    IEEE80211_ADDR_COPY(wh->i_addr3, itlAWDLBssid(ic));
    const uint16_t seq = (ic->ic_awdl_ba_resp_seq++ & 0xfff) << 4;
    LE_WRITE_2(wh->i_seq, seq);
    uint8_t *body = frame + sizeof(*wh);
    body[0] = IEEE80211_CATEG_BA;
    body[1] = IEEE80211_ACTION_DELBA;
    LE_WRITE_2(body + 2, tid << 12);
    LE_WRITE_2(body + 4, IEEE80211_REASON_SETUP_REQUIRED);
    uint32_t token = 0;
    if (!iwx_awdl_tx_frame(sc, frame, sizeof(frame), qid, chan, &token))
        dropped.sent(*entry, tid, token, now);
}

static bool
iwx_awdl_peer_addr_invalid(const struct iwx_softc *sc, const uint8_t *addr)
{
    if (!addr || IEEE80211_IS_MULTICAST(addr) ||
        IEEE80211_ADDR_EQ(addr, iwx_awdl_zero_addr))
        return true;
    const struct ieee80211com *ic = &sc->sc_ic;
    if (IEEE80211_ADDR_EQ(addr, ic->ic_myaddr))
        return true;
    if (ic->ic_awdl_addr_gen && IEEE80211_ADDR_EQ(addr, ic->ic_awdl_addr))
        return true;
    if (ic->ic_bss && IEEE80211_ADDR_EQ(addr, ic->ic_bss->ni_macaddr))
        return true;
    return false;
}

void ItlIwx::
iwx_awdl_peer_cache(struct ieee80211com *ic, uint32_t op, const uint8_t *peer,
    int ampduParam)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
    if (iwx_awdl_peer_addr_invalid(sc, peer))
        return;
    if (!sc->sc_use_mld_api) {
        if ((op == 0 || op == 6) && ampduParam >= 0)
            if (auto *p = iwx_legacy_reserve(sc, peer)) {
                p->ampdu_param = ampduParam;
                memcpy(&p->ht, peer + 8, sizeof(p->ht));
                const auto *vht = reinterpret_cast<const ieee80211_ie_vhtcap *>(peer + 38);
                p->vht = {};
                if (peer[37] && vht->ie == IEEE80211_ELEMID_VHT_CAP && vht->len == sizeof(*vht) - 2)
                    p->vht = *vht;
                p->tlc_dirty = true;
                ++p->caps_revision;
                task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            }
        if (op == 2)
            if (auto *p = iwx_legacy_peer_find(sc, peer)) {
                p->legacy_ba_remove = 1;
                for (auto &r : p->requests) {
                    ++r.revision;
                    r.awdl_ba_pending = r.awdl_ba_reply_pending = 0;
                }
                task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            }
        return;
    }
    if (op == 2) {
        const uint64_t nowUs = iwx_uptime_us();
        uint32_t peerRequests = 0;
        for (uint32_t mask = sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending; mask; mask &= mask - 1) {
            const unsigned i = __builtin_ctz(mask);
            if (IEEE80211_ADDR_EQ(sc->sc_awdl_ba_requests[i].peer, peer))
                peerRequests |= 1U << i;
        }
        const bool primaryActive = sc->sc_awdl_peer_added &&
            IEEE80211_ADDR_EQ(sc->sc_awdl_peer_addr, peer) &&
            ((sc->sc_awdl_primary_use_us && nowUs - sc->sc_awdl_primary_use_us < 6000000ULL) ||
             peerRequests ||
             (sc->sc_awdl_peer_qid >= 0 && sc->txq[sc->sc_awdl_peer_qid].queued) ||
             (sc->sc_awdl_peer_llw_qid >= 0 && sc->txq[sc->sc_awdl_peer_llw_qid].queued) ||
             (sc->sc_awdl_peer_mgmt_qid >= 0 && sc->txq[sc->sc_awdl_peer_mgmt_qid].queued));
        for (auto &other : sc->sc_awdl_secondary) {
            if (!other.used || !IEEE80211_ADDR_EQ(other.addr, peer))
                continue;
            if (peerRequests || nowUs - other.last_use_us < 6000000ULL ||
                (other.data_qid >= 0 && sc->txq[other.data_qid].queued) ||
                (other.llw_qid >= 0 && sc->txq[other.llw_qid].queued) ||
                (other.mgmt_qid >= 0 && sc->txq[other.mgmt_qid].queued))
                return;
            other.remove = true;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        }
        if (primaryActive)
            return;
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, peer)) {
            memset(sc->sc_awdl_peer_ampdu_addr, 0, IEEE80211_ADDR_LEN);
            sc->sc_awdl_peer_cache_wipes++;
            if (sc->sc_pcitag)
                sc->sc_pcitag->setProperty("AWDLPeerCacheCapsWipes",
                    sc->sc_awdl_peer_cache_wipes, 32);
        }
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, peer))
            memset(sc->sc_awdl_peer_target, 0, IEEE80211_ADDR_LEN);
        sc->sc_awdl_ba_pending &= ~peerRequests;
        sc->sc_awdl_ba_reply_pending &= ~peerRequests;
        if (iwx_awdl_listener_is_up(sc) && (sc->sc_awdl_peer_busy ||
            (sc->sc_awdl_peer_added && IEEE80211_ADDR_EQ(sc->sc_awdl_peer_addr, peer))))
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    } else if (op == 0 || op == 6) {
        if (sc->sc_listener_go && iwx_awdl_multipeer_enabled() &&
            sc->sc_capa_num_stations > IWX_AWDL_SECONDARY_STA_ID) {
            if (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, zero) &&
                !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, peer))
                return;
            for (const auto &other : sc->sc_awdl_secondary)
                if (other.used && IEEE80211_ADDR_EQ(other.addr, peer))
                    return;
        }
        if (ampduParam >= 0) {
            struct ieee80211_ie_htcap ht;
            memcpy(&ht, peer + 8, sizeof(ht));
            // WCL peer cache: the VHT IE follows the HT IE and VHT-present byte.
            const auto *vht = reinterpret_cast<const struct ieee80211_ie_vhtcap *>(peer + 38);
            struct ieee80211_ie_vhtcap vhtCaps = {};
            if (peer[37] && vht->ie == IEEE80211_ELEMID_VHT_CAP && vht->len == sizeof(*vht) - 2)
                vhtCaps = *vht;
            const bool hePresent = peer[52] != 0;
            if (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, peer) ||
                memcmp(&sc->sc_awdl_peer_ht, &ht, sizeof(ht)) ||
                memcmp(&sc->sc_awdl_peer_vht, &vhtCaps, sizeof(vhtCaps)) ||
                sc->sc_awdl_peer_he != hePresent) {
                sc->sc_awdl_peer_sta_config_dirty = true;
                sc->sc_awdl_peer_tlc_configured = 0;
                IEEE80211_ADDR_COPY(sc->sc_awdl_peer_ampdu_addr, peer);
                sc->sc_awdl_peer_ht = ht;
                sc->sc_awdl_peer_vht = vhtCaps;
                sc->sc_awdl_peer_he = hePresent;
            }
        }
        if (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, peer))
            IEEE80211_ADDR_COPY(sc->sc_awdl_peer_target, peer);
        sc->sc_awdl_peer_error = 0;
        if (iwx_awdl_listener_is_up(sc))
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    }
}

int ItlIwx::
iwx_awdl_key(struct ieee80211com *ic, const uint8_t *addr, uint8_t kid,
    const uint8_t *keydata, uint8_t keylen, uint32_t flags, uint64_t rsc, int remove)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    if (!addr || kid >= IEEE80211_GROUP_NKID || kid > 3)
        return EINVAL;
    struct iwx_awdl_key *slot = NULL;
    for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
        struct iwx_awdl_key *entry = &sc->sc_awdl_keys[i];
        if (entry->valid && entry->key.k_id == kid && IEEE80211_ADDR_EQ(entry->addr, addr) &&
            (entry->flags & IEEE80211_AWDL_KEY_GROUP) == (flags & IEEE80211_AWDL_KEY_GROUP) &&
            (entry->flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX)) ==
                (flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX))) {
            slot = entry;
            break;
        }
        if (!slot && !entry->valid)
            slot = entry;
    }
    if (remove) {
        for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
            struct iwx_awdl_key *entry = &sc->sc_awdl_keys[i];
            if (!entry->valid || entry->key.k_id != kid || !IEEE80211_ADDR_EQ(entry->addr, addr) ||
                (entry->flags & IEEE80211_AWDL_KEY_GROUP) != (flags & IEEE80211_AWDL_KEY_GROUP))
                continue;
            uint32_t directions = flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX);
            if (directions && !(entry->flags & directions))
                continue;
            ieee80211_ccmp_delete_key(ic, &entry->key);
            explicit_bzero(entry, sizeof(*entry));
        }
        return 0;
    }
    if (!keydata || keylen != 16 || !(flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX)))
        return EINVAL;
    if (!slot || (slot->valid && (!IEEE80211_ADDR_EQ(slot->addr, addr) || slot->key.k_id != kid)))
        return ENOSPC;
    if (slot->valid)
        ieee80211_ccmp_delete_key(ic, &slot->key);
    explicit_bzero(slot, sizeof(*slot));
    slot->key.k_id = kid;
    slot->key.k_cipher = IEEE80211_CIPHER_CCMP;
    slot->key.k_flags = IEEE80211_KEY_SWCRYPTO;
    if (flags & IEEE80211_AWDL_KEY_GROUP)
        slot->key.k_flags |= IEEE80211_KEY_GROUP;
    slot->key.k_len = keylen;
    memcpy(slot->key.k_key, keydata, keylen);
    slot->key.k_tsc = 0;
    for (int tid = 0; tid < IEEE80211_NUM_TID; tid++)
        slot->key.k_rsc[tid] = rsc;
    int err = ieee80211_ccmp_set_key(ic, &slot->key);
    if (err) {
        explicit_bzero(slot, sizeof(*slot));
        return err;
    }
    IEEE80211_ADDR_COPY(slot->addr, addr);
    slot->flags = flags;
    slot->valid = 1;
    return 0;
}

int ItlIwx::
iwx_awdl_crypto(struct ieee80211com *ic, mbuf_t *mp, int tx)
{
    if (!mp || !*mp || mbuf_pkthdr_len(*mp) < sizeof(struct ieee80211_frame))
        return EINVAL;
    struct ieee80211_frame *wh = mtod(*mp, struct ieee80211_frame *);
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    if ((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) != IEEE80211_FC0_TYPE_DATA)
        return 0;
    const int protected_frame = (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) != 0;
    if (sc->sc_awdl_encryption_type == 0 && !protected_frame)
        return 0;
    if (!tx && !protected_frame)
        return 0;
    if (sc->sc_awdl_encryption_type != 5)
        return ENOTSUP;
    const int group = IEEE80211_IS_MULTICAST(wh->i_addr1);
    uint8_t kid = 0;
    if (!tx) {
        const int hdrlen = ieee80211_get_hdrlen(wh);
        if (mbuf_pkthdr_len(*mp) < hdrlen + IEEE80211_CCMP_HDRLEN)
            return EINVAL;
        const uint8_t *iv = (const uint8_t *)wh + hdrlen;
        kid = iv[3] >> 6;
    }
    struct iwx_awdl_key *match = NULL;
    for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
        struct iwx_awdl_key *entry = &sc->sc_awdl_keys[i];
        if (!entry->valid || (entry->flags & IEEE80211_AWDL_KEY_GROUP) != (group ? IEEE80211_AWDL_KEY_GROUP : 0) ||
            !(entry->flags & (tx ? IEEE80211_AWDL_KEY_TX : IEEE80211_AWDL_KEY_RX)) ||
            (!tx && entry->key.k_id != kid))
            continue;
        const uint8_t *peer = tx ? wh->i_addr1 : wh->i_addr2;
        static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
        if (IEEE80211_ADDR_EQ(entry->addr, peer) || IEEE80211_ADDR_EQ(entry->addr, wh->i_addr3) ||
            (group && IEEE80211_ADDR_EQ(entry->addr, zero))) {
            match = entry;
            if (IEEE80211_ADDR_EQ(entry->addr, peer))
                break;
        }
    }
    if (!match)
        return ENOENT;
    if (tx) {
        if (protected_frame)
            return EALREADY;
        wh->i_fc[1] |= IEEE80211_FC1_PROTECTED;
        *mp = ieee80211_ccmp_encrypt(ic, *mp, &match->key);
    } else {
        *mp = ieee80211_ccmp_decrypt(ic, *mp, &match->key);
    }
    return *mp ? 0 : EIO;
}

int ItlIwx::
iwx_awdl_set_encryption(struct ieee80211com *ic, uint32_t type)
{
    if (type != 0 && type != 5)
        return ENOTSUP;
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    sc->sc_awdl_encryption_type = type;
    return 0;
}

int ItlIwx::
iwx_awdl_update_low_latency(struct iwx_softc *sc)
{
    if (!sc->sc_use_mld_api || (!iwx_awdl_listener_is_up(sc) && !iwx_awdl_listener_setting_up(sc)))
        return 0;
    const int generation = sc->sc_generation;
    const bool lowLatency = iwx_awdl_go_want_low_latency(sc, iwx_uptime_us());
    struct iwx_mac_low_latency_cmd lowLatencyCmd = {};
    lowLatencyCmd.mac_id = htole32(IWX_LISTENER_MAC_ID);
    lowLatencyCmd.low_latency_rx = lowLatency;
    lowLatencyCmd.low_latency_tx = lowLatency;
    int err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_LOW_LATENCY_CMD),
        0, sizeof(lowLatencyCmd), &lowLatencyCmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        return err;
    sc->sc_awdl_go_low_latency = lowLatency;
    sc->sc_pcitag->setProperty("AWDLLowLatency", lowLatency);
    return 0;
}

int ItlIwx::
iwx_awdl_set_low_latency(struct ieee80211com *ic, int active)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    const uint8_t previous = sc->sc_awdl_low_latency;
    if (previous == (active != 0))
        return 0;
    if (iwx_awdl_listener_setting_up(sc))
        return EBUSY;
    const int generation = sc->sc_generation;
    sc->sc_awdl_low_latency = active != 0;
    int err = that->iwx_awdl_update_low_latency(sc);
    if (!err && !active) {
        sc->sc_awdl_peer_llw_error = 0;
        sc->sc_awdl_peer_llw_requested = false;
    }
    if (err) {
        sc->sc_awdl_low_latency = previous;
        if (generation != sc->sc_generation)
            return ENXIO;
        int rollbackErr = that->iwx_awdl_update_low_latency(sc);
        if (rollbackErr)
            DPRINTFN(1, ("Failed to restore AWDL low-latency state: %d\n", rollbackErr));
    }
    return err;
}

void ItlIwx::
iwx_awdl_clear_keys(struct iwx_softc *sc)
{
    for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
        struct iwx_awdl_key *entry = &sc->sc_awdl_keys[i];
        if (entry->valid)
            ieee80211_ccmp_delete_key(&sc->sc_ic, &entry->key);
        explicit_bzero(entry, sizeof(*entry));
    }
}

/*
 * Receive Block Ack on pre-MLD firmware, after AirportIntel (kaixi2004, GPL-2.0) and ForbiddenItlwm: the AWDL peer
 * is a firmware station of its own (LINK type, bound to the listener MAC), and the session is ADD_STA MODIFY with
 * ADD_BA_TID. The phone's ADDBA is answered only once the firmware has taken the session, from the listener's
 * management queue. The host does no reordering; the firmware only keeps the scoreboard and acknowledges.
 * Anything that fails ends the attempts for this firmware run and answers REFUSED, so the phone falls back to
 * single frames, which is what happens without this flag.
 */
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
    int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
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

// ForbiddenItlwm: negotiate TID 0 on the listener before enabling its peer queue.
static constexpr unsigned kLegacyTxBaWindow = 64;
// ForbiddenItlwm awdlPeerTxCap: a peer whose ADDBA answer names a window under 64 gets
// at most that many frames outstanding, anything else gets kAwdlCoexBaTxQueuedMax. On MLD
// the firmware owns the TX ADDBA, so the answer's window never reaches us and the default
// is what applies.
static constexpr unsigned kAwdlCoexBaTxQueuedMax = 128;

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
    uint8_t frame[sizeof(ieee80211_frame) + 9] = {};
    auto *wh = reinterpret_cast<ieee80211_frame *>(frame);
    wh->i_fc[0] = IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_ACTION;
    IEEE80211_ADDR_COPY(wh->i_addr1, p.legacy_ba_peer);
    IEEE80211_ADDR_COPY(wh->i_addr2, ic->ic_awdl_addr);
    IEEE80211_ADDR_COPY(wh->i_addr3, itlAWDLBssid(ic));
    LE_WRITE_2(wh->i_seq, (ic->ic_awdl_ba_resp_seq++ & 0xfff) << 4);
    auto *body = reinterpret_cast<uint8_t *>(wh + 1);
    body[0] = IEEE80211_CATEG_BA;
    body[1] = IEEE80211_ACTION_ADDBA_REQ;
    body[2] = ++p.legacy_tx_ba_token;
    p.legacy_tx_amsdu_agreed = false;
    const unsigned amsdu = iwx_awdl_tx_amsdu_enabled() ? 1 : 0;
    LE_WRITE_2(body + 3, (kLegacyTxBaWindow << 6) | 2 | amsdu);
    LE_WRITE_2(body + 7, p.sequence << 4);
    if (iwx_awdl_tx_frame(sc, frame, sizeof(frame), sc->sc_aux_roc_qid, sc->sc_listener_chan) == 0) {
        p.legacy_tx_ba = LegacyTxBa::Waiting;
        p.legacy_tx_ba_retry_us = now + 1000000;
    }
}

void ItlIwx::
iwx_legacy_tx_ba_rx(struct iwx_softc *sc, struct iwx_legacy_peer &p, const struct ieee80211_frame *wh, size_t len, uint8_t chan)
{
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
        if (LE_READ_2(body + 3) != IEEE80211_STATUS_SUCCESS || !(params & 2)) {
            p.legacy_tx_ba = LegacyTxBa::Idle;
            p.legacy_tx_ba_retry_us = iwx_uptime_us() + 20000000;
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
            iwx_awdl_listener_refit(sc);
            if (generation != sc->sc_generation)
                return ENXIO;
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
        p.legacy_tx_amsdu_limit = 0;
        p.legacy_tx_amsdu_agreed = false;
        return iwx_rs_init(sc, reinterpret_cast<iwx_node *>(sc->sc_ic.ic_bss), true, true, p.station);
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
    if (p.legacy_ba_remove && !r.awdl_ba_pending) {
        /* macOS dropped the peer from its cache: the station goes, and the filter returns to what it was. */
        p.legacy_ba_remove = 0;
        sc->sc_awdl_peer_busy = 1;
        p.legacy_ba_stage = 6;
        err = p.legacy_ba_peer_added ? iwx_legacy_ba_peer_remove(sc, p) : 0;
        if (!err) p.used = false;
        if (generation != sc->sc_generation)
            return;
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
                if (!p.legacy_ba_tids)
                    iwx_awdl_listener_refit(sc);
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
            p.legacy_ba_ba_status = status;
            if (generation != sc->sc_generation)
                return;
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
        /* With a session open the filter drops promiscuous mode (see iwx_awdl_listener_refit). */
        p.legacy_ba_stage = 4;
        iwx_awdl_listener_refit(sc);
        if (generation != sc->sc_generation)
            return;
        r.awdl_ba_pending = 0;
        goto answer;
    failed:
        /* The peer station goes too, and nothing more is tried until the firmware restarts. */
        p.legacy_ba_quarantine = generation;
        p.legacy_ba_refused++;
        r.awdl_ba_pending = 0;
        if (p.legacy_ba_peer_added) {
            const bool hadSessions = p.legacy_ba_tids != 0;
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
                if (hadSessions)
                    iwx_awdl_listener_refit(sc);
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
    int err = iwx_flush_sta_tids(sc, sta, 0xffff);
    if (err || generation != sc->sc_generation)
        return err ? err : ENXIO;
    for (unsigned i = 0; i < nitems(queues); i++) {
        int &qid = *queues[i];
        if (qid < 0)
            continue;
        if (sc->txq[qid].queued)
            return EBUSY;
        err = iwx_mld_queue_cmd(sc, 1U << sta, tids[i], 1, 0, 0, 0, nullptr, nullptr);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
        iwx_free_tx_ring(sc, &sc->txq[qid]);
        qid = -1;
    }
    struct iwx_mld_mvm_remove_sta_cmd cmd = {};
    cmd.sta_id = htole32(sta);
    err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
        IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
    if (err || generation != sc->sc_generation)
        return err ? err : ENXIO;
    peer = {};
    if (!iwx_awdl_listener_refitting(sc)) {
        err = iwx_awdl_mld_sync_promisc(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }
    return err;
}

int ItlIwx::
iwx_awdl_configure_tlc(struct iwx_softc *sc, uint32_t staMask, uint8_t staId, uint8_t phyId,
    const struct ieee80211_ie_htcap *ht, const struct ieee80211_ie_vhtcap *vht, uint16_t maxMpduLen,
    bool peerHe)
{
    const int version = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD);
    if (version > 4 && version != 6 && version != IWX_FW_CMD_VER_UNKNOWN)
        return ENOTSUP;

    struct iwx_tlc_config_cmd_v4 tlc = {};
    tlc.sta_id = staId;
    const uint8_t txAnt = iwx_fw_valid_tx_ant(sc);
    const bool peerVht = vht && vht->ie;
    const uint32_t caps = peerVht ? le32toh(vht->vht_cap_info) : 0;
    const uint16_t htCaps = ht ? le16toh(ht->hc_cap) : 0;
    const auto *phy = sc->sc_use_mld_api ? &sc->sc_listener_phy :
        &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    const auto phyWidth = phy->mld_width;
    const auto peerWidth = caps & IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_MASK;
    uint8_t width = IWX_TLC_MNG_CH_WIDTH_20MHZ;
    if (peerVht && (phyWidth == IEEE80211_CHAN_WIDTH_80 ||
        phyWidth == IEEE80211_CHAN_WIDTH_160)) {
        width = IWX_TLC_MNG_CH_WIDTH_80MHZ;
        if (phyWidth == IEEE80211_CHAN_WIDTH_160 &&
            (peerWidth == IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_160MHZ ||
             peerWidth == IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_160_80P80MHZ))
            width = IWX_TLC_MNG_CH_WIDTH_160MHZ;
    } else if ((htCaps & IEEE80211_HTCAP_CBW20_40) &&
        (phyWidth == IEEE80211_CHAN_WIDTH_40 || phyWidth == IEEE80211_CHAN_WIDTH_80 ||
         phyWidth == IEEE80211_CHAN_WIDTH_160)) {
        width = IWX_TLC_MNG_CH_WIDTH_40MHZ;
    }
    tlc.max_ch_width = width;
    tlc.mode = peerVht ? IWX_TLC_MNG_MODE_VHT :
        ht ? IWX_TLC_MNG_MODE_HT : IWX_TLC_MNG_MODE_NON_HT;
    tlc.max_mpdu_len = htole16(maxMpduLen);
    if ((htCaps & IEEE80211_HTCAP_LDPC) || (caps & IEEE80211_VHTCAP_RXLDPC))
        tlc.flags |= htole16(IWX_TLC_MNG_CFG_FLAGS_LDPC_MSK);
    tlc.chains = ((txAnt & IWX_ANT_A) ? IWX_TLC_MNG_CHAIN_A_MSK : 0) |
        ((txAnt & IWX_ANT_B) ? IWX_TLC_MNG_CHAIN_B_MSK : 0);
    if (htCaps & IEEE80211_HTCAP_SGI20)
        tlc.sgi_ch_width_supp |= 1 << IWX_TLC_MNG_CH_WIDTH_20MHZ;
    if (htCaps & IEEE80211_HTCAP_SGI40)
        tlc.sgi_ch_width_supp |= 1 << IWX_TLC_MNG_CH_WIDTH_40MHZ;
    if (caps & IEEE80211_VHTCAP_SHORT_GI_80)
        tlc.sgi_ch_width_supp |= 1 << IWX_TLC_MNG_CH_WIDTH_80MHZ;
    if (caps & IEEE80211_VHTCAP_SHORT_GI_160)
        tlc.sgi_ch_width_supp |= 1 << IWX_TLC_MNG_CH_WIDTH_160MHZ;
    // The peer cache has no legacy rate set. Allow full OFDM fallback (6..54 Mbps).
    tlc.non_ht_rates = htole16(0x0ff0 |
        (phy->channel && IEEE80211_IS_CHAN_2GHZ(phy->channel) ? 0x000f : 0));
    const unsigned streams = MIN((unsigned)iwx_num_of_ant(txAnt), (unsigned)IWX_TLC_NSS_MAX);
    const uint16_t rxMcs = peerVht ? le16toh(vht->supp_mcs.rx_mcs_map) : 0;
    const uint16_t txMcs = le16toh(sc->sc_ic.ic_vht_tx_mcs_map);
    const bool peerVht2ss = peerVht && (((rxMcs >> 2) & 3) != IEEE80211_VHT_MCS_NOT_SUPPORTED);
    const bool peerHt2ss = ht && ht->hc_mcsset[1] != 0;
    for (unsigned nss = 0; nss < streams; nss++) {
        // Two-stream rates only on cards that actually advertise 2 streams (AX101 has 1).
        if (nss && !sc->sc_ic.ic_sup_mcs[1])
            break;
        // Peer cache often leaves HT SMPS bits zero even for 2x2 Apple peers;
        // enable NSS=2 whenever peer VHT/HT advertises 2 streams.
        if (nss && !peerVht2ss && !peerHt2ss && ht && !(htCaps & IEEE80211_HTCAP_SMPS_MASK))
            break;
        if (!peerVht) {
            if (ht)
                tlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_80] =
                    htole16(ht->hc_mcsset[nss] & sc->sc_ic.ic_sup_mcs[nss]);
            continue;
        }
        const unsigned rx = (rxMcs >> (2 * nss)) & 3;
        const unsigned tx = (txMcs >> (2 * nss)) & 3;
        if (MAX(rx, tx) == IEEE80211_VHT_MCS_NOT_SUPPORTED)
            continue;
        const unsigned mcs = MIN(rx, tx);
        uint16_t vhtRates = static_cast<uint16_t>((1U << (8 + mcs)) - 1);
        if (width == IWX_TLC_MNG_CH_WIDTH_20MHZ)
            vhtRates &= 0x01ff;
        tlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_80] = htole16(vhtRates);
        if (width == IWX_TLC_MNG_CH_WIDTH_160MHZ)
            tlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_160] = htole16(vhtRates);
    }
    // 5 GHz MLD IBSS supports full 4-layer HE (MCS 0..11 with LDPC, unmasked 0x0fff as verified
    // on BE200 FW92 at 52 MB/s in e78167bd). Unverified HE auto-demotes to VHT on repeated
    // unacked TX failures or low-rate/narrow-BW TLC updates.
    const bool tryHe = sc->sc_use_mld_api && sc->sc_listener_ibss && peerHe &&
        !sc->sc_awdl_he_disabled && peerVht &&
        (tlc.flags & htole16(IWX_TLC_MNG_CFG_FLAGS_LDPC_MSK)) &&
        phy->channel && !IEEE80211_IS_CHAN_2GHZ(phy->channel);
    if (sc->sc_pcitag) {
        // What this TLC configuration was actually built from. A peer-cache op 2
        // clears sc_awdl_peer_ampdu_addr, which silently turns every later call
        // into a capability-less NON_HT configuration.
        char caps[160];
        snprintf(caps, sizeof(caps),
            "sta=%u ver=%d ht=%d vht=%d he=%d max_mpdu=%u width=%u flags=0x%x tryHe=%d",
            staId, version, ht ? 1 : 0, peerVht ? 1 : 0, peerHe ? 1 : 0, maxMpduLen,
            width, le16toh(tlc.flags), tryHe ? 1 : 0);
        sc->sc_pcitag->setProperty("AWDLTlcCaps", caps);
    }
    const auto localHeMcsMask = [&](unsigned nss, bool bw160) -> uint16_t {
        const uint16_t map = le16toh(bw160 ? sc->sc_ic.ic_he_mcs_nss_supp.tx_mcs_160 :
            sc->sc_ic.ic_he_mcs_nss_supp.tx_mcs_80);
        const unsigned code = (map >> (2 * nss)) & 3;
        if (code == IEEE80211_HE_MCS_SUPPORT_0_7) return 0x00ff;
        if (code == IEEE80211_HE_MCS_SUPPORT_0_9) return 0x03ff;
        if (code == IEEE80211_HE_MCS_SUPPORT_0_11) return 0x0fff;
        return bw160 ? 0 : 0x0fff;
    };
    const auto recordTlcReq = [&](uint8_t ver, const void *buf, size_t sz) {
        sc->sc_tlc_req_len = static_cast<uint8_t>(MIN(sz, sizeof(sc->sc_tlc_req)));
        sc->sc_tlc_req_ver = ver;
        memcpy(sc->sc_tlc_req, buf, sc->sc_tlc_req_len);
    };
    if (staId == IWX_AWDL_PEER_STA_ID && !tryHe)
        sc->sc_awdl_he_active = false;
    if (version < 4 || version == IWX_FW_CMD_VER_UNKNOWN) {
        struct iwl_tlc_config_cmd_v3 tlcV3 = {
            .sta_id = tlc.sta_id,
            .max_ch_width = tlc.max_ch_width,
            .mode = tlc.mode,
            .chains = tlc.chains,
            .amsdu = tlc.mode != IWX_TLC_MNG_MODE_NON_HT && tlc.max_mpdu_len != 0,
            .flags = tlc.flags,
            .non_ht_rates = tlc.non_ht_rates,
            .ht_rates[0][0] = tlc.ht_rates[0][0],
            .ht_rates[0][1] = tlc.ht_rates[0][1],
            .ht_rates[1][0] = tlc.ht_rates[1][0],
            .ht_rates[1][1] = tlc.ht_rates[1][1],
            .sgi_ch_width_supp = tlc.sgi_ch_width_supp,
            .max_mpdu_len = tlc.max_mpdu_len,
        };
        uint16_t cmdSize = sizeof(tlcV3);
        if (version == IWX_FW_CMD_VER_UNKNOWN || version < 3)
            cmdSize -= 4;
        recordTlcReq(version == IWX_FW_CMD_VER_UNKNOWN ? 2 : static_cast<uint8_t>(version),
            &tlcV3, cmdSize);
        return iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
            IWX_TLC_MNG_CONFIG_CMD), IWX_CMD_ASYNC, cmdSize, &tlcV3);
    }
    if (version == 4) {
        if (tryHe) {
            struct iwx_tlc_config_cmd_v4 heTlc = tlc;
            heTlc.mode = IWX_TLC_MNG_MODE_HE;
            /* HE uses 0.8/1.6/3.2us GI; HT/VHT SGI bits must be 0 in HE mode (see iwx_rs_init). */
            heTlc.sgi_ch_width_supp = 0;
            for (unsigned nss = 0; nss < streams; nss++) {
                if (tlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_80])
                    heTlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_80] = htole16(localHeMcsMask(nss, false));
                if (width == IWX_TLC_MNG_CH_WIDTH_160MHZ &&
                    tlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_160])
                    heTlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_160] = htole16(localHeMcsMask(nss, true));
            }
            sc->sc_awdl_he_active = true;
            recordTlcReq(4, &heTlc, sizeof(heTlc));
            const int heErr = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
                IWX_TLC_MNG_CONFIG_CMD), 0, sizeof(heTlc), &heTlc);
            if (heErr == 0 && !sc->sc_awdl_he_disabled) {
                if (sc->sc_pcitag)
                    sc->sc_pcitag->setProperty("AWDLHeState", "active-v4");
                XYLog("AWDL TLC v4 sta=%u mode=HE width=%u flags=0x%x max_mpdu=%u\n",
                      staId, width, le16toh(heTlc.flags), maxMpduLen);
                return 0;
            }
            iwx_awdl_he_disable(sc, iwx_uptime_us());
            if (staId == IWX_AWDL_PEER_STA_ID) {
                sc->sc_awdl_peer_sta_config_dirty = true;
                task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            }
            if (sc->sc_pcitag)
                sc->sc_pcitag->setProperty("AWDLHeState", "fallback-v4");
            XYLog("AWDL TLC v4 HE fallback to VHT sta=%u err=%d\n", staId, heErr);
        }
        recordTlcReq(4, &tlc, sizeof(tlc));
        return iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
            IWX_TLC_MNG_CONFIG_CMD), 0, sizeof(tlc), &tlc);
    }

    struct iwx_tlc_config_cmd_v6 mldTlc = {};
    mldTlc.sta_mask = htole32(staMask);
    mldTlc.phy_id = htole32(phyId);
    mldTlc.max_ch_width = tlc.max_ch_width;
    mldTlc.mode = tlc.mode;
    mldTlc.chains = tlc.chains;
    mldTlc.sgi_ch_width_supp = tlc.sgi_ch_width_supp;
    mldTlc.flags = tlc.flags;
    mldTlc.non_ht_rates = tlc.non_ht_rates;
    mldTlc.max_mpdu_len = tlc.max_mpdu_len;
    mldTlc.max_tx_op = tlc.max_tx_op;
    for (unsigned nss = 0; nss < IWX_TLC_NSS_MAX; nss++)
        for (unsigned bw = 0; bw < IWX_TLC_MCS_PER_BW_NUM_V4; bw++)
            mldTlc.ht_rates[nss][bw] = htole32(le16toh(tlc.ht_rates[nss][bw]));

    if (tryHe) {
        struct iwx_tlc_config_cmd_v6 heTlc = mldTlc;
        heTlc.mode = IWX_TLC_MNG_MODE_HE;
        heTlc.sgi_ch_width_supp = 0;
        for (unsigned nss = 0; nss < streams; nss++) {
            if (mldTlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_80])
                heTlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_80] = htole32(localHeMcsMask(nss, false));
            if (width == IWX_TLC_MNG_CH_WIDTH_160MHZ &&
                mldTlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_160])
                heTlc.ht_rates[nss][IWX_TLC_MCS_PER_BW_160] = htole32(localHeMcsMask(nss, true));
        }
        sc->sc_awdl_he_active = true;
        recordTlcReq(6, &heTlc, sizeof(heTlc));
        const int heErr = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
            IWX_TLC_MNG_CONFIG_CMD), 0, sizeof(heTlc), &heTlc);
        if (heErr == 0 && !sc->sc_awdl_he_disabled) {
            if (sc->sc_pcitag)
                sc->sc_pcitag->setProperty("AWDLHeState", "active-v6");
            XYLog("AWDL TLC v6 sta=%u mode=HE width=%u flags=0x%x max_mpdu=%u\n",
                  staId, width, le16toh(heTlc.flags), maxMpduLen);
            return 0;
        }
        iwx_awdl_he_disable(sc, iwx_uptime_us());
        if (staId == IWX_AWDL_PEER_STA_ID) {
            sc->sc_awdl_peer_sta_config_dirty = true;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        }
        if (sc->sc_pcitag)
            sc->sc_pcitag->setProperty("AWDLHeState", "fallback-v6");
        XYLog("AWDL TLC v6 HE fallback to VHT sta=%u err=%d\n", staId, heErr);
    }
    recordTlcReq(6, &mldTlc, sizeof(mldTlc));
    return iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
        IWX_TLC_MNG_CONFIG_CMD), 0, sizeof(mldTlc), &mldTlc);
}

static void
iwx_awdl_peer_retry_schedule(struct iwx_softc *sc, uint64_t &retryUs, int error)
{
    if (!error) {
        retryUs = 0;
        return;
    }
    switch (error) {
    case EAGAIN:
    case EBUSY:
    case EIO:
    case ETIMEDOUT:
    case ENOMEM:
    case ENOSPC:
        break;
    default:
        retryUs = 0;
        return;
    }
    const uint64_t due = iwx_uptime_us() + 1000000;
    if (!retryUs || due < retryUs)
        retryUs = due;
    if (sc->sc_ic.ic_if.if_flags & IFF_UP)
        sc->sc_ic.ic_if.if_timer = 1;
}

static bool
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
        const int qid = iwx_tvqm_enable_txq(sc, tids[i], 0, IWX_DEFAULT_QUEUE_SIZE, sta);
        iwx_nic_unlock(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (qid < 0)
            return -qid;
        *queues[i] = qid;
    }
    return 0;
}

int ItlIwx::
iwx_awdl_secondary_txq(struct iwx_softc *sc, const uint8_t *addr, bool data, bool lowLatency)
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
            peer.last_use_us = now;
            if (peer.paused || peer.remove)
                return -EINPROGRESS;
            peer.llw_requested |= lowLatency;
            const int qid = data ? (lowLatency ? peer.llw_qid : peer.data_qid) : peer.mgmt_qid;
            if (qid >= 0)
                return qid;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            return -EINPROGRESS;
        } else if (now - peer.last_use_us > 10000000 &&
            (peer.data_qid < 0 || !sc->txq[peer.data_qid].queued) &&
            (peer.llw_qid < 0 || !sc->txq[peer.llw_qid].queued) &&
            (peer.mgmt_qid < 0 || !sc->txq[peer.mgmt_qid].queued)) {
            peer.remove = true;
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        }
    }
    if (freePeer) {
        freePeer->used = true;
        freePeer->data_qid = freePeer->llw_qid = freePeer->mgmt_qid = -1;
        freePeer->llw_requested = lowLatency;
        freePeer->tlc_configured = freePeer->rate_ready = freePeer->llw_rate_ready = 0;
        freePeer->retry_us = 0;
        freePeer->last_use_us = now;
        IEEE80211_ADDR_COPY(freePeer->addr, addr);
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    }
    return -EINPROGRESS;
}

void
ItlIwx::
iwx_awdl_peer_task(void *arg)
{
    struct iwx_softc *sc = static_cast<struct iwx_softc *>(arg);
    ItlIwx *that = container_of(sc, ItlIwx, com);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_awdl_peer_task(arg0);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    if (!sc->sc_use_mld_api) {
        if (iwx_awdl_legacy_ba_enabled()) {
            for (auto &p : sc->sc_legacy_peers) {
                if (!p.used || p.generation != sc->sc_generation)
                    continue;
                for (int tid = IWX_MAX_TID_COUNT - 1; tid >= 0 && p.used; --tid)
                    that->iwx_legacy_ba_step(sc, p, p.requests[tid]);
                if (p.used && p.generation == sc->sc_generation)
                    that->iwx_legacy_tx_ba_step(sc, p);
            }
        }
        return;
    }
    if (sc->sc_awdl_peer_busy || iwx_awdl_listener_refitting(sc) || sc->sc_listener_stop_pending ||
        !iwx_awdl_listener_is_up(sc) ||
        (sc->sc_ic.ic_state != IEEE80211_S_RUN && !iwx_awdl_standalone_roc(sc)) ||
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SHUTDOWN |
                         IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        iwx_awdl_peer_retry_pending(sc);
        return;
    }

    const int generation = sc->sc_generation;
    that->iwx_awdl_listener_refit(sc);
    if (generation != sc->sc_generation || iwx_awdl_listener_refitting(sc) ||
        sc->sc_listener_stop_pending ||
        !iwx_awdl_listener_is_up(sc) || !sc->sc_listener_chan ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        iwx_awdl_peer_retry_pending(sc);
        return;
    }

    sc->sc_awdl_peer_busy = true;
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (!peer.used || !peer.remove)
            continue;
        const int error = that->iwx_awdl_secondary_update(sc, i);
        if (generation != sc->sc_generation)
            return;
        if (error) {
            iwx_awdl_record_peer(&sc->sc_ic, 3, peer.addr, error);
            iwx_awdl_peer_retry_schedule(sc, peer.retry_us, error);
        }
        if (!iwx_awdl_listener_is_up(sc) || !sc->sc_listener_chan ||
            sc->sc_listener_stop_pending ||
            (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
            sc->sc_awdl_peer_busy = false;
            return;
        }
    }
    uint8_t target[IEEE80211_ADDR_LEN];
    static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
    IEEE80211_ADDR_COPY(target, sc->sc_awdl_peer_target);
    iwx_awdl_record_peer(&sc->sc_ic, 1, target, 0);
    sc->sc_awdl_peer_busy = 1;
    int err = 0;
    bool peerConfigFailed = false;
    auto queuesPending = [sc]() {
        return (sc->sc_awdl_peer_qid >= 0 && sc->txq[sc->sc_awdl_peer_qid].queued) ||
            (sc->sc_awdl_peer_llw_qid >= 0 && sc->txq[sc->sc_awdl_peer_llw_qid].queued) ||
            (sc->sc_awdl_peer_mgmt_qid >= 0 && sc->txq[sc->sc_awdl_peer_mgmt_qid].queued);
    };

    for (uint32_t mask = sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending; mask; mask &= mask - 1) {
        const unsigned i = __builtin_ctz(mask);
        const uint32_t bit = 1U << i;
        const auto &r = sc->sc_awdl_ba_requests[i];
        const unsigned slot = i % (1 + nitems(sc->sc_awdl_secondary));
        if (slot) {
            const auto &other = sc->sc_awdl_secondary[slot - 1];
            if (other.used && !other.remove && IEEE80211_ADDR_EQ(r.peer, other.addr))
                continue;
        } else if (IEEE80211_ADDR_EQ(r.peer, target))
            continue;
        sc->sc_awdl_ba_pending &= ~bit;
        sc->sc_awdl_ba_reply_pending &= ~bit;
        sc->sc_awdl_ba_error = ECANCELED;
    }

    if (sc->sc_awdl_peer_added &&
        !IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_addr)) {
        if (queuesPending()) {
            err = that->iwx_flush_sta_tids(sc, IWX_AWDL_PEER_STA_ID, 0xffff);
            if (generation != sc->sc_generation)
                return;
            if (err || queuesPending()) {
                sc->sc_awdl_peer_error = err ? err : EBUSY;
                iwx_awdl_record_peer(&sc->sc_ic, 3, target, sc->sc_awdl_peer_error);
                goto done;
            }
        }
        // The old queues are drained. A previous transient flush result no
        // longer blocks the frames waiting for this peer.
        sc->sc_awdl_peer_error = 0;
        iwx_awdl_note_dropped(sc, IWX_AWDL_PEER_STA_ID);
        for (int i = 0; i < nitems(sc->sc_rxba_data); i++) {
            struct iwx_rxba_data *rxba = &sc->sc_rxba_data[i];
            if (rxba->baid == IWX_RX_REORDER_DATA_INVALID_BAID ||
                rxba->sta_mask != (1U << IWX_AWDL_PEER_STA_ID))
                continue;
            err = that->iwx_awdl_ba_apply(sc, IWX_AWDL_PEER_STA_ID, rxba->tid, 0, 0, 0);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto failed;
        }
        if (sc->sc_awdl_peer_qid >= 0) {
            err = that->iwx_mld_queue_cmd(sc, 1U << IWX_AWDL_PEER_STA_ID,
                0, 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto failed;
            that->iwx_free_tx_ring(sc, &sc->txq[sc->sc_awdl_peer_qid]);
            sc->sc_awdl_peer_qid = -1;
        }
        if (sc->sc_awdl_peer_mgmt_qid >= 0) {
            err = that->iwx_mld_queue_cmd(sc, 1U << IWX_AWDL_PEER_STA_ID,
                IWX_MGMT_TID, 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto failed;
            that->iwx_free_tx_ring(sc, &sc->txq[sc->sc_awdl_peer_mgmt_qid]);
            sc->sc_awdl_peer_mgmt_qid = -1;
        }
        if (sc->sc_awdl_peer_llw_qid >= 0) {
            err = that->iwx_mld_queue_cmd(sc, 1U << IWX_AWDL_PEER_STA_ID,
                6, 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto failed;
            that->iwx_free_tx_ring(sc, &sc->txq[sc->sc_awdl_peer_llw_qid]);
            sc->sc_awdl_peer_llw_qid = -1;
        }
        struct iwx_mld_mvm_remove_sta_cmd rm = {};
        rm.sta_id = htole32(IWX_AWDL_PEER_STA_ID);
        err = that->iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
            IWX_MLD_STA_REMOVE_CMD), 0, sizeof(rm), &rm);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto failed;
        iwx_awdl_record_peer(&sc->sc_ic, 4, sc->sc_awdl_peer_addr, 0);
        sc->sc_awdl_peer_added = 0;
        sc->sc_awdl_peer_paused = false;
        sc->sc_awdl_peer_tlc_configured = 0;
        sc->sc_awdl_peer_rate_ready = false;
        sc->sc_awdl_peer_llw_rate_ready = false;
        sc->sc_awdl_peer_rate_chan = sc->sc_listener_chan;
        sc->sc_awdl_peer_rate_width = sc->sc_listener_phy.mld_width;
        sc->sc_awdl_peer_tx_seq = 0;
        sc->sc_awdl_peer_llw_tx_seq = 0;
        sc->sc_awdl_primary_use_us = 0;
        memset(sc->sc_awdl_peer_addr, 0, sizeof(sc->sc_awdl_peer_addr));
        if (sc->sc_listener_go) {
            const int filterError = iwx_awdl_mld_sync_promisc(sc);
            if (generation != sc->sc_generation)
                return;
            if (filterError) {
                sc->sc_awdl_peer_error = filterError;
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                goto done;
            }
        }
    }

    if (!iwx_awdl_listener_is_up(sc) || !sc->sc_listener_chan ||
        sc->sc_listener_stop_pending ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        sc->sc_awdl_peer_busy = false;
        return;
    }

    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (!peer.used || peer.remove || (peer.tlc_configured &&
            peer.data_qid >= 0 && peer.mgmt_qid >= 0 &&
            (!peer.llw_requested || peer.llw_qid >= 0)))
            continue;
        const int error = that->iwx_awdl_secondary_update(sc, i);
        if (generation != sc->sc_generation)
            return;
        if (error) {
            iwx_awdl_record_peer(&sc->sc_ic, 3, peer.addr, error);
            iwx_awdl_peer_retry_schedule(sc, peer.retry_us, error);
        }
        if (!iwx_awdl_listener_is_up(sc) || !sc->sc_listener_chan ||
            sc->sc_listener_stop_pending ||
            (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
            sc->sc_awdl_peer_busy = false;
            return;
        }
    }

    if (!iwx_awdl_listener_is_up(sc) || !sc->sc_listener_chan ||
        sc->sc_listener_stop_pending ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))
        goto done;
    if (IEEE80211_ADDR_EQ(target, zero))
        goto done;
    if (iwx_awdl_peer_addr_invalid(sc, target)) {
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, target))
            memset(sc->sc_awdl_peer_target, 0, sizeof(sc->sc_awdl_peer_target));
        goto done;
    }
    for (const auto &other : sc->sc_awdl_secondary) {
        if (other.used && other.added && IEEE80211_ADDR_EQ(other.addr, target))
            goto done;
    }
    if (!sc->sc_awdl_peer_added || sc->sc_awdl_peer_sta_config_dirty) {
        struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(IWX_AWDL_PEER_STA_ID);
        cmd.station_type = htole32(IWX_STA_LINK);
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        if (sc->sc_listener_go) {
            if (!sc->sc_listener_ibss)
                cmd.assoc_id = htole32(1);
            cmd.sp_length = htole32(128);
        }
        IEEE80211_ADDR_COPY(cmd.peer_mld_address, target);
        IEEE80211_ADDR_COPY(cmd.peer_link_address, target);
        const bool canMimo = that->iwx_mimo_enabled(sc);
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, target)) {
            const uint8_t ampdu = sc->sc_awdl_peer_ht.hc_param;
            const auto &vht = sc->sc_awdl_peer_vht;
            const uint16_t htCaps = le16toh(sc->sc_awdl_peer_ht.hc_cap);
            cmd.tx_ampdu_spacing = htole32((ampdu & IEEE80211_AMPDU_PARAM_SS) >> 2);
            cmd.tx_ampdu_max_size = htole32(vht.ie ?
                (le32toh(vht.vht_cap_info) & IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK) >>
                    IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT : ampdu & IEEE80211_AMPDU_PARAM_LE);
            const bool peer2ss = (vht.ie && (((le16toh(vht.supp_mcs.rx_mcs_map) >> 2) & 3) != IEEE80211_VHT_MCS_NOT_SUPPORTED)) ||
                sc->sc_awdl_peer_ht.hc_mcsset[1] != 0;
            if (canMimo && peer2ss)
                cmd.mimo = htole32(1);
            if (sc->sc_listener_ibss && sc->sc_awdl_peer_he && !sc->sc_awdl_he_disabled &&
                sc->sc_listener_phy.channel &&
                !IEEE80211_IS_CHAN_2GHZ(sc->sc_listener_phy.channel)) {
                cmd.ack_enabled = htole32(1);
                memset(&cmd.pkt_ext, 7, sizeof(cmd.pkt_ext));
            }
        } else if (sc->sc_listener_go) {
            // Seed a safe 64 KB A-MPDU ceiling before peer cache capabilities arrive
            // so FW TX_AMPDU_SETUP_IN_HW does not lock to an 8 KB (0) window.
            cmd.tx_ampdu_max_size = htole32(3);
            if (canMimo)
                cmd.mimo = htole32(1);
        }
        sc->sc_awdl_peer_sta_config_dirty = false;
        iwx_record_sta_config(sc, "awdl-peer", &cmd);
        err = that->iwx_mld_send_sta_cfg(sc, &cmd);
        if (generation != sc->sc_generation)
            return;
        if (err) {
            if (!sc->sc_awdl_peer_added)
                goto failed;
            iwx_awdl_record_peer(&sc->sc_ic, 3, target, err);
            iwx_awdl_peer_retry_schedule(sc, sc->sc_awdl_peer_rate_retry_us, err);
            sc->sc_awdl_peer_sta_config_dirty = true;
            peerConfigFailed = true;
        } else if (!sc->sc_awdl_peer_added) {
            // The firmware owns this STA until removal or recovery, even if filter sync fails.
            sc->sc_awdl_peer_added = 1;
            sc->sc_awdl_peer_paused = false;
            sc->sc_awdl_peer_tlc_configured = 0;
            sc->sc_awdl_peer_rate_ready = false;
            sc->sc_awdl_peer_llw_rate_ready = false;
            sc->sc_awdl_peer_rate_chan = sc->sc_listener_chan;
            sc->sc_awdl_peer_rate_width = sc->sc_listener_phy.mld_width;
            sc->sc_awdl_peer_tx_seq = 0;
            sc->sc_awdl_peer_llw_tx_seq = 0;
            IEEE80211_ADDR_COPY(sc->sc_awdl_peer_addr, target);
            iwx_awdl_record_peer(&sc->sc_ic, 2, target, 0);
            err = iwx_awdl_mld_sync_promisc(sc);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto failed;
        }
    }
    if (!sc->sc_awdl_peer_tlc_configured && !sc->sc_awdl_peer_sta_config_dirty) {
        sc->sc_awdl_tlc_notif_count = 0;
        sc->sc_awdl_tlc_amsdu_valid = false;
        sc->sc_awdl_tlc_amsdu_size = 0;
        sc->sc_awdl_tlc_amsdu_enabled = 0;
        sc->sc_awdl_tlc_rate = 0;
        sc->sc_awdl_tlc_rate_kbps = 0;
        const bool haveCaps = IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, target);
        if (sc->sc_pcitag) {
            char state[96];
            snprintf(state, sizeof(state),
                "haveCaps=%d ht=%d vht=%d he=%d tlc=%d dirty=%d ampdu=%02x:%02x:%02x:%02x:%02x:%02x",
                haveCaps ? 1 : 0,
                sc->sc_awdl_peer_ht.hc_id == IEEE80211_ELEMID_HTCAPS ? 1 : 0,
                sc->sc_awdl_peer_vht.ie == IEEE80211_ELEMID_VHT_CAP ? 1 : 0,
                sc->sc_awdl_peer_he ? 1 : 0, sc->sc_awdl_peer_tlc_configured,
                sc->sc_awdl_peer_sta_config_dirty ? 1 : 0,
                sc->sc_awdl_peer_ampdu_addr[0], sc->sc_awdl_peer_ampdu_addr[1],
                sc->sc_awdl_peer_ampdu_addr[2], sc->sc_awdl_peer_ampdu_addr[3],
                sc->sc_awdl_peer_ampdu_addr[4], sc->sc_awdl_peer_ampdu_addr[5]);
            sc->sc_pcitag->setProperty("AWDLPeerCapsState", state);
        }
        const int tlcErr = that->iwx_awdl_configure_tlc(sc,
            1U << IWX_AWDL_PEER_STA_ID, IWX_AWDL_PEER_STA_ID, sc->sc_listener_phy.id,
            haveCaps ? &sc->sc_awdl_peer_ht : nullptr, haveCaps ? &sc->sc_awdl_peer_vht : nullptr,
            kAwdlAmsduMaxMpdu, haveCaps && sc->sc_awdl_peer_he);
        if (generation != sc->sc_generation)
            return;
        iwx_awdl_peer_retry_schedule(sc, sc->sc_awdl_peer_rate_retry_us, tlcErr);
        if (tlcErr)
            iwx_awdl_record_peer(&sc->sc_ic, 3, target, tlcErr);
        else if (!sc->sc_awdl_peer_sta_config_dirty)
            sc->sc_awdl_peer_tlc_configured = 1;
    }
    {
        const int tids[] = {0, IWX_MGMT_TID};
        int *const queues[] = {&sc->sc_awdl_peer_qid, &sc->sc_awdl_peer_mgmt_qid};
        for (unsigned i = 0; i < nitems(queues); i++) {
            if (*queues[i] >= 0)
                continue;
            if (!that->iwx_nic_lock(sc)) {
                err = EBUSY;
                goto failed;
            }
            const uint32_t qSize = tids[i] == 0 ? iwx_tvqm_queue_size(sc) : IWX_DEFAULT_QUEUE_SIZE;
            const int qid = that->iwx_tvqm_enable_txq(sc, tids[i], 0,
                qSize, IWX_AWDL_PEER_STA_ID);
            that->iwx_nic_unlock(sc);
            if (generation != sc->sc_generation)
                return;
            if (qid < 0) {
                err = -qid;
                goto failed;
            }
            *queues[i] = qid;
        }
    }
    sc->sc_awdl_peer_error = 0;

    // A peer reached through AirDrop can already have working TID 0 and 15 queues.
    if (sc->sc_awdl_peer_llw_requested && sc->sc_awdl_peer_llw_qid < 0 &&
        IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_llw_target)) {
        sc->sc_awdl_peer_llw_requested = false;
        int qid = -EBUSY;
        if (that->iwx_nic_lock(sc)) {
            qid = that->iwx_tvqm_enable_txq(sc, 6, 0,
                iwx_tvqm_queue_size(sc), IWX_AWDL_PEER_STA_ID);
            that->iwx_nic_unlock(sc);
        }
        if (generation != sc->sc_generation)
            return;
        if (qid < 0) {
            sc->sc_awdl_peer_llw_error = -qid;
            // An ambiguous command reply can leave the firmware owning the queue.
            if (qid == -EWOULDBLOCK || qid == -EINTR || qid == -EIO)
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        } else {
            sc->sc_awdl_peer_llw_qid = qid;
            sc->sc_awdl_peer_llw_error = 0;
        }
    }

done:
    // High TIDs first. A sleeping command can be superseded by another ADDBA or DELBA.
    for (uint32_t pending = sc->sc_awdl_ba_pending; pending; ) {
        const unsigned index = 31U - __builtin_clz(pending);
        const uint32_t bit = 1U << index;
        pending &= ~bit;
        if (!(sc->sc_awdl_ba_pending & bit))
            continue;
        auto &r = sc->sc_awdl_ba_requests[index];
        const uint8_t sta = iwx_awdl_peer_station(sc, r.peer);
        if (sta == 0xff)
            continue;
        const uint8_t tid = index / (1 + nitems(sc->sc_awdl_secondary));
        const uint32_t revision = r.revision;
        const uint8_t dialog = r.start ? r.reply[sizeof(struct ieee80211_frame) + 2] : 0;
        err = that->iwx_awdl_ba_apply(sc, sta, tid, r.ssn, r.winsize, r.start, dialog);
        if (generation != sc->sc_generation)
            return;
        if (!(sc->sc_awdl_ba_pending & bit) || revision != r.revision)
            continue;
        sc->sc_awdl_ba_error = err;
        sc->sc_awdl_ba_pending &= ~bit;
        if (err && (sc->sc_awdl_ba_reply_pending & bit)) {
            r.reply[sizeof(struct ieee80211_frame) + 3] = IEEE80211_STATUS_REFUSED & 0xff;
            r.reply[sizeof(struct ieee80211_frame) + 4] = IEEE80211_STATUS_REFUSED >> 8;
            r.reply[sizeof(struct ieee80211_frame) + 5] &= ~IEEE80211_ADDBA_AMSDU;
        }
    }
    sc->sc_awdl_peer_busy = 0;
    iwx_awdl_sync_sta_data_pause(sc, iwx_uptime_us());
    if (generation != sc->sc_generation)
        return;
    iwx_awdl_peer_retry_pending(sc);
    that->iwx_awdl_ba_reply(sc);
    if ((sc->sc_awdl_peer_sta_config_dirty && !peerConfigFailed &&
         IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, sc->sc_awdl_peer_addr)) ||
        (!IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_target) && !queuesPending()))
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return;

failed:
    iwx_awdl_record_peer(&sc->sc_ic, 3, target, err);
    sc->sc_awdl_peer_error = err;
    sc->sc_awdl_ba_error = err;
    sc->sc_awdl_ba_pending = 0;
    sc->sc_awdl_ba_reply_pending = 0;
    sc->sc_awdl_peer_busy = 0;
    iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
}

size_t ItlIwx::
iwx_awdl_tx_amsdu_limit(struct ieee80211com *ic, const uint8_t *peer, uint8_t tid)
{
    auto *sc = static_cast<struct iwx_softc *>(IC2IFP(ic)->if_softc);
    const size_t overhead = IEEE80211_CRC_LEN +
        (sc->sc_awdl_encryption_type ? IEEE80211_CCMP_HDRLEN + IEEE80211_CCMP_MICLEN : 0);
    if (sc->sc_use_mld_api) {
        if (!iwx_awdl_listener_is_up(sc) || !sc->sc_awdl_peer_added || !sc->sc_awdl_peer_tlc_configured ||
            !sc->sc_awdl_peer_rate_ready || sc->sc_awdl_peer_paused || sc->sc_awdl_peer_busy ||
            sc->sc_awdl_peer_qid < 0 || !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr)) {
            sc->sc_awdl_amsdu_gate_notready++;
            return 0;
        }
        /*
         * FW92 reports amsdu_enabled as a per-TID bitmap. Honour it only when the
         * notification actually enables this TID and carries a size above the
         * per-frame overhead; anything else (no AMSDU-flagged notification since
         * the last TLC config, a stale value, or the 1500 B "no aggregation"
         * sentinel) falls back to the host 2-subframe 3839 B A-MSDU verified at
         * 46 MB/s average / 52 MB/s peak on this firmware in e78167bd.
         */
        const uint32_t tidBit = 1U << (tid & 0x1f);
        if (sc->sc_awdl_tlc_amsdu_valid && (sc->sc_awdl_tlc_amsdu_enabled & tidBit) &&
            sc->sc_awdl_tlc_amsdu_size > overhead) {
            size_t limit = kAwdlAmsduMaxMpdu;
            if (sc->sc_awdl_tlc_amsdu_size < limit)
                limit = sc->sc_awdl_tlc_amsdu_size;
            sc->sc_awdl_amsdu_gate_fw++;
            return limit > overhead ? limit - overhead : 0;
        }
        sc->sc_awdl_amsdu_gate_host++;
        return kAwdlAmsduMaxMpdu > overhead ? kAwdlAmsduMaxMpdu - overhead : 0;
    }
    const auto *p = iwx_legacy_peer_find(sc, peer);
    if (!p || p->legacy_tx_ba != LegacyTxBa::Active || p->legacy_ba_remove || p->paused ||
        sc->sc_awdl_peer_busy || !p->legacy_tx_amsdu_agreed)
        return 0;
    return p->legacy_tx_amsdu_limit > overhead ? p->legacy_tx_amsdu_limit - overhead : 0;
}

int ItlIwx::
iwx_awdl_tx(struct ieee80211com *ic, uint8_t chan, const uint8_t *frame, size_t len)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);

    if (!frame || len < sizeof(struct ieee80211_frame)) {
        ic->ic_awdl_tx_err++;
        return EINVAL;
    }
    const struct ieee80211_frame *wh = (const struct ieee80211_frame *)frame;
    const uint8_t type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    const uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    const int isData = type == IEEE80211_FC0_TYPE_DATA;
    const int unicast = !IEEE80211_IS_MULTICAST(wh->i_addr1);
    if (isData && unicast)
        sc->sc_awdl_uc_tx_attempt_us = iwx_uptime_us();
    const int qosData = isData && subtype == IEEE80211_FC0_SUBTYPE_QOS &&
        len >= sizeof(*wh) + 2;
    const uint16_t qos = qosData ? frame[sizeof(*wh)] |
        ((uint16_t)frame[sizeof(*wh) + 1] << 8) : 0;
    const int llwData = unicast && qosData && (qos & IEEE80211_QOS_TID) == 6;
    const bool standing = sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc);
    const bool standingWindow = iwx_awdl_listener_tx_window(sc, chan);
    const bool rocWindow = iwx_awdl_roc_running(sc) && chan == sc->sc_p2p_roc_chan;
    const bool listenerGoChannel = standing && sc->sc_listener_go && chan == sc->sc_listener_chan;
    const bool ch6 = !listenerGoChannel && ieee80211_awdl_management_only(ic, chan);
    if (ch6 && isData)
        return EINPROGRESS;
    if (llwData && (!standing || !sc->sc_awdl_low_latency)) {
        iwx_awdl_record_uc(ic, chan, -1, frame, len, 2);
        return standing ? EINPROGRESS : EAGAIN;
    }
    if ((!iwx_p2p_listen_enabled() && !iwx_awdl_listener_is_up(sc)) ||
        !sc->sc_p2p_queue ||
        (sc->ns_nstate != IEEE80211_S_RUN && !iwx_awdl_standalone_roc(sc)) ||
        ((sc->sc_use_mld_api || sc->sc_ic.ic_awdl_legacy_protection) && !iwx_awdl_tx_ready(ic, chan)) ||
        (!standingWindow && !rocWindow) || ic->ic_awdl_listen_chan != chan ||
        ic->ic_bss == NULL ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        ic->ic_awdl_tx_busy++;
        if (unicast || isData)
            iwx_awdl_record_uc(ic, chan, -1, frame, len, 1);
        return EAGAIN;
    }
    int qid = ch6 ? sc->sc_awdl_ch6_qid : sc->sc_aux_roc_qid;
    const bool unicastData = isData && unicast;
    iwx_legacy_peer *legacy = nullptr;
    if (!sc->sc_use_mld_api && unicastData && !llwData && iwx_legacy_ready(sc) &&
        iwx_awdl_legacy_ba_enabled() && sc->sc_device_family >= IWX_DEVICE_FAMILY_22000) {
        legacy = iwx_legacy_reserve(sc, wh->i_addr1);
        if (legacy && legacy->legacy_ba_remove)
            return EINPROGRESS;
        if (legacy && legacy->legacy_ba_quarantine != sc->sc_generation) {
            if (legacy->paused)
                return EINPROGRESS;
            const int peerQid = legacy->qid;
            if (legacy->legacy_tx_ba == LegacyTxBa::Active) {
                if (sc->sc_awdl_peer_busy || peerQid < 0)
                    return EINPROGRESS;
                if (sc->txq[peerQid].queued >= legacy->legacy_tx_ba_window) {
                    sc->txq[peerQid].awdl_tx_backpressure = true;
                    return ENOBUFS;
                }
                qid = peerQid;
            } else if (legacy->legacy_tx_ba == LegacyTxBa::Disable ||
                       (peerQid >= 0 && sc->txq[peerQid].queued)) {
                return EINPROGRESS;
            } else if (legacy->legacy_tx_ba != LegacyTxBa::Unavailable && !sc->sc_awdl_peer_busy) {
                if (peerQid < 0) {
                    IEEE80211_ADDR_COPY(legacy->legacy_tx_ba_target, wh->i_addr1);
                    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
                } else {
                    // Only transmit on peerQid once TID 0 is enabled (LegacyTxBa::Active);
                    // while Idle or Waiting for ADDBA_RESP, keep sending plain non-QoS
                    // frames on sc_aux_roc_qid so handshake packets never hit FAIL_TID_DISABLE
                    // or stall for a 1 s ADDBA timeout.
                    that->iwx_legacy_tx_ba_request(sc, *legacy);
                }
            }
            if (legacy->legacy_tx_ba == LegacyTxBa::Enable)
                return EINPROGRESS;
        }
    }
    if (standing && !ch6) {
        if (sc->sc_awdl_discovery_stage == 2 && !isData && !unicast) {
            if (!sc->sc_awdl_discovery_ready ||
                iwx_uptime_us() >= sc->sc_awdl_discovery_deadline_us)
                return EAGAIN;
            qid = sc->sc_aux_roc_qid;
        } else if (isData && !unicast) {
            qid = sc->sc_awdl_mcast_qid >= 0 ? sc->sc_awdl_mcast_qid : sc->sc_awdl_listener_data_qid;
            if (qid < 0) {
                iwx_awdl_record_uc(ic, chan, -1, frame, len, 4);
                return ENXIO;
            }
        } else if (unicast && !isData && sc->sc_listener_go) {
            // Send unicast management / Action frames on the GO broadcast-mgmt station (sta=11, TID 15).
            qid = sc->sc_aux_roc_qid;
        } else if (unicast) {
            const bool multi = sc->sc_listener_go && iwx_awdl_multipeer_enabled() &&
                sc->sc_capa_num_stations > IWX_AWDL_SECONDARY_STA_ID;
            const bool matchesPrimaryAdded = sc->sc_awdl_peer_added &&
                IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_awdl_peer_addr);
            bool secondary = multi && !matchesPrimaryAdded &&
                !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, iwx_awdl_zero_addr) &&
                !IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_awdl_peer_target);
            if (multi && !matchesPrimaryAdded)
                for (const auto &other : sc->sc_awdl_secondary)
                    secondary |= other.used && IEEE80211_ADDR_EQ(wh->i_addr1, other.addr);
            if (secondary) {
                qid = that->iwx_awdl_secondary_txq(sc, wh->i_addr1, unicastData, llwData);
                if (qid < 0)
                    return unicastData ? EINPROGRESS : EAGAIN;
            } else {
                const uint8_t *peer = wh->i_addr1;
                if (sc->sc_capa_num_stations <= IWX_AWDL_PEER_STA_ID) {
                    iwx_awdl_record_uc(ic, chan, -1, frame, len, 4);
                    return ENOSPC;
                }
                if (unicastData && matchesPrimaryAdded)
                    sc->sc_awdl_primary_use_us = sc->sc_awdl_uc_tx_attempt_us;
                if (sc->sc_awdl_peer_busy) {
                    iwx_awdl_record_uc(ic, chan, -1, frame, len, 2);
                    return unicastData ? EINPROGRESS : EAGAIN;
                }
                if (!IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_target)) {
                    IEEE80211_ADDR_COPY(sc->sc_awdl_peer_target, peer);
                    sc->sc_awdl_peer_error = 0;
                }
                if (sc->sc_awdl_peer_error) {
                    const int peerError = sc->sc_awdl_peer_error;
                    if (peerError == EBUSY || peerError == EAGAIN) {
                        const auto queued = [sc](int qid) { return qid >= 0 && sc->txq[qid].queued; };
                        if (!queued(sc->sc_awdl_peer_qid) && !queued(sc->sc_awdl_peer_llw_qid) &&
                            !queued(sc->sc_awdl_peer_mgmt_qid))
                            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
                        return unicastData ? EINPROGRESS : EAGAIN;
                    }
                    iwx_awdl_record_uc(ic, chan, -1, frame, len, 3);
                    return peerError;
                }
                if (llwData) {
                    if (!IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_llw_target)) {
                        IEEE80211_ADDR_COPY(sc->sc_awdl_peer_llw_target, peer);
                        sc->sc_awdl_peer_llw_error = 0;
                    }
                    const int llwError = sc->sc_awdl_peer_llw_error;
                    if (llwError == EWOULDBLOCK)
                        return ETIMEDOUT;
                    if (llwError && llwError != EBUSY)
                        return llwError == ENOBUFS ? ENOSPC : llwError;
                    if (!sc->sc_awdl_peer_added || sc->sc_awdl_peer_llw_qid < 0 ||
                        !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr))
                        sc->sc_awdl_peer_llw_requested = true;
                }
                int peerQid = unicastData ?
                    (llwData ? sc->sc_awdl_peer_llw_qid : sc->sc_awdl_peer_qid) :
                    sc->sc_awdl_peer_mgmt_qid;
                if (!sc->sc_awdl_peer_added || peerQid < 0 ||
                    !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr)) {
                    iwx_awdl_record_uc(ic, chan, peerQid, frame, len, 2);
                    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
                    return unicastData ? EINPROGRESS : EAGAIN;
                }
                qid = peerQid;
            }
        }
    }
    if (sc->sc_awdl_peer_paused && qid >= 0 &&
        (qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid || qid == sc->sc_awdl_peer_mgmt_qid))
        return unicastData ? EINPROGRESS : EAGAIN;
    const bool mldAmsduOk = sc->sc_use_mld_api && sc->sc_awdl_peer_added &&
        (qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid) &&
        IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_awdl_peer_addr);
    if ((qos & IEEE80211_QOS_AMSDU) &&
        ((!mldAmsduOk && (!legacy || qid != legacy->qid)) ||
         len > iwx_awdl_tx_amsdu_limit(ic, wh->i_addr1, qos & IEEE80211_QOS_TID)))
        return ENOTSUP;
    int err = that->iwx_awdl_tx_frame(sc, frame, len, qid, chan);
    if (err == ENOBUFS) {
        ic->ic_awdl_tx_busy++;
        if (unicast || isData)
            iwx_awdl_record_uc(ic, chan, qid, frame, len, 5);
        if (isData) {
            sc->txq[qid].awdl_tx_backpressure = true;
            return ENOBUFS;
        }
        return EAGAIN;
    }
    if (err == EAGAIN || err == EBUSY) {
        ic->ic_awdl_tx_busy++;
        if (unicast || isData)
            iwx_awdl_record_uc(ic, chan, qid, frame, len, 5);
        return err;
    }
    if (err) {
        ic->ic_awdl_tx_err++;
        if (unicast || isData)
            iwx_awdl_record_uc(ic, chan, qid, frame, len, 6);
    } else {
        ic->ic_awdl_tx_sent++;

        if (sc->sc_listener_go) {
            auto &sample = sc->sc_awdl_ba_sample;
            ++sample.handed;
            sample.qid = qid;
            sample.depth = qid >= 0 && qid < (int)nitems(sc->txq) ? sc->txq[qid].queued : 0;
        }
        if (unicast || isData)
            iwx_awdl_record_uc(ic, chan, qid, frame, len, 0);
    }
    return err;
}

/*
 * Data frames to a phone climb from 54 Mbit/s OFDM to HT20 or, on an 80 MHz listener, VHT80 two streams, one step
 * after 48 acknowledged frames in a row and one back after 3 failures (iwx_rx_tx_cmd counts them). The step ladder
 * and its two upper rates are AirportIntel's (kaixi2004, GPL-2.0). MLD QoS unicast uses the peer's TLC profile;
 * the ladder is enabled only for legacy listener mode. Only TX_CMD v9+ uses this rate format.
 */
static uint32_t
iwx_awdl_data_rate(struct iwx_softc *sc, uint32_t antenna, uint32_t legacy, bool twoAntennas)
{
    const unsigned step = sc->sc_awdl_rate_step;

    if (!step || sc->sc_use_mld_api || !sc->sc_listener_width)
        return legacy;
    if (sc->sc_listener_width == 80 && twoAntennas)
        return IWX_RATE_MCS_VHT_MSK | IWX_RATE_MCS_CHAN_WIDTH_80 | IWX_RATE_MCS_NSS_MSK |
            IWX_RATE_MCS_ANT_AB_MSK | (step == 1 ? 4 : 7);
    return IWX_RATE_MCS_HT_MSK | antenna | (step == 1 ? 5 : 7);
}

/* Same descriptor layout as iwx_tx, for a frame that net80211 never saw. */
int ItlIwx::
iwx_awdl_tx_frame(struct iwx_softc *sc, const uint8_t *frame, size_t len, int qid, uint8_t chan,
    uint32_t *token)
{
    struct ieee80211com *ic = &sc->sc_ic;
    size_t hdrlen;
    IOPhysicalSegment segs[IWX_TFH_NUM_TBS - 2];
    uint64_t paddr;
    mbuf_t m = NULL;

    if (sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc) &&
        (sc->sc_listener_stop_pending || iwx_awdl_listener_refitting(sc) ||
         !sc->sc_listener_chan))
        return EAGAIN;
    if (len <= sizeof(struct ieee80211_frame))
        return EINVAL;
    const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(frame);
    hdrlen = ieee80211_get_hdrlen(wh);
    if (hdrlen > len)
        return EINVAL;
    if (qid <= 0 || qid >= (int)nitems(sc->txq))
        return ENXIO;
    struct iwx_tx_ring *ring = &sc->txq[qid];
    if (ring->ring_count == 0 || !ring->desc || (!ring->cmd && !ring->cmd_pages))
        return ENXIO;
    // A discovery MPDU carries this window's sync timestamp. Let the scheduler
    // build a fresh frame once firmware has consumed the previous descriptor.
    if (((sc->sc_use_mld_api && sc->sc_listener_go && qid == sc->sc_aux_roc_qid) ||
         qid == sc->sc_awdl_ch6_qid) && ring->queued)
        return EAGAIN;
    // Cap MLD AWDL peer data queues at ForbiddenItlwm's awdlPeerTxCap default. FW92 lacks
    // STA_DISABLE_TX_CMD, so leaving a 1024-slot Gen3 ring uncapped spills hundreds of
    // frames into peer-away slots. Returning ENOBUFS arms awdl_tx_backpressure so
    // BA_NOTIF / TX_RESP immediately wakes drainData() to keep the BA window full.
    if (sc->sc_use_mld_api) {
        bool peerDataQ = qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid;
        if (!peerDataQ) {
            for (const auto &peer : sc->sc_awdl_secondary) {
                if (peer.added && (qid == peer.data_qid || qid == peer.llw_qid)) {
                    peerDataQ = true;
                    break;
                }
            }
        }
        if (peerDataQ && ring->queued >= static_cast<int>(MIN(kAwdlCoexBaTxQueuedMax, ring->hi_mark)))
            return ENOBUFS;
    }
    if (ring->queued >= ring->hi_mark)
        return ENOBUFS;
    int idx = ring->cur & (ring->ring_count - 1);
    struct iwx_tx_data *data = &ring->data[idx];
    if (data->m)
        return ENOBUFS;

    const bool dataFrame = (frame[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA;
    const uint8_t subtype = frame[0] & IEEE80211_FC0_SUBTYPE_MASK;
    uint8_t peerTid = qid == sc->sc_awdl_peer_llw_qid ? 6 : 0;
    /* The MLD peer uses TID 0 for AWDL data and TID 6 for LLW data. */
    const bool qosPeerData = dataFrame && sc->sc_awdl_peer_added &&
        (qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid) &&
        IEEE80211_ADDR_EQ(frame + 4, sc->sc_awdl_peer_addr) &&
        (subtype == IEEE80211_FC0_SUBTYPE_QOS || subtype == IEEE80211_FC0_SUBTYPE_DATA);
    auto *legacy = (!sc->sc_use_mld_api && dataFrame) ? iwx_legacy_peer_find(sc, wh->i_addr1) : nullptr;
    const bool legacyPeerQueue = legacy && legacy->qid >= 0 && qid == legacy->qid &&
        IEEE80211_ADDR_EQ(wh->i_addr1, legacy->legacy_ba_peer);
    const bool legacyAggregate = legacyPeerQueue &&
        legacy->legacy_tx_ba == LegacyTxBa::Active;
    const bool amsdu = (legacyAggregate || (sc->sc_use_mld_api && qosPeerData)) &&
        subtype == IEEE80211_FC0_SUBTYPE_QOS &&
        (ieee80211_get_qos(wh) & IEEE80211_QOS_AMSDU);
    uint16_t *secondarySequence = nullptr;
    struct iwx_awdl_secondary_peer *secondaryPeer = nullptr;
    if (dataFrame && sc->sc_use_mld_api)
        for (auto &peer : sc->sc_awdl_secondary)
            if (peer.added && (qid == peer.data_qid || qid == peer.llw_qid)) {
                secondaryPeer = &peer;
                peerTid = qid == peer.llw_qid ? 6 : 0;
                secondarySequence = peerTid == 6 ? &peer.llw_tx_seq : &peer.tx_seq;
            }
    const bool qosData = qosPeerData || legacyPeerQueue || secondarySequence;
    const bool blockAckAction = (frame[0] & (IEEE80211_FC0_TYPE_MASK | IEEE80211_FC0_SUBTYPE_MASK)) ==
        (IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_ACTION) && len > hdrlen &&
        frame[hdrlen] == IEEE80211_CATEG_BA;
    // Block Ack management uses the basic OFDM rate, including before the first peer ACK.
    const bool peerManagement = sc->sc_use_mld_api && !dataFrame && !blockAckAction &&
        sc->sc_awdl_peer_added && qid == sc->sc_awdl_peer_mgmt_qid &&
        sc->sc_awdl_peer_tlc_configured && IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_awdl_peer_addr);
    // On MLD IWX_STA_LINK data queues, let firmware TLC own rate control and fallback once configured,
    // matching normal BE200 infrastructure TX and iwlmld instead of forcing CMD_RATE before the first ACK.
    const bool usePeerRate = legacyAggregate || peerManagement ||
        (qosPeerData && sc->sc_awdl_peer_tlc_configured) ||
        (secondaryPeer && secondaryPeer->tlc_configured);
    // Group/multicast frames (including mDNS) have no peer rate feedback and must
    // always use the mandatory 20 MHz OFDM basic rate on both MLD and pre-MLD radios.
    const bool basicRate = (qosPeerData && !usePeerRate) ||
        (secondaryPeer && !usePeerRate) ||
        IEEE80211_IS_MULTICAST(wh->i_addr1);
    const size_t qosExtra = qosData && subtype == IEEE80211_FC0_SUBTYPE_DATA ? 2 : 0;
    if (len + qosExtra > (amsdu ? kAwdlAmsduMaxMpdu : MCLBYTES))
        return EINVAL;

    if (amsdu) {
        unsigned chunks = 1;
        if (mbuf_allocpacket(MBUF_DONTWAIT, len, &chunks, &m) != 0 ||
            !m || mbuf_next(m) || mbuf_maxlen(m) < len) {
            if (m)
                mbuf_freem(m);
            return ENOMEM;
        }
    } else {
        if (mbuf_gethdr(MBUF_DONTWAIT, MBUF_TYPE_DATA, &m) != 0 || !m)
            return ENOMEM;
        if (len + qosExtra > mbuf_get_mhlen() &&
            (mbuf_mclget(MBUF_DONTWAIT, MBUF_TYPE_DATA, &m) != 0 || !(mbuf_flags(m) & MBUF_EXT))) {
            mbuf_freem(m);
            return ENOMEM;
        }
    }
    memcpy(mbuf_data(m), frame, len);
    const uint16_t qosSequence = legacyPeerQueue ? legacy->sequence : secondarySequence ? *secondarySequence :
        (peerTid == 6 ? sc->sc_awdl_peer_llw_tx_seq : sc->sc_awdl_peer_tx_seq);
    if (qosData) {
        uint8_t *bytes = static_cast<uint8_t *>(mbuf_data(m));
        if (qosExtra) {
            memmove(bytes + hdrlen + 2, bytes + hdrlen, len - hdrlen);
            bytes[0] |= IEEE80211_FC0_SUBTYPE_QOS;
            bytes[hdrlen] = 0;
            bytes[hdrlen + 1] = 0;
            len += 2;
            hdrlen += 2;
        }
        uint8_t *qos = bytes + hdrlen - 2;
        qos[0] = (amsdu ? IEEE80211_QOS_AMSDU : 0) | (peerTid & IEEE80211_QOS_TID);
        qos[1] = 0;
        uint16_t sequenceControl = htole16((qosSequence & 0x0fff) << 4);
        memcpy(bytes + 22, &sequenceControl, sizeof(sequenceControl));
    }
    mbuf_setlen(m, len);
    mbuf_pkthdr_setlen(m, len);
    if (dataFrame && sc->sc_ic.ic_awdl_crypto) {
        int crypto_err = sc->sc_ic.ic_awdl_crypto(&sc->sc_ic, &m, 1);
        if (crypto_err) {
            if (m)
                mbuf_freem(m);
            return crypto_err;
        }
        len = mbuf_pkthdr_len(m);
    }
    const uint8_t *tx_frame = (const uint8_t *)mbuf_data(m);
    hdrlen = ieee80211_get_hdrlen((const struct ieee80211_frame *)tx_frame);
    if (hdrlen > len) {
        mbuf_freem(m);
        return EINVAL;
    }

    struct iwx_tfh_tfd *desc = &ring->desc[idx];
    memset(desc, 0, sizeof(*desc));
    struct iwx_device_cmd *cmd = iwx_tx_cmd_slot(ring, idx);
    cmd->hdr.cmd = IWX_TX_CMD;
    cmd->hdr.group_id = 0;
    cmd->hdr.qid = ring->qid;
    cmd->hdr.idx = idx;

    /* AUX ROC uses an explicit HE SU MCS 0, 20 MHz, one stream on 6 GHz. */
    uint32_t rate_n_flags = (1 << sc->sc_mgmt_last_antenna_idx) << IWX_RATE_MCS_ANT_POS;
    uint8_t cmdver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_TX_CMD);
    if (usePeerRate) {
        rate_n_flags = 0;
    } else if (sc->sc_use_mld_api && !iwx_awdl_listener_is_up(sc) && sc->sc_p2p_roc_chan &&
        IEEE80211_IS_CHAN_6GHZ(&ic->ic_channels[sc->sc_p2p_roc_chan])) {
        rate_n_flags |= IWX_RATE_MCS_HE_MSK | IWX_RATE_MCS_HE_TYPE_SU;
    } else if (cmdver > 8 && cmdver != IWX_FW_CMD_VER_UNKNOWN) {
        const uint32_t legacyRate = rate_n_flags | IWX_RATE_MCS_LEGACY_OFDM_MSK |
            (dataFrame && !basicRate ? iwx_rate2idx(48) : 0);
        rate_n_flags = dataFrame && !basicRate ? iwx_awdl_data_rate(sc, rate_n_flags, legacyRate,
            iwx_num_of_ant(iwx_fw_valid_tx_ant(sc)) >= 2) : legacyRate;
    } else
        rate_n_flags |= dataFrame && !basicRate ? IWX_RATE_24M_PLCP : IWX_RATE_6M_PLCP;
    const uint32_t sentRate = rate_n_flags;

    // Gen3 derives ACK handling from the station/TID queue; the legacy ACK bit is not in this API.
    uint32_t flags = IWX_TX_FLAGS_ENCRYPT_DIS |
        (usePeerRate ? 0 : IWX_TX_FLAGS_CMD_RATE) |
        (peerManagement ? IWX_TX_FLAGS_HIGH_PRI : 0);
    uint16_t offload_assist = itlTxOffloadHeader(hdrlen, amsdu);
    uint16_t cmd_size;
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        struct iwx_tx_cmd_gen3 *tx = (struct iwx_tx_cmd_gen3 *)cmd->data;
        cmd_size = sizeof(*tx);
        memset(tx, 0, cmd_size);
        tx->len = htole16(len);
        tx->offload_assist = htole32(offload_assist);
        memcpy((uint8_t *)tx + sizeof(*tx), tx_frame, hdrlen);
        tx->flags = htole16(flags);
        tx->rate_n_flags = htole32(rate_n_flags);
    } else {
        struct iwx_tx_cmd_gen2 *tx = (struct iwx_tx_cmd_gen2 *)cmd->data;
        cmd_size = sizeof(*tx);
        memset(tx, 0, cmd_size);
        tx->len = htole16(len);
        tx->offload_assist = htole16(offload_assist);
        memcpy((uint8_t *)tx + sizeof(*tx), tx_frame, hdrlen);
        tx->flags = htole32(flags);
        tx->rate_n_flags = htole32(rate_n_flags);
    }

    mbuf_adj(m, hdrlen);
    int nsegs = 0;
    if (mbuf_pkthdr_len(m) > 0) {
        nsegs = bus_dmamap_packet(data->map, m, &segs[0], IWX_TFH_NUM_TBS - 2, false);
        if (nsegs == 0) {
            mbuf_freem(m);
            return ENOMEM;
        }
    }
    data->m = m;
    /* iwx_txd_done releases it. */
    data->in = (struct iwx_node *)ieee80211_ref_node(ic->ic_bss);
    data->ic = ic;
    data->type = tx_frame[0] & IEEE80211_FC0_TYPE_MASK;
    uint8_t queueSta, queueTid;
    iwx_awdl_queue_identity(sc, qid, &queueSta, &queueTid);
    const uint8_t queuePhy = qid == sc->sc_awdl_ch6_qid ?
        (sc->sc_use_mld_api ? 0xff : IWX_P2P_PHY_IDX) :
        qid == sc->sc_aux_roc_qid && !iwx_awdl_listener_is_up(sc) ?
        (sc->sc_use_mld_api ? sc->sc_awdl_discovery_phy : IWX_P2P_PHY_IDX) : sc->sc_listener_phy.id;
    data->awdl_token = __sync_add_and_fetch(&ic->ic_awdl_tx_submit_count, 1);
    if (token)
        *token = data->awdl_token;
    data->awdl_cmd_rate = sentRate;
    data->awdl_queued_us = iwx_uptime_us();
    data->awdl_generation = sc->sc_generation;
    data->awdl_peer_epoch = legacyPeerQueue ? legacy->epoch : 0;
    data->awdl_seq = LE_READ_2(tx_frame + 22) >> 4;
    data->awdl_sta_id = queueSta;
    data->awdl_tid = queueTid;
    data->awdl_phy_id = queuePhy;
    data->awdl_channel = chan;
    data->awdl_fc0 = tx_frame[0];
    data->awdl_fc1 = tx_frame[1];

    uint16_t num_tbs = 2 + nsegs;
    desc->num_tbs = htole16(num_tbs);
    desc->tbs[0].tb_len = htole16(IWX_FIRST_TB_SIZE);
    paddr = htole64(data->cmd_paddr);
    memcpy(&desc->tbs[0].addr, &paddr, sizeof(paddr));
    const unsigned tb1 = sizeof(struct iwx_cmd_header) + cmd_size + hdrlen - IWX_FIRST_TB_SIZE;
    desc->tbs[1].tb_len = htole16(amsdu ? tb1 : _ALIGN(tb1, 4));
    paddr = htole64(data->cmd_paddr + IWX_FIRST_TB_SIZE);
    memcpy(&desc->tbs[1].addr, &paddr, sizeof(paddr));
    for (int i = 0; i < nsegs; i++) {
        desc->tbs[i + 2].tb_len = htole16(segs[i].length);
        paddr = htole64(segs[i].location);
        memcpy(&desc->tbs[i + 2].addr, &paddr, sizeof(paddr));
    }

    if (sc->sc_timing.active && tx_frame[0] == IEEE80211_FC0_SUBTYPE_ACTION)
        sc->sc_timing.record(tx_frame, len, true, ic->ic_awdl_addr, sc->sc_generation, iwx_uptime_us());
    iwx_tx_update_byte_tbl(sc, ring, idx, len, num_tbs);
    ring->cur = (ring->cur + 1) % getTxQueueSize();
    IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR, ring->qid << 16 | ring->cur);
    ring->queued++;
    if (qosData) {
        if (legacyPeerQueue)
            legacy->sequence = (qosSequence + 1) & 0x0fff;
        else if (secondarySequence)
            *secondarySequence = (qosSequence + 1) & 0x0fff;
        else if (peerTid == 6)
            sc->sc_awdl_peer_llw_tx_seq = (qosSequence + 1) & 0x0fff;
        else
            sc->sc_awdl_peer_tx_seq = (qosSequence + 1) & 0x0fff;
    }
    if ((ic->ic_if.if_flags & IFF_UP) && !sc->sc_tx_timer[ring->qid]) {
        sc->sc_tx_timer[ring->qid] = 15;
        ic->ic_if.if_timer = 1;
    }
    iwx_awdl_record_tx(ic, chan, qid, tx_frame, len, data->awdl_token,
        queueSta, queueTid, queuePhy, sentRate);
    return 0;
}

/*
 * P2P Device listen, enabled with -itlawdlp2p. Aux ROC never moved the radio
 * while associated, so do what Linux iwlmvm does for a P2P_DEVICE
 * vif: a second MAC bound to its own PHY context, a broadcast station with a
 * queue, and SESSION_PROTECTION_CMD to remain on channel. One difference: Linux
 * accepts only probe requests on this MAC, AWDL needs action frames, so the
 * filter is opened like the station's. The objects stay until the next
 * firmware reset. Failure stages: 4 MAC, 5 PHY, 6 binding, 7 station, 8 queue.
 */
int ItlIwx::
iwx_legacy_binding_cmd(struct iwx_softc *sc, struct iwx_phy_ctxt *phy,
                       uint32_t action, uint8_t mac, uint8_t second)
{
    struct iwx_binding_cmd cmd = {};
    cmd.id_and_color = cmd.phy = htole32(IWX_FW_CMD_ID_AND_COLOR(phy->id, phy->color));
    cmd.action = htole32(action);
    for (unsigned i = 0; i < nitems(cmd.macs); ++i)
        cmd.macs[i] = htole32(IWX_FW_CTXT_INVALID);
    if (action != IWX_FW_CTXT_ACTION_REMOVE) {
        cmd.macs[0] = htole32(IWX_FW_CMD_ID_AND_COLOR(mac, 0));
        if (second)
            cmd.macs[1] = htole32(IWX_FW_CMD_ID_AND_COLOR(second, 0));
    }
    cmd.lmac_id = htole32(iwx_lmac_id(sc, phy->channel));
    uint32_t status = 0;
    const int generation = sc->sc_generation;
    const int err = iwx_send_cmd_pdu_status(sc, IWX_BINDING_CONTEXT_CMD, sizeof(cmd), &cmd, &status);
    if (generation != sc->sc_generation)
        return ENXIO;
    return err ? err : (status ? EIO : 0);
}

/* Bands need REMOVE + ADD of the PHY, which must not be bound meanwhile. */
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

int ItlIwx::
iwx_p2p_setup(struct iwx_softc *sc, uint8_t chan, enum iwx_awdl_roc_kind kind)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    uint32_t stage = 0;
    int err = 0;

    /* Stop allocating rings until the scheduled firmware recovery runs. */
    if (sc->sc_aux_roc_fail_streak >= 8)
        return EIO;
    if (!sc->sc_use_mld_api && (!in || sc->sc_sap.stack))
        return EBUSY;

    if (sc->sc_use_mld_api) {
        if (kind == IWX_AWDL_ROC_CH6_COEX) {
            const int generation = sc->sc_generation;
            if (!sc->sc_p2p_mac || !sc->sc_p2p_promisc || sc->sc_p2p_ext_disc ||
                !sc->sc_p2p_handle_addr ||
                (sc->sc_p2p_addr_gen != ic->ic_awdl_addr_gen && ic->ic_awdl_addr_gen)) {
                err = iwx_mld_p2p_mac_cmd(sc,
                    sc->sc_p2p_mac ? IWX_FW_CTXT_ACTION_MODIFY : IWX_FW_CTXT_ACTION_ADD,
                    true, false, true);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (err)
                    return err;
                sc->sc_p2p_mac = 1;
                sc->sc_p2p_promisc = 1;
                sc->sc_p2p_ext_disc = 0;
                sc->sc_p2p_handle_addr = 1;
                sc->sc_p2p_addr_gen = ic->ic_awdl_addr_gen;
            }
            return iwx_mld_aux_sta_add(sc, true);
        }
        return iwx_mld_p2p_setup(sc);
    }
    int wantPromisc = iwx_awdl_promisc_enabled() && ic->ic_awdl_want_data;
    if (!sc->sc_p2p_mac ||
        (sc->sc_p2p_addr_gen != ic->ic_awdl_addr_gen && ic->ic_awdl_addr_gen) ||
        sc->sc_p2p_promisc != wantPromisc) {
        /*
         * ADD once, then MODIFY when awdl0's address or the AWDL BSSID
         * changes. Broadcom gives its firmware AWDL interface awdl0's address
         * and the BSSID from setAWDL_BSSID; data frames carry that BSSID in
         * addr3, so a wildcard BSSID may make the firmware drop them.
         */
        struct iwx_mac_ctx_cmd cmd;
        uint32_t action = sc->sc_p2p_mac ? IWX_FW_CTXT_ACTION_MODIFY : IWX_FW_CTXT_ACTION_ADD;
        stage = sc->sc_p2p_mac ? 9 : 4;
        memset(&cmd, 0, sizeof(cmd));
        iwx_mac_ctxt_cmd_common(sc, in, &cmd, action);
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_P2P_MAC_ID, 0));
        cmd.mac_type = htole32(IWX_FW_MAC_TYPE_P2P_DEVICE);
        cmd.tsf_id = htole32(IWX_TSF_ID_B);
        IEEE80211_ADDR_COPY(cmd.node_addr, ic->ic_myaddr);
        cmd.node_addr[0] ^= 0x02;   /* its own, locally administered address */
        /* Prefer awdl0's address: peers send unicast AWDL frames to it. */
        if (ic->ic_awdl_addr_gen)
            IEEE80211_ADDR_COPY(cmd.node_addr, ic->ic_awdl_addr);
        if (ic->ic_awdl_bssid_valid)
            IEEE80211_ADDR_COPY(cmd.bssid_addr, ic->ic_awdl_bssid);
        else
            memset(cmd.bssid_addr, 0xff, sizeof(cmd.bssid_addr));
        cmd.filter_flags = htole32(IWX_MAC_FILTER_IN_CONTROL_AND_MGMT |
                                   IWX_MAC_FILTER_ACCEPT_GRP |
                                   IWX_MAC_FILTER_IN_BEACON |
                                   IWX_MAC_FILTER_IN_PROBE_REQUEST);
        /*
         * -itlawdlpromisc: this P2P_DEVICE MAC only delivers management frames
         * unless IN_PROMISC is set; with it the firmware delivers and
         * ACKs data to awdl0's address. Only while an AWDL peer is active, so
         * the rest of the time other stations' data stays in the firmware.
         */
        if (wantPromisc)
            cmd.filter_flags |= htole32(IWX_MAC_FILTER_IN_PROMISC);
        err = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
        if (err)
            goto fail;
        if (sc->sc_p2p_mac && sc->sc_p2p_addr_gen != ic->ic_awdl_addr_gen) {
            sc->sc_p2p_addr_changes++;
            ic->ic_awdl_p2p_addr_changes = sc->sc_p2p_addr_changes;
        }
        if (sc->sc_p2p_mac && sc->sc_p2p_promisc != wantPromisc)
            ic->ic_awdl_promisc_changes++;
        sc->sc_p2p_mac = 1;
        sc->sc_p2p_addr_gen = ic->ic_awdl_addr_gen;
        sc->sc_p2p_promisc = wantPromisc;
    }
    stage = 5;
    if ((err = iwx_p2p_set_channel(sc, chan)) != 0)
        goto fail;
    if (!sc->sc_p2p_bound) {
        stage = 6;
        if ((err = iwx_legacy_binding_cmd(sc, &sc->sc_phyctxt[IWX_P2P_PHY_IDX],
            IWX_FW_CTXT_ACTION_ADD, IWX_P2P_MAC_ID)) != 0)
            goto fail;
        sc->sc_p2p_bound = 1;
    }
    if (!sc->sc_p2p_sta) {
        struct iwx_add_sta_cmd cmd;
        uint32_t status = IWX_ADD_STA_SUCCESS;
        stage = 7;
        memset(&cmd, 0, sizeof(cmd));
        cmd.sta_id = IWX_P2P_STA_ID;
        cmd.station_type = IWX_STA_GENERAL_PURPOSE;
        cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_P2P_MAC_ID, 0));
        memset(cmd.addr, 0xff, sizeof(cmd.addr));
        cmd.tid_disable_tx = htole16(0xffff);
        err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
        if (!err && (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
            err = EIO;
        if (err)
            goto fail;
        sc->sc_p2p_sta = 1;
    }
    if (!sc->sc_p2p_queue) {
        int generation = sc->sc_generation;
        stage = 8;
        if (!iwx_nic_lock(sc)) {
            err = EBUSY;
            goto fail;
        }
        int qid = iwx_tvqm_enable_txq(sc, IWX_MGMT_TID, 0, IWX_DEFAULT_QUEUE_SIZE, IWX_P2P_STA_ID);
        iwx_nic_unlock(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (qid < 0) {
            err = -qid;
            goto fail;
        }
        sc->sc_p2p_queue = 1;
        sc->sc_aux_roc_qid = qid;
        ic->ic_awdl_roc_qid = qid;
    }
    sc->sc_aux_roc_fail_streak = 0;
    return 0;
fail:
    sc->sc_aux_roc_sta_err++;
    if (++sc->sc_aux_roc_fail_streak == 8)
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    sc->sc_aux_roc_sta_stage = stage;
    sc->sc_aux_roc_sta_code = err;
    iwx_aux_roc_sync_counters(sc);
    return err;
}

/*
 * One START or END of a P2P Device listen, from the session protection
 * notification (pre-MLD firmware) or the ROC notification (MLD firmware).
 * The firmware sends a START and an END for every session, and either can
 * carry status 0 (Linux fw/api/time-event.h). Status 0 on START means it was
 * not scheduled; on END it means the session was cut short or the radio was
 * taken back [inferred], so count both separately.
 */
void ItlIwx::
iwx_p2p_roc_event(struct iwx_softc *sc, int status, bool start)
{
    struct ieee80211com *ric = &sc->sc_ic;
    uint64_t now = iwx_uptime_us();

    if (!start || status)
        iwx_awdl_roc_reset(sc);
    if (status && start) {
        sc->sc_aux_roc_not_sched++;
        sc->sc_p2p_start_fail++;
    } else if (status) {
        uint32_t us = (uint32_t)(now - sc->sc_p2p_start_us);
        sc->sc_p2p_end_fail++;
        if (us < sc->sc_p2p_dwell_tu * 1024 * 9 / 10)
            sc->sc_p2p_end_fail_short++;
        ric->ic_awdl_roc_end_fail_last_us = us;
    } else if (start) {
        sc->sc_aux_roc_started++;
        sc->sc_awdl_roc_state = IWX_AWDL_ROC_RUNNING;
        sc->sc_p2p_start_us = now;
        ric->ic_awdl_roc_delay_us = (uint32_t)(now - sc->sc_p2p_req_us);
        /* On MLD, this command targets the associated station's filter port. */
        if (!sc->sc_use_mld_api && iwx_awdl_promisc_enabled() && ric->ic_awdl_want_data)
            iwx_awdl_mcast_variant(sc, (uint8_t)(1 + sc->sc_awdl_mc_roc_count++ % 3));
    } else {
        uint32_t us = (uint32_t)(now - sc->sc_p2p_start_us);
        ric->ic_awdl_roc_last_us = us;
        if (!ric->ic_awdl_roc_min_us || us < ric->ic_awdl_roc_min_us)
            ric->ic_awdl_roc_min_us = us;
        if (us > ric->ic_awdl_roc_max_us)
            ric->ic_awdl_roc_max_us = us;
        sc->sc_aux_roc_ended++;
        ric->ic_awdl_listen_done++;
    }
    if (!start && sc->sc_awdl_mc_variant)
        iwx_awdl_mcast_variant(sc, 0);
    iwx_aux_roc_sync_counters(sc);
}

/*
 * Legacy P2P listen filter experiment: select the AWDL, broadcast or zero
 * BSSID during a dwell and restore the association BSSID on exit.
 */
void ItlIwx::
iwx_awdl_mcast_variant(struct iwx_softc *sc, uint8_t variant)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_mcast_filter_cmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.pass_all = 1;
    switch (variant) {
    case 1:
        if (ic->ic_awdl_bssid_valid)
            IEEE80211_ADDR_COPY(cmd.bssid, ic->ic_awdl_bssid);
        else
            memset(cmd.bssid, 0xff, sizeof(cmd.bssid));
        break;
    case 2:
        memset(cmd.bssid, 0xff, sizeof(cmd.bssid));
        break;
    case 3:
        break;
    default:
        if (!ic->ic_bss)
            return;
        cmd.filter_own = 1;
        IEEE80211_ADDR_COPY(cmd.bssid, ic->ic_bss->ni_bssid);
        variant = 0;
        break;
    }
    if (iwx_send_cmd_pdu(sc, IWX_MCAST_FILTER_CMD, IWX_CMD_ASYNC, sizeof(cmd), &cmd))
        return;
    sc->sc_awdl_mc_variant = variant;
    ic->ic_awdl_mc_variant_roc[variant & 3]++;
}

/* The scheduling handle must not compete with the GO for awdl0's address. */
static void
iwx_awdl_p2p_address(const struct ieee80211com *ic, bool handle, uint8_t *address)
{
    IEEE80211_ADDR_COPY(address, ic->ic_awdl_addr_gen ? ic->ic_awdl_addr : ic->ic_myaddr);
    if (handle) {
        address[0] |= 0x02;
        address[5] ^= 0xa5;
        if (IEEE80211_ADDR_EQ(address, ic->ic_myaddr))
            address[5] ^= 0x3c;
    } else if (!ic->ic_awdl_addr_gen) {
        address[0] ^= 0x02;
    }
}

/* iwl_mld_fill_mac_cmd_p2p_dev(), with the filters AWDL needs on top of the management frames. */
int ItlIwx::
iwx_mld_p2p_mac_cmd(struct iwx_softc *sc, uint32_t action, bool promisc,
    bool extendedDiscoverability, bool handleAddr)
{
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
    const int error = iwx_mld_send_mac_cfg(sc, &cmd);
    if (!error)
        sc->sc_pcitag->setProperty("AWDLP2PExtended", extendedDiscoverability);
    return error;
}

/*
 * The MLD MAC that owns awdl0. On the GO type promiscuous receive is needed while no peer
 * station exists, so shared-BSSID discovery frames can be heard; once a peer is installed at
 * that MAC the firmware cannot acknowledge its unicast frames with PROMISC enabled. On the IBSS
 * type the bit is never set: that is the MAC type AWDL is native to and it acknowledges unicast
 * in hardware. Management and group acceptance stay on throughout, so MI, mDNS and shared-BSSID
 * group data continue to arrive.
 */
static int
iwx_awdl_mld_go_filter(struct iwx_softc *sc, uint32_t action, bool promisc, bool allowHe)
{
    struct ieee80211com *ic = &sc->sc_ic;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    struct iwx_mld_mac_config_cmd cmd = {};
    cmd.id_and_color = htole32(IWX_LISTENER_MAC_ID);
    cmd.action = htole32(action);
    if (action == IWX_FW_CTXT_ACTION_REMOVE)
        return that->iwx_mld_send_mac_cfg(sc, &cmd);

    uint32_t filter = IWX_MLD_MAC_CFG_FILTER_ACCEPT_CONTROL_AND_MGMT |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_GRP |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_BEACON |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_PROBE_REQ;
    // IBSS is the MAC type AWDL is native to: it acknowledges unicast in hardware, and PROMISC on
    // it takes that away. The bit is never mentioned for IBSS, whatever the caller asks for.
    const bool setPromisc = promisc && !sc->sc_listener_ibss;
    if (setPromisc)
        filter |= IWX_MLD_MAC_CFG_FILTER_PROMISC;
    cmd.mac_type = htole32(sc->sc_listener_ibss ? IWX_FW_MAC_TYPE_IBSS : IWX_FW_MAC_TYPE_GO);
    if (ic->ic_awdl_addr_gen) {
        IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_awdl_addr);
    } else {
        IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_myaddr);
        cmd.local_mld_addr[0] ^= 0x02;
    }
    cmd.filter_flags = htole32(filter);
    const bool tryMacHe = allowHe && sc->sc_listener_ibss && !sc->sc_awdl_he_disabled;
    if (tryMacHe) {
        cmd.he_support = htole16(1);
        sc->sc_awdl_he_active = true;
    } else if (action == IWX_FW_CTXT_ACTION_ADD) {
        sc->sc_awdl_he_active = false;
    }
    int error = that->iwx_mld_send_mac_cfg(sc, &cmd);
    if (error && tryMacHe) {
        iwx_awdl_he_disable(sc, iwx_uptime_us());
        if (sc->sc_pcitag)
            sc->sc_pcitag->setProperty("AWDLHeState", "fallback-mac");
        cmd.he_support = 0;
        error = that->iwx_mld_send_mac_cfg(sc, &cmd);
    }
    if (!error)
        sc->sc_pcitag->setProperty("AWDLGoPromisc", setPromisc);
    return error;
}

static bool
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

static bool
iwx_awdl_has_discovered_peer(const struct ieee80211com *ic)
{
    return ic->ic_awdl_want_data != 0 ||
        ic->ic_awdl_peer_channel_slots[0] != 0 ||
        ic->ic_awdl_peer_channel_slots[1] != 0 ||
        ic->ic_awdl_peer_channel_slots[2] != 0;
}

static uint64_t
iwx_awdl_last_activity_us(const struct iwx_softc *sc)
{
    return MAX(sc->sc_awdl_last_uc_rx_us, sc->sc_listener_last_data_us);
}

static bool
iwx_awdl_recent_data(const struct iwx_softc *sc, uint64_t nowUs)
{
    constexpr uint64_t kRecentDataUs = 3000000ULL;
    const uint64_t last = iwx_awdl_last_activity_us(sc);
    return sc->sc_awdl_last_uc_rx != sc->sc_ic.ic_awdl_rx_uc_data ||
        (last && nowUs >= last && nowUs - last < kRecentDataUs);
}

bool
iwx_awdl_transfer_active(const struct iwx_softc *sc, uint64_t nowUs)
{
    if (!iwx_awdl_listener_is_up(sc))
        return false;
    if (sc->sc_awdl_low_latency != 0 || sc->sc_awdl_ba_pending || sc->sc_awdl_ba_reply_pending)
        return true;
    bool hasPeer = false;
    if (sc->sc_use_mld_api) {
        hasPeer = iwx_awdl_mld_has_peer(sc);
    } else {
        for (const auto &p : sc->sc_legacy_peers) {
            if (p.used && p.legacy_ba_peer_added) {
                hasPeer = true;
                break;
            }
        }
    }
    if (!hasPeer)
        return false;
    // Offline scans dismantle the standing link. Protect the first unicast
    // exchange before its ACK, without treating retries as STA suspension traffic.
    if (sc->sc_ic.ic_awdl_peer_cycle_tu && iwx_awdl_standalone_roc(sc) &&
        sc->sc_awdl_uc_tx_attempt_us && nowUs >= sc->sc_awdl_uc_tx_attempt_us &&
        nowUs - sc->sc_awdl_uc_tx_attempt_us < 3000000ULL)
        return true;
    return iwx_awdl_recent_data(sc, nowUs);
}

static bool
iwx_awdl_go_want_low_latency(struct iwx_softc *sc, uint64_t nowUs)
{
    if (sc->sc_awdl_low_latency != 0 || sc->sc_awdl_sta_data_paused)
        return true;
    if (!sc->sc_use_mld_api || !sc->sc_listener_go ||
        (!iwx_awdl_listener_is_up(sc) && !iwx_awdl_listener_setting_up(sc)))
        return false;
    // A separate PHY needs timely sync and service frames even between mDNS
    // bursts. The active schedule ends at stopAWTimeline, unlike a cached peer.
    if (sc->sc_listener_phy_owned && sc->sc_ic.ic_awdl_local_cycle_tu)
        return true;
    return sc->sc_ic.ic_awdl_tx_pending || sc->sc_awdl_ba_pending ||
        sc->sc_awdl_ba_reply_pending || iwx_awdl_recent_data(sc, nowUs);
}

static bool
iwx_awdl_coex_rewidth_pending(struct iwx_softc *sc)
{
    if (!sc->sc_listener_go || !iwx_awdl_listener_is_up(sc))
        return false;
    const uint8_t chan = sc->sc_listener_chan;
    if (!chan || chan == iwx_awdl_go_home_channel(sc))
        return false;
    uint8_t width;
    uint16_t center;
    iwx_awdl_go_standalone_width(sc, chan, width, center);
    return width == IEEE80211_CHAN_WIDTH_80 &&
        (sc->sc_listener_phy.mld_width != width ||
            sc->sc_listener_phy.mld_center_freq != center);
}

static void
iwx_awdl_cancel_sta_drain(struct iwx_softc *sc)
{
    if (!(sc->sc_flags & IWX_FLAG_AWDL_DRAIN))
        return;
    sc->sc_flags &= ~IWX_FLAG_AWDL_DRAIN;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    that->iwx_add_task(sc, sc->sc_nswq, &sc->start_task);
}

static bool
iwx_awdl_dedicated_transfer(const ieee80211com &ic, uint64_t nowUs)
{
    return ic.ic_awdl_airdrop_active ||
        ItlAWDL::BulkRx::active(ic.ic_awdl_bulk_rx_ms, uint32_t(nowUs / 1000));
}

void ItlIwx::
iwx_awdl_sta_coex_task(void *arg)
{
    struct iwx_softc *sc = static_cast<struct iwx_softc *>(arg);
    ItlIwx *that = container_of(sc, ItlIwx, com);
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
                  !iwx_awdl_dedicated_transfer(*ic, iwx_uptime_us()) || !iwx_awdl_sta_authorized(*ic) ||
                  !iwx_awdl_listener_is_up(sc) || !sc->sc_listener_ibss ||
                  sc->sc_listener_chan == iwx_awdl_go_home_channel(sc)))) {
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

void
iwx_awdl_sync_sta_data_pause(struct iwx_softc *sc, uint64_t nowUs)
{
    const uint32_t received = sc->sc_ic.ic_awdl_rx_uc_data;
    if (received != sc->sc_awdl_last_uc_rx) {
        sc->sc_awdl_last_uc_rx = received;
        sc->sc_awdl_last_uc_rx_us = nowUs;
    }
    const bool awdlActive = iwx_awdl_transfer_active(sc, nowUs);
    sc->sc_ic.ic_awdl_transfer_busy = awdlActive;
    // Require directed registration plus traffic, or a confirmed local
    // ASQUIC receive burst. Generic unicast and BA setup cannot pause STA.
    const bool dedicated = sc->sc_use_mld_api &&
        sc->sc_awdl_coex_mode == kItlAWDLCoexDedicated &&
        iwx_awdl_dedicated_transfer(sc->sc_ic, nowUs) &&
        iwx_awdl_sta_authorized(sc->sc_ic) &&
        sc->sc_mld_active_links == (1U << sc->sc_mld_primary_link);
    bool wantPause = dedicated && awdlActive && sc->sc_listener_ibss &&
        sc->sc_listener_chan != iwx_awdl_go_home_channel(sc);
    // Count the quiet gap from traffic, not from the last poll that still
    // classified that traffic as recent.
    const uint64_t lastData = iwx_awdl_last_activity_us(sc);
    if (dedicated && sc->sc_ic.ic_awdl_sta_link_suspended && lastData &&
        nowUs >= lastData && nowUs - lastData < kCoexResumeGapUs)
        wantPause = true;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    // Resume STA dequeue only after firmware accepts the link activation.
    sc->sc_awdl_sta_link_want_suspend = wantPause;
    if (!wantPause)
        iwx_awdl_cancel_sta_drain(sc);
    if (wantPause != sc->sc_ic.ic_awdl_sta_link_suspended && !(sc->sc_flags & IWX_FLAG_AWDL_DRAIN))
        that->iwx_add_task(sc, sc->sc_nswq, &sc->sc_awdl_sta_coex_task);
    if (sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc) && !iwx_awdl_ch6_roc_preparing(sc) &&
        sc->sc_awdl_go_low_latency != iwx_awdl_go_want_low_latency(sc, nowUs))
        that->iwx_awdl_update_low_latency(sc);
}

static bool
iwx_awdl_separate_lmac(struct iwx_softc *sc, uint8_t chan)
{
    auto &ic = sc->sc_ic;
    const auto *in = reinterpret_cast<const iwx_node *>(ic.ic_bss);
    if (ic.ic_state != IEEE80211_S_RUN || !in || !in->in_phyctxt)
        return false;
    auto *home = in->in_phyctxt->channel;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    return home && home != IEEE80211_CHAN_ANYC &&
        that->iwx_lmac_id(sc, home) != that->iwx_lmac_id(sc, &ic.ic_channels[chan]);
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

static int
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

    if (sc->sc_p2p_mac && (!sc->sc_p2p_handle_addr || sc->sc_awdl_discovery_stage == 2)) {
        const bool staAssociated = sc->sc_ic.ic_state == IEEE80211_S_RUN;
        const bool wantExtDisc = sc->sc_listener_go && !staAssociated;
        const bool wantP2pPromisc = wantGoPromisc && !staAssociated &&
            sc->sc_awdl_discovery_stage == 2 && sc->sc_listener_phy_owned &&
            sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id;
        if (sc->sc_p2p_promisc != wantP2pPromisc || sc->sc_p2p_ext_disc != wantExtDisc ||
            sc->sc_p2p_handle_addr != (wantExtDisc ? 1 : 0)) {
            ItlIwx *that = container_of(sc, ItlIwx, com);
            err = that->iwx_mld_p2p_mac_cmd(sc, IWX_FW_CTXT_ACTION_MODIFY,
                wantP2pPromisc, wantExtDisc, wantExtDisc);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            if (sc->sc_p2p_promisc != wantP2pPromisc)
                sc->sc_ic.ic_awdl_promisc_changes++;
            sc->sc_p2p_promisc = wantP2pPromisc;
            sc->sc_p2p_ext_disc = wantExtDisc;
            sc->sc_p2p_handle_addr = wantExtDisc ? 1 : 0;
        }
    }
    return 0;
}

/* iwl_mld_add_aux_sta(): AUX_STA_CMD, one TX queue for the frames sent during the ROC. */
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
    queue = iwx_tvqm_enable_txq(sc, IWX_MAX_TID_COUNT, 0, IWX_DEFAULT_QUEUE_SIZE,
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

/*
 * One LINK_CONFIG_CMD of the listener's link, as iwl_mld_add_link_to_fw() / iwl_mld_change_link_in_fw()
 * send it for a monitor interface: ADD with no PHY, MODIFY to attach the PHY and the rates, MODIFY
 * to activate.
 */
int ItlIwx::
iwx_mld_listener_link(struct iwx_softc *sc, uint32_t action, uint32_t changes, uint32_t active)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_mld_link_config_cmd cmd;
    const bool go = sc->sc_listener_go;

    memset(&cmd, 0, sizeof(cmd));
    cmd.action = htole32(action);
    cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
    cmd.mac_id = htole32(IWX_LISTENER_MAC_ID);
    cmd.spec_link_id = 0;
    cmd.phy_id = htole32(action == IWX_FW_CTXT_ACTION_ADD ? IWX_FW_CTXT_INVALID :
        sc->sc_listener_phy.id);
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
            if ((go) && i == EDCA_AC_VO)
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
            "rocUid=%u rocChannel=%u listen=%u cmdver=%u",
            (unsigned long long)iwx_uptime_us(), sc->sc_generation,
            IWX_LISTENER_MAC_ID, sc->sc_listener_ibss ? IWX_FW_MAC_TYPE_IBSS : go ? IWX_FW_MAC_TYPE_GO : IWX_FW_MAC_TYPE_LISTENER,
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
            iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD));
        sc->sc_pcitag->setProperty("AWDLActivationState", state);
        sc->sc_pcitag->setProperty("AWDLActivationLink", &cmd, sizeof(cmd));
    }
    return iwx_mld_send_link_cfg(sc, &cmd);
}

int ItlIwx::
iwx_awdl_discovery_setup(struct iwx_softc *sc)
{
    if (iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD) != 2 ||
        iwx_lookup_notif_ver(sc, IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_NOTIF) != 3)
        return ENOTSUP;
    const uint8_t chan = ieee80211_chan2ieee(&sc->sc_ic, sc->sc_listener_phy.channel);
    uint32_t phy = sc->sc_listener_phy.id;
    if (sc->sc_listener_go && chan == iwx_awdl_go_home_channel(sc)) {
        auto *node = reinterpret_cast<struct iwx_node *>(sc->sc_ic.ic_bss);
        if (!node->in_phyctxt)
            return EAGAIN;
        phy = node->in_phyctxt->id;
    }
    sc->sc_awdl_discovery_phy = phy;
    const int generation = sc->sc_generation;
    int err;
    // Never open global Rx filters or P2P promisc while infrastructure STA is associated.
    const bool staAssociated = sc->sc_ic.ic_state == IEEE80211_S_RUN;
    const bool wantPromisc = !staAssociated && sc->sc_listener_phy_owned &&
        phy == sc->sc_listener_phy.id && !iwx_awdl_mld_has_peer(sc);
    const bool wantExtDisc = sc->sc_listener_go && !staAssociated;
    if (!sc->sc_p2p_mac || sc->sc_p2p_addr_gen != sc->sc_ic.ic_awdl_addr_gen ||
        sc->sc_p2p_promisc != wantPromisc ||
        sc->sc_p2p_ext_disc != wantExtDisc ||
        sc->sc_p2p_handle_addr != (wantExtDisc ? 1 : 0)) {
        err = iwx_mld_p2p_mac_cmd(sc, sc->sc_p2p_mac ? IWX_FW_CTXT_ACTION_MODIFY :
            IWX_FW_CTXT_ACTION_ADD, wantPromisc, wantExtDisc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        sc->sc_p2p_mac = 1;
        sc->sc_p2p_addr_gen = sc->sc_ic.ic_awdl_addr_gen;
        sc->sc_p2p_promisc = wantPromisc;
        sc->sc_p2p_ext_disc = wantExtDisc;
        sc->sc_p2p_handle_addr = wantExtDisc ? 1 : 0;
    }

    struct iwx_mld_link_config_cmd link = {};
    link.action = htole32(IWX_FW_CTXT_ACTION_ADD);
    link.link_id = htole32(IWX_AWDL_DISCOVERY_LINK_ID);
    link.mac_id = htole32(IWX_P2P_MAC_ID);
    link.phy_id = htole32(IWX_FW_CTXT_INVALID);
    iwx_awdl_p2p_address(&sc->sc_ic, wantExtDisc, link.local_link_addr);
    const auto sendLink = [&]() -> int {
        const int result = iwx_mld_send_link_cfg(sc, &link);
        return generation == sc->sc_generation ? result : ENXIO;
    };
    if ((err = sendLink()) != 0)
        return err;
    sc->sc_awdl_discovery_stage = 1;
    link.action = htole32(IWX_FW_CTXT_ACTION_MODIFY);
    link.phy_id = htole32(phy);
    if ((err = sendLink()) != 0)
        return err;
    link.modify_mask = htole32(IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE | IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO);
    link.active = htole32(1);
    link.ofdm_rates = htole32(0x15);
    if ((err = sendLink()) != 0)
        return err;
    sc->sc_awdl_discovery_stage = 2;

    return 0;
}

static bool
iwx_awdl_discovery_expired(const iwx_softc *sc, uint64_t now)
{
    return now > sc->sc_awdl_discovery_deadline_us + 250000;
}

int ItlIwx::
iwx_awdl_discovery_window(struct iwx_softc *sc, uint64_t deadline, uint8_t context)
{
    if (sc->sc_use_mld_api ? sc->sc_awdl_discovery_stage != 2 : !sc->sc_ic.ic_awdl_legacy_protection)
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
    cmd.conf_id = htole32(iwx_awdl_discovery_config(sc));
    const bool offHome = !sc->sc_use_mld_api ||
        (sc->sc_listener_phy_owned && sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id);
    const uint16_t minTU = sc->sc_use_mld_api ? (offHome ? 8 : 1) : 16;
    const uint64_t remainingTU = deadline > now ? (deadline - now) / IEEE80211_DUR_TU : 0;
    if (remainingTU < minTU)
        return EAGAIN;
    const uint16_t maxTU = offHome && !sc->sc_awdl_low_latency &&
        !iwx_awdl_transfer_active(sc, now) ? kIWXAWDLDiscoveryLightMaxTU : kIWXAWDLDiscoveryMaxTU;
    if (sc->sc_use_mld_api && sc->sc_awdl_discovery_stage == 2 &&
        sc->sc_listener_phy_owned && sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id)
        sc->sc_ic.ic_awdl_listener_dwell_limit_tu = maxTU;
    const uint16_t budgetTU = MIN(remainingTU, maxTU);
    // Firmware counts duration from START. Reserve the measured command-to-START delay.
    const uint16_t reserveTU = offHome ?
        MIN(sc->sc_awdl_discovery_start_delay_tu, budgetTU - minTU) : 0;
    const uint16_t durationTU = budgetTU - reserveTU;
    cmd.duration_tu = htole32(durationTU);
    sc->sc_awdl_discovery_deadline_us = now + uint64_t(budgetTU) * IEEE80211_DUR_TU;
    sc->sc_awdl_discovery_duration_tu = durationTU;
    sc->sc_awdl_discovery_request_us = now;
    sc->sc_awdl_discovery_context = context;
    sc->sc_awdl_discovery_start_us = 0;
    sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_REQUESTED;
    const int err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD),
        IWX_CMD_ASYNC, sizeof(cmd), &cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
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
        cmd.conf_id = htole32(iwx_awdl_discovery_config(sc));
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
                sc->sc_awdl_discovery_state = (sc->sc_use_mld_api ||
                    iwx_awdl_discovery_expired(sc, iwx_uptime_us())) ?
                    IWX_AWDL_DISCOVERY_IDLE : IWX_AWDL_DISCOVERY_WAIT_END;
        }
        return err;
    }
    return 0;
}

int ItlIwx::
iwx_awdl_discovery_stop(struct iwx_softc *sc)
{
    const int generation = sc->sc_generation;
    int err = iwx_awdl_discovery_cancel(sc);
    if (err)
        return err;
    if (sc->sc_awdl_discovery_stage) {
        struct iwx_mld_link_config_cmd link = {};
        link.link_id = htole32(IWX_AWDL_DISCOVERY_LINK_ID);
        link.mac_id = htole32(IWX_P2P_MAC_ID);
        link.phy_id = htole32(IWX_FW_CTXT_INVALID);
        if (sc->sc_awdl_discovery_stage == 2) {
            link.action = htole32(IWX_FW_CTXT_ACTION_MODIFY);
            link.phy_id = htole32(sc->sc_awdl_discovery_phy);
            link.modify_mask = htole32(IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE);
            link.ofdm_rates = htole32(0x15);
            iwx_awdl_p2p_address(&sc->sc_ic, sc->sc_p2p_ext_disc, link.local_link_addr);
            err = iwx_mld_send_link_cfg(sc, &link);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err)
                return err;
            sc->sc_awdl_discovery_stage = 1;
        }
        link.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        link.modify_mask = 0;
        link.phy_id = htole32(IWX_FW_CTXT_INVALID);
        err = iwx_mld_send_link_cfg(sc, &link);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        sc->sc_awdl_discovery_stage = 0;
    }
    return 0;
}

int ItlIwx::
iwx_awdl_go_beacon(struct iwx_softc *sc)
{
    // BE firmware Beacon Template v13, followed by the GO beacon and TIM IE.
    static const uint8_t ies[] = {
        0, 0, 1, 8, 0x8c, 0x12, 0x98, 0x24, 0xb0, 0x48, 0x60, 0x6c,
    };
    static const uint8_t tim[] = { 5, 4, 0, 1, 0, 0 };
    auto &ic = sc->sc_ic;
    const auto &phy = sc->sc_listener_phy;
    constexpr unsigned htOpLen = 22;
    struct {
        uint16_t length, flags;
        uint32_t short_ssid, reserved, link_id, tim_offset, tim_length;
        uint32_t ecsa_offset, csa_offset;
        uint8_t frame[36 + sizeof(ies) + sizeof(tim) + 3 + sizeof(struct ieee80211_ie_htcap) + 2 + htOpLen +
            sizeof(struct ieee80211_ie_vhtcap) + sizeof(struct ieee80211_ie_vht_operation)];
    } __packed cmd = {};
    static_assert(offsetof(decltype(cmd), frame) == 32, "Beacon Template v13 ABI");
    const bool ibss = sc->sc_listener_ibss;
    cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
    auto *wh = reinterpret_cast<struct ieee80211_frame *>(cmd.frame);
    wh->i_fc[0] = IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_BEACON;
    memset(wh->i_addr1, 0xff, sizeof(wh->i_addr1));
    IEEE80211_ADDR_COPY(wh->i_addr2, sc->sc_ic.ic_awdl_addr);
    IEEE80211_ADDR_COPY(wh->i_addr3, ibss ? kAwdlBssid : wh->i_addr2);
    LE_WRITE_2(cmd.frame + 32, sc->sc_listener_bi);
    cmd.frame[34] = ibss ? IEEE80211_CAPINFO_IBSS : IEEE80211_CAPINFO_ESS;
    memcpy(cmd.frame + 36, ies, sizeof(ies));
    uint8_t *end = cmd.frame + 36 + sizeof(ies);
    if (IEEE80211_IS_CHAN_2GHZ(phy.channel)) {
        *end++ = IEEE80211_ELEMID_DSPARMS;
        *end++ = 1;
        *end++ = ieee80211_chan2number(&ic, phy.channel);
    }
    if (!ibss) {
        const uint8_t bcnVer = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP,
            IWX_BEACON_TEMPLATE_CMD);
        /* v14+ repurposed offset 20 from tim_size to btwt_offset (0 = none). */
        if (bcnVer == IWX_FW_CMD_VER_UNKNOWN || bcnVer < 14)
            cmd.tim_length = htole32(sizeof(tim) - 2);
        cmd.tim_offset = htole32(end - cmd.frame);
        memcpy(end, tim, sizeof(tim));
        end += sizeof(tim);
    }
    if (phy.mld_width != IEEE80211_CHAN_WIDTH_20) {
        end = ieee80211_add_htcaps(end, &ic);
        *end++ = IEEE80211_ELEMID_HTOP;
        *end++ = htOpLen;
        *end++ = ieee80211_chan2number(&ic, phy.channel);
        const int first = phy.mld_center_freq - (phy.mld_width == IEEE80211_CHAN_WIDTH_160 ? 70 :
            phy.mld_width == IEEE80211_CHAN_WIDTH_80 ? 30 : 10);
        const int pos = (phy.channel->ic_freq - first) / 20;
        *end++ = IEEE80211_HTOP0_CHW | (pos & 1 ? IEEE80211_HTOP0_SCO_SCB : IEEE80211_HTOP0_SCO_SCA);
        end += htOpLen - 2;
        if (phy.mld_width != IEEE80211_CHAN_WIDTH_40) {
            end = ieee80211_add_vhtcaps(end, &ic);
            auto *op = reinterpret_cast<struct ieee80211_ie_vht_operation *>(end);
            op->ie = IEEE80211_ELEMID_VHT_OPMODE;
            op->len = sizeof(*op) - 2;
            op->chan_width = IEEE80211_VHT_CHANWIDTH_80MHZ;
            const auto center = ieee80211_mhz2ieee(phy.mld_center_freq, IEEE80211_CHAN_5GHZ);
            op->center_freq_seg1_idx = center;
            if (phy.mld_width == IEEE80211_CHAN_WIDTH_160) {
                op->center_freq_seg1_idx = pos < 4 ? center - 8 : center + 8;
                op->center_freq_seg2_idx = center;
            }
            op->basic_mcs_set = htole16(0xfffc);
            end += sizeof(*op);
        }
    }
    const auto length = end - cmd.frame;
    cmd.length = htole16(length);
    return iwx_send_cmd_pdu(sc, IWX_BEACON_TEMPLATE_CMD, 0, offsetof(decltype(cmd), frame) + length, &cmd);
}

/*
 * Pre-MLD can keep 5 GHz data on a separate PHY alongside discovery on 6.
 * Peer slots take priority. Exclude radar channels and passive
 * channels without a beacon hint. On top of that, per firmware:
 * - MLD (BE): another band than any of the station's links (see iwx_mld_listener_setup); 2.4, 5 and 6 GHz
 *   count as separate bands, as for the driver's EMLSR pairs.
 * - legacy (AX): a station at 160 MHz holds its whole 160 MHz group, and a listener inside it on another
 *   channel got the station disconnected during transfers (ForbiddenItlwm, AX201), so not there.
 */
static uint8_t
iwx_awdl_listener_pick(struct iwx_softc *sc, uint8_t only, bool aux6, uint8_t *dataTarget)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    const struct ieee80211_channel *station = !iwx_awdl_standalone_roc(sc) && ni &&
        ni->ni_chan != IEEE80211_CHAN_ANYC ? ni->ni_chan : nullptr;
    const auto &kOrder = ItlAWDL::kSocialChannels;
    auto band = [](const struct ieee80211_channel *c) {
        return IEEE80211_IS_CHAN_2GHZ(c) ? 2 : IEEE80211_IS_CHAN_6GHZ(c) ? 6 : 5;
    };
    auto group160 = [](unsigned c) -> unsigned {
        return c >= 36 && c <= 64 ? 1U : c >= 100 && c <= 128 ? 2U : c >= 149 && c <= 177 ? 3U : 0U;
    };
    unsigned stationNum = 0, groupA = 0, groupB = 0, bands = station ? 1U << band(station) : 0U;
    for (unsigned i = 0; i < ic->ic_mld_link_count && i < IEEE80211_MLD_MAX_LINKS; i++) {
        const struct ieee80211_node *link = ic->ic_mld_links[i].ni;
        if (link && link->ni_chan && link->ni_chan != IEEE80211_CHAN_ANYC)
            bands |= 1U << band(link->ni_chan);
    }
    if (station && band(station) == 5) {
        stationNum = ieee80211_chan2ieee(ic, station);
        if (ni->ni_chw == IEEE80211_CHAN_WIDTH_160 || ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80)
            groupA = group160(stationNum);
        if (ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80 && station->ic_center_freq2)
            groupB = group160(ieee80211_mhz2ieee(station->ic_center_freq2, 0));
    }
    uint8_t common = 0;
    uint8_t why[nitems(kOrder)] = {};
    for (unsigned i = 0; i < nitems(kOrder); ++i) {
        const unsigned c = kOrder[i];
        if (only && c != only)
            continue;
        const struct ieee80211_channel &ch = ic->ic_channels[c];
        if (!ch.ic_flags)
            why[i] |= 1;
        if (!isset(ic->ic_chan_active, c))
            why[i] |= 2;
        if ((ch.ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC)) ||
            !ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, c))
            why[i] |= 4;
        if ((ch.ic_flags & IEEE80211_CHAN_PASSIVE) && !isset(ic->ic_beacon_hint, c))
            why[i] |= 8;
        if (!ItlAWDL::commonSocialMap(ItlAWDL::socialBit(c), ic->ic_awdl_peer_social_map))
            why[i] |= 4;
        const bool sharesStation = station && c == (unsigned)ieee80211_chan2ieee(ic, station);
        if (sc->sc_use_mld_api && ch.ic_flags && (bands & (1U << band(&ch))) && !sharesStation)
            why[i] |= 16;
        if (why[i])
            continue;
        if (!sc->sc_use_mld_api && c != stationNum && group160(c) && (group160(c) == groupA || group160(c) == groupB)) {
            why[i] |= 32;
            continue;
        }
        common |= ItlAWDL::socialBit(c);
    }
    if (only)
        return common ? only : 0;
    const auto &slots = ic->ic_awdl_peer_channel_slots;
    const auto current = sc->sc_listener_chan;
    const uint8_t data = ItlAWDL::peer5GHz(common, slots, current, stationNum,
        ic->ic_awdl_peer_5g_visits, ic->ic_awdl_pick_5g, ic->ic_awdl_live_5g);
    if (dataTarget)
        *dataTarget = data;
    // Pre-MLD AUX cannot carry directed data on 6.
    const bool offer44 = aux6 && !ic->ic_awdl_peer_needs_6 && !ic->ic_awdl_discovery_data &&
        ic->ic_awdl_peer_cycle_tu &&
        slots[0] && slots[2] && (ic->ic_awdl_peer_social_map & ItlAWDL::kSocial44) &&
        (common & ItlAWDL::kSocial44) && !(common & ItlAWDL::kSocial149);
    const uint8_t selected = offer44 ? data :
        ItlAWDL::legacyListener(common, slots, current, data, aux6, !aux6, ic->ic_awdl_peer_5g_visits);
    for (unsigned i = 0; i < nitems(kOrder); i++)
        if (selected == kOrder[i])
            why[i] |= 0x80;
    memcpy(ic->ic_awdl_listener_why, why, sizeof(why));
    ic->ic_awdl_listener_station = station ? ieee80211_chan2ieee(ic, station) : 0;
    if (!sc->sc_use_mld_api)
        ic->ic_awdl_second_chan = ic->ic_awdl_legacy_protection && !iwx_legacy_any(sc) &&
            !sc->sc_sap.stack && !sc->sc_awdl_peer_busy && !iwx_awdl_recent_data(sc, iwx_uptime_us()) ?
            ItlAWDL::alternate5GHz(current, stationNum, common) : 0;
    return selected;
}

static iwx_phy_ctxt
iwx_legacy_listener_phy(struct iwx_softc *sc, uint8_t chan)
{
    auto next = sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    next.channel = &sc->sc_ic.ic_channels[chan];
    next.mld_config_valid = 1;
    iwx_awdl_go_standalone_width(sc, chan, next.mld_width, next.mld_center_freq);
    return next;
}

/*
 * Standing AWDL data uses a GO MAC/link, beacon/TIM, MCAST station/TID 0,
 * broadcast management station/TID 15, and separate unicast peer queues.
 * The role is independent of infrastructure association; scans and joins
 * release it before taking the radio. Pure LISTENER remains a receive context.
 */
int ItlIwx::
iwx_mld_listener_setup(struct iwx_softc *sc, uint8_t chan)
{
    struct ieee80211com *ic = &sc->sc_ic;
    if (sc->sc_sap.active && itlAWDLStandingFlag()) {
        if (!sc->sc_sap.awdl_demoted)
            sc->sc_sap.awdl_color = (sc->sc_sap.awdl_color + 1) & 0xff;
        sc->sc_sap.awdl_demoted = true;
        return iwx_mld_p2p_setup(sc);
    }
    uint32_t stage = 0;
    int err = 0, queue = -1, dataQueue = -1, mcastQueue = -1;
    bool mac_added = false, link_added = false, phy_added = false, phy_incomplete = false;
    bool link_active = false, sta_added = false, bcast_added = false;
    bool queue_added = false, data_queue_added = false;
    bool mcast_added = false, mcast_queue_added = false, sf_held = false;
    bool activationDeferred = false;
    // MCAST/TID 0 is an AP/GO resource. A P2P client cannot carry AWDL's
    // no-DS group data through that station; use GO even without infrastructure.
    // Supported regdomains (NVM_CHANNEL_IBSS set, e.g. US/learned 0xf4b on ch149) run STA + IBSS.
    // On MLD FW92, FW_MAC_TYPE_LISTENER asserts LMAC_FATAL 0x4e at Stage 7 (tid=8 TXQ); if the
    // channel does not yet have NVM_CHANNEL_IBSS, defer standing setup and let AUX ROC serve
    // discovery until LAR updates the channel table, avoiding FW crash and HE80 demotion.
    const bool canIbss = iwx_awdl_want_ibss(sc) && iwx_awdl_channel_allows_ibss(sc, chan);
    if (sc->sc_use_mld_api && itlAWDLStandingFlag() && !canIbss)
        return EAGAIN;
    const bool go = itlAWDLStandingFlag() && canIbss;
    const bool offHome = go && chan != iwx_awdl_go_home_channel(sc);
    const bool dedicatedGroup = go;
    const int mgmtSta = dedicatedGroup ? IWX_AWDL_BCAST_STA_ID : IWX_LISTENER_STA_ID;
    const int mgmtTid = dedicatedGroup ? IWX_MGMT_TID : IWX_MAX_TID_COUNT;
    int generation = sc->sc_generation;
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

    /* The GO owns separate management and multicast stations. */
    {
        const int topSta = dedicatedGroup ? IWX_AWDL_MCAST_STA_ID : mgmtSta;
        if (ic->ic_mld_link_count > 2 || sc->sc_capa_num_stations <= topSta || !chan)
            return ENOTSUP;
    }

    const uint8_t bcnVer = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP,
        IWX_BEACON_TEMPLATE_CMD);
    if (go && (!ic->ic_awdl_addr_gen || bcnVer < 13 || bcnVer > 15))
        return ENOTSUP;
    const bool ibss = go && canIbss;
    sc->sc_listener_go = go;
    sc->sc_listener_ibss = ibss;
    sc->sc_listener_bi = go ? kAwdlGoBeaconInterval : ic->ic_awdl_sync_period_tu;
    setupStage(1);
    if (go && !isset(sc->sc_ucode_api, kSmartFifoOffload)) {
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
        if (ic->ic_awdl_addr_gen)
            IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_awdl_addr);
        else {
            IEEE80211_ADDR_COPY(cmd.local_mld_addr, ic->ic_myaddr);
            cmd.local_mld_addr[0] ^= 0x02;
        }
        if (go) {
            const bool allowHe = !IEEE80211_IS_CHAN_2GHZ(&ic->ic_channels[chan]);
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
        mac_added = true;
    }
    setupStage(2);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    if ((err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_ADD, 0, 0)) != 0)
        goto fail;
    link_added = true;
    setupStage(3);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    {
        /*
         * Match upstream linux-iwlwifi/mld: when the standing AWDL link runs
         * on the station's home channel, bind the link to the station's active
         * PHY context rather than creating a second PHY on the same channel.
         * BE200 FW92 asserts (UMAC 0x200014fc) when activating a second PHY
         * context on the same 5 GHz channel as the station link.
         */
        struct iwx_phy_ctxt *homePhy = nullptr;
        if (go && !offHome && ic->ic_state == IEEE80211_S_RUN && ic->ic_bss) {
            auto *in = reinterpret_cast<struct iwx_node *>(ic->ic_bss);
            if (in->in_phyctxt && in->in_phyctxt->channel &&
                ieee80211_chan2ieee(ic, in->in_phyctxt->channel) == chan)
                homePhy = in->in_phyctxt;
        }
        memset(&sc->sc_listener_phy, 0, sizeof(sc->sc_listener_phy));
        sc->sc_listener_phy.channel = &ic->ic_channels[chan];
        sc->sc_listener_phy.mld_config_valid = 1;
        sc->sc_listener_phy.mld_width = IEEE80211_CHAN_WIDTH_20;
        if (homePhy) {
            sc->sc_listener_phy.id = homePhy->id;
            sc->sc_listener_phy.color = homePhy->color;
            iwx_awdl_go_width(sc, sc->sc_listener_phy.mld_width, sc->sc_listener_phy.mld_center_freq);
            sc->sc_listener_phy_owned = false;
        } else {
            sc->sc_listener_phy.id = IWX_NUM_PHY_CTX - 1;
            if (go && !offHome)
                iwx_awdl_go_width(sc, sc->sc_listener_phy.mld_width, sc->sc_listener_phy.mld_center_freq);
            else if (go)
                iwx_awdl_go_standalone_width(sc, chan, sc->sc_listener_phy.mld_width, sc->sc_listener_phy.mld_center_freq);
            else
                sc->sc_listener_phy.mld_center_freq = sc->sc_listener_phy.channel->ic_freq;
            sc->sc_listener_phy_owned = true;
            phy_incomplete = true;
            if ((err = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1, IWX_FW_CTXT_ACTION_ADD, 0)) != 0)
                goto fail;
            phy_incomplete = false;
            phy_added = true;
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
    if (go && phy_added && iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_MLD_RLC_CONFIG_CMD) == 2) {
        struct {
            uint32_t phy_id;
            uint32_t rx_chain_info;
            uint32_t rlc_reserved;
            uint32_t sad[4];
            uint8_t flags;
            uint8_t reserved[3];
        } __packed rlc = {};
        const unsigned chains = iwx_num_of_ant(iwx_fw_valid_rx_ant(sc)) > 1 ? 2 : 1;
        rlc.phy_id = htole32(sc->sc_listener_phy.id);
        rlc.rx_chain_info = htole32((iwx_fw_valid_rx_ant(sc) << IWX_PHY_RX_CHAIN_VALID_POS) |
            (chains << IWX_PHY_RX_CHAIN_CNT_POS) | (chains << IWX_PHY_RX_CHAIN_MIMO_CNT_POS));
        err = iwx_send_cmd_pdu(sc, iwx_cmd_id(IWX_MLD_RLC_CONFIG_CMD, IWX_DATA_PATH_GROUP, 2),
            0, sizeof(rlc), &rlc);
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
    if (go && (!iwx_awdl_standing_ready(sc) || sc->sc_mld_link_updates ||
        (sc->sc_mld_active_links & (sc->sc_mld_active_links - 1)))) {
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
    link_active = true;
    if (go) {
        setupStage(51);
        const uint32_t baseFull = IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO |
            IWX_MLD_LINK_CONTEXT_MODIFY_PROTECT_FLAGS |
            IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS |
            IWX_MLD_LINK_CONTEXT_MODIFY_BEACON_TIMING;
        const bool tryHeLink = ibss && !sc->sc_awdl_he_disabled &&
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
        cmd.mfp = htole32(1);
        iwx_record_sta_config(sc, "listener-sta", &cmd);
        err = iwx_mld_send_sta_cfg(sc, &cmd);
        if (err)
            goto fail;
        sta_added = true;
    }
    if (dedicatedGroup) {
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
        if (!iwx_nic_lock(sc)) {
            err = EBUSY;
            goto fail;
        }
        mcastQueue = iwx_tvqm_enable_txq(sc, 0, 0, IWX_DEFAULT_QUEUE_SIZE, IWX_AWDL_MCAST_STA_ID);
        iwx_nic_unlock(sc);
        if (generation != sc->sc_generation) {
            err = ENXIO;
            goto fail;
        }
        if (mcastQueue < 0) {
            err = -mcastQueue;
            goto fail;
        }
        mcast_queue_added = true;
    }
    if (dedicatedGroup) {
        setupStage(11);
        if (generation != sc->sc_generation) {
            err = ENXIO;
            goto fail;
        }
        /* Broadcast management has its own station on the same firmware link. */
        struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
        cmd.sta_id = htole32(mgmtSta);
        cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
        cmd.station_type = htole32(IWX_STA_GENERAL_PURPOSE);
        cmd.mfp = htole32(1);
        if (ibss) {
            IEEE80211_ADDR_COPY(cmd.peer_mld_address, kAwdlBssid);
            IEEE80211_ADDR_COPY(cmd.peer_link_address, kAwdlBssid);
        } else {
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
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    if (!iwx_nic_lock(sc)) {
        err = EBUSY;
        goto fail;
    }
    queue = iwx_tvqm_enable_txq(sc, mgmtTid, 0, IWX_DEFAULT_QUEUE_SIZE, mgmtSta);
    iwx_nic_unlock(sc);
    if (generation != sc->sc_generation) {
        err = ENXIO;
        goto fail;
    }
    if (queue < 0) {
        err = -queue;
        goto fail;
    }
    queue_added = true;
    if (!go) {
        setupStage(9);
        if (!iwx_nic_lock(sc)) {
            err = EBUSY;
            goto fail;
        }
        dataQueue = iwx_tvqm_enable_txq(sc, 0, 0, IWX_DEFAULT_QUEUE_SIZE, IWX_LISTENER_STA_ID);
        iwx_nic_unlock(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (dataQueue < 0) {
            err = -dataQueue;
            goto fail;
        }
        data_queue_added = true;
    }
    // Do not attach a separate P2P_DEVICE discovery link to an active MLD GO:
    // SESSION_PROTECTION_CMD (P2P_DEVICE_DISCOV) on IWX_P2P_MAC_ID preempts
    // IWX_LISTENER_MAC_ID and freezes all GO TX queues (unicast/mcast/bcast)
    // for the entire AW window, causing unicast frames to flush after the AW
    // ends with FAIL_LONG_LIMIT (0x83). The active GO link already owns its
    // PHY (offline/same-channel) or time-slices natively via firmware MCC.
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
    if (go && phy_added) {
        err = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1,
            IWX_FW_CTXT_ACTION_MODIFY, 0);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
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
    ic->ic_awdl_passive_chan = ibss && chan == 44 && iwx_awdl_ctrl_chan(sc, 149) ? 149 : 0;
    if (go && chan != 6) {
        // AUX ROC covers discovery on 6; GO retains every data station and queue.
        ic->ic_awdl_listener_rx_chan = ic->ic_awdl_listener_tx_chan =
            isset(ic->ic_chan_active, 6) ? 6 : 0;
        ic->ic_awdl_target_5g_chan = 0;
    } else {
        ic->ic_awdl_listener_rx_chan = ic->ic_awdl_listener_tx_chan = 0;
        ic->ic_awdl_target_5g_chan = go && chan == 6 ? iwx_awdl_discovery_target(sc) : 0;
    }
    if (go)
        XYLog("AWDL %s primary=%u center=%u mode=%u phy=%u(%s)\n",
            ibss ? "IBSS" : "GO", chan,
            sc->sc_listener_phy.mld_center_freq, iwx_phy_context_width(ic, &sc->sc_listener_phy),
            sc->sc_listener_phy.id, sc->sc_listener_phy_owned ? "own" : "shared");
    ic->ic_awdl_roc_qid = queue;
    sc->sc_listener_chan = chan;
    sc->sc_awdl_peer_rate_chan = chan;
    sc->sc_awdl_peer_rate_width = sc->sc_listener_phy.mld_width;
    ic->ic_awdl_listener_chan = chan;
    ic->ic_awdl_listener_width = sc->sc_listener_phy.mld_width;
    {
        const uint8_t announce = iwx_awdl_go_home_channel(sc);
        ic->ic_awdl_announce_home_chan = announce && announce != 6 && chan == announce ? announce : 0;
    }
    // A private discovery PHY needs bounded windows beside the GO.
    ic->ic_awdl_listener_dwell_limit_tu = sc->sc_awdl_discovery_stage == 2 &&
        sc->sc_listener_phy_owned && sc->sc_awdl_discovery_phy == sc->sc_listener_phy.id ?
        kIWXAWDLDiscoveryMaxTU : 0;
    sc->sc_listener_addr_gen = ic->ic_awdl_addr_gen;
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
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
    sc->sc_listener_phy_owned = false;
    ic->ic_awdl_listener_stage = (uint8_t)stage;
    ic->ic_awdl_listener_code = err;
    if (ibss && (ic->ic_state == IEEE80211_S_RUN || sc->sc_mld_active_links) &&
        err && !activationDeferred && !(sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
        sc->sc_listener_ibss_linked_failed = true;
        XYLog("AWDL IBSS linked setup failed stage=%u err=%d, falling back to GO\n",
            stage, err);
    } else if (go && (stage == 5 || stage == 51 || stage == 52) && err &&
        !activationDeferred && !(sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
        sc->sc_listener_failed_chan = chan;
        sc->sc_listener_failed_home = iwx_awdl_go_home_channel(sc);
    }
    if (generation == sc->sc_generation &&
        !(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        if (phy_incomplete) {
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            return err;
        }
        int cleanup = go ? iwx_awdl_discovery_stop(sc) : 0;
        if (!cleanup && generation == sc->sc_generation &&
            sc->sc_p2p_mac && sc->sc_p2p_ext_disc) {
            cleanup = iwx_mld_p2p_mac_cmd(sc, IWX_FW_CTXT_ACTION_MODIFY,
                sc->sc_p2p_promisc, false);
            if (!cleanup) {
                sc->sc_p2p_ext_disc = 0;
                sc->sc_p2p_handle_addr = 0;
            }
        }
        if (!cleanup && queue_added && generation == sc->sc_generation) {
            cleanup = iwx_mld_queue_cmd(sc, 1U << mgmtSta,
                mgmtTid, 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return err;
            if (!cleanup)
                iwx_free_tx_ring(sc, &sc->txq[queue]);
        }
        if (!cleanup && data_queue_added && generation == sc->sc_generation) {
            cleanup = iwx_mld_queue_cmd(sc, 1U << IWX_LISTENER_STA_ID,
                0, 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return err;
            if (!cleanup)
                iwx_free_tx_ring(sc, &sc->txq[dataQueue]);
        }
        if (!cleanup && mcast_queue_added && generation == sc->sc_generation) {
            cleanup = iwx_mld_queue_cmd(sc, 1U << IWX_AWDL_MCAST_STA_ID,
                0, 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return err;
            if (!cleanup)
                iwx_free_tx_ring(sc, &sc->txq[mcastQueue]);
        }
        if (!cleanup && generation == sc->sc_generation && bcast_added) {
            struct iwx_mld_mvm_remove_sta_cmd cmd = {};
            cmd.sta_id = htole32(mgmtSta);
            cleanup = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
                IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
        }
        if (!cleanup && generation == sc->sc_generation && mcast_added) {
            struct iwx_mld_mvm_remove_sta_cmd cmd = {};
            cmd.sta_id = htole32(IWX_AWDL_MCAST_STA_ID);
            cleanup = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
                IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
        }
        if (!cleanup && generation == sc->sc_generation && sta_added) {
            struct iwx_mld_mvm_remove_sta_cmd cmd = {};
            cmd.sta_id = htole32(IWX_LISTENER_STA_ID);
            cleanup = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
                IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
        }
        if (!cleanup && generation == sc->sc_generation && link_active)
            cleanup = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY,
                IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 0);
        if (!cleanup && generation == sc->sc_generation && link_added) {
            struct iwx_mld_link_config_cmd cmd = {};
            cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
            cmd.link_id = htole32(IWX_LISTENER_LINK_ID);
            cmd.phy_id = htole32(IWX_FW_CTXT_INVALID);
            cleanup = iwx_mld_send_link_cfg(sc, &cmd);
        }
        if (!cleanup && generation == sc->sc_generation && mac_added) {
            struct iwx_mld_mac_config_cmd cmd = {};
            cmd.id_and_color = htole32(IWX_LISTENER_MAC_ID);
            cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
            cleanup = iwx_mld_send_mac_cfg(sc, &cmd);
        }
        if (!cleanup && generation == sc->sc_generation && phy_added)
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
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        } else if (activationDeferred && generation == sc->sc_generation) {
            // A station transition interrupted setup before activation. Retry after a clean rollback.
            sc->sc_listener_tries--;
            ic->ic_awdl_listener_tries = sc->sc_listener_tries;

        }
    }
    if (generation == sc->sc_generation) {
        sc->sc_listener_go = 0;
        sc->sc_listener_ibss = false;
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
    sc->sc_ic.ic_awdl_second_chan = 0;
    sc->sc_ic.ic_awdl_second_roc = false;
    sc->sc_ic.ic_awdl_listener_width = 0;
    sc->sc_ic.ic_awdl_listener_dwell_limit_tu = 0;

    const auto removeQueue = [&](int &qid, int sta, int tid) -> int {
        if (qid < 0)
            return 0;
        if (sc->txq[qid].queued)
            return EBUSY;
        const int err = iwx_mld_queue_cmd(sc, 1U << sta, tid, 1, 0, 0, 0, nullptr, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (!err) {
            iwx_free_tx_ring(sc, &sc->txq[qid]);
            qid = -1;
        }
        return err;
    };
    const auto removeStation = [&](int sta) -> int {
        struct iwx_mld_mvm_remove_sta_cmd cmd = {};
        cmd.sta_id = htole32(sta);
        return iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
            IWX_MLD_STA_REMOVE_CMD), 0, sizeof(cmd), &cmd);
    };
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
            if ((err = removeQueue(sc->sc_awdl_ch6_qid, IWX_AUX_STA_ID, IWX_MAX_TID_COUNT)) ||
                (err = removeStation(IWX_AUX_STA_ID)))
                return err;
            if (generation != sc->sc_generation)
                return ENXIO;
            sc->sc_aux_roc_sta = 0;
        }
        err = iwx_awdl_discovery_stop(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
            if (!sc->sc_awdl_secondary[i].used)
                continue;
            err = iwx_awdl_secondary_remove(sc, i);
            if (err || generation != sc->sc_generation)
                return err ? err : ENXIO;
        }
        const int stations[] = {IWX_AWDL_PEER_STA_ID, IWX_AWDL_BCAST_STA_ID,
            IWX_AWDL_MCAST_STA_ID};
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
            if ((err = removeQueue(sc->sc_awdl_peer_qid, IWX_AWDL_PEER_STA_ID, 0)) ||
                (err = removeQueue(sc->sc_awdl_peer_mgmt_qid, IWX_AWDL_PEER_STA_ID, IWX_MGMT_TID)) ||
                (err = removeQueue(sc->sc_awdl_peer_llw_qid, IWX_AWDL_PEER_STA_ID, 6)) ||
                (err = removeStation(IWX_AWDL_PEER_STA_ID)))
                return err;
            if (generation != sc->sc_generation)
                return ENXIO;
        }
        if ((err = removeQueue(sc->sc_aux_roc_qid, IWX_AWDL_BCAST_STA_ID, IWX_MGMT_TID)) ||
            (err = removeStation(IWX_AWDL_BCAST_STA_ID)))
            return err;
        if (generation != sc->sc_generation)
            return ENXIO;
        if ((err = removeQueue(sc->sc_awdl_mcast_qid, IWX_AWDL_MCAST_STA_ID, 0)) ||
            (err = removeStation(IWX_AWDL_MCAST_STA_ID)))
            return err;
        if (generation != sc->sc_generation)
            return ENXIO;
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY,
            IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 0);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        struct iwx_mld_link_config_cmd link = {};
        link.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        link.link_id = htole32(IWX_LISTENER_LINK_ID);
        link.phy_id = htole32(IWX_FW_CTXT_INVALID);
        err = iwx_mld_send_link_cfg(sc, &link);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        struct iwx_mld_mac_config_cmd mac = {};
        mac.id_and_color = htole32(IWX_LISTENER_MAC_ID);
        mac.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        err = iwx_mld_send_mac_cfg(sc, &mac);
        if (generation != sc->sc_generation)
            return ENXIO;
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
        return iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);
    };
    int err = stop();
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err && sc->sc_listener_go && !isset(sc->sc_ucode_api, kSmartFifoOffload)) {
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
    sc->sc_ic.ic_awdl_announce_home_chan = 0;
    sc->sc_ic.ic_awdl_target_5g_chan = 0;
    sc->sc_ic.ic_awdl_tx_qos = 0;
    sc->sc_ic.ic_awdl_llw_qos = 0;
    sc->sc_listener_chan = 0;
    sc->sc_listener_state = IWX_AWDL_LISTENER_DOWN;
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
    sc->sc_awdl_tlc_rate_kbps = 0;
    sc->sc_awdl_peer_rate_ready = false;
    sc->sc_awdl_peer_llw_rate_ready = false;
    sc->sc_awdl_peer_rate_chan = 0;
    sc->sc_awdl_peer_tx_seq = sc->sc_awdl_peer_llw_tx_seq = 0;
    sc->sc_awdl_peer_error = sc->sc_awdl_peer_llw_error = 0;
    sc->sc_awdl_peer_llw_requested = false;
    sc->sc_awdl_ba_pending = sc->sc_awdl_ba_reply_pending = 0;
    sc->sc_awdl_primary_use_us = 0;
    memset(sc->sc_awdl_peer_addr, 0, sizeof(sc->sc_awdl_peer_addr));
    memset(sc->sc_awdl_peer_target, 0, sizeof(sc->sc_awdl_peer_target));
    return 0;
}

/*
 * The pre-MLD listener's MAC: awdl0's address, AWDL's BSSID, the band's mandatory rates. Promiscuous only on a
 * channel other than the station's, where it can't take the station's frames.
 */
int ItlIwx::
iwx_legacy_listener_mac(struct iwx_softc *sc, uint32_t action, uint8_t chan, bool sameChannel)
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
    cmd.filter_flags = htole32(sameChannel ? IWX_MAC_FILTER_ACCEPT_GRP :
        (IWX_MAC_FILTER_IN_PROMISC | IWX_MAC_FILTER_IN_CONTROL_AND_MGMT |
         IWX_MAC_FILTER_ACCEPT_GRP));
    return iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
}

static bool iwx_legacy_peers_idle(struct iwx_softc *sc)
{
    if (!iwx_legacy_any(sc))
        return true;
    for (auto &p : sc->sc_legacy_peers)
        if (p.used)
            p.legacy_ba_remove = 1;
    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return false;
}

static void
iwx_awdl_listener_rates(struct iwx_softc *sc, uint8_t chan)
{
    const uint8_t width = chan ? sc->sc_listener_phy.mld_width : 0;
    sc->sc_ic.ic_awdl_listener_chan = chan;
    sc->sc_ic.ic_awdl_listener_width = width;
    if (chan && sc->sc_awdl_peer_rate_chan == chan && sc->sc_awdl_peer_rate_width == width)
        return;
    sc->sc_awdl_peer_rate_ready = sc->sc_awdl_peer_llw_rate_ready = false;
    sc->sc_awdl_peer_tlc_configured = 0;
    for (auto &peer : sc->sc_awdl_secondary) {
        peer.rate_ready = peer.llw_rate_ready = 0;
        peer.tlc_configured = 0;
    }
    sc->sc_awdl_peer_rate_chan = chan;
    sc->sc_awdl_peer_rate_width = width;
}

/*
 * The listener stays for the whole AWDL session, across the station's joins, and a join can take the station
 * somewhere the listener can't stay. Called once the station's channel (and, with MLD, its links) is known and
 * before any of its contexts is programmed.
 * - MLD GO/IBSS: rebuild when its PHY or width changes.
 * - MLD monitor: when a station link lands in the listener's band (band steering, a 2.4 GHz network), the listener
 *   moves first, as mac80211 moves a link to another channel context: deactivate, PHY MODIFY (one LMAC without
 *   CDB, so MODIFY crosses bands, as in iwlmvm), rates for the new band, activate. With no channel left it
 *   stays inactive until the next join.
 * - pre-MLD: change width or primary in place. Cross-band changes need a new binding.
 */
void ItlIwx::
iwx_awdl_listener_refit(struct iwx_softc *sc, uint8_t requested)
{
    struct ieee80211com *ic = &sc->sc_ic;
    const int generation = sc->sc_generation;
    uint8_t chan;
    int err = 0;

    if (!iwx_awdl_listener_is_up(sc))
        return;
    if (!sc->sc_use_mld_api) {
        if (!ic->ic_bss || sc->sc_awdl_discovery_state || sc->sc_listener_stop_pending)
            return;
        auto *phy = &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
        const uint8_t want = requested ? iwx_awdl_listener_pick(sc, requested) :
            iwx_awdl_listener_pick(sc, 0, ic->ic_awdl_listener_rx_chan == 6);
        if (requested && (!want || (requested != ic->ic_awdl_second_chan &&
            requested != sc->sc_listener_chan) || iwx_legacy_any(sc)))
            return;
        if (!want || IEEE80211_IS_CHAN_2GHZ(phy->channel) != IEEE80211_IS_CHAN_2GHZ(&ic->ic_channels[want])) {
            iwx_legacy_listener_release(sc, LegacyRelease::Retune);
            return;
        }
        const auto next = iwx_legacy_listener_phy(sc, want);
        const auto old = *phy;
        const bool change = want != sc->sc_listener_chan || next.mld_width != old.mld_width;
        if (change && (sc->sc_awdl_peer_busy || sc->txq[sc->sc_aux_roc_qid].queued ||
            !iwx_legacy_peers_idle(sc)))
            return;
        const auto state = sc->sc_listener_state;
        const auto pending = sc->ns_nstate;
        sc->sc_listener_state = IWX_AWDL_LISTENER_SETTING_UP;
        if (change)
            err = iwx_phy_ctxt_apply(sc, phy, next, 1, 1, 0);
        if (!err) {
            // Preserve ACKs while the peer station exists, even between Block Ack sessions.
            const bool sameChannel = (!iwx_awdl_standalone_roc(sc) &&
                ic->ic_bss->ni_chan == next.channel) || iwx_legacy_any(sc);
            err = iwx_legacy_listener_mac(sc, IWX_FW_CTXT_ACTION_MODIFY, want, sameChannel);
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
        if (err)
            return;
        sc->sc_listener_addr_gen = ic->ic_awdl_addr_gen;
        if (change) {
            ic->ic_awdl_second_chan = requested ? sc->sc_listener_chan : 0;
            sc->sc_listener_chan = ic->ic_awdl_listener_chan = want;
            if (sc->sc_awdl_handle_after_us)
                sc->sc_awdl_handle_after_us = iwx_uptime_us() + kAwdlSchedSettleUS;
            ic->ic_awdl_listener_width = phy->mld_width;
            sc->sc_listener_width = phy->mld_width == IEEE80211_CHAN_WIDTH_80 ? 80 : 20;
            sc->sc_awdl_rate_step = 0;
            sc->sc_awdl_rate_ok = sc->sc_awdl_rate_fail = 0;
            sc->sc_awdl_peer_rate_ready = sc->sc_awdl_peer_llw_rate_ready = false;
            sc->sc_awdl_peer_tlc_configured = 0;
            sc->sc_awdl_peer_rate_chan = want;
            sc->sc_awdl_peer_rate_width = sc->sc_listener_width;
        }
        return;
    }
    if (iwx_awdl_listener_refitting(sc) || iwx_awdl_ch6_roc_preparing(sc) ||
        sc->sc_awdl_peer_busy || sc->sc_listener_stop_pending)
        return;
    chan = iwx_awdl_standing_channel(sc);
    const bool go = sc->sc_listener_go;
    const uint64_t now = iwx_uptime_us();
    const bool addrChanged = ic->ic_awdl_addr_gen && sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen;
    if (addrChanged || (go && !iwx_awdl_go_matches_channel(sc, sc->sc_listener_chan))) {
        // FW92 asserted 0x20101a28 on PHY_CONTEXT_CMD with a peer still
        // attached. Retire BA, stations and links before changing IBSS width.
        const bool sameLink = !addrChanged && sc->sc_listener_ibss && chan && chan == sc->sc_listener_chan;
        const bool widen = sameLink && ic->ic_awdl_sta_link_suspended && iwx_awdl_coex_rewidth_pending(sc);
        err = iwx_awdl_mld_standing_stop(sc, ic->ic_state == IEEE80211_S_RUN, !addrChanged);
        if (err || generation != sc->sc_generation || sc->sc_listener_stop_pending)
            return;
        // The aligned timer may already be armed for the end of a full cycle.
        // Hand off once, through normal listen admission, without waiting for TX.
        if (widen)
            task_add(sc->sc_nswq, &sc->sc_awdl_listen_task);
        return;
    }
    if (chan == sc->sc_listener_chan) {
        sc->sc_listener_candidate = 0;
        return;
    }
    // ForbiddenItlwm #35/#68: protect active 5 GHz links from oscillation.
    // A move to or from discovery cannot wait on retries to an absent peer.
    const auto pending = [sc](int qid) { return qid >= 0 && sc->txq[qid].queued; };
    if (chan && chan != 6 && sc->sc_listener_chan && sc->sc_listener_chan != 6 &&
        (go || iwx_awdl_listener_pick(sc, sc->sc_listener_chan))) {
        constexpr uint64_t settleUs = 1000000ULL;
        constexpr uint64_t dataQuietUs = 1000000ULL;
        if (sc->sc_listener_candidate != chan) {
            sc->sc_listener_candidate = chan;
            sc->sc_listener_candidate_us = now;
            return;
        }
        if (now - sc->sc_listener_candidate_us < settleUs ||
            (sc->sc_listener_last_data_us && now - sc->sc_listener_last_data_us < dataQuietUs))
            return;
    }
    if (go || sc->sc_awdl_discovery_stage) {
        // Rebuild both links together when their shared PHY changes.
        if (!sc->sc_awdl_discovery_state || now >= sc->sc_awdl_discovery_deadline_us)
            iwx_awdl_mld_standing_stop(sc, ic->ic_state == IEEE80211_S_RUN, true);
        return;
    }

    sc->sc_listener_state = IWX_AWDL_LISTENER_REFITTING;
    ic->ic_awdl_listen_chan = 0;
    if (sc->sc_listener_chan) {
        const int mgmtSta = sc->sc_listener_go ?
            IWX_AWDL_BCAST_STA_ID : IWX_LISTENER_STA_ID;
        const int owners[] = {IWX_LISTENER_STA_ID, IWX_AWDL_BCAST_STA_ID,
            IWX_AWDL_MCAST_STA_ID, IWX_AWDL_PEER_STA_ID};
        const auto hasPending = [&](int owner) {
            return (owner == mgmtSta && pending(sc->sc_aux_roc_qid)) ||
                (owner == IWX_LISTENER_STA_ID && pending(sc->sc_awdl_listener_data_qid)) ||
                (owner == IWX_AWDL_MCAST_STA_ID && pending(sc->sc_awdl_mcast_qid)) ||
                (owner == IWX_AWDL_PEER_STA_ID &&
                    (pending(sc->sc_awdl_peer_qid) || pending(sc->sc_awdl_peer_llw_qid) ||
                        pending(sc->sc_awdl_peer_mgmt_qid)));
        };
        for (int owner : owners) {
            if (!hasPending(owner))
                continue;
            err = iwx_flush_sta_tids(sc, owner, 0xffff);
            if (generation != sc->sc_generation)
                return;
            if (err)
                goto fail;
            if (hasPending(owner)) {
                err = EBUSY;
                goto fail;
            }
        }
        for (unsigned i = 0; sc->sc_listener_go && i < nitems(sc->sc_awdl_secondary); i++) {
            const auto &peer = sc->sc_awdl_secondary[i];
            if (!peer.added || (!pending(peer.data_qid) && !pending(peer.llw_qid) && !pending(peer.mgmt_qid)))
                continue;
            err = iwx_flush_sta_tids(sc, IWX_AWDL_SECONDARY_STA_ID + i, 0xffff);
            if (generation != sc->sc_generation)
                return;
            if (err || pending(peer.data_qid) || pending(peer.llw_qid) || pending(peer.mgmt_qid)) {
                if (!err)
                    err = EBUSY;
                goto fail;
            }
        }
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 0);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
    }
    sc->sc_listener_chan = 0;
    ic->ic_awdl_listener_chan = 0;
    ic->ic_awdl_listener_width = 0;
    if (chan) {
        sc->sc_listener_phy.channel = &ic->ic_channels[chan];
        err = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1, IWX_FW_CTXT_ACTION_MODIFY, 0);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY,
            IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO | IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS, 0);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 1);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
        sc->sc_listener_chan = chan;
    }
    iwx_awdl_listener_rates(sc, chan);
    for (unsigned i = 0; i < nitems(sc->sc_awdl_ba_requests); ++i)
        if (sc->sc_awdl_ba_requests[i].chan != chan)
            sc->sc_awdl_ba_reply_pending &= ~(1U << i);
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    sc->sc_listener_candidate = 0;
    ic->ic_awdl_listener_code = 0;
    return;
fail:
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    ic->ic_awdl_listener_code = err;
}

// The pre-MLD LISTENER has its own PHY and binding (ForbiddenItlwm, WarnerATCN).
// A P2P Device on that binding reserves airtime. A second can handle discovery on 6.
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
    if (err)
        return err;

    err = shared ? iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_MODIFY, IWX_LISTENER_MAC_ID, id) :
        iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_ADD, id);
    if (err && generation == sc->sc_generation)
        iwx_legacy_awdl_unbind(sc, phy, id, false);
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
        if (!err && sc->sc_ic.ic_awdl_legacy_protection)
            err = iwx_legacy_awdl_unbind(sc, phy, IWX_P2P_MAC_ID, true);
        if (!err)
            err = iwx_legacy_awdl_unbind(sc, phy, IWX_LISTENER_MAC_ID, true);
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
    const bool protection = !sc->sc_p2p_mac && sc->sc_device_family >= IWX_DEVICE_FAMILY_22000 &&
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_SESSION_PROT_CMD) &&
        iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD) == 1 &&
        iwx_lookup_notif_ver(sc, IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_NOTIF) == 2;
    const bool aux6 = protection && !sc->sc_sap.stack &&
        in->in_phyctxt != &sc->sc_phyctxt[IWX_P2P_PHY_IDX] &&
        isset(ic->ic_chan_active, 6);
    uint8_t dataTarget;
    const uint8_t chan = iwx_awdl_listener_pick(sc, 0, aux6, &dataTarget);
    if (!chan)
        return ENOTSUP;
    const bool sameChannel = ic->ic_state == IEEE80211_S_RUN && in->in_phyctxt->channel == &ic->ic_channels[chan];
    const auto next = iwx_legacy_listener_phy(sc, chan);
    uint8_t stage = 1;
    int err = iwx_phy_ctxt_apply(sc, phy, next, 1, 1, 0);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    stage = 2;
    err = iwx_legacy_listener_mac(sc, IWX_FW_CTXT_ACTION_ADD, chan, sameChannel);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    stage = 3;
    err = iwx_legacy_binding_cmd(sc, phy, IWX_FW_CTXT_ACTION_ADD, IWX_LISTENER_MAC_ID);
    if (err) {
        if (generation == sc->sc_generation)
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
    sc->sc_listener_chan = chan;
    ic->ic_awdl_listener_chan = chan;
    ic->ic_awdl_target_5g_chan = chan == 6 ? dataTarget : 0;
    ic->ic_awdl_listener_width = phy->mld_width;
    sc->sc_listener_width = phy->mld_width == IEEE80211_CHAN_WIDTH_80 ? 80 : 20;
    sc->sc_awdl_rate_step = 0;
    sc->sc_awdl_rate_ok = sc->sc_awdl_rate_fail = 0;
    sc->sc_awdl_handle_after_us = protection ? iwx_uptime_us() + kAwdlSchedSettleUS : 0;
    sc->sc_listener_addr_gen = ic->ic_awdl_addr_gen;
    sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
    ic->ic_awdl_listener_stage = 0;
    ic->ic_awdl_listener_code = 0;
    return 0;
fail:
    if (generation != sc->sc_generation)
        return ENXIO;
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
        ic->ic_awdl_listener_dwell_limit_tu = iwx_awdl_legacy_protection_context(sc, chan) ? kIWXAWDLDiscoveryMaxTU : 0;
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

/*
 * What iwx_p2p_setup() does for the MLD API: the P2P Device MAC (ADD once,
 * MODIFY when awdl0's address or the promiscuous request changes) and the aux
 * station. There is no PHY context or binding to program: the channel travels
 * with ROC_CMD.
 */
int ItlIwx::
iwx_mld_p2p_setup(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    const int generation = sc->sc_generation;
    uint32_t stage = 0;
    int err = 0;

    // Bounded P2P_DEVICE ROC has no BSSID match for AWDL (00:25:00:ff:94:73),
    // so PROMISC is needed during discovery ROC (with is_disc_extended=0) to receive PSF/MI.
    const bool wantPromisc = ic->ic_awdl_addr_gen != 0;
    if (!sc->sc_p2p_mac ||
        (sc->sc_p2p_addr_gen != ic->ic_awdl_addr_gen && ic->ic_awdl_addr_gen) ||
        sc->sc_p2p_promisc != wantPromisc || sc->sc_p2p_ext_disc ||
        sc->sc_p2p_handle_addr) {
        stage = sc->sc_p2p_mac ? 9 : 4;
        err = iwx_mld_p2p_mac_cmd(sc, sc->sc_p2p_mac ? IWX_FW_CTXT_ACTION_MODIFY :
            IWX_FW_CTXT_ACTION_ADD, wantPromisc, false);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        if (sc->sc_p2p_mac && sc->sc_p2p_addr_gen != ic->ic_awdl_addr_gen) {
            sc->sc_p2p_addr_changes++;
            ic->ic_awdl_p2p_addr_changes = sc->sc_p2p_addr_changes;
        }
        if (sc->sc_p2p_mac && sc->sc_p2p_promisc != wantPromisc)
            ic->ic_awdl_promisc_changes++;
        sc->sc_p2p_mac = 1;
        sc->sc_p2p_addr_gen = ic->ic_awdl_addr_gen;
        sc->sc_p2p_promisc = wantPromisc;
        sc->sc_p2p_ext_disc = 0;
        sc->sc_p2p_handle_addr = 0;
    }
    if (!sc->sc_p2p_queue) {
        stage = 7;
        err = iwx_mld_aux_sta_add(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
    }
    sc->sc_aux_roc_fail_streak = 0;
    return 0;
fail:
    sc->sc_aux_roc_sta_err++;
    if (++sc->sc_aux_roc_fail_streak == 8)
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    sc->sc_aux_roc_sta_stage = stage;
    sc->sc_aux_roc_sta_code = err;
    iwx_aux_roc_sync_counters(sc);
    return err;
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
        err = iwx_mld_queue_cmd(sc, 1U << IWX_AUX_STA_ID, IWX_MAX_TID_COUNT,
            1, 0, 0, 0, nullptr, nullptr);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            return err;
        iwx_free_tx_ring(sc, &sc->txq[qid]);
        sc->sc_aux_roc_qid = sc->sc_ic.ic_awdl_roc_qid = -1;
        sc->sc_p2p_queue = 0;
    }
    if (sc->sc_aux_roc_sta && isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_REDUCED_SCAN_CONFIG)) {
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

/* iwl_mld_start_roc() and iwl_mld_cancel_roc(), for the P2P discovery activity. */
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

static constexpr unsigned kP2pRocWaitLimit = 64;

/* iwl_mld_handle_roc_notif() */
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
iwx_p2p_session_cmd(struct iwx_softc *sc, uint32_t action, uint32_t duration_tu)
{
    struct iwx_session_prot_cmd cmd = {
        .id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_P2P_MAC_ID, 0)),
        .action = htole32(action),
        .conf_id = htole32(IWX_SESSION_PROTECT_CONF_P2P_DEVICE_DISCOV),
        .duration_tu = htole32(duration_tu),
    };
    return iwx_send_cmd_pdu(sc, iwx_cmd_id(IWX_SESSION_PROTECTION_CMD, IWX_MAC_CONF_GROUP, 0),
                     action == IWX_FW_CTXT_ACTION_ADD ? IWX_CMD_ASYNC : 0, sizeof(cmd), &cmd);
}

int ItlIwx::
iwx_p2p_roc(struct iwx_softc *sc, uint8_t chan, uint16_t duration_tu,
    enum iwx_awdl_roc_kind kind)
{
    const uint64_t deadline_us = iwx_uptime_us() + uint64_t(duration_tu) * IEEE80211_DUR_TU;
    int err;

    const auto &ic = sc->sc_ic;
    const bool standalone = iwx_awdl_standalone_roc(sc);
    const bool associated = ic.ic_state == IEEE80211_S_RUN &&
        sc->ns_nstate == IEEE80211_S_RUN;
    if (iwx_awdl_roc_canceling(sc) || iwx_awdl_roc_preparing(sc) ||
        (!standalone && !associated) ||
        (associated && sc->sc_use_mld_api && (ic.ic_flags & IEEE80211_F_RSNON) &&
         !ic.ic_bss->ni_port_valid))
        return EBUSY;
    if (iwx_awdl_roc_busy(sc)) {
        if (++sc->sc_p2p_wait > kP2pRocWaitLimit) {
            if (sc->sc_use_mld_api) {
                int abortErr = iwx_awdl_listen_abort(sc);
                if (abortErr)
                    XYLogE("%s: ROC recovery abort failed err=%d\n", __FUNCTION__, abortErr);
            } else {
                iwx_awdl_roc_reset(sc);
                sc->sc_aux_roc_resp_err++;
                iwx_aux_roc_sync_counters(sc);
            }
        }
        return EBUSY;
    }
    const int generation = sc->sc_generation;
    const bool ch6 = kind == IWX_AWDL_ROC_CH6_COEX;
    if (sc->sc_use_mld_api) {
        if (ch6 && iwx_uptime_us() < sc->sc_awdl_sched_resume_us)
            return ENOTSUP;
        // Linux mld/roc.c: management TX uses NEG. Keep the selection across
        // command sleeps, cancellation and a rejected START's paired END.
        sc->sc_mld_roc_activity = ic.ic_awdl_directed_chan == chan ?
            IWX_MLD_ROC_ACTIVITY_P2P_NEG : IWX_MLD_ROC_ACTIVITY_P2P_DISC;
    }
    iwx_awdl_roc_prepare(sc, kind);
    const auto fail = [&](int error) {
        if (generation != sc->sc_generation)
            return ENXIO;
        iwx_awdl_roc_reset(sc);
        return error;
    };
    if (sc->sc_use_mld_api) {
        if (!standalone)
            iwx_mld_roc_block_emlsr(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (sc->sc_mld_emlsr_active)
            return fail(EBUSY);
        const int qid = ch6 ? sc->sc_awdl_ch6_qid : sc->sc_aux_roc_qid;
        // Discovery timestamps belong to one window; drain them before another ROC.
        // Other AUX traffic needs the same drain when its channel changes.
        if ((ch6 || chan != sc->sc_p2p_roc_chan) && qid > 0 && sc->txq[qid].queued) {
            err = iwx_flush_sta_tids(sc, IWX_AUX_STA_ID, 0xffff);
            if (generation != sc->sc_generation)
                return ENXIO;
            if (err || sc->txq[qid].queued)
                return fail(err ? err : EBUSY);
        }
    }
    err = iwx_p2p_setup(sc, chan, kind);
    if (err || generation != sc->sc_generation)
        return fail(err);
    // Setup may sleep while the station starts a scan or rejoins.
    if ((standalone ? !iwx_awdl_standalone_roc(sc) :
         (ic.ic_state != IEEE80211_S_RUN || sc->ns_nstate != IEEE80211_S_RUN)) ||
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)) ||
        sc->sc_listener_stop_pending || (ch6 && !iwx_awdl_listener_is_up(sc)) ||
        (!standalone && sc->sc_use_mld_api && (ic.ic_flags & IEEE80211_F_RSNON) &&
         !ic.ic_bss->ni_port_valid))
        return fail(EBUSY);
    const uint64_t now_us = iwx_uptime_us();
    uint32_t dwell_tu = duration_tu;
    uint32_t max_delay_tu = 0;
    if (sc->sc_use_mld_api) {
        constexpr uint32_t min_dwell_tu = 8;
        constexpr uint32_t min_start_tu = 5;
        constexpr uint32_t max_start_tu = 12;
        const uint32_t remaining_tu = deadline_us > now_us ?
            (deadline_us - now_us) / IEEE80211_DUR_TU : 0;
        if (remaining_tu < min_dwell_tu + min_start_tu)
            return fail(EAGAIN);
        // Firmware 92 took up to 12.147 ms to report START in the ROC capture.
        max_delay_tu = MIN(max_start_tu, remaining_tu - min_dwell_tu);
        dwell_tu = remaining_tu - max_delay_tu;
    }
    sc->sc_p2p_roc_chan = chan;
    sc->sc_p2p_wait = 0;
    sc->sc_p2p_dwell_tu = dwell_tu;
    sc->sc_p2p_req_us = now_us;
    sc->sc_awdl_roc_state = IWX_AWDL_ROC_PENDING;
    err = sc->sc_use_mld_api ?
        iwx_mld_roc_cmd(sc, IWX_FW_CTXT_ACTION_ADD, dwell_tu, max_delay_tu) :
        iwx_p2p_session_cmd(sc, IWX_FW_CTXT_ACTION_ADD, dwell_tu);
    if (err) {
        iwx_awdl_roc_reset(sc);
        sc->sc_aux_roc_resp_err++;
    } else {
        sc->sc_aux_roc_sent++;
    }
    iwx_aux_roc_sync_counters(sc);
    return err;
}

/*
 * With ADD_STA v12+ the firmware keeps no aux station of its own for ROC
 * (iwx_add_aux_sta returns early). Linux iwlmvm adds one for each aux ROC,
 * bound to the LMAC of the target band rather than to a MAC id
 * (iwl_mvm_add_aux_sta / iwl_mvm_add_int_sta_common with the new station
 * API), with a tx queue, and removes it when the ROC ends
 * (iwl_mvm_roc_done_wk).
 */
int ItlIwx::
iwx_aux_roc_add_sta(struct iwx_softc *sc, uint8_t chan)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_add_sta_cmd cmd;
    uint32_t status;
    int err;

    if (sc->sc_aux_roc_sta)
        return 0;
    /* Stop allocating rings until the scheduled firmware recovery runs. */
    if (sc->sc_aux_roc_fail_streak >= 8)
        return EIO;
    uint8_t cmdver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_ADD_STA);
    if (cmdver == IWX_FW_CMD_VER_UNKNOWN || cmdver < 12)
        return 0;   /* iwx_add_aux_sta already set it up at init */

    memset(&cmd, 0, sizeof(cmd));
    cmd.sta_id = IWX_AUX_STA_ID;
    cmd.station_type = IWX_STA_AUX_ACTIVITY;
    cmd.mac_id_n_color = htole32(iwx_lmac_id(sc, &ic->ic_channels[chan]));
    cmd.tid_disable_tx = htole16(0xffff);
    status = IWX_ADD_STA_SUCCESS;
    err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
    if (err) {
        sc->sc_aux_roc_sta_stage = 1;
        sc->sc_aux_roc_sta_code = err;
        return err;
    }
    if ((status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS) {
        sc->sc_aux_roc_sta_stage = 2;
        sc->sc_aux_roc_sta_code = status;
        return EIO;
    }
    sc->sc_aux_roc_sta = 1;
    /*
     * Linux gives the aux station a tx queue (iwl_mvm_enable_aux_snif_queue_tvqm)
     * and without one the dwell never left the home channel. It must not be
     * fixed to queue 1: with ADD_STA v12 the station may own it already.
     *
     * Unlike Linux, the station and queue stay until the next firmware reset:
     * a new ring per ROC would mean DMA allocation on the AW timer, and freeing
     * one right after an async REMOVE_STA is not safe here.
     */
    int generation = sc->sc_generation;
    if (!iwx_nic_lock(sc)) {
        sc->sc_aux_roc_sta_stage = 3;
        sc->sc_aux_roc_sta_code = EBUSY;
        iwx_aux_roc_rm_sta(sc);
        return EBUSY;
    }
    int qid = iwx_tvqm_enable_txq(sc, IWX_MGMT_TID, 0, IWX_DEFAULT_QUEUE_SIZE, IWX_AUX_STA_ID);
    iwx_nic_unlock(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (qid < 0) {
        sc->sc_aux_roc_sta_stage = 3;
        sc->sc_aux_roc_sta_code = -qid;
        iwx_aux_roc_rm_sta(sc);
        return -qid;
    }
    sc->sc_aux_roc_qid = qid;
    sc->sc_ic.ic_awdl_roc_qid = qid;
    return 0;
}

void ItlIwx::
iwx_aux_roc_rm_sta(struct iwx_softc *sc)
{
    if (!sc->sc_aux_roc_sta)
        return;
    struct iwx_rm_sta_cmd rm;
    memset(&rm, 0, sizeof(rm));
    rm.sta_id = IWX_AUX_STA_ID;
    /* Async: called from the notification path. The firmware frees the
     * station's queue with it (new tx API). */
    int err = iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, IWX_CMD_ASYNC, sizeof(rm), &rm);
    if (err)
        XYLogE("%s: IWX_REMOVE_STA failed err=%d\n", __FUNCTION__, err);
    sc->sc_aux_roc_sta = 0;
}

int ItlIwx::
iwx_aux_roc(struct iwx_softc *sc, uint8_t chan, uint16_t duration_tu)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_channel *c = &ic->ic_channels[chan];
    struct iwx_hs20_roc_req req;
    uint32_t gp2;
    const int generation = sc->sc_generation;
    const bool standalone = iwx_awdl_standalone_roc(sc);

    iwx_awdl_roc_prepare(sc, IWX_AWDL_ROC_AUX_TE);
    int err = iwx_aux_roc_add_sta(sc, chan);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err) {
        iwx_awdl_roc_reset(sc);
        sc->sc_aux_roc_sta_err++;
        if (++sc->sc_aux_roc_fail_streak == 8)
            iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        iwx_aux_roc_sync_counters(sc);
        return err;
    }
    if (sc->sc_listener_stop_pending ||
        (standalone ? !iwx_awdl_standalone_roc(sc) :
         (ic->ic_state != IEEE80211_S_RUN || sc->ns_nstate != IEEE80211_S_RUN)) ||
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN))) {
        iwx_awdl_roc_reset(sc);
        return EBUSY;
    }

    if (!iwx_nic_lock(sc)) {
        iwx_awdl_roc_reset(sc);
        return EBUSY;
    }
    const uint32_t gp2Reg = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
        IWX_AX210_GP2_REG : IWX_DEVICE_SYSTEM_TIME_REG;
    gp2 = iwx_read_prph(sc, gp2Reg);
    iwx_nic_unlock(sc);

    memset(&req, 0, sizeof(req));
    req.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_MAC_INDEX_AUX, 0));
    req.action = htole32(IWX_FW_CTXT_ACTION_ADD);
    req.sta_id_and_color = htole32(IWX_AUX_STA_ID);
    req.channel_info.channel = htole32(chan);
    req.channel_info.band = IEEE80211_IS_CHAN_2GHZ(c) ? IWX_PHY_BAND_24 : IWX_PHY_BAND_5;
    req.channel_info.width = IWX_PHY_VHT_CHANNEL_MODE20;
    req.channel_info.ctrl_pos = IWX_PHY_VHT_CTRL_POS_1_BELOW;
    IEEE80211_ADDR_COPY(req.node_addr, ic->ic_myaddr);
    req.apply_time = htole32(gp2);
    sc->sc_aux_roc_apply_gp2 = gp2;
    /* Let the firmware place it around the station's beacons (Linux uses
     * 200..600 ms when associated); AW alignment is not attempted yet. */
    constexpr uint32_t maxDelay = 200;
    req.apply_time_max_delay = htole32(maxDelay);
    req.duration = htole32(duration_tu);

    /* Async: the UID comes back before the time event START. */
    sc->sc_p2p_roc_chan = chan;
    // With no UID, wait until even the latest possible event has expired.
    const uint64_t maxEventUs = uint64_t(maxDelay + duration_tu) * IEEE80211_DUR_TU;
    sc->sc_aux_roc_uid_deadline_us = iwx_uptime_us() + MAX(2000000ULL, maxEventUs);
    sc->sc_aux_roc_cmd_idx = sc->txq[IWX_DQA_CMD_QUEUE].cur;
    sc->sc_awdl_roc_state = IWX_AWDL_ROC_PENDING;
    err = iwx_send_cmd_pdu(sc, IWX_HOT_SPOT_CMD, IWX_CMD_ASYNC, sizeof(req), &req);
    if (err) {
        iwx_awdl_roc_reset(sc);
        return err;
    }
    sc->sc_aux_roc_sent++;
    sc->sc_aux_roc_fail_streak = 0;
    iwx_aux_roc_sync_counters(sc);
    return 0;
}

void ItlIwx::
iwx_aux_roc_sync_counters(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    ic->ic_awdl_roc_sent = sc->sc_aux_roc_sent;
    ic->ic_awdl_roc_resp_err = sc->sc_aux_roc_resp_err;
    ic->ic_awdl_roc_started = sc->sc_aux_roc_started;
    ic->ic_awdl_roc_ended = sc->sc_aux_roc_ended;
    ic->ic_awdl_roc_not_sched = sc->sc_aux_roc_not_sched;
    ic->ic_awdl_roc_start_fail = sc->sc_p2p_start_fail;
    ic->ic_awdl_roc_end_fail = sc->sc_p2p_end_fail;
    ic->ic_awdl_roc_end_fail_short = sc->sc_p2p_end_fail_short;
    ic->ic_awdl_roc_chan_changes = sc->sc_p2p_chan_changes;
    ic->ic_awdl_roc_band_changes = sc->sc_p2p_band_changes;
    ic->ic_awdl_roc_sta_err = sc->sc_aux_roc_sta_err;
    ic->ic_awdl_roc_sta_stage = sc->sc_aux_roc_sta_stage;
    ic->ic_awdl_roc_sta_code = sc->sc_aux_roc_sta_code;
    if (ic->ic_bmiss_probe == 1)
        ieee80211_beacon_miss(ic);
}

void ItlIwx::
iwx_awdl_stop(struct ieee80211com *ic)
{
    auto *sc = static_cast<struct iwx_softc *>(IC2IFP(ic)->if_softc);
    auto *that = container_of(sc, ItlIwx, com);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *controller, void *arg, void *, void *) -> IOReturn {
                auto *that = static_cast<ItlIwx *>(controller);
                auto *sc = static_cast<struct iwx_softc *>(arg);
                that->iwx_awdl_stop(&sc->sc_ic);
                return kIOReturnSuccess;
            }, that, sc);
        return;
    }
    sc->sc_awdl_dropped.clear();
    sc->sc_awdl_delba_suppressed = 0;
    if (iwx_awdl_listener_setting_up(sc) || iwx_awdl_roc_preparing(sc) ||
        iwx_awdl_listener_refitting(sc) || sc->sc_awdl_peer_busy) {
        sc->sc_listener_stop_pending = true;
        return;
    }
    sc->sc_listener_stop_pending = false;

    sc->sc_awdl_uc_tx_attempt_us = 0;
    sc->sc_awdl_last_uc_rx = ic->ic_awdl_rx_uc_data;
    sc->sc_awdl_last_uc_rx_us = 0;
    const int generation = sc->sc_generation;
    if (ic->ic_awdl_peer_pause)
        ic->ic_awdl_peer_pause(ic, nullptr, 0);
    if (sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc) &&
        sc->sc_listener_go) {
        const int err = that->iwx_awdl_mld_standing_stop(sc, ic->ic_state == IEEE80211_S_RUN);
        if (generation == sc->sc_generation && (err == EBUSY || sc->sc_mld_roc_cancel_fails))
            sc->sc_listener_stop_pending = true;
        return;
    }
    const int cancelError = that->iwx_awdl_listen_abort(sc);
    if (generation != sc->sc_generation)
        return;
    if (!sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc)) {
        const int err = cancelError ? cancelError : that->iwx_legacy_listener_release(sc, LegacyRelease::Stop);
        if (generation == sc->sc_generation && err == EBUSY)
            sc->sc_listener_stop_pending = true;
        return;
    }
    if (sc->sc_use_mld_api && !iwx_awdl_listener_is_up(sc) && !cancelError) {
        // The normal throughput tick can select links again once AWDL has stopped.
        sc->sc_mld_roc_last = 0;
        ic->ic_awdl_listen_chan = 0;
        const int qid = sc->sc_aux_roc_qid;
        if (sc->sc_p2p_queue && qid > 0 && sc->txq[qid].queued) {
            sc->sc_awdl_roc_state = IWX_AWDL_ROC_CANCELING;
            sc->sc_p2p_roc_chan = 0;
            const int flushError = that->iwx_flush_sta_tids(sc, IWX_AUX_STA_ID, 0xffff);
            if (generation != sc->sc_generation)
                return;
            iwx_awdl_roc_reset(sc);
            if (flushError)
                XYLogE("%s: AWDL AUX flush failed (%d)\n", DEVNAME(sc), flushError);
        }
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
    const int err = iwx_mld_roc_cmd(sc, IWX_FW_CTXT_ACTION_REMOVE, 0, 0);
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

int ItlIwx::
iwx_awdl_listen_abort(struct iwx_softc *sc)
{
    if (iwx_awdl_roc_busy(sc)) {
        const bool aux = sc->sc_awdl_roc_kind == IWX_AWDL_ROC_AUX_TE;
        if (sc->sc_use_mld_api && !aux)
            return iwx_mld_roc_cancel(sc);
        if (iwx_awdl_roc_canceling(sc) || iwx_awdl_roc_preparing(sc))
            return EBUSY;
        if (aux && !sc->sc_aux_roc_uid) {
            if (iwx_uptime_us() < sc->sc_aux_roc_uid_deadline_us)
                return EBUSY;
            sc->sc_p2p_roc_chan = 0;
            iwx_awdl_roc_reset(sc);
            sc->sc_ic.ic_awdl_listen_chan = 0;
            sc->sc_aux_roc_resp_err++;
            iwx_aux_roc_sync_counters(sc);
            return 0;
        }
        const int generation = sc->sc_generation;
        const auto previous = sc->sc_awdl_roc_state;
        sc->sc_awdl_roc_state = IWX_AWDL_ROC_CANCELING;
        int err;
        if (aux) {
            /* REMOVE uses the station MAC ID/color and the UID returned by ADD. */
            struct iwx_hs20_roc_req req = {};
            const auto *in = reinterpret_cast<const struct iwx_node *>(sc->sc_ic.ic_bss);
            req.id_and_color = in ?
                htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color)) :
                htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_MAC_INDEX_AUX, 0));
            req.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
            req.event_unique_id = htole32(sc->sc_aux_roc_uid);
            // Wait for REMOVE's reply before accepting another ADD reply.
            err = iwx_send_cmd_pdu(sc, IWX_HOT_SPOT_CMD, 0, sizeof(req), &req);
        } else {
            err = iwx_p2p_session_cmd(sc, IWX_FW_CTXT_ACTION_REMOVE, 0);
        }
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err && sc->sc_p2p_roc_chan) {
            sc->sc_awdl_roc_state = aux ? IWX_AWDL_ROC_START_REJECTED : previous;
            sc->sc_aux_roc_resp_err++;
            iwx_aux_roc_sync_counters(sc);
            return err;
        }
        iwx_awdl_roc_reset(sc);
        return 0;
    }
    if (iwx_awdl_listener_is_up(sc)) {
        // The firmware link stays allocated while the current host window closes.
        if (iwx_awdl_listener_active(sc))
            sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
        sc->sc_ic.ic_awdl_listen_chan = 0;
        return (sc->sc_awdl_discovery_stage || sc->sc_ic.ic_awdl_legacy_protection) ?
            iwx_awdl_discovery_cancel(sc) : 0;
    }
    if (!sc->sc_awdl_v14_scan_active)
        return 0;
    struct iwx_umac_scan_abort cmd = { 0 };
    cmd.uid = htole32(IWX_AWDL_LISTEN_UID);
    int err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_LONG_GROUP, IWX_SCAN_ABORT_UMAC),
                               0, sizeof(cmd), &cmd);
    if (err)
        XYLogE("%s: v14 scan abort failed err=%d\n", DEVNAME(sc), err);
    if (!err || (sc->sc_flags & IWX_FLAG_SHUTDOWN))
        sc->sc_awdl_v14_scan_active = false;
    return err;
}

int ItlIwx::
iwx_awdl_listen_v14(struct iwx_softc *sc, uint8_t chan, uint16_t dwell_tu)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_scan_req_umac_v14 *req;
    struct iwx_scan_general_params_v10 *gp;
    struct iwx_scan_channel_params_v6 *cp;
    struct ieee80211_channel *c = &ic->ic_channels[chan];
    struct iwx_host_cmd hcmd = {
        .id = iwx_cmd_id(IWX_SCAN_REQ_UMAC, IWX_LONG_GROUP, 0),
        .len = { 0, },
        .data = { NULL, },
        .flags = IWX_CMD_ASYNC,
    };
    uint8_t dwell = dwell_tu < 20 ? 20 : (dwell_tu > 110 ? 110 : (uint8_t)dwell_tu);
    int err;

    req = (struct iwx_scan_req_umac_v14 *)malloc(sizeof(*req), 0, M_NOWAIT | M_ZERO);
    if (req == NULL)
        return ENOMEM;
    hcmd.len[0] = sizeof(*req);
    hcmd.data[0] = req;

    req->uid = htole32(IWX_AWDL_LISTEN_UID);
    req->ooc_priority = htole32(IWX_SCAN_PRIORITY_EXT_2);
    gp = &req->scan_params.general_params;
    gp->flags = htole16(IWX_UMAC_SCAN_GEN_FLAGS_V2_FORCE_PASSIVE |
                        IWX_UMAC_SCAN_GEN_FLAGS_V2_PASS_ALL);
    gp->scan_priority = htole32(IWX_SCAN_PRIORITY_EXT_2);
    /* One visit of dwell TU, then back home. */
    for (int i = 0; i < IWX_SCAN_TWO_LMACS; i++) {
        gp->max_out_of_time[i] = htole32(dwell + 10);
        gp->suspend_time[i] = htole32(dwell + 10);
        gp->active_dwell[i] = dwell;
        gp->passive_dwell[i] = dwell;
    }
    req->scan_params.periodic_params.schedule[0].interval = 0;
    req->scan_params.periodic_params.schedule[0].iter_count = 1;

    err = iwx_fill_probe_req(sc, &req->scan_params.probe_params.preq);
    if (err) {
        ::free(req);
        return err;
    }

    cp = &req->scan_params.channel_params;
    cp->flags = IWX_SCAN_CHANNEL_FLAG_ENABLE_CHAN_ORDER;
    cp->count = 1;
    struct iwx_scan_channel_cfg_umac *cc =
        (struct iwx_scan_channel_cfg_umac *)cp->channel_config;
    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER)) {
        cc->v2.channel_num = chan;
        cc->v2.band = IEEE80211_IS_CHAN_2GHZ(c) ? IWX_PHY_BAND_24 : IWX_PHY_BAND_5;
        cc->v2.iter_count = 1;
        cc->v2.iter_interval = 0;
    } else {
        cc->v1.channel_num = chan;
        cc->v1.iter_count = 1;
        cc->v1.iter_interval = 0;
    }

    const int generation = sc->sc_generation;
    sc->sc_awdl_v14_scan_active = true;
    err = iwx_send_cmd(sc, &hcmd);
    ::free(req);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        sc->sc_awdl_v14_scan_active = false;
    return err;
}
