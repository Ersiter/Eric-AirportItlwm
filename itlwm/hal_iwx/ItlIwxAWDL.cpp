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
#include <HAL/ItlAWDLLegacyPolicy.hpp>
#include <HAL/AWDLChannels.hpp>
#include <HAL/ItlAWDLRegdom.hpp>
#include <HAL/ItlAWDLRx.hpp>
#include "if_iwxapi86.h"

#include <sys/_task.h>
#include <net80211/ieee80211_priv.h>

#include <HAL/ItlChannelPolicy.hpp>
#include "ItlIwxAWDLInternal.hpp"
#include <HAL/ItlIwxAwdlTlcPolicy.hpp>
#include "iwx_airtime.hpp"
#include "iwx_fw_contract.hpp"

static const uint8_t iwx_awdl_zero_addr[IEEE80211_ADDR_LEN] = {};

static void iwx_awdl_listen_kick(struct iwx_softc *);
static bool iwx_awdl_go_want_low_latency(struct iwx_softc *, uint64_t);
static bool iwx_awdl_recent_data(const struct iwx_softc *, uint64_t);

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
        enabled = itlAWDLBootFlag("-itlawdlpromisc") ? 1 : 0;
    }
    return enabled == 1;
}

static bool iwx_awdl_listener_enabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        enabled = itlAWDLBootFlag("-itlawdllistener") ? 1 : 0;
    }
    return enabled == 1;
}

/*
 * -itlawdllegacyba and -itlawdlcoexbatx enable legacy listener Block Ack.
 * Transmit aggregation also requires the AX TVQM queue and compressed BA notification.
 */

unsigned iwx_awdl_peer_mpdu(const struct iwx_softc *sc)
{
#ifdef AIRPORT_VTD
    const auto &vht = sc->sc_awdl_peer_vht;
    if (sc->sc_use_mld_api && sc->sc_listener_vsta && sc->sc_awdl_peer_added &&
        vht.ie == IEEE80211_ELEMID_VHT_CAP &&
        IEEE80211_ADDR_EQ(sc->sc_awdl_peer_addr, sc->sc_awdl_peer_ampdu_addr)) {
        const auto cap = le32toh(vht.vht_cap_info) & IEEE80211_VHTCAP_MAX_MPDU_MASK;
        if (cap == IEEE80211_VHTCAP_MAX_MPDU_LENGTH_7991 ||
            cap == IEEE80211_VHTCAP_MAX_MPDU_LENGTH_11454)
            return IEEE80211_AWDL_MPDU_BULK;
    }
#endif
    return kAwdlAmsduMaxMpdu;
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

bool iwx_awdl_sta_authorized(const struct ieee80211com &ic)
{
    return ic.ic_state == IEEE80211_S_RUN && ic.ic_bss &&
        (!(ic.ic_flags & IEEE80211_F_RSNON) || ic.ic_bss->ni_port_valid);
}

bool iwx_awdl_standing_ready(const struct iwx_softc *sc)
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
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    int err;
    if (sc->sc_ftm.commandPending()) return EBUSY;
    ItlFtm::RadioScope radio(sc->sc_ftm);
    const int ftmGeneration = sc->sc_generation;
    if (sc->sc_scan_noise && !ic->ic_wcl_scan_restart)
        return EBUSY;
    if (sc->sc_ftm.active) that->cancelFtm(sc->sc_ftm.request.cookie);
    if (ftmGeneration != sc->sc_generation) return ENXIO;

    const uint64_t bgNow = iwx_uptime_us();
    // A managed association alone does not make a background scan directed.
    const bool directed = ic->ic_wcl_join_requested && ic->ic_wcl_scan_requested &&
        ic->ic_wcl_scan_ssid_length;
#ifdef AIRPORT_WCL
    iwx_airtime::track(sc, bgNow);
    const auto choice = iwx_airtime::radio(sc, directed ? iwx_airtime::Work::Join :
        ic->ic_wcl_scan_requested ? iwx_airtime::Work::UserScan :
        iwx_airtime::Work::Background, bgNow);
    const bool awdlBusy = choice.action == iwx_airtime::Action::RejectBusy ||
        choice.action == iwx_airtime::Action::DeferUntil;
#else
    const bool awdlBusy = !directed &&
        (iwx_awdl_transfer_active(sc, bgNow) || ic->ic_awdl_tx_pending);
#endif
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

void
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



// The primary is a station fact. Neither a social-channel mask nor a
// previous listener failure changes which channel a station is using.
uint8_t iwx_awdl_station_channel(const struct iwx_softc *sc)
{
    const auto &ic = sc->sc_ic;
    const auto *ni = ic.ic_bss;
    if (ic.ic_state != IEEE80211_S_RUN || !ni || !ni->ni_chan ||
        ni->ni_chan == IEEE80211_CHAN_ANYC || IEEE80211_IS_CHAN_6GHZ(ni->ni_chan))
        return 0;
    return ieee80211_mhz2ieee(ni->ni_chan->ic_freq, ni->ni_chan->ic_flags);
}

static bool iwx_awdl_he_candidate(const struct iwx_softc *sc)
{
    return sc->sc_awdl_he_active && sc->sc_awdl_peer_tlc_configured &&
        sc->sc_awdl_peer_added && !sc->sc_awdl_peer_sta_config_dirty &&
        !sc->sc_listener_stop_pending && iwx_awdl_listener_is_up(sc) &&
        sc->sc_listener_chan > 14 && sc->sc_listener_chan == sc->sc_awdl_peer_rate_chan &&
        sc->sc_awdl_peer_vht.ie == IEEE80211_ELEMID_VHT_CAP &&
        IEEE80211_ADDR_EQ(sc->sc_awdl_peer_addr, sc->sc_awdl_peer_ampdu_addr) &&
        IEEE80211_ADDR_EQ(sc->sc_awdl_peer_addr, sc->sc_awdl_peer_target);
}

bool iwx_awdl_he_eligible(const struct iwx_softc *sc)
{
    return iwx_awdl_he_candidate(sc) && !sc->sc_awdl_ba_sample.he.vht;
}

bool iwx_awdl_he_window_open(const struct iwx_softc *sc)
{
    return iwx_he::windowOpen(sc->sc_awdl_peer_paused, iwx_awdl_roc_is_ch6(sc),
        iwx_uptime_us(), sc->sc_ic.ic_awdl_tx_window_end_us);
}

bool iwx_awdl_he_stuck_legacy(const struct iwx_softc *sc)
{
    const uint32_t rate = sc->sc_awdl_tlc_rate;
    if (sc->sc_awdl_he_recovery.pending())
        return iwx_awdl_he_eligible(sc);
    return rate && (rate & IWX_RATE_MCS_MOD_TYPE_MSK) < IWX_RATE_MCS_HT_MSK &&
        iwx_awdl_he_candidate(sc);
}

uint8_t iwx_awdl_go_home_channel(struct iwx_softc *sc)
{
    const uint8_t home = iwx_awdl_station_channel(sc);
    if (!home || (sc->sc_use_mld_api && sc->sc_mld_primary_link != 0) ||
        !iwx_awdl_go_channel_usable(sc, home))
        return 0;
    return home;
}

/* A GO can use the home primary or a contiguous block inside the station PHY. */
static bool iwx_awdl_vsta_independent(const struct iwx_softc *sc, uint8_t chan);

static bool iwx_awdl_vsta_subchannel(const struct iwx_softc *sc, uint8_t chan, bool shared,
    bool shared160 = false)
{
    const auto flags = sc->sc_chan_nvm_flags[chan];
    // The authorized home AP owns DFS. The caller checks active membership
    // and the policy checks NOADHOC and NO_160MHZ on every subchannel.
    if (shared && shared160)
        return flags & IWX_NVM_CHANNEL_VALID;
    if (!(flags & IWX_NVM_CHANNEL_VALID) ||
        (flags & (IWX_NVM_CHANNEL_RADAR | IWX_NVM_CHANNEL_DFS)))
        return false;
    // Only the authorized home PHY can supply a concurrent station grant.
    return (shared && !(flags & IWX_NVM_CHANNEL_INDOOR_ONLY)) ||
        iwx_awdl_vsta_independent(sc, chan);
}

void iwx_awdl_go_width(struct iwx_softc *sc, uint8_t &width, uint16_t &center, bool vsta)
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
    static constexpr struct { int mhz; uint8_t width; } candidates[] = {
        {160, IEEE80211_CHAN_WIDTH_160},
        {80, IEEE80211_CHAN_WIDTH_80},
        {40, IEEE80211_CHAN_WIDTH_40},
    };
    auto &ic = sc->sc_ic;
    for (const auto &candidate : candidates) {
        if (candidate.mhz > homeWidth)
            continue;
        const int start = first + (offset / candidate.mhz) * candidate.mhz;
        const unsigned mask = ((1U << (candidate.mhz / 20)) - 1) << ((start - first) / 20);
        const bool punctured = in->in_ni.ni_eht_puncture & mask;
        const auto primaryChan = ieee80211_mhz2ieee(primary->ic_freq, IEEE80211_CHAN_5GHZ);
        const bool station = sc->sc_use_mld_api && vsta &&
            (candidate.mhz == 160 || ItlChannelPolicy::social80(primaryChan));
        if (station ? !ItlChannelPolicy::vstaCandidate(primaryChan, candidate.mhz,
                homeWidth, punctured, primary->ic_flags & IEEE80211_CHAN_HT40U,
                primary->ic_flags & IEEE80211_CHAN_VHT80,
                ((primary->ic_flags & IEEE80211_CHAN_VHT160) || homeWidth == 160) &&
                (ic.ic_vhtcaps & IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_MASK)) : punctured)
            continue;
        ItlChannelPolicy::RadioContext radio{station ? ItlChannelPolicy::Role::AWDL_vSTA :
            ItlChannelPolicy::Role::AWDL_Legacy};
        radio.shared = station;
        radio.width = candidate.mhz;
        if (radio.width != 40 && radio.width != 80 && !(station && radio.width == 160))
            continue;
        radio.first = ieee80211_mhz2ieee(start, IEEE80211_CHAN_5GHZ);
        bool usable = true;
        for (int freq = start; freq < start + candidate.mhz; freq += 20) {
            const unsigned number = ieee80211_mhz2ieee(freq, IEEE80211_CHAN_5GHZ);
            const unsigned index = ieee80211_ieee2chanidx(&ic, number, IEEE80211_CHAN_5GHZ);
            if (!index || !isset(ic.ic_chan_active, index)) {
                usable = false;
                break;
            }
            const auto &ch = ic.ic_channels[index];
            auto &m = radio.members[(freq - start) / 20];
            m.number = number;
            m.valid = station ? iwx_awdl_vsta_subchannel(sc, number, true, candidate.mhz == 160) :
                iwx_awdl_channel_allows_ibss(sc, number);
            m.noAdhoc = ch.ic_flags & IEEE80211_CHAN_NOADHOC;
            m.apOnly = station && (ch.ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY);
            m.domainAllowed = ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, number);
            m.radar = ch.ic_flags & IEEE80211_CHAN_DFS;
            m.passive = ch.ic_flags & IEEE80211_CHAN_PASSIVE;
            m.hint = isset(ic.ic_beacon_hint, index);
            m.width40 = !(ch.ic_reg_flags & IEEE80211_CHAN_NO_40MHZ);
            m.width80 = !(ch.ic_reg_flags & IEEE80211_CHAN_NO_80MHZ);
            m.width160 = !(ch.ic_reg_flags & IEEE80211_CHAN_NO_160MHZ);
        }
        if (usable && ItlChannelPolicy::evaluate({primaryChan}, radio).maxWidthMhz == radio.width) {
            width = candidate.width;
            center = start + candidate.mhz / 2 - 10;
            return;
        }
    }
}

static bool iwx_awdl_concurrent_go(const struct iwx_softc *sc, uint8_t chan)
{
    if (!sc->sc_use_mld_api || !itlAWDLStandingFlag() || !ItlAWDL::data5GHz(chan) ||
        sc->sc_ic.ic_state != IEEE80211_S_RUN || !(sc->sc_flags & IWX_FLAG_STA_ACTIVE) ||
        !iwx_awdl_sta_authorized(sc->sc_ic))
        return false;
    const auto flags = sc->sc_chan_nvm_flags[chan];
    ItlChannelPolicy::ChannelInput c{chan};
    c.valid = flags & IWX_NVM_CHANNEL_VALID;
    c.concurrent = flags & IWX_NVM_CHANNEL_GO_CONCURRENT;
    c.ibss = iwx_awdl_channel_allows_ibss(sc, chan);
    c.radar = flags & (IWX_NVM_CHANNEL_RADAR | IWX_NVM_CHANNEL_DFS);
    return ItlChannelPolicy::evaluate(c, {ItlChannelPolicy::Role::AWDL_ConcurrentGO,
        true, iwx_awdl_station_channel(sc), false, true}).allowed;
}

static bool iwx_awdl_vsta_independent(const struct iwx_softc *sc, uint8_t chan)
{
    const auto flags = sc->sc_chan_nvm_flags[chan];
    const auto reg = sc->sc_ic.ic_channels[chan].ic_reg_flags;
    ItlChannelPolicy::ChannelInput c{chan};
    c.apOnly = reg & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY;
    c.indoor = flags & IWX_NVM_CHANNEL_INDOOR_ONLY;
    c.indoorPermission = reg & IEEE80211_CHAN_AWDL_INDOOR;
    c.hint = isset(sc->sc_ic.ic_beacon_hint, chan);
    c.active = flags & IWX_NVM_CHANNEL_ACTIVE;
    return ItlChannelPolicy::evaluate(c, {ItlChannelPolicy::Role::AWDL_vSTA}).allowed;
}

