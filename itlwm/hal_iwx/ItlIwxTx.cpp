// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"
#include <net/if_llc.h>
#include <net/ethernet.h>

#define IWX_RIDX_OFDM    4
#define IWX_RIDX_IS_CCK(_i_) ((_i_) < IWX_RIDX_OFDM)

bool
iwx_tx_status_is_acked(uint16_t status)
{
    status &= IWX_TX_STATUS_MSK;
    return status == IWX_TX_STATUS_SUCCESS ||
        status == IWX_TX_STATUS_DIRECT_DONE;
}

void ItlIwx::
iwx_rx_tx_cmd_single(struct iwx_softc *sc, struct iwx_rx_packet *pkt,
                     struct iwx_tx_data *txd, bool awdl)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    struct iwx_tx_resp *tx_resp = (struct iwx_tx_resp *)pkt->data;
    uint16_t rawStatus = le16toh(tx_resp->status.status);
    int status = rawStatus & IWX_TX_STATUS_MSK;
    int txfail;

    KASSERT(tx_resp->frame_count == 1, "tx_resp->frame_count == 1");

    txfail = !iwx_tx_status_is_acked(rawStatus);

    if (txfail) {
        DPRINTFN(3, ("%s %d OUTPUT_ERROR type=%d status=%d\n", __FUNCTION__, __LINE__, txd->type, status));
        if (!awdl)
            ifp->netStat->outputErrors++;
        if (txd->type == IEEE80211_FC0_TYPE_MGT)
            iwx_toggle_tx_ant(sc, &sc->sc_mgmt_last_antenna_idx);
    }
}

void
iwx_clear_tx_desc(struct iwx_softc *sc, struct iwx_tx_ring *ring, int idx)
{
    struct iwx_tfh_tfd *desc = &ring->desc[idx];
    uint8_t num_tbs = le16toh(desc->num_tbs) & 0x1f;
    int i;

    /* First TB is never cleared - it is bidirectional DMA data. */
    for (i = 1; i < num_tbs; i++) {
        struct iwx_tfh_tb *tb = &desc->tbs[i];
        memset(tb, 0, sizeof(*tb));
    }
    desc->num_tbs = 0;

//    bus_dmamap_sync(sc->sc_dmat, ring->desc_dma.map,
//                    (char *)(void *)desc - (char *)(void *)ring->desc_dma.vaddr,
//                    sizeof(*desc), BUS_DMASYNC_PREWRITE);
}

void ItlIwx::
iwx_txd_done(struct iwx_softc *sc, struct iwx_tx_data *txd)
{
    struct ieee80211com *ic = txd->ic ?: &sc->sc_ic;

    //    bus_dmamap_sync(sc->sc_dmat, txd->map, 0, txd->map->dm_mapsize,
    //        BUS_DMASYNC_POSTWRITE);
    //    bus_dmamap_unload(sc->sc_dmat, txd->map);
    ieee80211_m4_tx_drop(ic, &txd->in->in_ni, ieee80211_m4_tx_cookie(txd->m));
    mbuf_freem(txd->m);
    txd->m = NULL;
#ifndef AIRPORT_VTD
    iwx_tx_bounce_free(txd);
#endif

    KASSERT(txd->in, "txd->in");
    ieee80211_release_node(ic, &txd->in->in_ni);
    txd->in = NULL;
    txd->ic = NULL;
}

void ItlIwx::
iwx_clear_oactive(struct iwx_softc *sc, struct iwx_tx_ring *ring)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = &ic->ic_if;

    if (ring->queued < ring->low_mark) {
        sc->qfullmsk.clear(ring->qid);
        if (sc->qfullmsk.empty() && ifq_is_oactive(&ifp->if_snd)) {
            ifq_clr_oactive(&ifp->if_snd);
            (*ifp->if_start)(ifp);
        }
#ifdef __PRIVATE_SPI__
        ifp->iface->signalOutputThread();
#endif
    }
}

bool ItlIwx::iwx_legacy_ready(const struct iwx_softc *sc)
{
    return !sc->sc_use_mld_api && !sc->sc_scan_active && iwx_awdl_listener_is_up(sc) && sc->sc_p2p_queue &&
        !iwx_awdl_listener_refitting(sc) &&
        !sc->sc_listener_stop_pending && sc->sc_listener_chan &&
        ((sc->sc_ic.ic_state == IEEE80211_S_RUN && sc->ns_nstate == IEEE80211_S_RUN) ||
         iwx_awdl_standalone_roc(sc)) &&
        !(sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SCAN_ABORTING | IWX_FLAG_SHUTDOWN |
                         IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL));
}

iwx_legacy_peer *iwx_legacy_peer_find(struct iwx_softc *sc,
    const uint8_t *address, int qid, int station)
{
    if (sc->sc_use_mld_api)
        return nullptr;
    for (auto &p : sc->sc_legacy_peers)
        if (p.used && p.generation == sc->sc_generation &&
            ((address && IEEE80211_ADDR_EQ(address, p.legacy_ba_peer)) ||
             (qid >= 0 && p.qid == qid) || (station >= 0 && p.station == station)))
            return &p;
    return nullptr;
}

bool iwx_legacy_any(const struct iwx_softc *sc, bool queue)
{
    for (const auto &p : sc->sc_legacy_peers)
        if (p.used && p.generation == sc->sc_generation && p.legacy_ba_peer_added &&
            (!queue || p.qid >= 0))
            return true;
    return false;
}

static bool
iwx_awdl_peer_tx_queue(const struct iwx_softc *sc, int qid)
{
    if (!sc->sc_use_mld_api)
        return iwx_legacy_peer_find(const_cast<iwx_softc *>(sc), nullptr, qid) != nullptr;
    return sc->sc_awdl_peer_added && (qid == sc->sc_awdl_peer_qid ||
        qid == sc->sc_awdl_peer_llw_qid || qid == sc->sc_awdl_peer_mgmt_qid);
}

uint8_t
iwx_awdl_peer_station(const struct iwx_softc *sc, const uint8_t *address)
{
    if (sc->sc_awdl_peer_added && IEEE80211_ADDR_EQ(address, sc->sc_awdl_peer_addr))
        return IWX_AWDL_PEER_STA_ID;
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
        const auto &peer = sc->sc_awdl_secondary[i];
        if (peer.used && peer.added && !peer.remove && IEEE80211_ADDR_EQ(address, peer.addr))
            return IWX_AWDL_SECONDARY_STA_ID + i;
    }
    return 0xff;
}

static int
iwx_awdl_secondary_for_qid(const struct iwx_softc *sc, int qid, bool data)
{
    for (unsigned i = 0; i < nitems(sc->sc_awdl_secondary); i++) {
        const auto &peer = sc->sc_awdl_secondary[i];
        if (peer.used && peer.added &&
            (data ? (qid == peer.data_qid || qid == peer.llw_qid) : qid == peer.mgmt_qid))
            return (int)i;
    }
    return -1;
}

bool
iwx_awdl_tid_matches(bool mld, uint8_t expected, uint8_t reported)
{
    return expected == reported ||
        (mld && expected == IWX_MAX_TID_COUNT && reported == IWX_MGMT_TID);
}

void
iwx_awdl_queue_identity(const struct iwx_softc *sc, int qid, uint8_t *sta, uint8_t *tid)
{
    *sta = 0xff;
    *tid = 0xff;
    if (auto *p = iwx_legacy_peer_find(const_cast<iwx_softc *>(sc), nullptr, qid)) {
        *sta = p->station;
        *tid = 0;
        return;
    }
    if (qid == sc->sc_awdl_ch6_qid) {
        *sta = sc->sc_use_mld_api ? IWX_AUX_STA_ID : IWX_AWDL_CH6_STA_ID;
        *tid = iwx_awdl_aux_tid(sc);
    } else if (qid == sc->sc_aux_roc_qid) {
        if (iwx_awdl_listener_is_up(sc)) {
            *sta = sc->sc_use_mld_api && sc->sc_listener_go ?
                IWX_AWDL_BCAST_STA_ID : IWX_LISTENER_STA_ID;
            *tid = sc->sc_listener_go ? IWX_MGMT_TID : iwx_awdl_aux_tid(sc);
        } else {
            *sta = sc->sc_use_mld_api ? IWX_AUX_STA_ID : IWX_P2P_STA_ID;
            *tid = iwx_awdl_aux_tid(sc);
        }
    } else if (qid == sc->sc_awdl_listener_data_qid) {
        *sta = IWX_LISTENER_STA_ID;
        *tid = sc->sc_listener_vsta ? IWX_MGMT_TID : 0;
    } else if (qid == sc->sc_awdl_mcast_qid) {
        *sta = IWX_AWDL_MCAST_STA_ID;
        *tid = 0;
    } else if (qid == sc->sc_awdl_peer_qid) {
        *sta = IWX_AWDL_PEER_STA_ID;
        *tid = 0;
    } else if (qid == sc->sc_awdl_peer_llw_qid) {
        *sta = IWX_AWDL_PEER_STA_ID;
        *tid = 6;
    } else if (qid == sc->sc_awdl_peer_mgmt_qid) {
        *sta = IWX_AWDL_PEER_STA_ID;
        *tid = IWX_MGMT_TID;
    } else {
        const int data = iwx_awdl_secondary_for_qid(sc, qid, true);
        const int mgmt = iwx_awdl_secondary_for_qid(sc, qid, false);
        if (data >= 0 || mgmt >= 0) {
            const int index = data >= 0 ? data : mgmt;
            *sta = (uint8_t)(IWX_AWDL_SECONDARY_STA_ID + index);
            *tid = data >= 0 ? (qid == sc->sc_awdl_secondary[index].llw_qid ? 6 : 0) : IWX_MGMT_TID;
        }
    }
}

static bool
iwx_awdl_tx_queue(const struct iwx_softc *sc, int qid)
{
    if (sc->sc_use_mld_api)
        for (const auto &peer : sc->sc_awdl_secondary)
            if (peer.added && (qid == peer.data_qid || qid == peer.llw_qid || qid == peer.mgmt_qid))
                return true;
    return sc->sc_p2p_queue && (qid == sc->sc_aux_roc_qid || qid == sc->sc_awdl_ch6_qid ||
        qid == sc->sc_awdl_listener_data_qid || qid == sc->sc_awdl_mcast_qid ||
        iwx_awdl_peer_tx_queue(sc, qid));
}

static void
iwx_awdl_notify_tx_reclaim(struct iwx_softc *sc, struct iwx_tx_ring *ring)
{
    if (!ring->awdl_tx_backpressure || !iwx_awdl_tx_queue(sc, ring->qid))
        return;
    ring->awdl_tx_backpressure = false;
    auto *ic = &sc->sc_ic;
    if (ic->ic_awdl_tx_reclaim)
        ic->ic_awdl_tx_reclaim(ic);
}

/* iwl_txq_progress / iwl_pcie_freeze_txq_timer: freeze only the owned queue,
 * retaining its remaining timeout until the radio or peer resumes. */
static bool
iwx_txq_held(struct iwx_softc *sc, int qid)
{
    if (!sc->txq[qid].queued)
        return false;
    const bool awdl = iwx_awdl_tx_queue(sc, qid);
    bool peerPaused = sc->sc_awdl_peer_paused &&
        (qid == sc->sc_awdl_peer_qid || qid == sc->sc_awdl_peer_llw_qid ||
            qid == sc->sc_awdl_peer_mgmt_qid);
    for (const auto &peer : sc->sc_awdl_secondary)
        peerPaused |= peer.used && peer.paused &&
            (qid == peer.data_qid || qid == peer.llw_qid || qid == peer.mgmt_qid);
    if (!sc->sc_use_mld_api)
        if (const auto *peer = iwx_legacy_peer_find(sc, nullptr, qid))
            peerPaused |= peer->paused;
    const bool scanAway = sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN);
    const uint8_t txChannel = sc->txq[qid].data[sc->txq[qid].tail].awdl_channel;
    const bool rocAway = iwx_awdl_roc_busy(sc) &&
        (!iwx_awdl_roc_running(sc) || txChannel != sc->sc_p2p_roc_chan);
    const bool listenerAway = iwx_awdl_listener_active(sc) && !sc->sc_listener_go &&
        txChannel != sc->sc_ic.ic_awdl_listen_chan;
    const uint8_t context = awdl ? iwx_awdl_legacy_protection_context(sc, txChannel) : 0;
    // A persistent GO can transmit outside the host window. Only known radio/peer holds freeze its queue.
    const bool paused = peerPaused || (awdl ? (scanAway || rocAway || listenerAway ||
        (context && (!sc->sc_awdl_discovery_ready || sc->sc_awdl_discovery_context != context))) :
        (sc->sc_ic.ic_state == IEEE80211_S_RUN && sc->sc_ic.ic_sta_radio_ready &&
            !sc->sc_ic.ic_sta_radio_ready(&sc->sc_ic)));
    return paused;
}

static void
iwx_mld_m4_complete_reclaimed(struct ieee80211com *ic, struct iwx_tx_ring *ring,
    int next, bool first_acked)
{
    if (!itlTxCompletionValid(ring->tail, ring->queued, next, ring->ring_count))
        return;
    for (int idx = ring->tail; idx != next; idx = (idx + 1) % ring->ring_count) {
        const auto &slot = ring->data[idx];
        if (slot.in && slot.m)
            ieee80211_m4_tx_done(ic, &slot.in->in_ni, ieee80211_m4_tx_cookie(slot.m),
                idx != ring->tail || first_acked);
    }
}

void ItlIwx::
iwx_rx_tx_ba_notif(struct iwx_softc *sc, struct iwx_rx_packet *pkt, struct iwx_rx_data *data)
{
    struct iwx_compressed_ba_notif *ba_res = (struct iwx_compressed_ba_notif *)pkt->data;
    uint16_t qid;
    int i;
    struct iwx_tx_ring *ring;

    const size_t length = iwx_rx_packet_payload_len(pkt);
    if (length < sizeof(*ba_res) ||
        le16toh(ba_res->tfd_cnt) > (length - sizeof(*ba_res)) / sizeof(ba_res->tfd[0])) {
        DPRINTFN(1, ("%s: invalid BA notif length=%zu\n", __FUNCTION__, length));
        return;
    }
    auto *legacyOwner = iwx_legacy_peer_find(sc, nullptr, -1, ba_res->sta_id);
    const bool legacyPeer = legacyOwner && legacyOwner->legacy_ba_peer_added;
    const bool mld = sc->sc_use_mld_api;
    if (!sc->sc_use_mld_api && ba_res->sta_id != IWX_STATION_ID && !legacyPeer) {
        DPRINTFN(1, ("%s: ignoring BA notif for sta_id=%u\n", __FUNCTION__, ba_res->sta_id));
        return;
    }
    const bool infrastructure = ba_res->sta_id < 32 &&
        (sc->sc_mld_sta_mask & (1U << ba_res->sta_id));
    if (le32toh(ba_res->flags) != IWX_BA_RESP_TX_BAR && le32toh(ba_res->flags) != IWX_BA_RESP_TX_AGG){
        DPRINTFN(3, ("BA_NOTIFICATION flags %x, sent:%d, acked:%d, tfd_cnt:%d, query_frame_cnt:%d, retry_cnt:%d\n",
              le32toh(ba_res->flags),
              le16toh(ba_res->txed),
              le16toh(ba_res->done),
                     le16toh(ba_res->tfd_cnt),
              ba_res->query_frame_cnt,
              ba_res->retry_cnt));
    }

    if (!le16toh(ba_res->tfd_cnt))
        return;

    bool reclaimedAwdl = false;
    struct iwx_tx_ring *reclaimRings[IWX_MAX_TID_COUNT];
    unsigned reclaimCount = 0;
    bool mldAwdlUnicastDone = false;
    bool primaryBa = false;
    const uint32_t done = le16toh(ba_res->done);
    const uint32_t txed = le16toh(ba_res->txed);
    for (i = 0; i < le16toh(ba_res->tfd_cnt); i++) {
        struct iwx_compressed_ba_tfd *ba_tfd = &ba_res->tfd[i];

        qid = le16toh(ba_tfd->q_num);
        if (qid == IWX_DQA_CMD_QUEUE || qid >= nitems(sc->txq) || !sc->txq[qid].ring_count) {
            DPRINTFN(1, ("%s: invalid BA tfd qid=%u\n", __FUNCTION__, qid));
            continue;
        }
        /* As in iwlmld, the TFD queue identifies entries to reclaim. */
        const bool awdl = mld ? iwx_awdl_tx_queue(sc, qid) : legacyPeer;
        if ((legacyPeer && qid != legacyOwner->qid) ||
            (mld && !awdl && !infrastructure)) {
            DPRINTFN(1, ("%s: skipping BA tfd qid=%u sta_id=%u\n", __FUNCTION__, qid, ba_res->sta_id));
            continue;
        }
        ring = &sc->txq[qid];
        if (legacyPeer && (ba_tfd->tid != 0 || !ring->queued ||
            ring->data[ring->tail].awdl_generation != sc->sc_generation ||
            ring->data[ring->tail].awdl_peer_epoch != legacyOwner->epoch))
            continue;

        const int queued = ring->queued;
        const int next = IWX_AGG_SSN_TO_TXQ_IDX(le16toh(ba_tfd->tfd_index),
            ring->ring_count);
        // MLD reports failed aggregate frames separately as single TX responses.
        if (mld && infrastructure && !awdl)
            iwx_mld_m4_complete_reclaimed(&sc->sc_ic, ring, next, true);
        const bool primary = mld && qid == sc->sc_awdl_peer_qid &&
            ba_res->sta_id == IWX_AWDL_PEER_STA_ID && ba_tfd->tid == 0;
        const bool measure = primary && le16toh(ba_res->tfd_cnt) == 1 && txed > 1 &&
            done == txed && le32toh(ba_res->flags) == IWX_BA_RESP_TX_AGG &&
            le32toh(ba_res->wireless_time) != 0;
        iwx_ampdu_txq_advance(sc, ring, next, measure ? ba_res : nullptr);
        if (awdl && ring->queued < queued) {
            bool seen = false;
            for (unsigned k = 0; k < reclaimCount; ++k) {
                if (reclaimRings[k] == ring) {
                    seen = true;
                    break;
                }
            }
            if (!seen && reclaimCount < nitems(reclaimRings))
                reclaimRings[reclaimCount++] = ring;
            reclaimedAwdl = true;
            if (mld) {
                uint8_t sta, tid;
                iwx_awdl_queue_identity(sc, qid, &sta, &tid);
                if (sta != ba_res->sta_id || tid != ba_tfd->tid) {
                    iwx_clear_oactive(sc, ring);
                    continue;
                }
                // Firmware TX_AMPDU_SETUP_IN_HW delivers aggregated ACKs via BA_NOTIF
                // instead of single-MPDU TX responses; keep rate_ready and data activity in sync.
                const uint32_t reclaimed = static_cast<uint32_t>(queued - ring->queued);
                if (primary) {
                    primaryBa = true;
                    if (done)
                        sc->sc_awdl_peer_consec_fail = 0;
                    else if (txed)
                        sc->sc_awdl_peer_consec_fail++;
                    auto &sample = sc->sc_awdl_ba_sample;
                    if (done)
                        sample.he.blockAck();
                    sample.peak = MAX(sample.peak, uint32_t(queued));
                    sample.empty += ring->queued == 0;
                }
                const uint32_t acked = MIN(done, reclaimed);
                const bool unicastSta = sta == IWX_AWDL_PEER_STA_ID ||
                    (sta >= IWX_AWDL_SECONDARY_STA_ID &&
                     sta < IWX_AWDL_SECONDARY_STA_ID + nitems(sc->sc_awdl_secondary));
                if ((tid == 0 || tid == 6) && acked && unicastSta) {
                    sc->sc_ic.ic_awdl_tx_uc_data += acked;
                    iwx_awdl_peer_activity(sc, sta, iwx_uptime_us(), false);
                }
                if (done) {
                    const bool onRateChannel = sc->sc_listener_chan &&
                        sc->sc_listener_chan == sc->sc_awdl_peer_rate_chan;
                    if (onRateChannel) {
                        if (qid == sc->sc_awdl_peer_qid) {
                            sc->sc_awdl_peer_rate_ready = true;
                        } else if (qid == sc->sc_awdl_peer_llw_qid) {
                            sc->sc_awdl_peer_llw_rate_ready = true;
                        } else if (sta >= IWX_AWDL_SECONDARY_STA_ID &&
                                 sta < IWX_AWDL_SECONDARY_STA_ID + nitems(sc->sc_awdl_secondary)) {
                            auto &peer = sc->sc_awdl_secondary[sta - IWX_AWDL_SECONDARY_STA_ID];
                            if (qid == peer.data_qid)
                                peer.rate_ready = 1;
                            else if (qid == peer.llw_qid)
                                peer.llw_rate_ready = 1;
                        }
                        sc->sc_listener_last_data_us = iwx_uptime_us();
                    }
                    if (unicastSta)
                        mldAwdlUnicastDone = true;
                }
            } else if (done && legacyPeer) {
                sc->sc_ic.ic_awdl_tx_uc_data += done;
                sc->sc_listener_last_data_us = iwx_uptime_us();
            }
        }
        iwx_clear_oactive(sc, ring);
    }
    // Rates and frame counts describe the entire notification, not each TFD.
    if (primaryBa) {
        auto &sample = sc->sc_awdl_ba_sample;
        ++sample.reports;
        sample.sent += txed;
        sample.acked += done;
        sample.retries += ba_res->retry_cnt;
        sample.rate = iwx_rate_from_fw(ba_res->tx_rate, sc->sc_rate_v3);
        auto &recovery = sc->sc_awdl_he_recovery;
        const auto large = recovery.reclaimed;
        recovery.reclaimed = 0;
        if (recovery.block(iwx_uptime_us(), iwx_awdl_he_eligible(sc) && sample.he.ba_seen,
                iwx_awdl_he_window_open(sc), sample.rate, txed, large < done ? large : done))
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        if (done && sample.rate) {
            const uint32_t kbps = iwx_rate_kbps(sample.rate);
            if (kbps)
                sc->sc_awdl_tx_rate_kbps = kbps;
        }
        sample.rate_us = iwx_uptime_us();
        sample.channel = sc->sc_listener_chan;
    }
    if (reclaimedAwdl) {
        if (!mld && legacyPeer && txed > 1 && legacyOwner->legacy_tx_ba_aggregates++ == 0)
            XYLog("AWDL TX A-MPDU qid=%d sent=%u acked=%u\n", legacyOwner->qid, txed, done);
        sc->sc_ic.ic_awdl_tx_ok += done;
        if (txed > done)
            sc->sc_ic.ic_awdl_tx_fail += txed - done;
        if (mld && mldAwdlUnicastDone && sc->sc_pcitag) {
            sc->sc_awdl_mld_tx_ba_notifs++;
            sc->sc_awdl_mld_tx_ba_frames += done;
            sc->sc_awdl_ba_sample.last_done = done;
        }
        // Reclaim can synchronously submit more frames using this BA feedback.
        if (primaryBa && !done && txed)
            sc->sc_awdl_last_tx_fail_us = iwx_uptime_us();
        for (unsigned k = 0; k < reclaimCount; ++k) {
            if (done)
                iwx_awdl_notify_tx_reclaim(sc, reclaimRings[k]);
            else
                reclaimRings[k]->awdl_tx_backpressure = false;
        }
    }
}

void ItlIwx::
iwx_ampdu_txq_advance(struct iwx_softc *sc, struct iwx_tx_ring *ring, int idx,
                       const struct iwx_compressed_ba_notif *ba)
{
    if (!itlTxCompletionValid(ring->tail, ring->queued, idx, ring->ring_count))
        return;
    int queued = ring->queued;
    struct iwx_tx_data *txd;

    auto &air = sc->sc_awdl_ba_sample.airtime;
    const bool trackBulk = sc->sc_awdl_he_active &&
        sc->sc_awdl_peer_qid < IWX_MAX_TVQM_QUEUES && ring == &sc->txq[sc->sc_awdl_peer_qid];
    if (trackBulk)
        sc->sc_awdl_he_recovery.reclaimed = 0;
    uint32_t bytes = 0;
    while (ring->tail != idx) {
        txd = &ring->data[ring->tail];
        if (txd->m != NULL) {
            if (ba && (txd->awdl_generation != sc->sc_generation ||
                       txd->awdl_channel != sc->sc_listener_chan ||
                       txd->awdl_queued_us < air.start_us || txd->awdl_queued_us >= air.end_us))
                ba = nullptr;
            if (ba) {
                const auto *cmd = iwx_tx_cmd_slot(ring, ring->tail);
                bytes += le16toh(reinterpret_cast<const iwx_tx_cmd_gen3 *>(cmd->data)->len);
            }
            if (trackBulk && txd->awdl_generation == sc->sc_generation &&
                txd->awdl_channel == sc->sc_listener_chan) {
                const auto *cmd = iwx_tx_cmd_slot(ring, ring->tail);
                const auto *tx = reinterpret_cast<const iwx_tx_cmd_gen3 *>(cmd->data);
                if (le16toh(tx->len) >= 600)
                    sc->sc_awdl_he_recovery.reclaimed++;
            }
            iwx_txd_done(sc, txd);
            iwx_clear_tx_desc(sc, ring, ring->tail);
            ring->queued--;
        }
        ring->tail = (ring->tail + 1) % ring->ring_count;
    }
    if (ba && queued - ring->queued == le16toh(ba->txed) && bytes) {
        air.bytes += bytes;
        air.medium_us += le32toh(ba->wireless_time);
    }
    if (ring->queued != queued) {
        if (!ring->queued)
            sc->sc_tx_timer[ring->qid] = 0;
        else if (!iwx_txq_held(sc, ring->qid))
            sc->sc_tx_timer[ring->qid] = 15;
        getMainCommandGate()->commandWakeup(&ring->queued);
        if (!ring->queued && (sc->sc_flags & IWX_FLAG_AWDL_DRAIN) &&
            !iwx_awdl_tx_queue(sc, ring->qid))
            iwx_add_task(sc, sc->sc_nswq, &sc->sc_awdl_sta_coex_task);
        if (!ring->queued && iwx_legacy_peer_find(sc, nullptr, ring->qid))
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
        if (!ring->queued && !sc->sc_awdl_peer_busy &&
            (ring->qid == sc->sc_awdl_peer_qid || ring->qid == sc->sc_awdl_peer_llw_qid ||
             ring->qid == sc->sc_awdl_peer_mgmt_qid) &&
            (sc->sc_awdl_ba_pending || sc->sc_awdl_ba_reply_pending || sc->sc_awdl_ba_sample.he.pending() ||
             sc->sc_awdl_he_recovery.pending() ||
             sc->sc_awdl_peer_sta_config_dirty || !sc->sc_awdl_peer_tlc_configured ||
             !IEEE80211_ADDR_EQ(sc->sc_awdl_peer_target, sc->sc_awdl_peer_addr)))
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    }
}