// The virtual AP is a listener resource. It cannot supply a beacon hint or
// the infrastructure association needed for concurrent operation.
bool iwx_awdl_can_vsta(const struct iwx_softc *sc, uint8_t chan)
{
    if (!sc->sc_use_mld_api || !sc->sc_awdl_vsta_supported || !itlAWDLStandingFlag() ||
        (sc->sc_nvm.lar_enabled && !sc->sc_mcc_profile_synced) ||
        (chan != 44 && chan != 149))
        return false;
    if ((sc->sc_listener_vsta_failed & ItlAWDL::socialBit(chan)) &&
        sc->sc_listener_vsta_home == iwx_awdl_station_channel(sc))
        return false;
    const auto flags = sc->sc_chan_nvm_flags[chan];
    if (!(flags & IWX_NVM_CHANNEL_VALID) ||
        (flags & (IWX_NVM_CHANNEL_RADAR | IWX_NVM_CHANNEL_DFS)))
        return false;
    const auto &fault = sc->sc_awdl_vsta_faults[sc->sc_ic.ic_state == IEEE80211_S_RUN];
    const bool avoidDedicated = fault.repeated && fault.channel == chan &&
        chan != iwx_awdl_station_channel(sc);
    if ((sc->sc_awdl_ibss_first || avoidDedicated) &&
        iwx_awdl_channel_allows_ibss(sc, chan) && iwx_awdl_want_ibss(sc))
        return false;
    return iwx_awdl_concurrent_go(sc, chan) || iwx_awdl_vsta_independent(sc, chan);
}

bool iwx_awdl_role_matches(const struct iwx_softc *sc, uint8_t chan)
{
    const bool vsta = iwx_awdl_can_vsta(sc, chan);
    const bool ibss = !vsta && iwx_awdl_channel_allows_ibss(sc, chan);
    return sc->sc_listener_vsta == vsta && sc->sc_listener_ibss == ibss;
}

bool iwx_awdl_go_channel_usable(const struct iwx_softc *sc, uint8_t chan)
{
    const ieee80211com &ic = sc->sc_ic;
    if (!ItlAWDL::data5GHz(chan) ||
        (sc->sc_nvm.lar_enabled && !sc->sc_mcc_profile_synced) ||
        (chan >= 149 && ItlAWDLRegdom::unii3Prohibited(sc->sc_fw_mcc)) ||
        !ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, chan))
        return false;
    if (sc->sc_use_mld_api) {
        if (sc->sc_listener_failed_chan == chan)
            return false;
        // A parked MLO link can retain its PHY even with a single active link.
        for (unsigned i = 1; i < IWX_NUM_PHY_CTX; ++i)
            if ((sc->sc_mld_phy_active & (1U << i)) && sc->sc_phyctxt[i].channel == &ic.ic_channels[chan])
                return false;
    }
    const bool concurrent = iwx_awdl_concurrent_go(sc, chan);
    const auto &c = ic.ic_channels[chan];
    const bool hinted = isset(ic.ic_beacon_hint, chan);
    // A 20 MHz AP grant permits a dedicated GO, not a virtual STA or IBSS.
    const bool go20 = c.ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY;
    if (!ItlChannelPolicy::goEvidence(concurrent, c.ic_reg_flags & IEEE80211_CHAN_INDOOR_ONLY,
        c.ic_reg_flags & IEEE80211_CHAN_AWDL_INDOOR, c.ic_flags & IEEE80211_CHAN_PASSIVE,
        go20, hinted))
        return false;
    if (go20 && !concurrent &&
        (!sc->sc_use_mld_api || !itlAWDLStandingFlag() || ic.ic_state == IEEE80211_S_RUN))
        return false;
    if (sc->sc_use_mld_api && itlAWDLStandingFlag() && !iwx_awdl_channel_allows_ibss(sc, chan) &&
        !concurrent && !go20 && !iwx_awdl_can_vsta(sc, chan))
        return false;
    return c.ic_freq && IEEE80211_IS_CHAN_5GHZ(&c) &&
        isset(ic.ic_chan_active, chan) &&
        !(c.ic_flags & (IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC));
}

// Candidate HT40 pair within a permitted 5 GHz data block. Both halves
// must be usable, with the extension on the side the firmware permits.
uint16_t iwx_awdl_pair_center(const struct iwx_softc *sc, uint8_t chan)
{
    if (!ItlAWDL::data5GHz(chan) || chan == 165)
        return 0;
    const unsigned first = chan < 149 ? 36 : 149;
    const bool upper = ((chan - first) / 4) & 1;
    const uint8_t other = upper ? chan - 4 : chan + 4;
    const auto &primary = sc->sc_ic.ic_channels[chan];
    const auto &extension = sc->sc_ic.ic_channels[other];
    if ((primary.ic_reg_flags | extension.ic_reg_flags) & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY)
        return 0;
    if (!(primary.ic_flags & (upper ? IEEE80211_CHAN_HT40D : IEEE80211_CHAN_HT40U)) ||
        ((primary.ic_reg_flags | extension.ic_reg_flags) & IEEE80211_CHAN_NO_40MHZ) ||
        !iwx_awdl_go_channel_usable(sc, chan) || !iwx_awdl_go_channel_usable(sc, other))
        return 0;
    return (primary.ic_freq + extension.ic_freq) / 2;
}

static void iwx_awdl_ty_failure(struct iwx_softc *sc, unsigned stage, int err)
{
    auto &ic = sc->sc_ic;
    if (ic.ic_awdl_ty89 && err)
        __sync_bool_compare_and_swap(&ic.ic_awdl_ty_first_failure, 0, (stage << 16) | (err & 0xffff));
}

void iwx_awdl_go_standalone_width(struct iwx_softc *sc, uint8_t chan,
    uint8_t &width, uint16_t &center, bool vsta)
{
    auto &ic = sc->sc_ic;
    width = IEEE80211_CHAN_WIDTH_20;
    center = chan && chan <= IEEE80211_CHAN_MAX ? ic.ic_channels[chan].ic_freq : 0;
    if (!ItlAWDL::data5GHz(chan) || chan == 165)
        return;
    const bool stationVsta = sc->sc_use_mld_api && vsta && ItlChannelPolicy::social80(chan);
    if (!stationVsta && !(ic.ic_channels[chan].ic_flags & IEEE80211_CHAN_VHT80))
        return;
    static constexpr uint8_t kBlock149[] = {149, 153, 157, 161};
    static constexpr uint8_t kBlock44[] = {36, 40, 44, 48};
    const auto &block = chan >= 149 ? kBlock149 : kBlock44;
    ItlChannelPolicy::RadioContext radio{ItlChannelPolicy::Role::AWDL_vSTA};
    radio.first = block[0];
    const auto selectWidth = [&](unsigned limit) {
        const auto flags = ic.ic_channels[chan].ic_flags;
        return ItlChannelPolicy::ownedVstaWidth(chan, radio, limit,
            flags & IEEE80211_CHAN_HT40U, flags & IEEE80211_CHAN_VHT80);
    };
    for (const uint8_t c : block) {
        const auto &entry = ic.ic_channels[c];
        if (stationVsta) {
            auto &m = radio.members[(c - radio.first) / 4];
            m.number = c;
            m.valid = entry.ic_freq && entry.ic_flags && isset(ic.ic_chan_active, c) &&
                iwx_awdl_vsta_subchannel(sc, c, false);
            m.domainAllowed = ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, c);
            m.radar = entry.ic_flags & IEEE80211_CHAN_DFS;
            m.passive = entry.ic_flags & IEEE80211_CHAN_PASSIVE;
            m.hint = isset(ic.ic_beacon_hint, c);
            m.active = !m.passive;
            m.apOnly = entry.ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY;
            m.width40 = !(entry.ic_reg_flags & IEEE80211_CHAN_NO_40MHZ);
            m.width80 = !(entry.ic_reg_flags & IEEE80211_CHAN_NO_80MHZ);
            continue;
        }
        if (!entry.ic_freq || !entry.ic_flags || (entry.ic_reg_flags & IEEE80211_CHAN_NO_80MHZ))
            return;
        if (!isset(ic.ic_chan_active, c) || !ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, c) ||
            (sc->sc_use_mld_api && !iwx_awdl_channel_allows_ibss(sc, c)) ||
            (entry.ic_flags & IEEE80211_CHAN_NOADHOC) ||
            (entry.ic_flags & IEEE80211_CHAN_DFS) ||
            ((entry.ic_flags & IEEE80211_CHAN_PASSIVE) && !isset(ic.ic_beacon_hint, c)))
            return;
    }
    // Legacy can widen an overlapping channel only once a protection
    // session has actually started. MLD uses its own STA suspension state.
    if (!sc->sc_use_mld_api) {
        if (!iwx_legacy_wide_allowed(sc, chan))
            return;
    } else if (!ic.ic_awdl_sta_link_suspended) {
        const uint8_t sta = iwx_awdl_station_channel(sc);
        if (sta) {
            const auto *ni = ic.ic_bss;
            const auto sameGroup = [chan](unsigned primary) {
                return chan <= 48 ? primary >= 36 && primary <= 64 : primary >= 149 && primary <= 177;
            };
            if (((ni->ni_chw == IEEE80211_CHAN_WIDTH_160 || ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80) &&
                    sameGroup(sta)) ||
                (ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80 && ni->ni_chan->ic_center_freq2 &&
                    sameGroup(ieee80211_mhz2ieee(ni->ni_chan->ic_center_freq2, IEEE80211_CHAN_5GHZ))))
                return;
            if (sta != chan && memchr(block, sta, sizeof(block))) {
                // 36+40 and 44+48 are disjoint even though their 80 MHz
                // block is the same. Use the programmed STA geometry.
                const auto &home = sc->sc_phyctxt[0];
                uint16_t pair = 0;
                if (stationVsta) {
                    const auto d = selectWidth(40);
                    if (d.maxWidthMhz == 40) pair = d.centerFreq;
                } else {
                    pair = iwx_awdl_pair_center(sc, chan);
                }
                if (pair && sc->sc_mld_active_links == 1 && home.mld_config_valid &&
                    home.channel == ni->ni_chan && home.mld_width == ni->ni_chw &&
                    home.mld_width <= IEEE80211_CHAN_WIDTH_40) {
                    const bool wide = home.mld_width == IEEE80211_CHAN_WIDTH_40;
                    const int station = wide ? home.mld_center_freq : home.channel->ic_freq;
                    if (station && abs(station - int(pair)) >= (wide ? 40 : 30)) {
                        width = IEEE80211_CHAN_WIDTH_40;
                        center = pair;
                    }
                }
                return;
            }
        }
    }
    if (stationVsta) {
        const auto d = selectWidth(80);
        if (d.maxWidthMhz == 40 || d.maxWidthMhz == 80) {
            width = d.maxWidthMhz == 40 ? IEEE80211_CHAN_WIDTH_40 : IEEE80211_CHAN_WIDTH_80;
            center = d.centerFreq;
        }
        return;
    }
    width = IEEE80211_CHAN_WIDTH_80;
    center = (ic.ic_channels[block[0]].ic_freq + ic.ic_channels[block[nitems(block) - 1]].ic_freq) / 2;
}

bool iwx_awdl_channel_allows_ibss(const struct iwx_softc *sc, uint8_t chan)
{
    return chan && (!sc->sc_nvm.lar_enabled || sc->sc_mcc_profile_synced) &&
        iwx_nvm_allows_ibss(sc->sc_chan_nvm_flags[chan], sc->sc_nvm.lar_enabled);
}

bool iwx_awdl_want_ibss(const struct iwx_softc *sc)
{
    return sc->sc_use_mld_api &&
        !((sc->sc_ic.ic_state == IEEE80211_S_RUN || sc->sc_mld_active_links) &&
          sc->sc_listener_ibss_linked_failed);
}

// A channel without the NVM IBSS bit may still carry peer sync frames.
// Recheck the active regulatory profile when the receive window opens.
bool
iwx_awdl_ctrl_chan(const struct iwx_softc *sc, uint8_t chan)
{
    if (chan <= 14 || chan > IEEE80211_CHAN_MAX || chan == sc->sc_listener_chan)
        return false;
    const auto *c = &sc->sc_ic.ic_channels[chan];
    return IEEE80211_IS_CHAN_5GHZ(c) && isset(sc->sc_ic.ic_chan_active, chan) &&
        !(c->ic_flags & IEEE80211_CHAN_DFS) && ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, chan) &&
        !iwx_awdl_channel_allows_ibss(sc, chan) && !iwx_awdl_go_channel_usable(sc, chan);
}


uint8_t iwx_awdl_share_target(struct iwx_softc *sc)
{
    const auto &ic = sc->sc_ic;
    uint8_t home = iwx_awdl_go_home_channel(sc);
    if (sc->sc_sap.stack || (ItlAWDL::socialBit(home) &&
        !ItlAWDL::commonSocialMap(ItlAWDL::socialBit(home), ic.ic_awdl_peer_social_map)))
        home = 0;
    if (sc->sc_use_mld_api) {
        if (!iwx_awdl_sta_authorized(ic) || sc->ns_nstate != IEEE80211_S_RUN ||
            !(sc->sc_flags & IWX_FLAG_STA_ACTIVE))
            home = 0;
    } else if (!iwx_awdl_listener_is_up(sc) || sc->sc_awdl_handle_after_us ||
        sc->sc_awdl_legacy_share.failed ||
        !iwx_legacy_station_matches(sc, home, ic.ic_awdl_shared_phy)) {
        home = 0;
    }

    const uint64_t now = iwx_uptime_us();
    const bool peerMatches = !ic.ic_awdl_peer_cycle_tu ||
        ItlAWDL::dataEntries(ic.ic_awdl_peer_plan, home) || ic.ic_awdl_live_5g == home;
    const unsigned entries = ItlAWDL::dataEntries(ic.ic_awdl_native_plan, home);
    const bool realtime = ic.ic_awdl_realtime && peerMatches;
    // Only a completed move can need an exit delay. Revoke an unused
    // grant immediately when its session or its plan disappears.
    const auto grant = sc->sc_awdl_share.update(ic.ic_awdl_shared_phy || (realtime && entries > 6) ?
        home : 0, realtime, entries, now);
    if (iwx_awdl_dedicated_transfer(ic, now) && iwx_awdl_recent_data(sc, now))
        return ic.ic_awdl_shared_phy ? home : 0;
    return grant;
}

static uint8_t iwx_awdl_native_target(struct iwx_softc *sc)
{
    const auto &ic = sc->sc_ic;
    uint8_t ch = ItlAWDL::nativeDataChannel(ic.ic_awdl_native_5g, ic.ic_awdl_peer_plan,
        sc->sc_listener_chan, ic.ic_awdl_live_5g);
    if (!ch || !iwx_awdl_go_channel_usable(sc, ch)) {
        // Infra Priority can name 149 as secondary master while both devices
        // visit 36 and the peer never visits our only permitted social channel.
        if (!ic.ic_awdl_native_5g || ic.ic_awdl_live_5g || ic.ic_awdl_realtime)
            return 0;
        ch = iwx_awdl_go_home_channel(sc);
        if (!ItlAWDL::data5GHz(ch) || ItlAWDL::socialBit(ch) ||
            !ItlAWDL::dataEntries(ic.ic_awdl_native_plan, ch) ||
            !ItlAWDL::dataEntries(ic.ic_awdl_peer_plan, ch))
            return 0;
        const auto visits = ItlAWDL::commonSocialMap(ic.ic_awdl_peer_5g_visits, ic.ic_awdl_peer_social_map);
        for (const auto social : ItlAWDL::kSocialChannels)
            if ((visits & ItlAWDL::socialBit(social)) && iwx_awdl_go_channel_usable(sc, social) &&
                (sc->sc_use_mld_api || iwx_legacy_overlap_allowed(sc, social)))
                return 0;
    }
    // Do not bypass a pending real-time grant via the ordinary plan preference.
    if (ic.ic_awdl_realtime && ch == iwx_awdl_station_channel(sc) &&
        ch != sc->sc_listener_chan && ItlAWDL::dataEntries(ic.ic_awdl_native_plan, ch) > 6)
        return 0;
    if (sc->sc_use_mld_api) {
        if (ch == iwx_awdl_station_channel(sc) && ch != iwx_awdl_go_home_channel(sc))
            return 0;
    } else if (!iwx_legacy_overlap_allowed(sc, ch))
        return 0;
    return ch;
}

uint8_t ItlIwx::
iwx_awdl_standing_channel(struct iwx_softc *sc, uint8_t preferred)
{
    auto &ic = sc->sc_ic;
    const uint8_t home = iwx_awdl_go_home_channel(sc);
    uint8_t local = 0;
    for (uint8_t channel : ItlAWDL::kSocialChannels)
        if (iwx_awdl_go_channel_usable(sc, channel) &&
            (channel != iwx_awdl_station_channel(sc) || channel == home))
            local |= ItlAWDL::socialBit(channel);

    // Publish data capability even when a non-social primary wins selection.
    ic.ic_awdl_data_social_map = local & (ItlAWDL::kSocial44 | ItlAWDL::kSocial149);
    if (const uint8_t shared = iwx_awdl_share_target(sc))
        return shared;
    if (const uint8_t native = iwx_awdl_native_target(sc))
        return native;
    const uint8_t common = ItlAWDL::commonSocialMap(local, ic.ic_awdl_peer_social_map);
    const auto &slots = ic.ic_awdl_peer_channel_slots;
    // An AUX ROC has no data station. Promote a confirmed peer channel through
    // the normal GO rebuild, retaining the settle and queue-drain checks.
    if (ic.ic_awdl_second_roc && ic.ic_awdl_live_5g && ic.ic_awdl_live_5g == ic.ic_awdl_second_chan &&
        (common & ic.ic_awdl_peer_5g_visits & ItlAWDL::socialBit(ic.ic_awdl_live_5g)))
        return ic.ic_awdl_live_5g;
    const uint8_t data = ItlAWDL::peer5GHz(common, slots, sc->sc_listener_chan,
        home ? home : preferred, ic.ic_awdl_peer_5g_visits, ic.ic_awdl_pick_5g, ic.ic_awdl_live_5g);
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
    snprintf(state, sizeof(state), "handed=%llu qid=%d depth=%u busy=0x%x err=0x%x window_holds=%u kbps=%u air_bytes=%llu air_us=%llu",
        s.handed, s.qid, s.depth, sc->sc_ic.ic_awdl_tx_busy, sc->sc_ic.ic_awdl_tx_err,
        s.window_holds, sc->sc_awdl_tx_rate_kbps, s.airtime.bytes, s.airtime.medium_us);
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
        { "mgmt", sc->sc_aux_roc_qid }, { sc->sc_listener_vsta ? "vsta" : "data", sc->sc_awdl_listener_data_qid },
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
    const char *mode = !iwx_awdl_listener_is_up(sc) ? "none" : sc->sc_listener_vsta ? "vsta" :
        sc->sc_listener_ibss ? "ibss" :
        sc->sc_listener_go ? (sc->sc_use_mld_api ? "go-conc" : "go") : "listener";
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
        "sta=%u native=%u peer_slots=%u rtg=%u sta_slots=%u peer_home=%u home_ok=%u grant=%u shared=%u widen_wait=%u "
        "rate_chan=%u rate_width=%u center_mhz=%u peer_tlc=%d peer_rate_ready=%d llw_rate_ready=%d "
        "sec0_tlc=%d sec0_ready=%d sec1_tlc=%d sec1_ready=%d "
        "ba_apply=%u ba_reply=%u ba_err=%d peer_retry_ms=%llu sec0_retry_ms=%llu sec1_retry_ms=%llu",
        iwx_awdl_listener_is_up(sc), mode,
        sc->sc_listener_chan, sc->sc_scan_generation, sc->sc_scan_active, rxba,
        iwx_awdl_listener_refitting(sc), 0,
        sc->sc_awdl_peer_added, sc->sc_p2p_promisc,
        iwx_awdl_station_channel(sc), ic->ic_awdl_native_5g,
        ItlAWDL::dataEntries(ic->ic_awdl_peer_plan, ic->ic_awdl_native_5g), ic->ic_awdl_realtime,
        ItlAWDL::dataEntries(ic->ic_awdl_native_plan, iwx_awdl_station_channel(sc)),
        ItlAWDL::dataEntries(ic->ic_awdl_peer_plan, iwx_awdl_station_channel(sc)),
        iwx_awdl_go_home_channel(sc), sc->sc_awdl_share.granted, ic->ic_awdl_shared_phy,
        sc->sc_awdl_widen_since_us != 0, sc->sc_awdl_peer_rate_chan,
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

static bool iwx_awdl_primary_queued(const iwx_softc *sc)
{
    const auto queued = [sc](int qid) { return qid >= 0 && sc->txq[qid].queued; };
    return queued(sc->sc_awdl_peer_qid) || queued(sc->sc_awdl_peer_llw_qid) ||
        queued(sc->sc_awdl_peer_mgmt_qid);
}

// A third-channel ROC must not overlap live vSTA queues or station updates.
static bool iwx_awdl_vsta_busy(const iwx_softc *sc)
{
    return iwx_awdl_mld_queues_busy(sc) || sc->sc_awdl_peer_sta_config_dirty ||
        sc->sc_awdl_dropped.pending() || (sc->sc_ic.ic_awdl_tx_pending && (sc->sc_awdl_peer_added ||
        sc->sc_ic.ic_state == IEEE80211_S_RUN)) || iwx_awdl_transfer_active(sc, iwx_uptime_us());
}

int ItlIwx::
iwx_awdl_listen(struct ieee80211com *ic, uint8_t chan, uint16_t dwell_tu)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

#ifdef ITL_WFD_IWX
    if (that->wfdReserved(ic))
        return EBUSY;
#endif
    if (ic->ic_opmode == IEEE80211_M_MONITOR || (sc->sc_sap.stack && !sc->sc_sap.active))
        return EBUSY;
    const uint64_t deadline = iwx_uptime_us() + uint64_t(dwell_tu) * IEEE80211_DUR_TU;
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
    {
        const auto choice = iwx_airtime::radio(sc, iwx_airtime::Work::Listen, iwx_uptime_us());
        if (choice.action == iwx_airtime::Action::RejectBusy) {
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
    // A discovery timer may predate the first bulk RX. Decline its visit
    // before disturbing ranging, leaving outstanding ROC ownership intact.
    if (chan == 6 && sc->sc_use_mld_api && sc->sc_listener_go &&
        iwx_awdl_listener_is_up(sc) && sc->sc_listener_chan != chan && ieee80211_awdl_priority(ic))
        return EBUSY;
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
    bool coldPassiveRoc = false;
    if (ic->ic_awdl_passive_chan && !iwx_awdl_ctrl_chan(sc, ic->ic_awdl_passive_chan))
        ic->ic_awdl_passive_chan = 0;
    const bool passive = chan == ic->ic_awdl_passive_chan;
    const bool second = ic->ic_awdl_second_roc && chan == ic->ic_awdl_second_chan;
    const bool vsta = sc->sc_use_mld_api && sc->sc_listener_go && sc->sc_listener_vsta &&
        iwx_awdl_listener_is_up(sc) && chan != sc->sc_listener_chan;
    if (second && (!ic->ic_awdl_dual_plan || !iwx_awdl_go_channel_usable(sc, chan) || chan == iwx_awdl_go_home_channel(sc) ||
        (!vsta && iwx_awdl_transfer_active(sc, iwx_uptime_us()))))
        return EBUSY;
    const bool auxChan = chan == ic->ic_awdl_listener_tx_chan || passive || second ||
        (itlAWDL149RocFlag() && iwx_awdl_ctrl_chan(sc, chan));
    if (sc->sc_use_mld_api && sc->sc_listener_go && iwx_awdl_listener_is_up(sc) &&
        chan != sc->sc_listener_chan && auxChan) {
        if (iwx_awdl_listener_refitting(sc) || iwx_awdl_ch6_roc_preparing(sc) || sc->sc_listener_stop_pending ||
            sc->sc_awdl_peer_busy || sc->sc_awdl_ba_sample.he.pending() || !iwx_awdl_standing_ready(sc))
            return EBUSY;
        const bool recent = vsta && iwx_awdl_recent_data(sc, iwx_uptime_us());
        if (iwx_airtime::deferAuxRoc(vsta,
            sc->sc_awdl_ba_pending || sc->sc_awdl_ba_reply_pending ||
                sc->sc_awdl_peer_sta_config_dirty || sc->sc_awdl_dropped.pending(),
            vsta && !recent && iwx_awdl_mld_queues_busy(sc), recent && iwx_awdl_vsta_busy(sc), recent))
            return EBUSY;
        if (!iwx_awdl_roc_is_ch6(sc))
            sc->sc_listener_state = IWX_AWDL_LISTENER_UP_IDLE;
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
        for (unsigned i = 0; i < nitems(ItlAWDL::kSocialChannels); ++i) {
            const auto c = ItlAWDL::kSocialChannels[i];
            ic->ic_awdl_listener_why[i] = !standing ? 0x40 :
                (c == 6 ? 0 : sc->sc_listener_failed_chan == c ? 0x80 :
                 !iwx_awdl_go_channel_usable(sc, c) ? 0x20 : 0);
            if (c == 149 || c == 44) {
                const auto &ch = ic->ic_channels[c];
                bool phyBusy = false;
                for (unsigned p = 1; p < IWX_NUM_PHY_CTX; ++p)
                    if ((sc->sc_mld_phy_active & (1U << p)) && sc->sc_phyctxt[p].channel == &ch)
                        phyBusy = true;
                const bool failed = (sc->sc_listener_vsta_failed & ItlAWDL::socialBit(c)) &&
                    sc->sc_listener_vsta_home == iwx_awdl_station_channel(sc);
                ic->ic_awdl_mld_admission[c == 44] =
                    (!!isset(ic->ic_beacon_hint, c)) | (failed << 1) | (phyBusy << 2) |
                    (!!(ch.ic_reg_flags & IEEE80211_CHAN_INDOOR_ONLY) << 3) |
                    (!!(ch.ic_reg_flags & IEEE80211_CHAN_AWDL_INDOOR) << 4) |
                    (!!(ch.ic_flags & IEEE80211_CHAN_PASSIVE) << 5) |
                    (iwx_awdl_can_vsta(sc, c) << 6) | (sc->sc_awdl_vsta_supported << 7) |
                    (sc->sc_mcc_profile_synced << 8) | (!!isset(ic->ic_chan_active, c) << 9) |
                    (!!(ch.ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY) << 10);
            }
        }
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
            if (!sc->sc_use_mld_api && chan == 6 && !iwx_awdl_listener_pick(sc))
                goto roc;
            if (sc->sc_use_mld_api) {
                if (ic->ic_awdl_ty89)
                    ic->ic_awdl_ty_admission = sc->sc_awdl_vsta_supported |
                        (iwx_awdl_can_vsta(sc, 149) << 1) | (iwx_awdl_can_vsta(sc, 44) << 2) |
                        (iwx_awdl_go_channel_usable(sc, 149) << 3) | (iwx_awdl_go_channel_usable(sc, 44) << 4);
                target = that->iwx_awdl_standing_channel(sc, chan);
                const bool offHome = target != iwx_awdl_go_home_channel(sc);
                if (!target && (chan == 44 || chan == 149) && iwx_awdl_ctrl_chan(sc, chan) &&
                    !iwx_awdl_roc_busy(sc)) {
                    ic->ic_awdl_passive_chan = chan;
                    ic->ic_awdl_data_social_map = 0;
                    coldPassiveRoc = true;
                    goto roc;
                }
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
                if (ic->ic_state == IEEE80211_S_RUN && (offHome || sc->sc_mld_emlsr_active ||
                    __builtin_popcount((unsigned)sc->sc_mld_active_links) > 1)) {
                    // Assign or borrow a PHY only after the station has a single active link.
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
                    if (!err && generation == sc->sc_generation)
                        sc->sc_awdl_rewidth_chan = 0;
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
                if (sc->sc_listener_candidate != target)
                    sc->sc_listener_candidate = 0;
                const bool addrChanged = ic->ic_awdl_addr_gen &&
                    sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen;
                const bool retarget = addrChanged || (sc->sc_listener_go &&
                    !iwx_awdl_go_matches_channel(sc, target));
                if (retarget)
                    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
            } else if (!sc->sc_use_mld_api) {
                auto want = iwx_awdl_listener_pick(sc);
                // The first call can retune and yield. Its retry must stay on the same plan entry.
                const bool visit = ic->ic_awdl_dual_plan && ic->ic_awdl_second_chan &&
                    (chan == ic->ic_awdl_second_chan || chan == sc->sc_listener_chan) &&
                    (want == 44 || want == 149) && chan != want;
                if (visit)
                    want = chan;
                if (want != sc->sc_listener_chan || sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen ||
                    iwx_legacy_needs_refit(sc, want)) {
                    that->iwx_awdl_listener_refit(sc, visit ? chan : 0);
                    return EAGAIN;
                }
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
            const uint8_t context = iwx_awdl_legacy_protection_context(sc, chan);
            if (!receiveOnly && sc->sc_ic.ic_awdl_legacy_protection) {
                const bool separate = iwx_awdl_separate_lmac(sc, chan);
                ic->ic_awdl_listener_dwell_limit_tu = context ? ItlAWDL::legacyDiscoveryMaxTU : 0;
                if (sc->sc_awdl_cdb_separate_lmac != separate && sc->sc_pcitag)
                    sc->sc_pcitag->setProperty("AWDLCdbSeparateLmac", separate);
                sc->sc_awdl_cdb_separate_lmac = separate;
            }
            if (context) {
                err = that->iwx_awdl_discovery_window(sc, deadline, context);
                if (!err && (!iwx_awdl_listener_is_up(sc) ||
                    sc->sc_listener_stop_pending || iwx_uptime_us() >= sc->sc_awdl_discovery_deadline_us))
                    return EAGAIN;
                if (err) {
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
    // Without a data candidate only a channel-6 management visit or a verified
    // receive-only 5 GHz discovery ROC is allowed.
    if (standing && sc->sc_use_mld_api && chan != 6 && !coldPassiveRoc) {
        failStage(15, EAGAIN);
        return EAGAIN;
    }

    if (coldPassiveRoc)
        dwell_tu = MIN(dwell_tu, (uint16_t)32);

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
    const auto scan = that->iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC);
    if (scan != 14 && scan != 15) {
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


// Snapshot confirmed recipient agreements before firmware station IDs can be reused.
void
iwx_awdl_note_dropped(struct iwx_softc *sc, int onlySta)
{
    if ((sc->sc_use_mld_api && !sc->sc_listener_go) ||
        sc->sc_listener_addr_gen != sc->sc_ic.ic_awdl_addr_gen)
        return;
    if (sc->sc_awdl_delba_addr_gen != sc->sc_listener_addr_gen)
        sc->sc_awdl_dropped.clear();
    sc->sc_awdl_delba_addr_gen = sc->sc_listener_addr_gen;
    const uint64_t now = iwx_uptime_us();
    if (!sc->sc_use_mld_api) {
        for (const auto &p : sc->sc_legacy_peers) {
            if (!p.used || !p.legacy_ba_peer_added || p.generation != sc->sc_generation ||
                (onlySta >= 0 && p.station != onlySta))
                continue;
            uint8_t tids = p.legacy_ba_tids;
            for (unsigned tid = 0; tid < nitems(p.requests); ++tid)
                if (p.requests[tid].awdl_ba_pending || p.requests[tid].awdl_ba_reply_pending)
                    tids &= ~(1U << tid);
            if (tids)
                sc->sc_awdl_dropped.note(p.legacy_ba_peer, tids, now);
        }
        return;
    }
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

// Keep pending and established peers in their slots. A new transport may
// take an idle STA 10 instead of inheriting an ND-only peer's slow queue.
static bool iwx_awdl_needs_secondary(const iwx_softc *sc, const uint8_t *addr, bool neighbor)
{
    if (IEEE80211_ADDR_EQ(addr, sc->sc_awdl_peer_target) ||
        (sc->sc_awdl_peer_added && IEEE80211_ADDR_EQ(addr, sc->sc_awdl_peer_addr)))
        return false;
    for (const auto &peer : sc->sc_awdl_secondary)
        if (peer.used && IEEE80211_ADDR_EQ(addr, peer.addr))
            return true;
    if (!sc->sc_awdl_peer_added)
        return !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, iwx_awdl_zero_addr);
    return sc->sc_awdl_peer_busy || !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, sc->sc_awdl_peer_addr) ||
        ieee80211_awdl_priority(&sc->sc_ic) || !iwx_awdl_peer_idle(sc, 0, iwx_uptime_us(), neighbor);
}

int ItlIwx::
iwx_awdl_rx_ba(struct ieee80211com *ic, const uint8_t *peer, uint8_t tid,
    uint16_t ssn, uint16_t winsize, int start, const uint8_t *reply, uint8_t chan)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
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
    const bool secondary = sc->sc_listener_go && iwx_awdl_needs_secondary(sc, peer, false);
    if (secondary && (!iwx_awdl_multipeer_enabled() ||
        sc->sc_capa_num_stations <= IWX_AWDL_SECONDARY_STA_ID))
        return start ? EBUSY : 0;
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
        // Save the old dialog before the new ADDBA reuses this TID slot.
        if (sc->sc_awdl_peer_added && !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_addr, peer))
            iwx_awdl_note_dropped(sc, IWX_AWDL_PEER_STA_ID);
        IEEE80211_ADDR_COPY(sc->sc_awdl_peer_target, peer);
        sc->sc_awdl_peer_error = 0;
    }
    if (start)
        sc->sc_listener_last_data_us = iwx_uptime_us();
    sc->sc_awdl_delba_suppressed &= ~bit;
    ++r.revision;
    IEEE80211_ADDR_COPY(r.peer, peer);
    const uint8_t station = iwx_awdl_peer_station(sc, peer);
    r.bound = sc->sc_use_mld_api && station != 0xff;
    r.station = r.bound ? sc->sc_mld_resources.current<IwxMld::StaHandle>(station) :
        IwxMld::StaHandle{};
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

// If a width handoff loses its target, there may be no listener left
// to trigger another coex tick. Release the station before returning.
static void iwx_awdl_cancel_rewidth(struct iwx_softc *sc)
{
    if (!sc->sc_awdl_rewidth_chan)
        return;
    sc->sc_awdl_rewidth_chan = 0;
    if (!iwx_awdl_listener_is_up(sc) && sc->sc_ic.ic_awdl_sta_link_suspended)
        iwx_awdl_sync_sta_data_pause(sc, iwx_uptime_us());
}

void ItlIwx::
iwx_awdl_listen_rebuild_task(void *arg)
{
    auto *sc = static_cast<struct iwx_softc *>(arg);
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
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
    const uint8_t rebuild = sc->sc_awdl_rebuild_chan;
    const uint32_t addrGen = sc->sc_awdl_rebuild_addr_gen;
    sc->sc_awdl_rebuild_chan = 0;
    sc->sc_awdl_rebuild_addr_gen = 0;
    if (iwx_awdl_listener_is_up(sc) || !ic->ic_awdl_listen || sc->sc_listener_stop_pending ||
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SHUTDOWN |
            IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
        iwx_awdl_cancel_rewidth(sc);
        return;
    }
    uint8_t target = that->iwx_awdl_standing_channel(sc, ic->ic_awdl_listen_chan);
    // A completed GO retune has retired every peer. Only that handoff may
    // reopen without a station, and only while its original plan is current.
    if (!sc->sc_awdl_peer_added && (!rebuild || rebuild != target || !ic->ic_awdl_local_cycle_tu ||
        sc->sc_sap.stack || !addrGen || addrGen != ic->ic_awdl_addr_gen)) {
        iwx_awdl_cancel_rewidth(sc);
        return;
    }
    if (!target)
        target = sc->sc_listener_chan;
    if (!target)
        target = iwx_awdl_go_home_channel(sc);
    if (!target) {
        iwx_awdl_cancel_rewidth(sc);
        iwx_awdl_record_listen(ic, 0, 4, EAGAIN, 15);
        return;
    }
    const uint16_t dwell = ic->ic_awdl_listener_dwell_limit_tu ?
        ic->ic_awdl_listener_dwell_limit_tu : 100;
    const int generation = sc->sc_generation;
    const int err = ic->ic_awdl_listen(ic, target, dwell);
    if (generation != sc->sc_generation)
        return;
    iwx_awdl_cancel_rewidth(sc);
    if (err)
        iwx_awdl_record_listen(ic, target, 4, err, 15);
}

int
iwx_awdl_tx_ready(struct ieee80211com *ic, uint8_t chan)
{
    auto *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;

    if (!iwx_awdl_listener_is_up(sc))
        iwx_awdl_listen_kick(sc);
    else if (sc->sc_use_mld_api && sc->sc_listener_go && chan == sc->sc_listener_chan &&
        (!iwx_awdl_go_channel_usable(sc, chan) || !iwx_awdl_role_matches(sc, chan)))
        return 0;
    const bool ch6Roc = sc->sc_use_mld_api && iwx_awdl_roc_is_ch6(sc);
    const bool ch6Busy = sc->sc_use_mld_api &&
        (iwx_awdl_roc_is_ch6(sc) || iwx_awdl_ch6_roc_preparing(sc));
    const uint8_t context = iwx_awdl_legacy_protection_context(sc, chan);
    if (context && context != sc->sc_awdl_discovery_context)
        return 0;
    const bool protectedWindow = !ch6Roc && context;
    const bool secondaryChannel = ieee80211_awdl_management_only(ic, chan);
    if (!secondaryChannel && (ch6Busy || iwx_airtime::yieldHomeTx(
        sc->sc_use_mld_api && sc->sc_listener_vsta, iwx_awdl_roc_busy(sc),
        sc->sc_p2p_roc_chan, chan)))
        return 0;
    const bool standingWindow = iwx_awdl_listener_tx_window(sc, chan);
    const bool rocWindow = iwx_awdl_roc_running(sc) && chan == sc->sc_p2p_roc_chan;
    return chan && chan != ic->ic_awdl_passive_chan &&
        (chan != ic->ic_awdl_listener_rx_chan || secondaryChannel) &&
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
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if ((sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN | IWX_FLAG_RFKILL)) ||
        (!iwx_awdl_listener_is_up(sc) && !iwx_awdl_listener_refitting(sc) && !iwx_awdl_listener_setting_up(sc)))
        return ENOTSUP;
    if (sc->sc_awdl_peer_busy || iwx_awdl_listener_refitting(sc) || iwx_awdl_listener_setting_up(sc))
        return EBUSY;
    if (!sc->sc_use_mld_api)
        return that->iwx_legacy_peer_pause(sc, away, count);
    const auto pausePeer = [&](const uint8_t *peer, int sta, bool &paused) {
        bool pause = false;
        for (unsigned i = 0; i < count; i++)
            pause |= IEEE80211_ADDR_EQ(peer, away[i]);
        if (pause == paused)
            return 0;
        const uint32_t cmd[] = {htole32(sta), htole32(pause)};
        const int error = that->iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP, kIWXStationDisableTxCmd),
            IWX_CMD_ASYNC, sizeof(cmd), cmd);
        if (!error) {
            paused = pause;
            if (pause)
                ic->ic_awdl_peer_pauses++;
        }
        return error;
    };

    int error = 0;
    if (sc->sc_awdl_peer_added) {
        error = pausePeer(sc->sc_awdl_peer_addr, IWX_AWDL_PEER_STA_ID, sc->sc_awdl_peer_paused);
    }
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (!peer.added || peer.remove)
            continue;
        const int result = pausePeer(peer.addr, IWX_AWDL_SECONDARY_STA_ID + i, peer.paused);
        if (result)
            error = result;
    }
    return error;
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

bool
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

// A WCL capability announcement is not a request to replace STA 10.
static iwx_awdl_cached_caps *iwx_awdl_caps(iwx_softc *sc, const uint8_t *addr, bool reserve)
{
    auto *oldest = &sc->sc_awdl_peer_caps[0];
    for (auto &entry : sc->sc_awdl_peer_caps) {
        if (IEEE80211_ADDR_EQ(entry.addr, addr))
            return &entry;
        if (entry.use_us < oldest->use_us)
            oldest = &entry;
    }
    return reserve ? oldest : nullptr;
}

static bool iwx_awdl_load_caps(iwx_softc *sc, const uint8_t *addr)
{
    auto *caps = iwx_awdl_caps(sc, addr, false);
    if (!caps)
        return false;
    caps->use_us = iwx_uptime_us();
    if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, addr) &&
        !memcmp(&sc->sc_awdl_peer_ht, &caps->ht, sizeof(caps->ht)) &&
        !memcmp(&sc->sc_awdl_peer_vht, &caps->vht, sizeof(caps->vht)) &&
        sc->sc_awdl_peer_he == caps->he)
        return false;
    IEEE80211_ADDR_COPY(sc->sc_awdl_peer_ampdu_addr, addr);
    sc->sc_awdl_peer_ht = caps->ht;
    sc->sc_awdl_peer_vht = caps->vht;
    sc->sc_awdl_peer_he = caps->he;
    sc->sc_awdl_peer_sta_config_dirty = true;
    sc->sc_awdl_peer_tlc_configured = 0;
    return true;
}