#define IWX_AGG_TX_STATE_(x) case IWX_AGG_TX_STATE_ ## x: return #x
static const char *iwx_get_agg_tx_status(uint16_t status)
{
    switch (status & IWX_AGG_TX_STATE_STATUS_MSK) {
            IWX_AGG_TX_STATE_(TRANSMITTED);
            IWX_AGG_TX_STATE_(UNDERRUN);
            IWX_AGG_TX_STATE_(BT_PRIO);
            IWX_AGG_TX_STATE_(FEW_BYTES);
            IWX_AGG_TX_STATE_(ABORT);
            IWX_AGG_TX_STATE_(TX_ON_AIR_DROP);
            IWX_AGG_TX_STATE_(LAST_SENT_TRY_CNT);
            IWX_AGG_TX_STATE_(LAST_SENT_BT_KILL);
            IWX_AGG_TX_STATE_(SCD_QUERY);
            IWX_AGG_TX_STATE_(TEST_BAD_CRC32);
            IWX_AGG_TX_STATE_(RESPONSE);
            IWX_AGG_TX_STATE_(DUMP_TX);
            IWX_AGG_TX_STATE_(DELAY_TX);
    }

    return "UNKNOWN";
}

#if defined(AIRPORT_WCL) && defined(DEBUG)
static void
iwx_record_assoc_tx(struct iwx_softc *sc, const struct iwx_tx_ring *ring,
    int slot, uint16_t status)
{
    const auto &frame = ring->data[slot];
    if (!frame.m || frame.type != IEEE80211_FC0_TYPE_MGT)
        return;

    const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(
        iwx_tx_cmd_slot(ring, slot)->data + sizeof(struct iwx_tx_cmd_gen3));
    const uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    if (subtype != IEEE80211_FC0_SUBTYPE_ASSOC_REQ &&
        subtype != IEEE80211_FC0_SUBTYPE_REASSOC_REQ &&
        subtype != IEEE80211_FC0_SUBTYPE_AUTH)
        return;

    const size_t body_len = mbuf_pkthdr_len(frame.m);
    if (body_len > IEEE80211_MAX_LEN - sizeof(*wh))
        return;
    auto raw = OSData::withCapacity(unsigned(sizeof(*wh) + body_len));
    if (!raw)
        return;
    bool copied = raw->appendBytes(wh, sizeof(*wh));
    uint8_t chunk[256];
    for (unsigned offset = 0; copied && offset < body_len; offset += sizeof(chunk)) {
        const unsigned size = MIN(unsigned(sizeof(chunk)), unsigned(body_len - offset));
        copied = mbuf_copydata(frame.m, offset, size, chunk) == 0 &&
            raw->appendBytes(chunk, size);
    }
    if (copied) {
        struct timeval now;
        getmicrouptime(&now);
        char state[144];
        snprintf(state, sizeof(state), "uptime=%ld.%06d gen=%d qid=%d idx=%d status=0x%x acked=%u",
            (long)now.tv_sec, (int)now.tv_usec, sc->sc_generation, ring->qid,
            slot, status, iwx_tx_status_is_acked(status));
        auto text = OSString::withCString(state);
        auto record = OSDictionary::withCapacity(2);
        auto records = OSDynamicCast(OSArray, sc->sc_pcitag->getProperty("AirportItlwm-AssocTx"));
        auto updated = records ? OSArray::withArray(records) : OSArray::withCapacity(16);
        if (text && record && updated) {
            record->setObject("State", text);
            record->setObject("Frame", raw);
            if (updated->getCount() >= 16)
                updated->removeObject(0);
            updated->setObject(record);
            sc->sc_pcitag->setProperty("AirportItlwm-AssocTx", updated);
        }
        if (updated) updated->release();
        if (record) record->release();
        if (text) text->release();
    }
    raw->release();
}
#endif

void ItlIwx::
iwx_rx_tx_cmd(struct iwx_softc *sc, struct iwx_rx_packet *pkt,
              struct iwx_rx_data *data)
{
    uint32_t ssn;
    int idx;
    int tid;
    struct iwx_tx_resp *tx_resp = (struct iwx_tx_resp *)pkt->data;
    const size_t length = iwx_rx_packet_payload_len(pkt);
    if (length < sizeof(*tx_resp) || !tx_resp->frame_count ||
        length < offsetof(struct iwx_tx_resp, status) +
        size_t(tx_resp->frame_count) * sizeof(tx_resp->status) + sizeof(ssn)) {
        DPRINTFN(1, ("%s: invalid tx_resp length=%zu frame_count=%u\n", __FUNCTION__, length, tx_resp->frame_count));
        return;
    }
    int qid = le16toh(tx_resp->tx_queue);
    if (qid == IWX_DQA_CMD_QUEUE || qid >= nitems(sc->txq) || !sc->txq[qid].ring_count) {
        DPRINTFN(1, ("%s: invalid tx_resp qid=%d\n", __FUNCTION__, qid));
        return;
    }
    struct iwx_tx_ring *ring = &sc->txq[qid];
    struct iwx_tx_data *txd;

    bus_dmamap_sync(sc->sc_dmat, data->map, 0, IWX_RBUF_SIZE,
                    BUS_DMASYNC_POSTREAD);

    if (tx_resp->frame_count > 1) {
        for (int i = 0; i < tx_resp->frame_count; i++) {
            uint16_t fstatus = le16_to_cpu((&tx_resp->status)[i].status);

            DPRINTFN(3, ("status %s (0x%04x), try-count (%d) qid (%d) seq (0x%x)\n",
                         iwx_get_agg_tx_status(fstatus),
                         fstatus & IWX_AGG_TX_STATE_STATUS_MSK,
                         (fstatus & IWX_AGG_TX_STATE_TRY_CNT_MSK) >>
                         IWX_AGG_TX_STATE_TRY_CNT_POS,
                         qid,
                         le16_to_cpu((&tx_resp->status)[i].sequence)));
        }
    } else {
        tid = tx_resp->ra_tid & 0x0f;
        memcpy(&ssn, &tx_resp->status + tx_resp->frame_count, sizeof(ssn));
        ssn = le32toh(ssn) & 0xfff;
        idx = IWX_AGG_SSN_TO_TXQ_IDX(ssn, ring->ring_count);
        if (!itlTxCompletionValid(ring->tail, ring->queued, idx, ring->ring_count)) {
            DPRINTFN(1, ("%s: out-of-window completion qid=%d tail=%d queued=%d idx=%d\n",
                __FUNCTION__, qid, ring->tail, ring->queued, idx));
            return;
        }
        if (idx == ring->tail)
            return;
        txd = &ring->data[(idx + ring->ring_count - 1) % ring->ring_count];
        const int status_slot = sc->sc_use_mld_api ? ring->tail :
            (idx + ring->ring_count - 1) % ring->ring_count;
        const auto &status_frame = ring->data[status_slot];
        const bool m4_acked = (le16toh(tx_resp->status.status) & IWX_TX_STATUS_MSK) ==
            IWX_TX_STATUS_SUCCESS;
#ifdef ITL_WFD_IWX
        if (displayRadio && wfdCompletion(qid, status_slot, m4_acked)) {
            iwx_ampdu_txq_advance(sc, ring, idx);
            return;
        }
#endif
        if (sc->sc_use_mld_api) {
            // Only the first reclaimed frame takes the explicit status.
            iwx_mld_m4_complete_reclaimed(&sc->sc_ic, ring, idx, m4_acked);
        } else if (status_frame.in && status_frame.m) {
            ieee80211_m4_tx_done(&sc->sc_ic, &status_frame.in->in_ni,
                ieee80211_m4_tx_cookie(status_frame.m), m4_acked);
        }
#if defined(AIRPORT_WCL) && defined(DEBUG)
        if (sc->sc_use_mld_api)
            iwx_record_assoc_tx(sc, ring, status_slot, le16toh(tx_resp->status.status));
#endif
        uint8_t snap[8];
        if (sc->sc_use_mld_api && status_frame.m &&
            mbuf_copydata(status_frame.m, 0, sizeof(snap), snap) == 0 &&
            snap[0] == LLC_SNAP_LSAP && snap[1] == LLC_SNAP_LSAP &&
            snap[6] == 0x88 && snap[7] == 0x8e) {
            const uint16_t status = le16toh(tx_resp->status.status);
#if defined(AIRPORT_WCL) && defined(DEBUG)
            if (!status_frame.ic || status_frame.ic == &sc->sc_ic)
                ieee80211_trace_enterprise(&sc->sc_ic, status_frame.m, sizeof(snap),
                    "tx-complete", status);
#endif
            XYLog("EAPOL TX complete gen=%d queue=%d slot=%d status=0x%x acked=%d\n",
                sc->sc_generation, qid, status_slot, status,
                (status & IWX_TX_STATUS_MSK) == IWX_TX_STATUS_SUCCESS);
        }
        auto target = OSDynamicCast(OSData, sc->sc_pcitag->getProperty("AirportItlwm-HotspotScanSSID"));
        if (target && status_frame.m && status_frame.in && target->getLength() == status_frame.in->in_ni.ni_esslen &&
            memcmp(target->getBytesNoCopy(), status_frame.in->in_ni.ni_essid, target->getLength()) == 0 &&
            sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
            uint8_t payload[512];
            const size_t packetSize = mbuf_pkthdr_len(status_frame.m);
            const unsigned size = unsigned(MIN(packetSize, 128U));
            mbuf_copydata(status_frame.m, 0, size, payload);
            const bool eapol = size >= 8 && payload[0] == 0xaa && payload[1] == 0xaa &&
                payload[6] == 0x88 && payload[7] == 0x8e;
            const unsigned ipHeader = size >= 9 ? (payload[8] & 15) * 4 : 0;
            const bool dhcp = size >= 8 + ipHeader + 4 && ipHeader >= 20 &&
                payload[0] == 0xaa && payload[1] == 0xaa && payload[6] == 8 && payload[7] == 0 &&
                payload[17] == 17 && payload[8 + ipHeader] == 0 && payload[9 + ipHeader] == 68 &&
                payload[10 + ipHeader] == 0 && payload[11 + ipHeader] == 67;
            const bool earlyProtected = status_frame.host_tx_pn >= 1 && status_frame.host_tx_pn <= 4;
            auto records = OSDynamicCast(OSArray, sc->sc_pcitag->getProperty("AirportItlwm-HotspotTx"));
            if ((eapol || dhcp || earlyProtected) && (!records || records->getCount() < 64)) {
                auto updated = records ? OSArray::withArray(records) : OSArray::withCapacity(64);
                auto record = OSDictionary::withCapacity(4);
                if (updated && record) {
                    auto command = iwx_tx_cmd_slot(ring, status_slot);
                    auto tx = reinterpret_cast<iwx_tx_cmd_gen3 *>(command->data);
                    auto wh = reinterpret_cast<ieee80211_frame *>(command->data + sizeof(*tx));
                    char state[256];
                    struct timeval now;
                    getmicrouptime(&now);
                    snprintf(state, sizeof(state),
                        "uptime=%ld.%06d gen=%d kind=%s qid=%d idx=%d status=0x%x acked=%u flags=0x%x offload=0x%x fc=%02x/%02x raTid=0x%x keyId=%u hostTxPN=%llu",
                        (long)now.tv_sec, (int)now.tv_usec, sc->sc_generation,
                        eapol ? "eapol" : (dhcp ? "dhcp" : "prot"),
                        qid, status_slot,
                        le16toh(tx_resp->status.status), iwx_tx_status_is_acked(le16toh(tx_resp->status.status)),
                        le16toh(tx->flags), le32toh(tx->offload_assist), wh->i_fc[0], wh->i_fc[1],
                        tx_resp->ra_tid, status_frame.tx_key_id, (unsigned long long)status_frame.host_tx_pn);
                    auto text = OSString::withCString(state);
                    if (text) {
                        record->setObject("State", text);
                        text->release();
                    }
                    auto bytes = [&](const char *key, const void *data, unsigned length) {
                        auto value = OSData::withBytes(data, length);
                        if (value) {
                            record->setObject(key, value);
                            value->release();
                        }
                    };
                    const unsigned captureSize = unsigned(MIN(packetSize, sizeof(payload)));
                    if (captureSize > size)
                        mbuf_copydata(status_frame.m, size, captureSize - size, payload + size);
                    bytes("PayloadPrefix", payload, captureSize);
                    bytes("TxCommand", tx, sizeof(*tx) + ieee80211_get_hdrlen(wh));
                    bytes("TxResponse", tx_resp, (unsigned)length);
                    updated->setObject(record);
                    sc->sc_pcitag->setProperty("AirportItlwm-HotspotTx", updated);
                }
                if (record) record->release();
                if (updated) updated->release();
            }
        }
        const bool awdlQueue = iwx_awdl_tx_queue(sc, qid);
        bool awdlPrimaryFailed = false;
        bool awdlStatusKnown = true;
        if (awdlQueue) {
            const uint16_t txStatus = le16toh(tx_resp->status.status);
            const int st = txStatus & IWX_TX_STATUS_MSK;
            const int last = (idx + ring->ring_count - 1) % ring->ring_count;
            const int n = ring->ring_count;
            const int freed = (idx - ring->tail + n) % n;
            const bool mld = sc->sc_use_mld_api;
            // Linux iwlmld applies the response status to the first reclaimed MPDU.
            const int statusFrame = mld ? ring->tail : last;
            txd = &ring->data[statusFrame];
            const auto *legacyOwner = iwx_legacy_peer_find(sc, nullptr, qid);
            awdlStatusKnown = txd->m && (!legacyOwner ||
                (txd->awdl_generation == sc->sc_generation &&
                 txd->awdl_peer_epoch == legacyOwner->epoch &&
                 txd->awdl_sta_id == IWX_TX_RES_GET_RA(tx_resp->ra_tid) &&
                 txd->awdl_tid == IWX_TX_RES_GET_TID(tx_resp->ra_tid))) && (!mld ||
                (txd->awdl_generation == sc->sc_generation &&
                 (txd->awdl_sta_id & 0xf) == IWX_TX_RES_GET_RA(tx_resp->ra_tid) &&
                 iwx_awdl_tid_matches(true, txd->awdl_tid, IWX_TX_RES_GET_TID(tx_resp->ra_tid))));
            const size_t txSize = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
                sizeof(struct iwx_tx_cmd_gen3) : sizeof(struct iwx_tx_cmd_gen2);
            const bool primaryDataQueue = qid == sc->sc_awdl_peer_qid;
            const bool llwDataQueue = qid == sc->sc_awdl_peer_llw_qid;
            const int secondary = mld ? iwx_awdl_secondary_for_qid(sc, qid, true) : -1;
            iwx_awdl_record_completion(sc, qid, awdlStatusKnown ? statusFrame : -1,
                freed, statusFrame, tx_resp, txStatus);
            if (!awdlStatusKnown)
                __sync_add_and_fetch(&sc->sc_ic.ic_awdl_tx_completion_unattributed_count, 1);
            for (int slot = ring->tail; slot != idx; slot = (slot + 1) % ring->ring_count) {
                const auto &completed = ring->data[slot];
                if (sc->sc_awdl_dropped.pending() && qid == sc->sc_aux_roc_qid &&
                    completed.m && completed.awdl_generation == sc->sc_generation)
                    sc->sc_awdl_dropped.result(completed.awdl_token,
                        awdlStatusKnown && slot == statusFrame && st == IWX_TX_STATUS_SUCCESS);
                if (!completed.m || !awdlStatusKnown)
                    continue;
                if (mld && primaryDataQueue && slot == statusFrame &&
                    st == IWX_TX_STATUS_SUCCESS)
                    sc->sc_awdl_peer_consec_fail = 0;
                const bool currentChannel = !mld ||
                    completed.awdl_channel == sc->sc_listener_chan;
                if (slot == statusFrame && !iwx_tx_status_is_acked(txStatus)) {
                    if (mld && primaryDataQueue) {
                        awdlPrimaryFailed = true;
                        sc->sc_awdl_last_tx_fail_us = iwx_uptime_us();
                        sc->sc_awdl_peer_consec_fail++;
                    }
                    sc->sc_ic.ic_awdl_tx_fail++;
                    sc->sc_ic.ic_awdl_tx_last_status = st;
                    if (currentChannel && (st == IWX_TX_STATUS_FAIL_STA_INVALID ||
                        st == IWX_TX_STATUS_FAIL_TID_DISABLE)) {
                        if (primaryDataQueue)
                            sc->sc_awdl_peer_rate_ready = false;
                        if (llwDataQueue)
                            sc->sc_awdl_peer_llw_rate_ready = false;
                        if (secondary >= 0) {
                            auto &peer = sc->sc_awdl_secondary[secondary];
                            (qid == peer.llw_qid ? peer.llw_rate_ready : peer.rate_ready) = 0;
                        }
                    }
                    continue;
                }
                sc->sc_ic.ic_awdl_tx_ok++;
                if (mld ? (slot != statusFrame || st != IWX_TX_STATUS_SUCCESS) :
                    (slot == statusFrame && st != IWX_TX_STATUS_SUCCESS))
                    continue;
                const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(iwx_tx_cmd_slot(ring, slot)->data + txSize);
                if (mld && IEEE80211_IS_MULTICAST(wh->i_addr1))
                    continue;
                if (completed.type == IEEE80211_FC0_TYPE_DATA &&
                    !IEEE80211_IS_MULTICAST(wh->i_addr1)) {
                    sc->sc_ic.ic_awdl_tx_uc_data++;
                    if (mld && primaryDataQueue && currentChannel &&
                        completed.awdl_sta_id == IWX_AWDL_PEER_STA_ID && completed.awdl_tid == 0 &&
                        IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_awdl_peer_addr) &&
                        sc->sc_awdl_he_active) {
                        // The Gen3 command retains the full MPDU length after mbuf_adj.
                        const auto *cmd = iwx_tx_cmd_slot(ring, slot);
                        const auto *tx = reinterpret_cast<const iwx_tx_cmd_gen3 *>(cmd->data);
                        auto &he = sc->sc_awdl_ba_sample.he;
                        const auto len = le16toh(tx->len);
                        if (sc->sc_awdl_he_recovery.single(iwx_uptime_us(), iwx_awdl_he_eligible(sc),
                                iwx_awdl_he_window_open(sc), he.ba_seen, len) ||
                            (!he.ba_seen && iwx_awdl_he_stuck_legacy(sc) && he.singleAck(len)))
                            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
                    }
                }
                if (completed.type == IEEE80211_FC0_TYPE_MGT)
                    ieee80211_awdl_report_umi_ack(&sc->sc_ic, wh, completed.m);
                if (!currentChannel)
                    continue;
                if (primaryDataQueue || llwDataQueue) {
                    if (primaryDataQueue)
                        sc->sc_awdl_peer_rate_ready = true;
                    if (llwDataQueue)
                        sc->sc_awdl_peer_llw_rate_ready = true;
                    sc->sc_listener_last_data_us = iwx_uptime_us();
                }
                if (secondary >= 0) {
                    auto &peer = sc->sc_awdl_secondary[secondary];
                    (qid == peer.llw_qid ? peer.llw_rate_ready : peer.rate_ready) = 1;
                    sc->sc_listener_last_data_us = iwx_uptime_us();
                }
            }
            const auto *statusWh = awdlStatusKnown ?
                reinterpret_cast<const struct ieee80211_frame *>(iwx_tx_cmd_slot(ring, statusFrame)->data + txSize) :
                nullptr;
            if (!sc->sc_use_mld_api && !iwx_awdl_peer_tx_queue(sc, qid) && statusWh &&
                !IEEE80211_IS_MULTICAST(statusWh->i_addr1) &&
                (le16toh(tx_resp->frame_ctrl) & 0x0c) == 0x08) {
                ItlAWDL::legacyRateFeedback(sc->sc_awdl_rate_step, sc->sc_awdl_rate_ok,
                    sc->sc_awdl_rate_fail, st == IWX_TX_STATUS_SUCCESS, sc->sc_listener_width,
                    (iwx_fw_valid_tx_ant(sc) & IWX_ANT_AB) == IWX_ANT_AB);
            }
        }
        if (awdlStatusKnown)
            iwx_rx_tx_cmd_single(sc, pkt, txd, awdlQueue);
        DPRINTFN(3, ("%s tid=%d ssn=%d idx=%d\n", __FUNCTION__, tid, ssn, idx));
        const int queued = ring->queued;
        iwx_ampdu_txq_advance(sc, ring, idx);
        if (awdlQueue && ring->queued < queued) {
            if (awdlPrimaryFailed)
                ring->awdl_tx_backpressure = false;
            else
                iwx_awdl_notify_tx_reclaim(sc, ring);
        }
        iwx_clear_oactive(sc, ring);
    }
}