void ItlIwx::
iwx_awdl_peer_cache(struct ieee80211com *ic, uint32_t op, const uint8_t *peer,
    int ampduParam)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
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
        if (auto *caps = iwx_awdl_caps(sc, peer, false))
            *caps = {};
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, peer)) {
            memset(sc->sc_awdl_peer_ampdu_addr, 0, IEEE80211_ADDR_LEN);
            sc->sc_awdl_peer_sta_config_dirty = false;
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
    } else if ((op == 0 || op == 6) && ampduParam >= 0) {
        auto *caps = iwx_awdl_caps(sc, peer, true);
        IEEE80211_ADDR_COPY(caps->addr, peer);
        caps->use_us = iwx_uptime_us();
        memcpy(&caps->ht, peer + 8, sizeof(caps->ht));
        const auto *vht = reinterpret_cast<const ieee80211_ie_vhtcap *>(peer + 38);
        caps->vht = {};
        if (peer[37] && vht->ie == IEEE80211_ELEMID_VHT_CAP && vht->len == sizeof(*vht) - 2)
            caps->vht = *vht;
        caps->he = peer[52] != 0;
        if (IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, peer) &&
            iwx_awdl_load_caps(sc, peer) && iwx_awdl_listener_is_up(sc))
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

// Pausing BSD traffic does not require removing the station radio link.
// Only borrow its airtime from firmware if the listener can survive alone.
bool iwx_awdl_can_suspend_sta(const struct iwx_softc *sc)
{
    const auto &ic = sc->sc_ic;
    const auto chan = sc->sc_listener_chan;
    if (!sc->sc_use_mld_api || sc->sc_awdl_coex_mode != kItlAWDLCoexDedicated ||
        !ieee80211_awdl_priority(&ic) || !iwx_awdl_sta_authorized(ic) ||
        sc->sc_mld_emlsr_active || sc->sc_mld_active_links != (1U << sc->sc_mld_primary_link) ||
        !iwx_awdl_listener_is_up(sc) || !sc->sc_listener_phy_owned || ic.ic_awdl_shared_phy ||
        !chan || chan == iwx_awdl_station_channel(sc) || !iwx_awdl_go_channel_usable(sc, chan))
        return false;
    if ((ic.ic_channels[chan].ic_flags & IEEE80211_CHAN_PASSIVE) && !isset(ic.ic_beacon_hint, chan))
        return false;
    if (sc->sc_listener_ibss)
        return iwx_awdl_channel_allows_ibss(sc, chan);
    return sc->sc_listener_vsta && iwx_awdl_can_vsta(sc, chan) &&
        iwx_awdl_vsta_independent(sc, chan);
}

static void iwx_awdl_request_sta_pause(struct iwx_softc *sc)
{
    if (!sc->sc_use_mld_api || sc->sc_awdl_coex_mode != kItlAWDLCoexDedicated)
        return;
    const auto &ic = sc->sc_ic;
    // Only bridge the same listener's width rebuild. Never extend a pause
    // through withdrawal, loss of authorization or a change to the home channel.
    const bool handoff = ic.ic_awdl_sta_link_suspended && sc->sc_awdl_rewidth_chan &&
        sc->sc_awdl_rewidth_chan != iwx_awdl_station_channel(sc) &&
        ieee80211_awdl_priority(&ic) && iwx_awdl_sta_authorized(ic) &&
        !sc->sc_mld_emlsr_active && sc->sc_mld_active_links == (1U << sc->sc_mld_primary_link) &&
        iwx_awdl_go_channel_usable(sc, sc->sc_awdl_rewidth_chan);
    const bool want = handoff || iwx_awdl_can_suspend_sta(sc);
    sc->sc_awdl_sta_link_want_suspend = want;
    if (!want) {
        sc->sc_awdl_rewidth_chan = 0;
        iwx_awdl_cancel_sta_drain(sc);
    }
    if (want != ic.ic_awdl_sta_link_suspended && !(sc->sc_flags & IWX_FLAG_AWDL_DRAIN))
        static_cast<ItlIwx *>(sc->sc_dev.hal)->iwx_add_task(sc, sc->sc_nswq, &sc->sc_awdl_sta_coex_task);
}

int ItlIwx::
iwx_awdl_set_low_latency(struct ieee80211com *ic, int active)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    const uint8_t previous = sc->sc_awdl_low_latency;
    iwx_awdl_request_sta_pause(sc);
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


// ForbiddenItlwm: negotiate TID 0 on the listener before enabling its peer queue.
// ForbiddenItlwm awdlPeerTxCap: a peer whose ADDBA answer names a window under 64 gets
// at most that many frames outstanding, anything else gets kAwdlCoexBaTxQueuedMax. On MLD
// the firmware owns the TX ADDBA, so the answer's window never reaches us and the default
// is what applies.


int ItlIwx::
iwx_awdl_configure_tlc(struct iwx_softc *sc, uint32_t staMask, uint8_t staId, uint8_t phyId,
    const struct ieee80211_ie_htcap *ht, const struct ieee80211_ie_vhtcap *vht, uint16_t maxMpduLen,
    bool peerHe)
{
    const int version = iwx_tlc_config_version(sc);

    struct iwx_tlc_config_cmd_v4 tlc = {};
    tlc.sta_id = staId;
    const uint8_t txAnt = iwx_fw_valid_tx_ant(sc);
    const bool peerVht = vht && vht->ie;
    const uint32_t caps = peerVht ? le32toh(vht->vht_cap_info) : 0;
    const uint16_t htCaps = ht ? le16toh(ht->hc_cap) : 0;
    const auto *phy = sc->sc_use_mld_api ? &sc->sc_listener_phy :
        &sc->sc_phyctxt[IWX_NUM_PHY_CTX - 1];
    const auto peerWidth = caps & IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_MASK;
    const auto widthMhz = [](uint8_t w) -> uint8_t {
        return w == IEEE80211_CHAN_WIDTH_160 ? 160 :
            w == IEEE80211_CHAN_WIDTH_80 ? 80 :
            w == IEEE80211_CHAN_WIDTH_40 ? 40 : 20;
    };
    auto phyMhz = widthMhz(phy->mld_width);
    // A shared PHY can narrow before listener refit finishes.
    if (sc->sc_use_mld_api && sc->sc_listener_vsta && !sc->sc_listener_phy_owned) {
        const auto &home = sc->sc_phyctxt[0];
        const auto activeMhz = home.mld_config_valid && home.channel == phy->channel ?
            widthMhz(home.mld_width) : 20;
        if (activeMhz < phyMhz)
            phyMhz = activeMhz;
    }
    const bool peer160 = peerWidth == IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_160MHZ ||
        peerWidth == IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_160_80P80MHZ;
    const auto &ic = sc->sc_ic;
    const bool localHe160 = (ic.ic_he_cap_elem.phy_cap_info[0] &
        IEEE80211_HE_PHY_CAP0_CHANNEL_WIDTH_SET_160MHZ_IN_5G) &&
        (le16toh(ic.ic_he_mcs_nss_supp.tx_mcs_160) & 3) != 3;
    const auto mhz = ItlAWDL::selectTlcWidth(phyMhz, peer160, peerVht,
        htCaps & IEEE80211_HTCAP_CBW20_40,
        ic.ic_vhtcaps & IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_MASK, peerHe, localHe160);
    const uint8_t width = mhz == 160 ? IWX_TLC_MNG_CH_WIDTH_160MHZ :
        mhz == 80 ? IWX_TLC_MNG_CH_WIDTH_80MHZ :
        mhz == 40 ? IWX_TLC_MNG_CH_WIDTH_40MHZ : IWX_TLC_MNG_CH_WIDTH_20MHZ;
    tlc.max_ch_width = width;
    tlc.mode = peerVht ? IWX_TLC_MNG_MODE_VHT :
        ht ? IWX_TLC_MNG_MODE_HT : IWX_TLC_MNG_MODE_NON_HT;
    if (!sc->sc_use_mld_api && maxMpduLen && (peerVht || ht))
        maxMpduLen = iwx_he::wireMpdu(peerVht, caps & IEEE80211_VHTCAP_MAX_MPDU_MASK,
            htCaps & IEEE80211_HTCAP_AMSDU7935);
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
    if (width == IWX_TLC_MNG_CH_WIDTH_160MHZ && (caps & IEEE80211_VHTCAP_SHORT_GI_160))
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
    // A rejected HE command may fall back only on the same firmware instance.
    const int generation = sc->sc_generation;
    const bool tryHe = sc->sc_use_mld_api && (sc->sc_listener_ibss || sc->sc_listener_vsta) && peerHe &&
        !sc->sc_awdl_he_disabled && peerVht &&
        !(staId == IWX_AWDL_PEER_STA_ID && sc->sc_awdl_ba_sample.he.vht) &&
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
            if (generation != sc->sc_generation)
                return ENXIO;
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
        if (generation != sc->sc_generation)
            return ENXIO;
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

void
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


// A failed reservation owns no firmware station. Move its unsubmitted BA
// requests with it; the normal primary worker owns teardown and setup.
static bool iwx_awdl_promote_waiter(iwx_softc *sc, unsigned index)
{
    auto &peer = sc->sc_awdl_secondary[index];
    if (!peer.used || peer.remove || peer.added || sc->sc_listener_stop_pending ||
        !iwx_awdl_listener_is_up(sc) || ieee80211_awdl_priority(&sc->sc_ic))
        return false;
    if (sc->sc_awdl_peer_added) {
        if (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, sc->sc_awdl_peer_addr) ||
            !iwx_awdl_peer_idle(sc, 0, iwx_uptime_us(), !peer.real_us))
            return false;
        // Moving a request for the same TID overwrites the old dialog.
        iwx_awdl_note_dropped(sc, IWX_AWDL_PEER_STA_ID);
    } else if (!IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, iwx_awdl_zero_addr)) {
        return false;
    }

    const unsigned stride = 1 + nitems(sc->sc_awdl_secondary);
    for (unsigned dst = 0; dst < nitems(sc->sc_awdl_ba_requests); dst += stride) {
        const unsigned src = dst + 1 + index;
        const uint32_t from = 1U << src, to = 1U << dst;
        if ((sc->sc_awdl_ba_pending | sc->sc_awdl_ba_reply_pending) & from) {
            sc->sc_awdl_ba_requests[dst] = sc->sc_awdl_ba_requests[src];
            if (sc->sc_awdl_ba_pending & from)
                sc->sc_awdl_ba_pending = (sc->sc_awdl_ba_pending & ~from) | to;
            if (sc->sc_awdl_ba_reply_pending & from)
                sc->sc_awdl_ba_reply_pending = (sc->sc_awdl_ba_reply_pending & ~from) | to;
            sc->sc_awdl_delba_suppressed &= ~(from | to);
        }
    }
    IEEE80211_ADDR_COPY(sc->sc_awdl_peer_target, peer.addr);
    sc->sc_awdl_peer_rate_retry_us = 0;
    sc->sc_awdl_peer_error = sc->sc_awdl_peer_llw_error = 0;
    sc->sc_awdl_peer_llw_requested = peer.llw_requested;
    if (peer.llw_requested)
        IEEE80211_ADDR_COPY(sc->sc_awdl_peer_llw_target, peer.addr);
    peer = {};
    return true;
}