uint32_t ItlIwx::
iwx_get_tx_ant(struct iwx_softc *sc, struct ieee80211_node *ni,
                               const struct iwx_rate *rinfo, int type, struct ieee80211_frame *wh)
{
    if (sc->sc_bt_activity.exclusive() && ni && ni->ni_chan &&
        IEEE80211_IS_CHAN_2GHZ(ni->ni_chan) && (iwx_fw_valid_tx_ant(sc) & IWX_ANT_B))
        return IWX_ANT_B << IWX_RATE_MCS_ANT_POS;
    return ((1 << sc->sc_mgmt_last_antenna_idx) << IWX_RATE_MCS_ANT_POS);
}

void ItlIwx::
iwx_toggle_tx_ant(struct iwx_softc *sc, uint8_t *ant)
{
    uint8_t valid = iwx_fw_valid_tx_ant(sc);
    int i;
    uint8_t ind = *ant;

    for (i = 0; i < IWX_RATE_MCS_ANT_NUM; i++) {
        ind = (ind + 1) % IWX_RATE_MCS_ANT_NUM;
        if (valid & (1 << ind)) {
            *ant = ind;
            break;
        }
    }
}

/*
 * Fill in various bit for management frames, and leave them
 * unfilled for data frames (firmware takes care of that).
 * Return the selected TX rate.
 */
const struct iwx_rate *ItlIwx::
iwx_tx_fill_cmd(struct iwx_softc *sc, struct iwx_node *in,
                struct ieee80211_frame *wh, uint32_t *flags, uint32_t *rate_n_flags)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    struct ieee80211_rateset *rs = &ni->ni_rates;
    const struct iwx_rate *rinfo;
    int type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    int min_ridx = iwx_rval2ridx(ieee80211_min_basic_rate(ic));
    int ridx, rate_flags;
    uint8_t cmdver;
    uint8_t hwrate;

    *flags = 0;
    if (IEEE80211_IS_MULTICAST(wh->i_addr1) ||
        type != IEEE80211_FC0_TYPE_DATA) {
        /* for non-data, use the lowest supported rate */
        ridx = min_ridx;
        *flags |= IWX_TX_FLAGS_CMD_RATE;
    } else if (ic->ic_fixed_mcs != -1) {
        ridx = sc->sc_fixed_ridx;
        *flags |= IWX_TX_FLAGS_CMD_RATE;
    } else if (ic->ic_fixed_rate != -1) {
        ridx = sc->sc_fixed_ridx;
        *flags |= IWX_TX_FLAGS_CMD_RATE;
    } else if (ni->ni_flags & IEEE80211_NODE_HT) {
        ridx = iwx_mcs2ridx[ni->ni_txmcs];
        return &iwx_rates[ridx];
    } else {
        uint8_t rval;
        rval = (rs->rs_rates[ni->ni_txrate] & IEEE80211_RATE_VAL);
        ridx = iwx_rval2ridx(rval);
        if (ridx < min_ridx)
            ridx = min_ridx;
        return &iwx_rates[ridx];
    }

    rinfo = &iwx_rates[ridx];

    rate_flags = iwx_get_tx_ant(sc, ni, rinfo, type, wh);

    hwrate = rinfo->plcp;
    cmdver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_TX_CMD);
    if (cmdver > 8 && cmdver != IWX_FW_CMD_VER_UNKNOWN) {
        if (IWX_RIDX_IS_CCK(ridx)) {
            rate_flags |= IWX_RATE_MCS_CCK_MSK;
            hwrate = ridx;
        } else {
            rate_flags |= IWX_RATE_MCS_LEGACY_OFDM_MSK;
            hwrate = iwx_rate2idx(iwx_ridx2rate(rs, ridx) & IEEE80211_RATE_VAL);
        }
    } else if (IWX_RIDX_IS_CCK(ridx))
        rate_flags |= IWX_RATE_MCS_CCK_MSK_V1;
    XYLog("%s hwrate: %d ridx: %d rate: %d minrate: %d\n", __FUNCTION__, hwrate, ridx, iwx_ridx2rate(rs, ridx) & IEEE80211_RATE_VAL, ieee80211_min_basic_rate(ic));
    *rate_n_flags = htole32(rate_flags | hwrate);

    return rinfo;
}

void ItlIwx::
iwx_tx_update_byte_tbl(struct iwx_softc *sc, struct iwx_tx_ring *txq, int idx, uint16_t byte_cnt,
                       uint16_t num_tbs)
{
    uint8_t filled_tfd_size, num_fetch_chunks;
    uint16_t len = byte_cnt;
    uint16_t bc_ent;

    filled_tfd_size = offsetof(struct iwx_tfh_tfd, tbs) +
    num_tbs * sizeof(struct iwx_tfh_tb);
    /*
     * filled_tfd_size contains the number of filled bytes in the TFD.
     * Dividing it by 64 will give the number of chunks to fetch
     * to SRAM- 0 for one chunk, 1 for 2 and so on.
     * If, for example, TFD contains only 3 TBs then 32 bytes
     * of the TFD are used, and only one chunk of 64 bytes should
     * be fetched
     */
    num_fetch_chunks = howmany(filled_tfd_size, 64) - 1;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        struct iwx_gen3_bc_tbl *scd_bc_tbl_gen3 = (struct iwx_gen3_bc_tbl *)txq->bc_tbl.vaddr;

        /* Starting from AX210, the HW expects bytes */
        bc_ent = htole16(len | (num_fetch_chunks << 14));
        scd_bc_tbl_gen3->tfd_offset[idx] = bc_ent;
    } else {
        struct iwx_agn_scd_bc_tbl *scd_bc_tbl = (struct iwx_agn_scd_bc_tbl *)txq->bc_tbl.vaddr;

        /* Before AX210, the HW expects DW */
        len = howmany(len, 4);
        bc_ent = htole16(len | (num_fetch_chunks << 12));
        scd_bc_tbl->tfd_offset[idx] = bc_ent;
    }
}

/*
 * A-MSDU subframe construction adapted from Linux net/mac80211/tx.c
 * ieee80211_amsdu_prepare_head()/ieee80211_amsdu_aggregate().
 * Copyright (C) 2018-2024 Intel Corporation. GPL-2.0-only.
 * Queue and buffer operations use the macOS mbuf/IOPacketQueue APIs.
 */
static int
iwx_amsdu_append(mbuf_t aggregate, size_t offset, const struct ether_header *eth,
    mbuf_t packet, size_t payload_offset, size_t payload_length, bool add_snap)
{
    struct ether_header subframe = *eth;
    subframe.ether_type = htons(payload_length + (add_snap ? LLC_SNAPFRAMELEN : 0));
    int err = mbuf_copyback(aggregate, offset, sizeof(subframe), &subframe, MBUF_DONTWAIT);
    if (err)
        return err;
    offset += sizeof(subframe);
    if (add_snap) {
        struct llc snap = {};
        snap.llc_dsap = snap.llc_ssap = LLC_SNAP_LSAP;
        snap.llc_control = LLC_UI;
        snap.llc_snap.ether_type = eth->ether_type;
        err = mbuf_copyback(aggregate, offset, LLC_SNAPFRAMELEN, &snap, MBUF_DONTWAIT);
        if (err)
            return err;
        offset += LLC_SNAPFRAMELEN;
    }
    uint8_t bytes[256];
    while (payload_length) {
        size_t length = MIN(sizeof(bytes), payload_length);
        err = mbuf_copydata(packet, payload_offset, length, bytes);
        if (!err)
            err = mbuf_copyback(aggregate, offset, length, bytes, MBUF_DONTWAIT);
        if (err)
            return err;
        offset += length;
        payload_offset += length;
        payload_length -= length;
    }
    return 0;
}

static bool
iwx_amsdu_ip_packet(mbuf_t packet, uint16_t type, size_t offset)
{
    size_t minimum = type == htons(ETHERTYPE_IP) ? 20 :
        type == htons(ETHERTYPE_IPV6) ? 40 : 0;
    mbuf_tso_request_flags_t tso = 0;
    uint32_t segment_size = 0;
    return minimum && mbuf_pkthdr_len(packet) >= offset + minimum &&
        mbuf_get_tso_requested(packet, &tso, &segment_size) == 0 && !tso;
}

static mbuf_t
iwx_tx_amsdu(struct iwx_softc *sc, mbuf_t packet, struct ieee80211_node *ni,
    struct iwx_node *tx_in, const struct ether_header *addresses, uint8_t tid,
    unsigned *subframes)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_frame *wh = mtod(packet, struct ieee80211_frame *);
    *subframes = 1;
    if (!(ic->ic_caps & IEEE80211_C_TX_AMSDU) || ic->ic_opmode != IEEE80211_M_STA ||
        ic->ic_state != IEEE80211_S_RUN || !ni->ni_port_valid ||
        tid >= IWX_MAX_TID_COUNT || !ieee80211_has_qos(wh) ||
        (wh->i_fc[1] & IEEE80211_FC1_DIR_MASK) != IEEE80211_FC1_DIR_TODS ||
        !(wh->i_fc[1] & IEEE80211_FC1_PROTECTED) ||
        (ieee80211_get_qos(wh) & (IEEE80211_QOS_AMSDU | IEEE80211_QOS_ACK_POLICY_NOACK)) ||
        ni->ni_tx_ba[tid].ba_state != IEEE80211_BA_AGREED ||
        !(ni->ni_tx_ba[tid].ba_params & IEEE80211_ADDBA_AMSDU) ||
        IEEE80211_IS_MULTICAST(addresses->ether_dhost))
        return packet;
    size_t hdrlen = ieee80211_get_hdrlen(wh);
    if (hdrlen != sizeof(struct ieee80211_qosframe))
        return packet;
    if (ni->ni_rsncipher != IEEE80211_CIPHER_CCMP &&
        ni->ni_rsncipher != IEEE80211_CIPHER_GCMP_256)
        return packet;
    int s = splnet();
    uint16_t max_mpdu = tx_in->in_max_mpdu_len;
    uint16_t limit = tx_in->in_amsdu_size;
    bool enabled = tx_in->in_amsdu_generation == sc->sc_generation &&
        (tx_in->in_amsdu_tids & (1U << tid));
    splx(s);
    const size_t crypto = ni->ni_rsncipher == IEEE80211_CIPHER_GCMP_256 ?
        IEEE80211_GCMP_HDRLEN + IEEE80211_GCMP_MICLEN :
        IEEE80211_CCMP_HDRLEN + IEEE80211_CCMP_MICLEN;
    const size_t overhead = hdrlen + crypto + IEEE80211_CRC_LEN;
    if (!enabled || limit < 2000 || max_mpdu <= overhead)
        return packet;
    limit = MIN(limit, max_mpdu - overhead);
    size_t body_length = mbuf_pkthdr_len(packet) - hdrlen;
    struct llc snap;
    if (mbuf_copydata(packet, hdrlen, LLC_SNAPFRAMELEN, &snap) != 0 ||
        snap.llc_dsap != LLC_SNAP_LSAP || snap.llc_ssap != LLC_SNAP_LSAP ||
        !iwx_amsdu_ip_packet(packet, snap.llc_snap.ether_type, hdrlen + LLC_SNAPFRAMELEN))
        return packet;
    size_t length = sizeof(struct ether_header) + body_length;
    if (length >= limit)
        return packet;
    struct ether_header first = *addresses;
    first.ether_type = snap.llc_snap.ether_type;
    mbuf_t aggregate = NULL;
    size_t allocation = hdrlen + limit;
    for (;;) {
        mbuf_t next = ifq_dequeue(&ic->ic_if.if_snd);
        if (!next)
            break;
        struct ether_header eth;
        size_t next_length = mbuf_pkthdr_len(next);
        size_t pad = (-length) & 3;
        bool compatible = next_length >= sizeof(eth) &&
            mbuf_copydata(next, 0, sizeof(eth), &eth) == 0 &&
            IEEE80211_ADDR_EQ(eth.ether_dhost, first.ether_dhost) &&
            IEEE80211_ADDR_EQ(eth.ether_shost, first.ether_shost) &&
            iwx_amsdu_ip_packet(next, eth.ether_type, sizeof(eth)) &&
            ieee80211_classify(ic, next) == tid;
        size_t subframe_length = next_length + LLC_SNAPFRAMELEN;
        if (!compatible || length + pad + subframe_length > limit) {
            ic->ic_if.if_snd.queue->lockPrepend(next);
            break;
        }
        if (!aggregate) {
            unsigned chunks = 1;
            if (mbuf_allocpacket(MBUF_DONTWAIT, allocation, &chunks, &aggregate) != 0) {
                ic->ic_if.if_snd.queue->lockPrepend(next);
                break;
            }
            mbuf_setlen(aggregate, allocation);
            mbuf_pkthdr_setlen(aggregate, allocation);
            mbuf_outbound_finalize(packet, first.ether_type == htons(ETHERTYPE_IP) ?
                AF_INET : AF_INET6, hdrlen + LLC_SNAPFRAMELEN);
            if (mbuf_copyback(aggregate, 0, hdrlen, mtod(packet, void *), MBUF_DONTWAIT) ||
                iwx_amsdu_append(aggregate, hdrlen, &first, packet, hdrlen, body_length, false)) {
                ic->ic_if.if_snd.queue->lockPrepend(next);
                mbuf_freem(aggregate);
                return packet;
            }
        }
        mbuf_outbound_finalize(next, eth.ether_type == htons(ETHERTYPE_IP) ?
            AF_INET : AF_INET6, sizeof(eth));
        const uint8_t padding[3] = {};
        if ((pad && mbuf_copyback(aggregate, hdrlen + length, pad, padding, MBUF_DONTWAIT)) ||
            iwx_amsdu_append(aggregate, hdrlen + length + pad, &eth, next,
                sizeof(eth), next_length - sizeof(eth), true)) {
            ic->ic_if.if_snd.queue->lockPrepend(next);
            break;
        }
#if NBPFILTER > 0
        if (ic->ic_if.if_bpf != NULL)
            bpf_mtap(ic->ic_if.if_bpf, next, BPF_DIRECTION_OUT);
#endif
        mbuf_freem(next);
        length += pad + subframe_length;
        ++*subframes;
    }
    if (*subframes == 1) {
        if (aggregate)
            mbuf_freem(aggregate);
        return packet;
    }
    mbuf_adj(aggregate, -int(allocation - (hdrlen + length)));
    struct ieee80211_qosframe *qwh = mtod(aggregate, struct ieee80211_qosframe *);
    uint16_t qos = ieee80211_get_qos((struct ieee80211_frame *)qwh);
    LE_WRITE_2(qwh->i_qos, qos | IEEE80211_QOS_AMSDU);
    /* Linux vif.cfg.ap_addr is the AP MLD address for an MLO association. */
#ifdef AIRPORT_WCL
    if (ic->ic_wcl_peer_is_mlo)
        IEEE80211_ADDR_COPY(qwh->i_addr3, ni->ni_mld_addr);
    else
#endif
        IEEE80211_ADDR_COPY(qwh->i_addr3, qwh->i_addr1);
    mbuf_freem(packet);
    return aggregate;
}

#ifndef AIRPORT_VTD
// Upstream iwl_txq_crosses_4g_boundary(): a TB that ends on a 4 GiB boundary makes the device fetch the next
// TB with a wrong address.
static inline bool
iwx_tb_crosses_4g_boundary(uint64_t addr, uint32_t len)
{
    return (addr >> 32) != ((addr + len) >> 32);
}

/*
 * Upstream iwl_txq_gen2_set_tb_with_wa() copies such a TB elsewhere and points the descriptor at the new
 * mapping. The copies land in one page-aligned buffer per ring entry, because a page-aligned start with a
 * length below a page can never end on a 4 GiB boundary. Without AIRPORT_VTD the payload TBs are raw mbuf
 * segments, so nothing else keeps them from crossing.
 */
bool ItlIwx::
iwx_tx_bounce_tbs(struct iwx_softc *sc, struct iwx_tx_data *data, mbuf_t m,
                  IOPhysicalSegment *segs, int nsegs)
{
    uint32_t offset = 0;
    for (int i = 0; i < nsegs; i++) {
        const uint32_t length = static_cast<uint32_t>(segs[i].length);
        if (iwx_tb_crosses_4g_boundary(segs[i].location, length)) {
            if (!length || data->bounce_used + length >= 4096)
                return false;
            if (!data->bounce.vaddr) {
                if (iwx_dma_contig_alloc(sc->sc_dmat, &data->bounce, 4096, 4096))
                    return false;
                if (data->bounce.paddr & 4095) {
                    iwx_dma_contig_free(&data->bounce);
                    return false;
                }
                data->bounce_used = 0;
            }
            if (mbuf_copydata(m, offset, length,
                              static_cast<uint8_t *>(data->bounce.vaddr) + data->bounce_used) != 0)
                return false;
            segs[i].location = data->bounce.paddr + data->bounce_used;
            data->bounce_used += length;
        }
        offset += length;
    }
    return true;
}

void ItlIwx::
iwx_tx_bounce_free(struct iwx_tx_data *data)
{
    iwx_dma_contig_free(&data->bounce);
    data->bounce_used = 0;
}
#endif

static int iwx_data_tid(mbuf_t m)
{
    const auto *wh = mtod(m, struct ieee80211_frame *);
    return ieee80211_has_qos(wh) ? ieee80211_get_qos(wh) & IEEE80211_QOS_TID : 0;
}