void
ItlIwx::
iwx_awdl_peer_task(void *arg)
{
    struct iwx_softc *sc = static_cast<struct iwx_softc *>(arg);
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_awdl_peer_task(arg0);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    if (!sc->sc_use_mld_api) {
        if (iwx_awdl_legacy_ba_enabled())
            that->iwx_legacy_peer_step(sc);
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
    if (sc->sc_awdl_peer_tlc_configured && !sc->sc_awdl_peer_sta_config_dirty)
        sc->sc_awdl_peer_rate_retry_us = 0;
    if (sc->sc_listener_vsta && sc->sc_listener_phy_owned && iwx_awdl_roc_is_ch6(sc)) {
        const int cancel = that->iwx_mld_roc_cancel(sc);
        if (generation != sc->sc_generation)
            return;
        if (cancel || !iwx_awdl_listener_is_up(sc) || sc->sc_listener_stop_pending ||
            !sc->sc_listener_chan || (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
            sc->sc_awdl_peer_busy = false;
            if (cancel)
                iwx_awdl_peer_retry_schedule(sc, sc->sc_awdl_peer_rate_retry_us, cancel);
            return;
        }
    }
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
        auto &peer = sc->sc_awdl_secondary[i];
        if (peer.used && peer.reclaim) {
            // RX, TX or a new BA request can arrive before the worker runs.
            peer.reclaim = false;
            if (iwx_awdl_peer_idle(sc, i + 1, iwx_uptime_us()))
                peer.remove = true;
        }
        if (!peer.used || !peer.remove)
            continue;
        peer.retry_us = 0;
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
    bool draining = false;
    auto &he = sc->sc_awdl_ba_sample.he;
    bool retryVht = false;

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

retirePrimary:
    // A late BA or a recovered TLC rate can cancel the request during drain.
    retryVht = (he.pending() || sc->sc_awdl_he_recovery.pending()) &&
        iwx_awdl_he_stuck_legacy(sc) &&
        IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_addr);
    if (retryVht && iwx_awdl_roc_is_ch6(sc)) {
        iwx_awdl_peer_retry_schedule(sc, sc->sc_awdl_peer_rate_retry_us, EBUSY);
        goto done;
    }
    if (sc->sc_awdl_peer_added &&
        (retryVht || !IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_addr))) {
        if (iwx_awdl_primary_queued(sc)) {
            draining = true;
            goto done;
        }
        sc->sc_awdl_peer_error = 0;
        iwx_awdl_note_dropped(sc, IWX_AWDL_PEER_STA_ID);
        for (int i = 0; i < nitems(sc->sc_rxba_data); i++) {
            struct iwx_rxba_data *rxba = &sc->sc_rxba_data[i];
            if (rxba->baid == IWX_RX_REORDER_DATA_INVALID_BAID ||
                rxba->sta_mask != (1U << IWX_AWDL_PEER_STA_ID))
                continue;
            auto &peers = sc->sc_mld_resources;
            const auto retiring = peers.current<IwxMld::StaHandle>(IWX_AWDL_PEER_STA_ID);
            err = that->iwx_awdl_ba_apply(sc, IWX_AWDL_PEER_STA_ID, rxba->tid, 0, 0, 0);
            if (generation != sc->sc_generation || !peers.valid(retiring))
                return;
            if (err)
                goto failed;
        }
        auto &ledger = sc->sc_mld_resources;
        const auto role = ledger.listenerRole(IWX_LISTENER_MAC_ID);
        const auto parent = ledger.current<IwxMld::StaHandle>(IWX_AWDL_PEER_STA_ID);
        if (ledger.check(parent, role) != IwxMld::Result::Ok) {
            err = EBUSY;
            goto failed;
        }
        err = that->iwx_flush_sta_tids(sc, IWX_AWDL_PEER_STA_ID, 0xffff);
        if (generation != sc->sc_generation)
            return;
        if (err) {
            if (err != EBUSY && err != ENOSPC) {
                ledger.quarantinePeerQueues(parent, role);
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            }
            goto failed;
        }
        const int tids[] = {6, IWX_MGMT_TID, 0};
        int *const queues[] = {&sc->sc_awdl_peer_llw_qid,
            &sc->sc_awdl_peer_mgmt_qid, &sc->sc_awdl_peer_qid};
        for (unsigned i = 0; i < nitems(queues); ++i) {
            int &qid = *queues[i];
            if (qid < 0)
                continue;
            const auto claim = ledger.current<IwxMld::TxqHandle>(qid);
            if (ledger.checkPeerQueue(parent, role, claim, tids[i]) != IwxMld::Result::Ok ||
                sc->txq[qid].queued || ledger.beginRelease(claim, role) != IwxMld::Result::Ok) {
                err = EBUSY;
                goto failed;
            }
            err = that->iwx_mld_queue_cmd(sc, 1U << IWX_AWDL_PEER_STA_ID,
                tids[i], 1, 0, 0, 0, NULL, NULL);
            if (generation != sc->sc_generation)
                return;
            if (err == EBUSY || err == ENOSPC) {
                ledger.rejectRelease(claim, role);
                goto failed;
            }
            if (err || qid != claim.id || ledger.check(parent, role) != IwxMld::Result::Ok ||
                ledger.confirmRelease(claim, role) != IwxMld::Result::Ok) {
                ledger.quarantinePeerQueues(parent, role);
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                if (!err)
                    err = EBUSY;
                goto failed;
            }
            that->iwx_free_tx_ring(sc, &sc->txq[qid]);
            qid = -1;
        }
        if (ledger.beginRelease(parent, role) != IwxMld::Result::Ok) {
            err = EBUSY;
            goto failed;
        }
        struct iwx_mld_mvm_remove_sta_cmd rm = {};
        rm.sta_id = htole32(IWX_AWDL_PEER_STA_ID);
        err = that->iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_MAC_CONF_GROUP,
            IWX_MLD_STA_REMOVE_CMD), 0, sizeof(rm), &rm);
        if (generation != sc->sc_generation)
            return;
        if (err || ledger.confirmRelease(parent, role) != IwxMld::Result::Ok) {
            if (err == EBUSY || err == ENOSPC)
                ledger.rejectRelease(parent, role);
            else {
                ledger.markUncertain(parent, role);
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            }
            if (!err)
                err = EBUSY;
            goto failed;
        }
        iwx_awdl_record_peer(&sc->sc_ic, 4, sc->sc_awdl_peer_addr, 0);
        he = {};
        sc->sc_awdl_he_recovery = {};
        sc->sc_awdl_peer_added = 0;
        ledger.validate();
        sc->sc_awdl_last_tx_fail_us = 0;
        sc->sc_awdl_peer_consec_fail = 0;
        sc->sc_awdl_peer_paused = false;
        sc->sc_awdl_peer_tlc_configured = 0;
        sc->sc_awdl_peer_rate_ready = false;
        sc->sc_awdl_peer_llw_rate_ready = false;
        sc->sc_awdl_peer_rate_chan = sc->sc_listener_chan;
        sc->sc_awdl_peer_rate_width = sc->sc_listener_phy.mld_width;
        sc->sc_awdl_primary_use_us = 0;
        sc->sc_awdl_primary_real_us = 0;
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
        const uint64_t now = iwx_uptime_us();
        if (peer.retry_us && now < peer.retry_us)
            continue;
        if (peer.retry_us && !peer.added && iwx_awdl_peer_idle(sc, i + 1, now)) {
            peer = {};
            continue;
        }
        peer.retry_us = 0;
        const int error = that->iwx_awdl_secondary_update(sc, i);
        if (generation != sc->sc_generation)
            return;
        if (error && peer.used) {
            iwx_awdl_record_peer(&sc->sc_ic, 3, peer.addr, error);
            if ((error == ENOMEM || error == ENOSPC) && !peer.remove &&
                !(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) &&
                !iwx_awdl_reclaim_secondary(sc, &peer) && iwx_awdl_promote_waiter(sc, i)) {
                // Finish removal before ba_reply can see the old BA as
                // still open. The new nonempty target prevents reentry.
                IEEE80211_ADDR_COPY(target, sc->sc_awdl_peer_target);
                goto retirePrimary;
            }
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
    if (!sc->sc_awdl_peer_added)
        iwx_awdl_load_caps(sc, target);
    if (sc->sc_awdl_peer_added && (sc->sc_awdl_peer_sta_config_dirty ||
        !sc->sc_awdl_peer_tlc_configured) && iwx_awdl_primary_queued(sc)) {
        draining = true;
        goto done;
    }
    if (!sc->sc_awdl_peer_added || sc->sc_awdl_peer_sta_config_dirty) {
        if (retryVht) {
            if (!IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_target))
                goto done;
            he.vht = true;
        }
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
            cmd.tx_ampdu_spacing = htole32((ampdu & IEEE80211_AMPDU_PARAM_SS) >> 2);
            cmd.tx_ampdu_max_size = htole32(vht.ie ?
                (le32toh(vht.vht_cap_info) & IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK) >>
                    IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT : ampdu & IEEE80211_AMPDU_PARAM_LE);
            const bool peer2ss = (vht.ie && (((le16toh(vht.supp_mcs.rx_mcs_map) >> 2) & 3) != IEEE80211_VHT_MCS_NOT_SUPPORTED)) ||
                sc->sc_awdl_peer_ht.hc_mcsset[1] != 0;
            if (canMimo && peer2ss)
                cmd.mimo = htole32(1);
            if ((sc->sc_listener_ibss || sc->sc_listener_vsta) && sc->sc_awdl_peer_he &&
                !sc->sc_awdl_he_disabled && !he.vht &&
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
                iwx_awdl_ty_failure(sc, 101, err);
                iwx_awdl_record_peer(&sc->sc_ic, 3, target, err);
            iwx_awdl_peer_retry_schedule(sc, sc->sc_awdl_peer_rate_retry_us, err);
            sc->sc_awdl_peer_sta_config_dirty = true;
            peerConfigFailed = true;
        } else if (!sc->sc_awdl_peer_added) {
            // The firmware owns this STA until removal or recovery, even if filter sync fails.
            sc->sc_awdl_peer_added = 1;
            sc->sc_mld_resources.observeSta(sc->sc_mld_resources.listenerRole(IWX_LISTENER_MAC_ID),
                IWX_AWDL_PEER_STA_ID, IWX_LISTENER_LINK_ID);
            sc->sc_awdl_primary_use_us = iwx_uptime_us();
            sc->sc_awdl_peer_paused = false;
            sc->sc_awdl_peer_tlc_configured = 0;
            sc->sc_awdl_peer_rate_ready = false;
            sc->sc_awdl_peer_llw_rate_ready = false;
            sc->sc_awdl_peer_rate_chan = sc->sc_listener_chan;
            sc->sc_awdl_peer_rate_width = sc->sc_listener_phy.mld_width;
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
        he.legacy_acks = 0;
        sc->sc_awdl_he_recovery = {};
        sc->sc_awdl_tlc_notif_count = 0;
        sc->sc_awdl_tlc_amsdu_valid = false;
        sc->sc_awdl_tlc_amsdu_size = 0;
        sc->sc_awdl_tlc_amsdu_enabled = 0;
        sc->sc_awdl_tlc_rate = 0;
        sc->sc_awdl_tx_rate_kbps = 0;
        sc->sc_awdl_ba_sample.airtime = {};
        sc->sc_awdl_last_tx_fail_us = 0;
        sc->sc_awdl_peer_consec_fail = 0;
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
        const auto mpdu = iwx_he::wireMpdu(haveCaps &&
            sc->sc_awdl_peer_vht.ie == IEEE80211_ELEMID_VHT_CAP,
            le32toh(sc->sc_awdl_peer_vht.vht_cap_info) & IEEE80211_VHTCAP_MAX_MPDU_MASK,
            haveCaps && (le16toh(sc->sc_awdl_peer_ht.hc_cap) & IEEE80211_HTCAP_AMSDU7935));
        sc->sc_awdl_tlc_wire_mpdu = mpdu;
        const int tlcErr = that->iwx_awdl_configure_tlc(sc,
            1U << IWX_AWDL_PEER_STA_ID, IWX_AWDL_PEER_STA_ID, sc->sc_listener_phy.id,
            haveCaps ? &sc->sc_awdl_peer_ht : nullptr, haveCaps ? &sc->sc_awdl_peer_vht : nullptr,
            static_cast<uint16_t>(mpdu), haveCaps && sc->sc_awdl_peer_he);
        if (generation != sc->sc_generation)
            return;
        iwx_awdl_peer_retry_schedule(sc, sc->sc_awdl_peer_rate_retry_us, tlcErr);
        if (he.vht && sc->sc_pcitag)
            sc->sc_pcitag->setProperty("AWDLHeState", tlcErr ? "retry-vht-failed" : "vht-auto-fallback");
        iwx_awdl_ty_failure(sc, 102, tlcErr);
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
        auto &ledger = sc->sc_mld_resources;
        if (!r.bound) {
            // ADDBA may have arrived before the peer was installed.
            r.station = ledger.current<IwxMld::StaHandle>(sta);
            r.bound = true;
        }
        const auto station = r.station;
        const auto role = ledger.listenerRole(IWX_LISTENER_MAC_ID);
        if (!ledger.peerDispatchValid(station, role, sta)) {
            sc->sc_awdl_ba_pending &= ~bit;
            sc->sc_awdl_ba_reply_pending &= ~bit;
            continue;
        }
        const uint8_t tid = index / (1 + nitems(sc->sc_awdl_secondary));
        const uint32_t revision = r.revision;
        const uint8_t dialog = r.start ? r.reply[sizeof(struct ieee80211_frame) + 2] : 0;
        err = that->iwx_awdl_ba_apply(sc, sta, tid, r.ssn, r.winsize, r.start, dialog);
            iwx_awdl_ty_failure(sc, 103, err);
        if (generation != sc->sc_generation)
            return;
        if (!(sc->sc_awdl_ba_pending & bit) || revision != r.revision)
            continue;
        if (!ledger.peerDispatchValid(station, role, sta)) {
            sc->sc_awdl_ba_pending &= ~bit;
            sc->sc_awdl_ba_reply_pending &= ~bit;
            continue;
        }
        if (r.start && !err)
            iwx_awdl_peer_activity(sc, sta, iwx_uptime_us(), false);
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
    if (!iwx_awdl_primary_queued(sc) && (draining || (sc->sc_awdl_peer_sta_config_dirty && !peerConfigFailed &&
         IEEE80211_ADDR_EQ(sc->sc_awdl_peer_ampdu_addr, sc->sc_awdl_peer_addr)) ||
        !IEEE80211_ADDR_EQ(target, sc->sc_awdl_peer_target)))
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    return;

failed:
    iwx_awdl_ty_failure(sc, 101, err);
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
        if (tid == 0) {
            if (sc->sc_awdl_peer_consec_fail) {
                sc->sc_awdl_amsdu_gate_notready++;
                return 0;
            }
            const uint64_t failUs = sc->sc_awdl_last_tx_fail_us;
            if (failUs) {
                const uint64_t nowUs = iwx_uptime_us();
                if (nowUs >= failUs && nowUs - failUs < 2000000ULL) {
                    sc->sc_awdl_amsdu_gate_notready++;
                    return 0;
                }
            }
        }
        size_t hostCap = kAwdlAmsduMaxMpdu;
#ifdef AIRPORT_VTD
        // The primary queue may predate the capability update or use one-page maps.
        if (!tid && !sc->sc_awdl_peer_sta_config_dirty) {
            const auto &ring = sc->txq[sc->sc_awdl_peer_qid];
            const auto map = ring.ring_count ? ring.data[ring.cur & (ring.ring_count - 1)].map : nullptr;
            if (map && map->dma.size >= IEEE80211_AWDL_MPDU_BULK)
                hostCap = iwx_awdl_peer_mpdu(sc);
        }
#endif
        const auto &sample = sc->sc_awdl_ba_sample;
        const uint32_t rate = sc->sc_awdl_tlc_rate ? sc->sc_awdl_tlc_rate : sample.rate;
        const uint32_t peerWireMpdu = sc->sc_awdl_tlc_wire_mpdu ?
            sc->sc_awdl_tlc_wire_mpdu : static_cast<uint32_t>(iwx_awdl_peer_mpdu(sc));
        const auto decision = iwx_he::txAmsdu(tid, sc->sc_listener_vsta,
            sc->sc_awdl_tlc_amsdu_valid, sc->sc_awdl_tlc_amsdu_enabled,
            sc->sc_awdl_tlc_amsdu_size, rate, sample.he.ba_seen || sample.reports != 0,
            sample.he.pending() || sc->sc_awdl_he_recovery.pending(), peerWireMpdu,
            static_cast<uint32_t>(hostCap), static_cast<uint32_t>(overhead));
        if (decision.fromFw)
            sc->sc_awdl_amsdu_gate_fw++;
        else if (decision.payload)
            sc->sc_awdl_amsdu_gate_host++;
        return decision.payload;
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
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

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
    const bool managementOnly = ieee80211_awdl_management_only(ic, chan);
    const bool ch6 = !listenerGoChannel && iwx_awdl_listener_is_up(sc) && managementOnly;
    if (isData && managementOnly)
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
    const bool neighbor = standing && unicastData && !llwData && iwx_awdl_neighbor(wh, len);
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
        if (isData && !unicast) {
            // BSS_STA has no AP multicast station. Send group frames on the
            // broadcast queue, never on the placeholder AP's private queue.
            qid = sc->sc_listener_vsta ? sc->sc_aux_roc_qid :
                sc->sc_awdl_mcast_qid >= 0 ? sc->sc_awdl_mcast_qid : sc->sc_awdl_listener_data_qid;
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
            if (sc->sc_listener_go && iwx_awdl_needs_secondary(sc, wh->i_addr1, neighbor)) {
                if (!multi)
                    return neighbor ? ECANCELED : EINPROGRESS;
                qid = that->iwx_awdl_secondary_txq(sc, wh->i_addr1, unicastData, llwData, neighbor);
                if (qid == -ECANCELED)
                    return ECANCELED;
                if (qid < 0)
                    return unicastData ? EINPROGRESS : EAGAIN;
            } else {
                const uint8_t *peer = wh->i_addr1;
                if (sc->sc_capa_num_stations <= IWX_AWDL_PEER_STA_ID) {
                    iwx_awdl_record_uc(ic, chan, -1, frame, len, 4);
                    return ENOSPC;
                }
                if (matchesPrimaryAdded && (sc->sc_awdl_peer_sta_config_dirty ||
                    (!sc->sc_awdl_peer_tlc_configured && !sc->sc_awdl_peer_rate_retry_us) ||
                    !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_target) ||
            ((sc->sc_awdl_ba_sample.he.pending() || sc->sc_awdl_he_recovery.pending()) &&
                iwx_awdl_he_stuck_legacy(sc)))) {
                    if (!sc->sc_awdl_peer_busy && !iwx_awdl_primary_queued(sc) &&
                        !sc->sc_awdl_peer_rate_retry_us)
                        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
                    return EINPROGRESS;
                }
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

        if (standing && unicastData && (qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid))
            iwx_awdl_peer_activity(sc, IWX_AWDL_PEER_STA_ID, iwx_uptime_us(), neighbor);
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

// SCD v3 owns the queue write pointer. The 802.11 header sequence
// belongs to the receiver and TID, independent of the current ring.
static uint16_t &
iwx_awdl_mld_next_seq(struct iwx_softc *sc, const uint8_t *addr, uint8_t tid)
{
    auto &table = sc->sc_awdl_sequences;
    if (table.addr_gen != sc->sc_ic.ic_awdl_addr_gen || table.generation != sc->sc_generation) {
        table = {};
        table.addr_gen = sc->sc_ic.ic_awdl_addr_gen;
        table.generation = sc->sc_generation;
    }
    for (auto &entry : table.entries)
        if (IEEE80211_ADDR_EQ(entry.addr, addr))
            return entry.next[tid == 6];

    // There are at most three active peer stations. Never evict their counters.
    static_assert(nitems(table.entries) > 1 + nitems(sc->sc_awdl_secondary), "AWDL sequence slots");
    while (iwx_awdl_peer_station(sc, table.entries[table.cursor].addr) != 0xff)
        table.cursor = (table.cursor + 1) % nitems(table.entries);
    auto &entry = table.entries[table.cursor];
    table.cursor = (table.cursor + 1) % nitems(table.entries);
    entry = {};
    IEEE80211_ADDR_COPY(entry.addr, addr);
    return entry.next[tid == 6];
}

#include "../../include/HAL/ItlIwxAwdlTxPacing.hpp"

// Bound outstanding MPDUs by remaining peer airtime, in addition to
// the firmware descriptor limit. Reclaim wakes the existing output path.
static bool
iwx_awdl_window_full(const struct iwx_tx_ring *ring, uint64_t now, uint64_t end,
                     uint32_t kbps, size_t length)
{
    if (!end || !kbps || !ring->queued)
        return false;
    const uint64_t bytes = end > now ? (end - now) * kbps / 8000 : 0;
    if (bytes >= length + unsigned(ring->queued) * IEEE80211_AWDL_MPDU_BULK)
        return false;
    // Near the end, account for actual short ACKs and packed A-MSDUs
    // rather than assuming the entire ring consists of full-size MPDUs.
    unsigned idx = ring->tail;
    for (int n = 0; n < ring->queued && length <= bytes; ++n) {
        const auto *cmd = iwx_tx_cmd_slot(ring, idx);
        length += le16toh(reinterpret_cast<const iwx_tx_cmd_gen3 *>(cmd->data)->len);
        idx = (idx + 1) & (ring->ring_count - 1);
    }
    return length > bytes;
}

/* Same descriptor layout as iwx_tx, for a frame that net80211 never saw. */
int ItlIwx::
iwx_awdl_tx_frame(struct iwx_softc *sc, const uint8_t *frame, size_t len, int qid, uint8_t chan,
    uint32_t *token)
{
    struct ieee80211com *ic = &sc->sc_ic;
    unsigned hdrlen;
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
    // The descriptor bound survives rate changes. BA/TX completion wakes
    // drainData when a full queue or a short peer visit applies backpressure.
    const bool dataFrame = (frame[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA;
    auto *legacy = (!sc->sc_use_mld_api && dataFrame) ? iwx_legacy_peer_find(sc, wh->i_addr1) : nullptr;
    const bool legacyPeerQueue = legacy && legacy->qid >= 0 && qid == legacy->qid &&
        IEEE80211_ADDR_EQ(wh->i_addr1, legacy->legacy_ba_peer);
    const bool legacyAggregate = legacyPeerQueue &&
        legacy->legacy_tx_ba == LegacyTxBa::Active;
    const bool primary = sc->sc_use_mld_api && qid == sc->sc_awdl_peer_qid;
    bool peerDataQ = legacyPeerQueue;
    if (sc->sc_use_mld_api) {
        peerDataQ = primary || qid == sc->sc_awdl_peer_llw_qid;
        if (!peerDataQ) {
            for (const auto &peer : sc->sc_awdl_secondary) {
                if (peer.added && (qid == peer.data_qid || qid == peer.llw_qid)) {
                    peerDataQ = true;
                    break;
                }
            }
        }
    }
    if (peerDataQ && dataFrame) {
        auto &sample = sc->sc_awdl_ba_sample;
        const uint64_t now = iwx_uptime_us();
        const uint64_t end = ic->ic_awdl_tx_window_end_us;
        const uint64_t left = !end ? UINT32_MAX : end > now ? end - now : 0;
        const uint8_t home = iwx_awdl_station_channel(sc);
        // MLD firmware owns BA negotiation. Only recent feedback on this
        // channel may raise the primary queue above the single-frame cap;
        // keep a 1.5 s grace window so normal 130-260 ms AWDL away gaps do
        // not reset BA pacing back to single-frame depth on every slot return.
        const bool ba = legacyAggregate || (primary && sample.channel == chan &&
            sample.rate_us && now >= sample.rate_us && now - sample.rate_us < 1500000 &&
            (sample.sent > sample.reports || sample.last_done > 1));
        const uint32_t kbps = primary ? sc->sc_awdl_tx_rate_kbps : 0;
        const unsigned freeSlots = ring->queued < ring->ring_count ?
            ring->ring_count - ring->queued : 0;
        const bool sameChannel = home && home == chan;
        const bool dedicated = ic->ic_awdl_sta_link_suspended || ic->ic_state != IEEE80211_S_RUN;
        const uint64_t failWindowUs = (sameChannel || dedicated) ? 1000000ULL : 2000000ULL;
        const uint64_t failUs = sc->sc_awdl_last_tx_fail_us;
        const bool recentFail = primary && !sc->sc_awdl_peer_paused &&
            (sc->sc_awdl_peer_consec_fail || (failUs && now >= failUs && now - failUs < failWindowUs));
        const bool ownedVstaCoex = sc->sc_listener_vsta && sc->sc_listener_phy_owned;
        const unsigned cap = ItlAWDL::computeInFlightCap(sameChannel, dedicated,
            static_cast<uint32_t>(MIN(left, UINT32_MAX)), kbps, ba, freeSlots,
            MIN(kAwdlCoexBaTxQueuedMax, ring->hi_mark), recentFail, ownedVstaCoex);
        if (static_cast<unsigned>(ring->queued) >= cap) {
            if (primary && left < 16000)
                ++sample.window_holds;
            return ENOBUFS;
        }
        if (primary && end) {
            const uint32_t rate = sample.airtime.budgetRate(now, end, kbps);
            if (iwx_awdl_window_full(ring, now, end, rate, len)) {
                ++sample.window_holds;
                return ENOBUFS;
            }
        }
    }
    if (ring->queued >= ring->hi_mark)
        return ENOBUFS;
    int idx = ring->cur & (ring->ring_count - 1);
    struct iwx_tx_data *data = &ring->data[idx];
    if (data->m)
        return ENOBUFS;

    const uint8_t subtype = frame[0] & IEEE80211_FC0_SUBTYPE_MASK;
    uint8_t peerTid = qid == sc->sc_awdl_peer_llw_qid ? 6 : 0;
    /* The MLD peer uses TID 0 for AWDL data and TID 6 for LLW data. */
    const bool qosPeerData = dataFrame && sc->sc_awdl_peer_added &&
        (qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid) &&
        IEEE80211_ADDR_EQ(frame + 4, sc->sc_awdl_peer_addr) &&
        (subtype == IEEE80211_FC0_SUBTYPE_QOS || subtype == IEEE80211_FC0_SUBTYPE_DATA);
    if (legacyPeerQueue && ItlAWDL::legacyQueueBackpressure(ring->queued,
        legacy->legacy_tx_ba_window, kAwdlCoexBaTxQueuedMax))
        return ENOBUFS;
    const bool amsdu = (legacyAggregate || (sc->sc_use_mld_api && qosPeerData)) &&
        subtype == IEEE80211_FC0_SUBTYPE_QOS &&
        (ieee80211_get_qos(wh) & IEEE80211_QOS_AMSDU);
    struct iwx_awdl_secondary_peer *secondaryPeer = nullptr;
    if (dataFrame && sc->sc_use_mld_api)
        for (auto &peer : sc->sc_awdl_secondary)
            if (peer.added && (qid == peer.data_qid || qid == peer.llw_qid)) {
                secondaryPeer = &peer;
                peerTid = qid == peer.llw_qid ? 6 : 0;
                break;
            }
    const bool qosData = qosPeerData || legacyPeerQueue || secondaryPeer;
    if (qosData && sc->sc_use_mld_api && sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen)
        return EAGAIN;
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
    if (len + qosExtra > (amsdu ? IEEE80211_AWDL_MPDU_BULK : MCLBYTES))
        return EINVAL;

    if (amsdu) {
        unsigned chunks = 1;
        if (mbuf_allocpacket(MBUF_DONTWAIT, len, &chunks, &m) != 0 ||
            !m || mbuf_next(m) || mbuf_maxlen(m) < len) {
            if (m)
                mbuf_freem(m);
            return len > kAwdlAmsduMaxMpdu ? ENOTSUP : ENOMEM;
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
    uint16_t *sequence = nullptr;
    if (qosData) {
        sequence = legacyPeerQueue ? &legacy->sequence : &iwx_awdl_mld_next_seq(sc, wh->i_addr1, peerTid);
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
        uint16_t sequenceControl = htole16((*sequence & 0x0fff) << 4);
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
    if (!iwx_tx_length_fits(sc, len)) {
        mbuf_freem(m);
        return EMSGSIZE;
    }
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
    const bool dedicated = chan == 6 && sc->sc_bt_activity.exclusive() &&
        (iwx_fw_valid_tx_ant(sc) & IWX_ANT_B);
    const unsigned antenna = dedicated ? IWX_ANT_B : 1U << sc->sc_mgmt_last_antenna_idx;
    uint32_t rate_n_flags = antenna << IWX_RATE_MCS_ANT_POS;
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
            !dedicated && (iwx_fw_valid_tx_ant(sc) & IWX_ANT_AB) == IWX_ANT_AB) : legacyRate;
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
        (sc->sc_use_mld_api ? 0 : IWX_P2P_PHY_IDX) : sc->sc_listener_phy.id;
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
    const size_t tb1 = sizeof(struct iwx_cmd_header) + cmd_size + hdrlen - IWX_FIRST_TB_SIZE;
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
    if (sequence)
        *sequence = (*sequence + 1) & 0x0fff;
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

/* Bands need REMOVE + ADD of the PHY, which must not be bound meanwhile. */

int ItlIwx::
iwx_p2p_setup(struct iwx_softc *sc, uint8_t chan, enum iwx_awdl_roc_kind kind)
{
#ifdef ITL_WFD_IWX
    if (!sc->sc_use_mld_api && displayRadio && (wfdReserved(&sc->sc_ic) || wfdYield()))
        return EBUSY;
#endif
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
                const auto addrGen = ic->ic_awdl_addr_gen;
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
                sc->sc_p2p_addr_gen = addrGen;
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
        const auto addrGen = ic->ic_awdl_addr_gen;
        const int generation = sc->sc_generation;
        err = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        if (sc->sc_p2p_mac && sc->sc_p2p_addr_gen != addrGen) {
            sc->sc_p2p_addr_changes++;
            ic->ic_awdl_p2p_addr_changes = sc->sc_p2p_addr_changes;
        }
        if (sc->sc_p2p_mac && sc->sc_p2p_promisc != wantPromisc)
            ic->ic_awdl_promisc_changes++;
        sc->sc_p2p_mac = 1;
        sc->sc_p2p_addr_gen = addrGen;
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
void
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

/*
 * The MLD MAC that owns awdl0. On the GO type promiscuous receive is needed while no peer
 * station exists, so shared-BSSID discovery frames can be heard; once a peer is installed at
 * that MAC the firmware cannot acknowledge its unicast frames with PROMISC enabled. On the IBSS
 * type the bit is never set: that is the MAC type AWDL is native to and it acknowledges unicast
 * in hardware. Management and group acceptance stay on throughout, so MI, mDNS and shared-BSSID
 * group data continue to arrive.
 */


bool
iwx_awdl_has_discovered_peer(const struct ieee80211com *ic)
{
    return ic->ic_awdl_want_data != 0 ||
        ic->ic_awdl_peer_channel_slots[0] != 0 ||
        ic->ic_awdl_peer_channel_slots[1] != 0 ||
        ic->ic_awdl_peer_channel_slots[2] != 0 ||
        ItlAWDL::dataEntries(ic->ic_awdl_peer_plan, ic->ic_awdl_native_5g) != 0;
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
    const bool listener = iwx_awdl_listener_is_up(sc);
    if (!listener)
        return false;
    const bool negotiating = sc->sc_awdl_low_latency != 0 ||
        sc->sc_awdl_ba_pending || sc->sc_awdl_ba_reply_pending;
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
    // Offline scans dismantle the standing link. Protect the first unicast
    // exchange before its ACK, without treating retries as STA suspension traffic.
    const auto attempt = sc->sc_ic.ic_awdl_peer_cycle_tu && iwx_awdl_standalone_roc(sc)
        ? sc->sc_awdl_uc_tx_attempt_us : 0;
    return iwx_airtime::protectsTransfer(listener, negotiating, hasPeer,
        hasPeer && iwx_awdl_recent_data(sc, nowUs), attempt, nowUs);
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

bool
iwx_awdl_coex_rewidth_pending(struct iwx_softc *sc)
{
    if (!sc->sc_listener_go || !iwx_awdl_listener_is_up(sc))
        return false;
    const uint8_t chan = sc->sc_listener_chan;
    if (!chan || chan == iwx_awdl_station_channel(sc))
        return false;
    uint8_t width;
    uint16_t center;
    iwx_awdl_go_standalone_width(sc, chan, width, center);
    return width == IEEE80211_CHAN_WIDTH_80 &&
        (sc->sc_listener_phy.mld_width != width ||
            sc->sc_listener_phy.mld_center_freq != center);
}

void
iwx_awdl_cancel_sta_drain(struct iwx_softc *sc)
{
    if (!(sc->sc_flags & IWX_FLAG_AWDL_DRAIN))
        return;
    sc->sc_flags &= ~IWX_FLAG_AWDL_DRAIN;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    that->iwx_add_task(sc, sc->sc_nswq, &sc->start_task);
}

bool
iwx_awdl_dedicated_transfer(const ieee80211com &ic, uint64_t nowUs)
{
    return ic.ic_awdl_airdrop_active ||
        ItlAWDL::BulkRx::active(ic.ic_awdl_bulk_rx_ms, uint32_t(nowUs / 1000));
}


void
iwx_awdl_sync_sta_data_pause(struct iwx_softc *sc, uint64_t nowUs)
{
    const uint32_t received = sc->sc_ic.ic_awdl_rx_uc_data;
    if (received != sc->sc_awdl_last_uc_rx) {
        sc->sc_awdl_last_uc_rx = received;
        sc->sc_awdl_last_uc_rx_us = nowUs;
    }
    sc->sc_ic.ic_awdl_transfer_busy = iwx_awdl_transfer_active(sc, nowUs);
    iwx_awdl_request_sta_pause(sc);
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc) && !iwx_awdl_ch6_roc_preparing(sc) &&
        sc->sc_awdl_go_low_latency != iwx_awdl_go_want_low_latency(sc, nowUs))
        that->iwx_awdl_update_low_latency(sc);
}

bool
iwx_awdl_separate_lmac(struct iwx_softc *sc, uint8_t chan)
{
    auto &ic = sc->sc_ic;
    const auto *in = reinterpret_cast<const iwx_node *>(ic.ic_bss);
    if (ic.ic_state != IEEE80211_S_RUN || !in || !in->in_phyctxt)
        return false;
    auto *home = in->in_phyctxt->channel;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    return home && home != IEEE80211_CHAN_ANYC &&
        that->iwx_lmac_id(sc, home) != that->iwx_lmac_id(sc, &ic.ic_channels[chan]);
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
    uint32_t timOffset = 0;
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
        /* v14+ repurposed offset 20 from tim_size to btwt_offset (0 = none). */
        timOffset = static_cast<uint32_t>(end - cmd.frame);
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
    const auto size = iwx_fw::beacon(cmd, iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP,
        IWX_BEACON_TEMPLATE_CMD), length, false, IWX_LISTENER_LINK_ID,
        timOffset, timOffset ? sizeof(tim) - 2 : 0);
    if (!size)
        return ENOTSUP;
    return iwx_send_cmd_pdu(sc, IWX_BEACON_TEMPLATE_CMD, 0, size, &cmd);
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
uint8_t
iwx_awdl_listener_pick(struct iwx_softc *sc, uint8_t only)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    const struct ieee80211_channel *station = !iwx_awdl_standalone_roc(sc) && ni &&
        ni->ni_chan != IEEE80211_CHAN_ANYC ? ni->ni_chan : nullptr;
    const auto &kOrder = ItlAWDL::kSocialChannels;
    auto band = [](const struct ieee80211_channel *c) {
        return IEEE80211_IS_CHAN_2GHZ(c) ? 2 : IEEE80211_IS_CHAN_6GHZ(c) ? 6 : 5;
    };
    const uint8_t stationNum = station && band(station) == 5 ? ieee80211_chan2ieee(ic, station) : 0;
    unsigned bands = station ? 1U << band(station) : 0U;
    for (unsigned i = 0; i < ic->ic_mld_link_count && i < IEEE80211_MLD_MAX_LINKS; i++) {
        const struct ieee80211_node *link = ic->ic_mld_links[i].ni;
        if (link && link->ni_chan && link->ni_chan != IEEE80211_CHAN_ANYC)
            bands |= 1U << band(link->ni_chan);
    }
    if (!sc->sc_use_mld_api) {
        const uint8_t shared = iwx_awdl_share_target(sc);
        const auto current = sc->sc_listener_chan;
        const auto now = iwx_uptime_us();
        const bool preserve = current && current != 6 && iwx_awdl_listener_is_up(sc) &&
            iwx_awdl_dedicated_transfer(*ic, now) && iwx_awdl_recent_data(sc, now) &&
            iwx_awdl_go_channel_usable(sc, current) && iwx_legacy_overlap_allowed(sc, current);
        const uint8_t chosen = shared ? shared : preserve ? current : iwx_awdl_native_target(sc);
        if (chosen && (!only || only == chosen)) {
            if (!only) {
                ic->ic_awdl_second_chan = 0;
                ic->ic_awdl_listener_station = iwx_awdl_station_channel(sc);
                memset(ic->ic_awdl_listener_why, 0, sizeof(ic->ic_awdl_listener_why));
            }
            return chosen;
        }
        if (only && (shared || preserve))
            return 0;
    }
    uint8_t common = 0;
    uint8_t why[nitems(kOrder)] = {};
    for (unsigned i = 0; i < nitems(kOrder); ++i) {
        const unsigned c = kOrder[i];
        if (c == 6 || (only && c != only))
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
        if (!sc->sc_use_mld_api && !iwx_legacy_overlap_allowed(sc, c)) {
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
    for (unsigned i = 0; i < nitems(kOrder); i++)
        if (data == kOrder[i])
            why[i] |= 0x80;
    memcpy(ic->ic_awdl_listener_why, why, sizeof(why));
    ic->ic_awdl_listener_station = station ? ieee80211_chan2ieee(ic, station) : 0;
    if (!sc->sc_use_mld_api)
        ic->ic_awdl_second_chan = !ic->ic_awdl_shared_phy && ic->ic_awdl_legacy_protection && !iwx_legacy_any(sc) &&
            !sc->sc_sap.stack && !sc->sc_awdl_peer_busy && !iwx_awdl_recent_data(sc, iwx_uptime_us()) ?
            ItlAWDL::alternate5GHz(current, stationNum, common) : 0;
    return data;
}


/*
 * Standing AWDL data uses a GO MAC/link, beacon/TIM, MCAST station/TID 0,
 * broadcast management station/TID 15, and separate unicast peer queues.
 * The role is independent of infrastructure association; scans and joins
 * release it before taking the radio. Pure LISTENER remains a receive context.
 */


/*
 * The pre-MLD listener's MAC: awdl0's address, AWDL's BSSID, the band's mandatory rates. Promiscuous only on a
 * channel other than the station's, where it can't take the station's frames.
 */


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
        const bool shared = ic->ic_awdl_shared_phy;
        iwx_legacy_listener_refit(sc, requested);
        if (generation == sc->sc_generation && shared != ic->ic_awdl_shared_phy)
            sc->sc_awdl_share.lastMoveUs = iwx_uptime_us();
        return;
    }
    if (iwx_awdl_listener_refitting(sc) || iwx_awdl_ch6_roc_preparing(sc) ||
        sc->sc_awdl_peer_busy || sc->sc_listener_stop_pending || sc->sc_mld_link_updates)
        return;
    chan = iwx_awdl_standing_channel(sc);
    const bool go = sc->sc_listener_go;
    const uint64_t now = iwx_uptime_us();
    const bool addrChanged = ic->ic_awdl_addr_gen && sc->sc_listener_addr_gen != ic->ic_awdl_addr_gen;
    const auto rebuild = [&](bool widen) {
        const uint32_t addrGen = ic->ic_awdl_addr_gen;
        sc->sc_awdl_rewidth_chan = widen ? chan : 0;
        const int stopped = iwx_awdl_mld_standing_stop(sc, ic->ic_state == IEEE80211_S_RUN, !addrChanged);
        if (generation != sc->sc_generation)
            return;
        if (stopped || sc->sc_listener_stop_pending || !chan || !ic->ic_awdl_local_cycle_tu ||
            !addrGen || ic->ic_awdl_addr_gen != addrGen) {
            iwx_awdl_cancel_rewidth(sc);
            return;
        }
        // No surviving peer can trigger a new listener. Use the existing task
        // once, after the old listener's firmware teardown has completed.
        sc->sc_awdl_rebuild_chan = chan;
        sc->sc_awdl_rebuild_addr_gen = addrGen;
        task_add(sc->sc_nswq, &sc->sc_awdl_listen_task);
    };
    if (addrChanged || (go && !iwx_awdl_go_matches_channel(sc, sc->sc_listener_chan))) {
        // FW92 asserted 0x20101a28 on PHY_CONTEXT_CMD with a peer still
        // attached. Retire BA, stations and links before changing IBSS width.
        const bool sameLink = !addrChanged && sc->sc_listener_go && chan && chan == sc->sc_listener_chan &&
            iwx_awdl_role_matches(sc, chan);
        rebuild(sameLink && ic->ic_awdl_sta_link_suspended && iwx_awdl_coex_rewidth_pending(sc));
        return;
    }
    if (chan == sc->sc_listener_chan) {
        sc->sc_listener_candidate = 0;
        return;
    }
    // ForbiddenItlwm #35/#68: protect active 5 GHz links from oscillation.
    const auto pending = [sc](int qid) { return qid >= 0 && sc->txq[qid].queued; };
    const bool rtg = go && chan && chan == iwx_awdl_share_target(sc);
    // Keep a sending peer's BA during a plan change. Real-time moves have
    // already passed their hold and transfer guards in iwx_awdl_share_target.
    if (go && (sc->sc_awdl_ba_pending || sc->sc_awdl_ba_reply_pending ||
        (!rtg && iwx_awdl_recent_data(sc, now))))
        return;
    if (go && chan && iwx_awdl_mld_queues_busy(sc))
        return;
    if (!rtg && chan && sc->sc_listener_chan &&
        (go || iwx_awdl_listener_pick(sc, sc->sc_listener_chan))) {
        constexpr uint64_t settleUs = 1000000ULL;
        if (sc->sc_listener_candidate != chan) {
            sc->sc_listener_candidate = chan;
            sc->sc_listener_candidate_us = now;
            return;
        }
        if (now - sc->sc_listener_candidate_us < settleUs ||
            (!go && sc->sc_listener_last_data_us && now - sc->sc_listener_last_data_us < settleUs))
            return;
    }
    if (go) {
        rebuild(false);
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
        auto &resources = sc->sc_mld_resources;
        const auto link = resources.current<IwxMld::LinkHandle>(IWX_LISTENER_LINK_ID);
        const auto role = resources.listenerRole(IWX_LISTENER_MAC_ID);
        if (resources.check(link, role) != IwxMld::Result::Ok ||
            resources.modifyPhy(resources.slot(link)->phy, role) != IwxMld::Result::Ok) {
            err = EBUSY;
            goto fail;
        }
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 0);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
        if (!resources.valid(link)) return;
        resources.refit = {};
        if (resources.detach(resources.refit, link, role) != IwxMld::Result::Ok) return;
    }
    sc->sc_listener_chan = 0;
    ic->ic_awdl_listener_chan = 0;
    ic->ic_awdl_listener_width = 0;
    if (chan) {
        auto &resources = sc->sc_mld_resources;
        const auto owner = resources.listenerRole(IWX_LISTENER_MAC_ID);
        auto released = resources.refit;
        if (!resources.restorable(released, IWX_LISTENER_LINK_ID, owner) ||
            resources.modifyPhy(released.phy, owner) != IwxMld::Result::Ok) {
            err = EBUSY;
            goto fail;
        }
        sc->sc_listener_phy.channel = &ic->ic_channels[chan];
        err = iwx_phy_ctxt_cmd(sc, &sc->sc_listener_phy, 1, 1, IWX_FW_CTXT_ACTION_MODIFY, 0);
        if (generation != sc->sc_generation)
            return;
        if (!resources.restorable(released, IWX_LISTENER_LINK_ID, owner)) return;
        if (err == ETIMEDOUT) resources.markUncertain(released.phy, owner);
        if (err)
            goto fail;
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY,
            IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO | IWX_MLD_LINK_CONTEXT_MODIFY_QOS_PARAMS, 0);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
        if (!resources.restorable(released, IWX_LISTENER_LINK_ID, owner)) return;
        err = iwx_mld_listener_link(sc, IWX_FW_CTXT_ACTION_MODIFY, IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 1);
        if (generation != sc->sc_generation)
            return;
        if (err)
            goto fail;
        if (resources.restore(released, IWX_LISTENER_LINK_ID, owner) != IwxMld::Result::Ok) return;
        resources.refit = {};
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
        const auto addrGen = ic->ic_awdl_addr_gen;
        err = iwx_mld_p2p_mac_cmd(sc, sc->sc_p2p_mac ? IWX_FW_CTXT_ACTION_MODIFY :
            IWX_FW_CTXT_ACTION_ADD, wantPromisc, false);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        if (sc->sc_p2p_mac && sc->sc_p2p_addr_gen != addrGen) {
            sc->sc_p2p_addr_changes++;
            ic->ic_awdl_p2p_addr_changes = sc->sc_p2p_addr_changes;
        }
        if (sc->sc_p2p_mac && sc->sc_p2p_promisc != wantPromisc)
            ic->ic_awdl_promisc_changes++;
        sc->sc_p2p_mac = 1;
        sc->sc_p2p_addr_gen = addrGen;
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


/* iwl_mld_start_roc() and iwl_mld_cancel_roc(), for the P2P discovery activity. */


/* iwl_mld_handle_roc_notif() */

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
            uint32_t((deadline_us - now_us) / IEEE80211_DUR_TU) : 0;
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
        ([&]() -> int {
            auto &resources = sc->sc_mld_resources;
            IwxMld::Lease lease{};
            if (resources.beginRoc(lease) != IwxMld::Result::Ok) return EBUSY;
            int status = iwx_mld_roc_cmd(sc, IWX_FW_CTXT_ACTION_ADD, dwell_tu, max_delay_tu);
            if (status && resources.roc.serial == lease.serial) resources.endRoc(lease);
            return status;
        })() :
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
    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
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
    ic->ic_awdl_data_social_map = 0;
    sc->sc_awdl_last_tx_fail_us = 0;
    sc->sc_awdl_peer_consec_fail = 0;
    sc->sc_awdl_dropped.clear();
    sc->sc_awdl_delba_suppressed = 0;
    sc->sc_awdl_rebuild_chan = 0;
    sc->sc_awdl_rebuild_addr_gen = 0;
    if (iwx_awdl_listener_setting_up(sc) || iwx_awdl_roc_preparing(sc) ||
        iwx_awdl_listener_refitting(sc) || sc->sc_awdl_peer_busy) {
        sc->sc_listener_stop_pending = true;
        return;
    }
    sc->sc_listener_stop_pending = false;

    sc->sc_awdl_share = {};
    iwx_awdl_cancel_rewidth(sc);
#ifdef AIRPORT_WCL
    struct RecheckAfterStop {
        iwx_softc *device;
        int owner;
        ~RecheckAfterStop()
        {
            if (owner == device->sc_generation && !iwx_awdl_listener_is_up(device)) {
                device->sc_airtime_discovery_us = 0;
                iwx_airtime::reevaluate(device);
            }
        }
    } recheck{sc, sc->sc_generation};
#endif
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
        if (generation == sc->sc_generation && (err == EBUSY || cancelError))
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
        return sc->sc_ic.ic_awdl_legacy_protection ?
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
        .data = { NULL, },
        .flags = IWX_CMD_ASYNC,
        .len = { 0, },
        .id = iwx_cmd_id(IWX_SCAN_REQ_UMAC, IWX_LONG_GROUP, 0),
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