int ItlIwx::
iwx_tx(struct iwx_softc *sc, mbuf_t m, struct ieee80211_node *ni, int ac)
{
    if (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) {
        mbuf_freem(m);
        return ENXIO;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ni;
    struct iwx_tx_ring *ring;
    struct iwx_tx_data *data;
    struct iwx_tfh_tfd *desc;
    struct iwx_device_cmd *cmd;
    struct iwx_tx_cmd_gen2 *tx_gen2;
    struct iwx_tx_cmd_gen3 *tx_gen3;
    struct iwx_node *tx_in = in;
    struct ieee80211_frame *wh;
    struct ether_header amsdu_addresses = {};
    unsigned amsdu_subframes = 1;
    struct ieee80211_key *k = NULL;
    const struct iwx_rate *rinfo;
    uint64_t paddr;
    u_int hdrlen;
    IOPhysicalSegment *seg;
    IOPhysicalSegment segs[IWX_TFH_NUM_TBS - 2];
    int nsegs = 0;
    uint32_t flags = 0, rate_n_flags = 0;
    uint16_t offload_assist = 0;
    uint16_t cmd_size = 0;
    uint16_t tb1_len;

    uint16_t num_tbs;
    uint8_t tid, type, subtype;
    int i;
    int qid = IWX_INVALID_QUEUE;
    int idx;
    wh = mtod(m, struct ieee80211_frame *);

    type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    if (type == IEEE80211_FC0_TYPE_DATA &&
        (wh->i_fc[1] & IEEE80211_FC1_DIR_MASK) == IEEE80211_FC1_DIR_TODS) {
        IEEE80211_ADDR_COPY(amsdu_addresses.ether_dhost, wh->i_addr3);
        IEEE80211_ADDR_COPY(amsdu_addresses.ether_shost, wh->i_addr2);
    }
#ifdef AIRPORT_WCL
    if (sc->sc_use_mld_api && ic->ic_wcl_peer_is_mlo &&
        ic->ic_mld_link_count > 1 &&
        (sc->sc_flags & IWX_FLAG_STA_ACTIVE) &&
        ic->ic_state == IEEE80211_S_RUN &&
        (type == IEEE80211_FC0_TYPE_MGT ||
         (type == IEEE80211_FC0_TYPE_DATA &&
          (wh->i_fc[1] & IEEE80211_FC1_DIR_MASK) ==
            IEEE80211_FC1_DIR_TODS))) {
        /*
         * Frames go out on the primary link. With EMLSR both links are active
         * but the radio serves one at a time, and alternating between them
         * would pay the transition delay on every frame.
         */
        uint8_t link_slot = sc->sc_mld_primary_link;

        if (link_slot < ic->ic_mld_link_count &&
            (sc->sc_mld_active_links & (1U << link_slot))) {
            struct ieee80211_mld_link_info *link =
                &ic->ic_mld_links[link_slot];
            if (link->ni != NULL &&
                (link_slot == 0 || link->assoc_accepted)) {
                if (type == IEEE80211_FC0_TYPE_MGT) {
                    if (!IEEE80211_IS_MULTICAST(wh->i_addr1))
                        IEEE80211_ADDR_COPY(wh->i_addr1,
                            link->ni->ni_bssid);
                    IEEE80211_ADDR_COPY(wh->i_addr3,
                        link->ni->ni_bssid);
                } else {
                    IEEE80211_ADDR_COPY(wh->i_addr1,
                        link->ni->ni_bssid);
                }
                IEEE80211_ADDR_COPY(wh->i_addr2, link->local_addr);
                tx_in = (struct iwx_node *)link->ni;
            }
        }
    }
#endif
    const int trafficAC = ieee80211_has_qos(wh) ?
        ieee80211_wcl_ac(ieee80211_get_qos(wh) & IEEE80211_QOS_TID) : EDCA_AC_BE;
    if (type == IEEE80211_FC0_TYPE_CTL)
        hdrlen = sizeof(struct ieee80211_frame_min);
    else
        hdrlen = ieee80211_get_hdrlen(wh);

    tid = IWX_MGMT_TID;
    qid = sc->first_data_qid;

    /* iwl_mvm_tx_mpdu selects data TIDs independently of BA state. */
    if (sc->sc_use_mld_api && type == IEEE80211_FC0_TYPE_DATA &&
        !(subtype & IEEE80211_FC0_SUBTYPE_NODATA)) {
        tid = iwx_data_tid(m);
        if (tid >= IWX_MAX_TID_COUNT ||
            sc->sc_tid_data[tid].qid == IWX_INVALID_QUEUE) {
            mbuf_freem(m);
            return ENXIO;
        }
        qid = sc->sc_tid_data[tid].qid;
    } else if (!sc->sc_use_mld_api && ieee80211_has_qos(wh)) {
        struct ieee80211_tx_ba *ba;
        uint16_t qos = ieee80211_get_qos(wh);
        tid = qos & IEEE80211_QOS_TID;

        ba = &ni->ni_tx_ba[tid];
        if (!IEEE80211_IS_MULTICAST(wh->i_addr1) &&
            type == IEEE80211_FC0_TYPE_DATA &&
            subtype != IEEE80211_FC0_SUBTYPE_NODATA &&
            sc->sc_tid_data[tid].qid != 0 &&
            sc->sc_tid_data[tid].qid != IWX_INVALID_QUEUE &&
            ba->ba_state == IEEE80211_BA_AGREED) {
            qid = sc->sc_tid_data[tid].qid;
        }
    }

    if (qid <= IWX_DQA_CMD_QUEUE || qid >= nitems(sc->txq)) {
        mbuf_freem(m);
        return ENXIO;
    }
#ifdef AIRPORT_VTD
    if (dmaDetaching) {
        mbuf_freem(m);
        return ENXIO;
    }
#endif
    ring = &sc->txq[qid];
    if (ring->ring_count == 0) {
        mbuf_freem(m);
        return EINVAL;
    }
    idx = (ring->cur & (ring->ring_count - 1));
#ifdef AIRPORT_VTD
    if (!ring->desc || ring->data[idx].m || ring->queued >= ring->ring_count - 1) {
        mbuf_freem(m);
        return ENOBUFS;
    }
#endif
    desc = &ring->desc[idx];
    memset(desc, 0, sizeof(*desc));
    data = &ring->data[idx];

    cmd = iwx_tx_cmd_slot(ring, idx);
    cmd->hdr.cmd = IWX_TX_CMD;
    cmd->hdr.group_id = 0;
    cmd->hdr.qid = ring->qid;
    cmd->hdr.idx = idx;

    if (type == IEEE80211_FC0_TYPE_DATA && !(subtype & IEEE80211_FC0_SUBTYPE_NODATA) &&
        !ieee80211_m4_tx_cookie(m)) {
        m = iwx_tx_amsdu(sc, m, ni, tx_in, &amsdu_addresses, tid, &amsdu_subframes);
        wh = mtod(m, struct ieee80211_frame *);
    }
    rinfo = iwx_tx_fill_cmd(sc, tx_in, wh, &flags, &rate_n_flags);
    struct llc snap;
    const bool control_port = sc->sc_use_mld_api && type == IEEE80211_FC0_TYPE_DATA &&
        !(subtype & IEEE80211_FC0_SUBTYPE_NODATA) &&
        !(wh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
        mbuf_copydata(m, hdrlen, LLC_SNAPFRAMELEN, &snap) == 0 &&
        snap.llc_dsap == LLC_SNAP_LSAP && snap.llc_ssap == LLC_SNAP_LSAP &&
        snap.llc_snap.ether_type == htons(ETHERTYPE_PAE);
    // iwl_mld sets HIGH_PRI for data on stations awaiting authorization.
    if (control_port && !ni->ni_port_valid && !(flags & IWX_TX_FLAGS_CMD_RATE))
        flags |= IWX_TX_FLAGS_HIGH_PRI;

#if NBPFILTER > 0
    if (sc->sc_drvbpf != NULL) {
        struct iwx_tx_radiotap_header *tap = &sc->sc_txtap;
        uint16_t chan_flags;

        tap->wt_flags = 0;
        tap->wt_chan_freq = htole16(tx_in->in_ni.ni_chan->ic_freq);
        chan_flags = tx_in->in_ni.ni_chan->ic_flags;
        if (ic->ic_curmode != IEEE80211_MODE_11N)
            chan_flags &= ~IEEE80211_CHAN_HT;
        tap->wt_chan_flags = htole16(chan_flags);
        if ((tx_in->in_ni.ni_flags & IEEE80211_NODE_HT) &&
            !IEEE80211_IS_MULTICAST(wh->i_addr1) &&
            type == IEEE80211_FC0_TYPE_DATA &&
            rinfo->ht_plcp != IWX_RATE_HT_SISO_MCS_INV_PLCP) {
            tap->wt_rate = (0x80 | rinfo->ht_plcp);
        } else
            tap->wt_rate = rinfo->rate;
        if ((ic->ic_flags & IEEE80211_F_WEPON) &&
            (wh->i_fc[1] & IEEE80211_FC1_PROTECTED))
            tap->wt_flags |= IEEE80211_RADIOTAP_F_WEP;

        bpf_mtap_hdr(sc->sc_drvbpf, tap, sc->sc_txtap_len,
                     m, BPF_DIRECTION_OUT);
    }
#endif

    if (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) {
        k = ieee80211_get_txkey(ic, wh, ni);
        if (k == NULL) {
            mbuf_freem(m);
            return ENOENT;
        }
        if (k->k_cipher != IEEE80211_CIPHER_CCMP &&
            (k->k_cipher != IEEE80211_CIPHER_GCMP_256 ||
             !(ic->ic_caps & IEEE80211_C_GCMP_256))) {
            if ((m = ieee80211_encrypt(ic, m, k)) == NULL)
                return ENOBUFS;
            /* 802.11 header may have moved. */
            wh = mtod(m, struct ieee80211_frame *);
            flags |= htole32(IWX_TX_FLAGS_ENCRYPT_DIS);
        } else {
            k->k_tsc++;
            /* Hardware increments PN internally and adds IV/MIC. */
        }
    } else
        flags |= htole32(IWX_TX_FLAGS_ENCRYPT_DIS);
    const size_t packetLength = mbuf_pkthdr_len(m);
    if (!iwx_tx_length_fits(sc, packetLength)) {
        mbuf_freem(m);
        return EMSGSIZE;
    }
    const uint16_t totlen = uint16_t(packetLength);

    offload_assist = itlTxOffloadHeader(hdrlen, amsdu_subframes > 1);

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        tx_gen3 = (struct iwx_tx_cmd_gen3 *)cmd->data;

        cmd_size = sizeof(*tx_gen3);
        memset(tx_gen3, 0, cmd_size);

        tx_gen3->len = htole16(totlen);
        tx_gen3->offload_assist = htole32(offload_assist);
        /* Copy 802.11 header in TX command. */
        memcpy(((uint8_t *)tx_gen3) + sizeof(*tx_gen3), wh, hdrlen);
        tx_gen3->flags = htole16(flags);
        tx_gen3->rate_n_flags = htole32(rate_n_flags);
    } else {
        tx_gen2 = (struct iwx_tx_cmd_gen2 *)cmd->data;

        cmd_size = sizeof(*tx_gen2);
        memset(tx_gen2, 0, cmd_size);
        tx_gen2->len = htole16(totlen);
        tx_gen2->offload_assist = htole16(offload_assist);
        /* Copy 802.11 header in TX command. */
        memcpy(((uint8_t *)tx_gen2) + sizeof(*tx_gen2), wh, hdrlen);
        tx_gen2->flags = htole32(flags);
        tx_gen2->rate_n_flags = htole32(rate_n_flags);
    }

    /* Trim 802.11 header. */
    mbuf_adj(m, hdrlen);

    if (mbuf_pkthdr_len(m) > 0) {
        nsegs = bus_dmamap_packet(data->map, m, &segs[0], IWX_TFH_NUM_TBS - 2, false);
        if (nsegs == 0) {
            XYLogE("%s: can't map mbuf (error %d)\n", DEVNAME(sc),
                  nsegs);
            mbuf_freem(m);
            return ENOMEM;
        }
    } else {
        nsegs = 0;
    }
#ifndef AIRPORT_VTD
    if (nsegs && !iwx_tx_bounce_tbs(sc, data, m, segs, nsegs)) {
        XYLogE("%s: cannot work around a TB crossing the 4 GiB boundary\n", DEVNAME(sc));
        iwx_tx_bounce_free(data);
        mbuf_freem(m);
        return ENOMEM;
    }
#endif
    data->m = m;
    data->in = in;
    data->ic = ic;
    data->type = type;
    data->tx_key_id = k ? k->k_id : 0xff;
    data->host_tx_pn = k ? k->k_tsc : 0;

    DPRINTFN(3, ("sending data: 嘤嘤嘤 tid=%d qid=%d idx=%d queued=%d len=%d nsegs=%d flags=0x%08x rate_n_flags=0x%08x offload_assist=%u\n",
          tid, ring->qid, ring->cur, ring->queued, totlen, nsegs, le32toh(flags),
          le32toh(rate_n_flags), offload_assist));

    /* Fill TX descriptor. */
    num_tbs = 2 + nsegs;
    desc->num_tbs = htole16(num_tbs);

    desc->tbs[0].tb_len = htole16(IWX_FIRST_TB_SIZE);
    paddr = htole64(data->cmd_paddr);
    memcpy(&desc->tbs[0].addr, &paddr, sizeof(paddr));
    if (data->cmd_paddr >> 32 != (data->cmd_paddr + le16toh(desc->tbs[0].tb_len)) >> 32)
        DPRINTFN(1, ("%s: TB0 crosses 32bit boundary\n", __func__));
    /* Linux iwl_txq_gen2_build_tx() pads TB1 only when the frame is not an A-MSDU. */
    tb1_len = sizeof(struct iwx_cmd_header) + cmd_size + hdrlen - IWX_FIRST_TB_SIZE;
    if (amsdu_subframes == 1)
        tb1_len = _ALIGN(tb1_len, 4);
    desc->tbs[1].tb_len = htole16(tb1_len);
    paddr = htole64(data->cmd_paddr + IWX_FIRST_TB_SIZE);
    memcpy(&desc->tbs[1].addr, &paddr, sizeof(paddr));

    if (data->cmd_paddr >> 32 != (data->cmd_paddr + le16toh(desc->tbs[1].tb_len)) >> 32)
        DPRINTFN(1, ("%s: TB1 crosses 32bit boundary\n", __func__));

    /* Other DMA segments are for data payload. */
    for (i = 0; i < nsegs; i++) {
        seg = &segs[i];
        desc->tbs[i + 2].tb_len = htole16(seg->length);
        paddr = htole64(seg->location);
        memcpy(&desc->tbs[i + 2].addr, &paddr, sizeof(paddr));
        if (data->cmd_paddr >> 32 != (data->cmd_paddr + le32toh(desc->tbs[i + 2].tb_len)) >> 32)
            DPRINTFN(1, ("%s: TB%d crosses 32bit boundary\n", __func__, i + 2));
//        XYLog("DMA segments index=%d location=0x%llx length=%llu", i, seg->location, seg->length);
    }

    //    bus_dmamap_sync(sc->sc_dmat, data->map, 0, data->map->dm_mapsize,
    //        BUS_DMASYNC_PREWRITE);
    //    bus_dmamap_sync(sc->sc_dmat, ring->cmd_dma.map,
    //        (char *)(void *)cmd - (char *)(void *)ring->cmd_dma.vaddr,
    //        sizeof (*cmd), BUS_DMASYNC_PREWRITE);
    //    bus_dmamap_sync(sc->sc_dmat, ring->desc_dma.map,
    //        (char *)(void *)desc - (char *)(void *)ring->desc_dma.vaddr,
    //        sizeof (*desc), BUS_DMASYNC_PREWRITE);

    iwx_tx_update_byte_tbl(sc, ring, idx, totlen, num_tbs);

    {
        struct iwx_tx_trace *trace = &sc->sc_tx_trace[sc->sc_tx_trace_next++ % IWX_TX_TRACE_COUNT];
        trace->qid = ring->qid;
        trace->idx = idx;
        trace->tid = tid;
        trace->fc0 = wh->i_fc[0];
        trace->fc1 = wh->i_fc[1];
        trace->ntbs = num_tbs;
        trace->len = totlen;
        trace->hdrlen = hdrlen;
        trace->offload = offload_assist;
        trace->flags = le32toh(flags);
        trace->rate = le32toh(rate_n_flags);
        trace->cross4g = 0;
        for (int tb = 0; tb < 4 && tb < num_tbs; tb++)
            trace->tb[tb] = le16toh(desc->tbs[tb].tb_len);
        for (int tb = 0; tb < num_tbs && tb < IWX_TFH_NUM_TBS; tb++) {
            uint64_t start;
            memcpy(&start, &desc->tbs[tb].addr, sizeof(start));
            start = le64toh(start);
            if ((start >> 32) != ((start + le16toh(desc->tbs[tb].tb_len)) >> 32))
                trace->cross4g |= 1 << tb;
        }
    }
    if (sc->sc_timing.active && type == IEEE80211_FC0_TYPE_MGT &&
        subtype == IEEE80211_FC0_SUBTYPE_ACTION && totlen >= 38) {
        // The MAC header was trimmed from the mbuf after copying it into the command.
        uint8_t frame[44];
        const size_t n = MIN(sizeof(frame), totlen);
        if (hdrlen == sizeof(ieee80211_frame) &&
            !mbuf_copydata(m, 0, n - hdrlen, frame + hdrlen)) {
            memcpy(frame, cmd->data + cmd_size, hdrlen);
            sc->sc_timing.record(frame, n, true, ic->ic_myaddr, sc->sc_generation, iwx_uptime_us());
        }
    }
    /* Kick TX ring. */
    ring->cur = (ring->cur + 1) % getTxQueueSize();
    IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR, ring->qid << 16 | ring->cur);

    if (control_port)
        XYLog("EAPOL TX submit gen=%d queue=%d slot=%d flags=0x%x\n",
            sc->sc_generation, ring->qid, idx, flags);

    /* Mark TX ring as full if we reach a certain threshold. */
    if (++ring->queued > ring->hi_mark) {
//        XYLog("%s sc->qfullmsk is FULL qid=%d ring->cur=%d ring->queued=%d\n", __FUNCTION__, ring->qid, ring->cur, ring->queued);
        sc->qfullmsk.set(ring->qid);
    }
    if ((ic->ic_if.if_flags & IFF_UP) && !sc->sc_tx_timer[ring->qid]) {
        sc->sc_tx_timer[ring->qid] = 15;
        ic->ic_if.if_timer = 1;
    }

    if (type == IEEE80211_FC0_TYPE_DATA && !(subtype & IEEE80211_FC0_SUBTYPE_NODATA))
        ++ic->ic_wcl_tx_packets[trafficAC];
    return 0;
}

static int
iwx_sap_station_queue(const iwx_softc *sc, int staId)
{
    const auto &sap = sc->sc_sap;
    if (!sap.stack)
        return -1;
    if (staId == IWX_SAP_BCAST_STA_ID)
        return sap.mgmt_qid;
    if (staId == IWX_SAP_MCAST_STA_ID)
        return sap.mcast_qid;
    for (const auto &client : sap.clients)
        if (client.used && client.sta_id == staId)
            return client.qid;
    return -1;
}

int ItlIwx::
iwx_flush_sta_tids(struct iwx_softc *sc, int sta_id, uint16_t tids)
{
    struct iwx_rx_packet *pkt;
    struct iwx_tx_path_flush_cmd_rsp *resp;
    struct iwx_tx_path_flush_cmd flush_cmd = {
        .sta_id = htole32(sta_id),
        .tid_mask = htole16(tids),
    };
    const uint8_t notif_ver = iwx_lookup_notif_ver(sc, IWX_LONG_GROUP, IWX_TXPATH_FLUSH);
    // MLD reclaims descriptors from the command reply even without a notification version TLV.
    const bool want_resp = sc->sc_use_mld_api ||
        (notif_ver != IWX_FW_CMD_VER_UNKNOWN && notif_ver > 0);
    struct iwx_host_cmd hcmd = {
        .data = { &flush_cmd, },
        .resp_pkt_len = sizeof(*pkt) + sizeof(*resp),
        .flags = want_resp ? IWX_CMD_WANT_RESP : 0U,
        .len = { sizeof(flush_cmd), },
        .id = IWX_TXPATH_FLUSH,
    };
    int err, resp_len, i, num_flushed_queues;

    err = iwx_send_cmd(sc, &hcmd);
    if (err)
        return err;

    if (!want_resp)
        return 0;

    pkt = hcmd.resp_pkt;
    if (!pkt || (pkt->hdr.group_id & IWX_CMD_FAILED_MSK)) {
        err = EIO;
        goto out;
    }

    resp_len = iwx_rx_packet_payload_len(pkt);
    if (resp_len != sizeof(*resp)) {
        if (sc->sc_use_mld_api)
            XYLogE("MLD TXPATH_FLUSH sta=%d response bytes=%d expected=%zu\n",
                sta_id, resp_len, sizeof(*resp));
        err = EIO;
        goto out;
    }

    resp = (struct iwx_tx_path_flush_cmd_rsp *)pkt->data;
    if (le16toh(resp->sta_id) != sta_id) {
        err = EIO;
        goto out;
    }

    num_flushed_queues = le16toh(resp->num_flushed_queues);
    if (num_flushed_queues > IWX_TX_FLUSH_QUEUE_RSP) {
        err = EIO;
        goto out;
    }

    for (i = 0; i < num_flushed_queues; i++) {
        struct iwx_flush_queue_info *queue_info = &resp->queues[i];
        uint16_t tid = le16toh(queue_info->tid);
        uint16_t qid = le16toh(queue_info->queue_num);
        uint16_t read_before = le16toh(queue_info->read_before_flush);
        uint16_t read_after = le16toh(queue_info->read_after_flush);
        struct iwx_tx_ring *txq;

        if (qid == IWX_DQA_CMD_QUEUE || qid >= nitems(sc->txq) || !sc->txq[qid].ring_count)
            continue;
        const int sapQueue = iwx_sap_station_queue(sc, sta_id);
        if (sapQueue >= 0) {
            if (qid != sapQueue)
                continue;
        } else if (auto *owner = iwx_legacy_peer_find(sc, nullptr, -1, sta_id)) {
            if (qid != owner->qid || tid != 0)
                continue;
        } else if (sta_id == IWX_AWDL_PEER_STA_ID) {
            if (!iwx_awdl_peer_tx_queue(sc, qid))
                continue;
        } else if (sc->sc_use_mld_api && sta_id >= IWX_AWDL_SECONDARY_STA_ID &&
            sta_id < IWX_AWDL_SECONDARY_STA_ID + nitems(sc->sc_awdl_secondary)) {
            const auto &peer = sc->sc_awdl_secondary[sta_id - IWX_AWDL_SECONDARY_STA_ID];
            if (!peer.added || (qid != peer.data_qid && qid != peer.llw_qid && qid != peer.mgmt_qid))
                continue;
        } else if (sc->sc_use_mld_api && sta_id == IWX_AWDL_BCAST_STA_ID) {
            if (!sc->sc_listener_go || qid != sc->sc_aux_roc_qid)
                continue;
        } else if (sc->sc_use_mld_api && sta_id == IWX_AUX_STA_ID) {
            const int auxQid = iwx_awdl_listener_is_up(sc) ? sc->sc_awdl_ch6_qid : sc->sc_aux_roc_qid;
            if (qid != auxQid)
                continue;
        } else if (sc->sc_use_mld_api && sta_id == IWX_AWDL_MCAST_STA_ID) {
            if (qid != sc->sc_awdl_mcast_qid)
                continue;
        } else if (sta_id == IWX_LISTENER_STA_ID) {
            if ((sc->sc_listener_vsta || qid != sc->sc_aux_roc_qid) &&
                (!sc->sc_use_mld_api || qid != sc->sc_awdl_listener_data_qid))
                continue;
        } else if (sc->sc_use_mld_api) {
            // MLD flush replies identify the hardware queue independently of the reported TID.
            bool owned = qid == sc->first_data_qid;
            for (const auto &queue : sc->sc_tid_data)
                owned |= qid == queue.qid;
            if (!owned || !(sc->sc_mld_sta_mask & (1U << sta_id)))
                continue;
        } else if (!sc->sc_use_mld_api && sta_id == IWX_AWDL_CH6_STA_ID) {
            if (qid != sc->sc_awdl_ch6_qid)
                continue;
        } else if (tid > IWX_MGMT_TID || (tid == IWX_MGMT_TID && qid != sc->first_data_qid)) {
            continue;
        }
        txq = &sc->txq[qid];
        DPRINTFN(3, ("%s: flush sta=%d tid=%u qid=%u read-before=%u read-after=%u\n",
            __FUNCTION__, sta_id, tid, qid, read_before, read_after));
        iwx_ampdu_txq_advance(sc, txq,
            IWX_AGG_SSN_TO_TXQ_IDX(read_after, txq->ring_count));
        if (sc->sc_use_mld_api && (sc->sc_flags & IWX_FLAG_TXFLUSH) && txq->queued)
            XYLog("MLD TXPATH_FLUSH sta=%d tid=%u qid=%u read-before=%u read-after=%u tail=%d cur=%d queued=%d\n",
                sta_id, tid, qid, read_before, read_after, txq->tail, txq->cur, txq->queued);
    }
out:
    iwx_free_resp(sc, &hcmd);
    return err;
}

int ItlIwx::
iwx_flush_sta(struct iwx_softc *sc, struct iwx_node *in)
{
    int err, generation = sc->sc_generation;

    splassert(IPL_NET);

    sc->sc_flags |= IWX_FLAG_TXFLUSH;

    err = iwx_drain_sta(sc, in, 1);

    if (err)
        goto done;

    err = iwx_flush_sta_tids(sc, IWX_STATION_ID, 0xffff);
    if (err) {
        XYLogE("%s: could not flush Tx path (error %d)\n",
               __FUNCTION__, err);
        goto done;
    }

    err = iwx_drain_sta(sc, in, 0);
    if (err)
        goto done;

done:
    if (generation == sc->sc_generation)
        sc->sc_flags &= ~IWX_FLAG_TXFLUSH;
    return err;
}

int ItlIwx::
iwx_drain_sta(struct iwx_softc *sc, struct iwx_node* in, int drain)
{
    if (sc->sc_use_mld_api)
        return 0;
    struct iwx_add_sta_cmd cmd;
    int err;
    uint32_t status;

    memset(&cmd, 0, sizeof(cmd));
    cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id,
                                                         in->in_color));
    cmd.sta_id = IWX_STATION_ID;
    cmd.add_modify = IWX_STA_MODE_MODIFY;
    cmd.station_flags = drain ? htole32(IWX_STA_FLG_DRAIN_FLOW) : 0;
    cmd.station_flags_msk = htole32(IWX_STA_FLG_DRAIN_FLOW);

    status = IWX_ADD_STA_SUCCESS;
    err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA,
                                  sizeof(cmd), &cmd, &status);
    if (err) {
        printf("%s: could not update sta (error %d)\n",
               DEVNAME(sc), err);
        return err;
    }

    switch (status & IWX_ADD_STA_STATUS_MASK) {
        case IWX_ADD_STA_SUCCESS:
            break;
        default:
            err = EIO;
            printf("%s: Couldn't %s draining for station\n",
                   DEVNAME(sc), drain ? "enable" : "disable");
            break;
    }

    return err;
}

void ItlIwx::
iwx_drop_pending_tx(struct iwx_softc *sc)
{
    mbuf_t m = sc->sc_tx_pending;
    if (!m)
        return;
    auto *ni = sc->sc_tx_pending_node;
    sc->sc_tx_pending = NULL;
    sc->sc_tx_pending_node = NULL;
    ieee80211_m4_tx_drop(&sc->sc_ic, ni, ieee80211_m4_tx_cookie(m));
    ieee80211_release_node(&sc->sc_ic, ni);
    mbuf_freem(m);
}

IOReturn ItlIwx::
_iwx_start_task(OSObject *target, void *arg0, void *arg1, void *arg2, void *arg3)
{
    struct _ifnet *ifp = (struct _ifnet *)arg0;
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni;
    struct ether_header *eh;
    mbuf_t m;
    int ac = EDCA_AC_BE; /* XXX */
    const bool deferred = arg1 != nullptr;

    if (!(ifp->if_flags & IFF_RUNNING) || ifq_is_oactive(&ifp->if_snd) ||
        (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_TXFLUSH |
                         IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) ||
        (ic->ic_state == IEEE80211_S_RUN && sc->ns_nstate != IEEE80211_S_RUN)) {
        return kIOReturnError;
    }

    for (;;) {
        /* Leave software packets queued until firmware can accept them. */
        if (sc->sc_flags & (IWX_FLAG_TXFLUSH | IWX_FLAG_SHUTDOWN |
                            IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))
            break;

        /* need to send management frames even if we're not RUNning */
        m = mq_dequeue(&ic->ic_mgtq);
        if (m) {
            //            ni = m->m_pkthdr.ph_cookie;
            ni = (struct ieee80211_node *)mbuf_pkthdr_rcvif(m);
            goto sendit;
        }

        /* why isn't this done per-queue? */
        if (!sc->qfullmsk.empty()) {
            ifq_set_oactive(&ifp->if_snd);
            break;
        }

        if (
#ifndef AIRPORT
            ic->ic_state != IEEE80211_S_RUN ||
#endif
            (ic->ic_xflags & IEEE80211_F_TX_MGMT_ONLY))
            break;

        // Drain only payload. Management and TX completions must still run.
        if ((sc->sc_flags & IWX_FLAG_AWDL_DRAIN) || sc->sc_awdl_sta_data_paused)
            break;

        if (sc->sc_tx_pending) {
            // Only the state worker may sleep for ADD. Inline TX and command
            // completions leave this frame and the rest of if_snd in order.
            if (ic->ic_state != IEEE80211_S_RUN || sc->ns_nstate != IEEE80211_S_RUN)
                break;
            if (!deferred) {
                that->iwx_add_task(sc, sc->sc_nswq, &sc->start_task);
                break;
            }
            const int generation = sc->sc_generation;
            m = sc->sc_tx_pending;
            ni = sc->sc_tx_pending_node;
            const int tid = iwx_data_tid(m);
            if (sc->sc_tid_data[tid].qid == IWX_INVALID_QUEUE) {
                const int qid = that->iwx_tvqm_alloc_txq(sc, tid, 0);
                if (generation != sc->sc_generation || !sc->sc_tx_pending)
                    return kIOReturnAborted;
                if (qid < 0) {
                    iwx_drop_pending_tx(sc);
                    ifp->netStat->outputErrors++;
                    iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                    return kIOReturnError;
                }
                // Recheck the link and flow control after commandSleep().
                continue;
            }
            sc->sc_tx_pending = NULL;
            sc->sc_tx_pending_node = NULL;
            goto sendit;
        }

        m = ifq_dequeue(&ifp->if_snd);
        if (!m)
            break;
        if (mbuf_len(m) < sizeof (*eh) &&
            mbuf_pullup(&m, sizeof (*eh)) != 0) {
            ifp->netStat->outputErrors++;
            continue;
        }
#if NBPFILTER > 0
        if (ifp->if_bpf != NULL)
            bpf_mtap(ifp->if_bpf, m, BPF_DIRECTION_OUT);
#endif
        if ((m = ieee80211_encap(ifp, m, &ni)) == NULL) {
            ifp->netStat->outputErrors++;
            continue;
        }
        if (sc->sc_use_mld_api && ic->ic_state == IEEE80211_S_RUN) {
            const int tid = iwx_data_tid(m);
            if (tid < IWX_MAX_TID_COUNT && sc->sc_tid_data[tid].qid == IWX_INVALID_QUEUE) {
                // Keep the encapsulated frame, including its sequence and M4 cookie.
                sc->sc_tx_pending = m;
                sc->sc_tx_pending_node = ni;
                continue;
            }
        }

    sendit:
        ;
#if NBPFILTER > 0
        if (ic->ic_rawbpf != NULL)
            bpf_mtap(ic->ic_rawbpf, m, BPF_DIRECTION_OUT);
#endif
        const uint64_t m4 = ieee80211_m4_tx_cookie(m);
        int txError = that->iwx_tx(sc, m, ni, ac);
        if (txError != 0) {
            ieee80211_m4_tx_drop(ic, ni, m4);
            ieee80211_release_node(ic, ni);
            ifp->netStat->outputErrors++;
            continue;
        }
        ifp->netStat->outputPackets++;

    }

    return kIOReturnSuccess;
}

void ItlIwx::
iwx_start(struct _ifnet *ifp)
{
    struct iwx_softc *sc = (struct iwx_softc*)ifp->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
#ifdef AIRPORT_WCL
    if (that->getMainWorkLoop()->inGate()) {
        _iwx_start_task(that, &that->com.sc_ic.ic_ac.ac_if,
                        nullptr, nullptr, nullptr);
        return;
    }
    // NDRV/DLIL output callbacks must not wait on the controller command gate.
    that->iwx_add_task(sc, sc->sc_nswq, &sc->start_task);
#else
    that->getMainCommandGate()->attemptAction(_iwx_start_task, &that->com.sc_ic.ic_ac.ac_if);
#endif
}

void ItlIwx::
iwx_start_deferred(void *arg)
{
    struct iwx_softc *sc = static_cast<struct iwx_softc *>(arg);
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    that->getMainCommandGate()->runAction(_iwx_start_task,
        &that->com.sc_ic.ic_ac.ac_if, sc);
}

void ItlIwx::
iwx_watchdog(struct _ifnet *ifp)
{
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    ifp->if_timer = 0;
    if (sc->sc_monitor.active) {
        const auto &mon = sc->sc_monitor;
        char state[640];
        snprintf(state, sizeof(state),
            "ch=%u band=%u width=%u center=%u ppdu=%llu data=%llu us=%llu he=%llu eht=%llu "
            "mu=%llu trigger=%llu other_aid=%llu ndp=%llu missing_mpdu=%llu ru=%llu tb=%llu rate=0x%x "
            "vht_mu=%llu vht_member=%llu us20=%llu us40=%llu us80=%llu us160=%llu us320=%llu",
            mon.channel, mon.band, mon.width_mhz, mon.center_mhz, mon.ppdus, mon.with_data,
            mon.medium_us, mon.he, mon.eht, mon.mu, mon.trigger, mon.unmatched, mon.ndp,
            mon.missing_mpdu, mon.ru_valid, mon.tb_valid, mon.last_rate, mon.vht_mu, mon.vht_member,
            mon.width_us[0], mon.width_us[1], mon.width_us[2], mon.width_us[3], mon.width_us[4]);
        sc->sc_pcitag->setProperty("AirportItlwm-AirMonitor", state);
        ifp->if_timer = 1;
    }
    if (sc->sc_awdl_sta_data_paused || sc->sc_awdl_sta_link_want_suspend ||
        sc->sc_awdl_go_low_latency || sc->sc_ic.ic_awdl_transfer_busy)
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg, void *, void *, void *) -> IOReturn {
                auto *sc = static_cast<struct iwx_softc *>(arg);
                iwx_awdl_sync_sta_data_pause(sc, iwx_uptime_us());
                return kIOReturnSuccess;
            }, sc);
#ifdef AIRPORT_WCL
    const uint64_t scanResumeUs = __atomic_load_n(&sc->sc_awdl_scan_resume_us, __ATOMIC_RELAXED);
    if (scanResumeUs && iwx_uptime_us() < scanResumeUs)
        ifp->if_timer = 1;
    else if (scanResumeUs)
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg, void *, void *, void *) -> IOReturn {
                auto *sc = static_cast<struct iwx_softc *>(arg);
                const uint64_t resume = __atomic_load_n(&sc->sc_awdl_scan_resume_us, __ATOMIC_RELAXED);
                if (!resume || iwx_uptime_us() < resume)
                    return kIOReturnSuccess;
                __atomic_store_n(&sc->sc_awdl_scan_resume_us, 0, __ATOMIC_RELAXED);
                // A completed WCL request may have gone away during the gap.
                // Do not dismantle the listener for an unsolicited rescan.
                const auto &ic = sc->sc_ic;
                if (sc->sc_use_mld_api && ic.ic_event_handler && ic.ic_awdl_want_data &&
                    !ic.ic_wcl_scan_requested && !ic.ic_wcl_join_requested) {
                    sc->sc_airtime_request_us = 0;
                    sc->sc_airtime_discovery_us = 0;
                    return kIOReturnSuccess;
                }
                if (sc->sc_ic.ic_state == IEEE80211_S_SCAN && sc->ns_nstate == IEEE80211_S_SCAN &&
                    !sc->sc_scan_active &&
                    !(sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN | IWX_FLAG_SCAN_ABORTING |
                                      IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))) {
                    auto *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
                    that->iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
                }
                return kIOReturnSuccess;
            }, sc);
#endif
    bool txTimedOut = false;
    that->getMainCommandGate()->runAction(
        [](OSObject *, void *arg, void *timedOutPtr, void *, void *) -> IOReturn {
            auto *sc = static_cast<struct iwx_softc *>(arg);
            auto *ifp = &sc->sc_ic.ic_if;
            auto *timedOut = static_cast<bool *>(timedOutPtr);
            if (sc->sc_flags & IWX_FLAG_SHUTDOWN)
                return kIOReturnSuccess;
            for (int qid = 0; qid < nitems(sc->sc_tx_timer); qid++) {
                if (sc->sc_tx_timer[qid] == 0)
                    continue;
                const bool paused = iwx_txq_held(sc, qid);
                if (paused) {
                    ifp->if_timer = 1;
                    continue;
                }
                if (--sc->sc_tx_timer[qid] == 0) {
                    XYLogE("%s: device timeout on queue %d\n", DEVNAME(sc), qid);
#ifdef AIRPORT_WCL
                    iwx_record_diagnostic(sc, "tx-queue-timeout", __FUNCTION__, __LINE__,
                        ETIMEDOUT, 0, -1, -1, nullptr, qid);
                    // A watchdog expiry is not a firmware error interrupt. Retain
                    // the stalled ring across recovery without tripping AWDL HE.
                    const auto &ring = sc->txq[qid];
                    char timeout[192];
                    snprintf(timeout, sizeof(timeout),
                        "uptime_us=%llu gen=%d qid=%d queued=%d tail=%d cur=%d awdl=%d paused=%d suspended=%d",
                        iwx_uptime_us(), sc->sc_generation, qid, ring.queued, ring.tail, ring.cur,
                        iwx_awdl_tx_queue(sc, qid), sc->sc_awdl_sta_data_paused,
                        sc->sc_ic.ic_awdl_sta_link_suspended);
                    sc->sc_pcitag->setProperty("AirportItlwm-TxQueueTimeout", timeout);
                    iwx_publish_tx_state(sc);
#endif
#ifdef IWX_DEBUG
                    XYLog("driver status:\n");
                    for (int i = 0; i < IWX_MAX_QUEUES; i++) {
                        struct iwx_tx_ring *ring = &sc->txq[i];
                        XYLog("  tx ring %2d: qid=%-2d cur=%-3d "
                              "queued=%-3d\n",
                              i, ring->qid, ring->cur, ring->queued);
                    }
                    XYLog("  rx ring: cur=%d\n", sc->rxq.cur);
                    XYLog("  802.11 state %s\n",
                          ieee80211_state_name[sc->sc_ic.ic_state]);
#endif
                    if ((sc->sc_flags & IWX_FLAG_SHUTDOWN) == 0)
                        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                    ifp->netStat->outputErrors++;
                    *timedOut = true;
                    return kIOReturnSuccess;
                }
                ifp->if_timer = 1;
            }
            return kIOReturnSuccess;
        }, sc, &txTimedOut);
    if (txTimedOut)
        return;

    const uint64_t nowUS = iwx_uptime_us();
    if (sc->sc_listener_stop_pending || sc->sc_mld_roc_cancel_fails ||
        (sc->sc_aux_roc_uid_deadline_us && nowUS >= sc->sc_aux_roc_uid_deadline_us)) {
        const IOReturn result = that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg, void *, void *, void *) -> IOReturn {
                auto *that = static_cast<ItlIwx *>(arg);
                auto *sc = &that->com;
                if (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL))
                    return kIOReturnSuccess;
                const int generation = sc->sc_generation;
                if (sc->sc_listener_stop_pending && !iwx_awdl_listener_setting_up(sc) &&
                    !iwx_awdl_listener_refitting(sc) && !iwx_awdl_roc_preparing(sc) &&
                    !iwx_awdl_roc_canceling(sc) && !sc->sc_awdl_peer_busy) {
                    iwx_awdl_stop(&sc->sc_ic);
                } else if (sc->sc_mld_roc_cancel_fails ||
                    (sc->sc_aux_roc_uid_deadline_us && iwx_uptime_us() >= sc->sc_aux_roc_uid_deadline_us))
                    that->iwx_awdl_listen_abort(sc);
                return generation == sc->sc_generation ? kIOReturnSuccess : kIOReturnAborted;
            }, that);
        if (result == kIOReturnAborted)
            return;
    }
    bool rateRetryPending = false;
    bool rateRetryDue = false;
    const auto checkRateRetry = [&](uint64_t &retryUS) {
        if (!retryUS)
            return;
        if (retryUS <= nowUS) {
            rateRetryDue = true;
        } else {
            rateRetryPending = true;
        }
    };
    checkRateRetry(sc->sc_awdl_peer_rate_retry_us);
    for (auto &peer : sc->sc_awdl_secondary)
        checkRateRetry(peer.retry_us);
    if (rateRetryDue)
        task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    if (rateRetryPending)
        ifp->if_timer = 1;

    // A regulatory update deferred during a scan or join runs once the radio is idle.
    if (sc->sc_ic.ic_state == IEEE80211_S_RUN && sc->sc_driver_ready && sc->sc_nvm.lar_enabled &&
        !sc->sc_mcc_fixed && sc->sc_mcc_request_pending &&
        !sc->sc_scan_active && !sc->sc_ic.ic_wcl_scan_requested &&
        !(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL | IWX_FLAG_SCANNING |
            IWX_FLAG_BGSCAN)))
        that->iwx_add_task(sc, systq, &sc->mcc_task);

    ieee80211_watchdog(ifp);
    if (sc->sc_sap.active && sc->sc_sap.stack)
        ieee80211_watchdog(&sc->sc_sap.stack->ic_if);
}
