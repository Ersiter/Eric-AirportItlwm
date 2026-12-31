// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"
#include <net/if_llc.h>
#include <net/ethernet.h>

void ItlIwx::
iwx_init_reorder_buffer(struct iwx_reorder_buffer *reorder_buf,
                        uint16_t ssn, uint16_t buf_size)
{
    reorder_buf->head_sn = ssn;
    reorder_buf->num_stored = 0;
    reorder_buf->buf_size = buf_size;
    reorder_buf->last_amsdu = 0;
    reorder_buf->last_sub_index = 0;
    reorder_buf->removed = 0;
    reorder_buf->valid = 0;
    reorder_buf->consec_oldsn_drops = 0;
    reorder_buf->consec_oldsn_ampdu_gp2 = 0;
    reorder_buf->consec_oldsn_prev_drop = 0;
}

int ItlIwx::
iwx_setup_rx_windows(struct iwx_softc *sc, struct iwx_rxba_data *rxba,
                     uint16_t ssn, uint16_t winsize)
{
    if (!winsize || winsize > IEEE80211_RX_BA_MAX_WINSZ) {
        iwx_clear_reorder_buffer(sc, rxba);
        return EINVAL;
    }

    // The slot count must divide the 12-bit SN space. At winsize 63, for
    // example, using SN % winsize would alias SN 4095 and 0 across wrap.
    uint16_t slots = 1;
    while (slots < winsize)
        slots <<= 1;

    // Keep the timer contexts stable when a callback tears down its own BAID.
    for (unsigned q = 0; q < sc->sc_rx_queues; q++) {
        auto *buf = iwx_rx_window(rxba, q);
        buf->session = rxba;
        buf->slot_mask = slots - 1;
        buf->slots = rxba->entries;
        if (q) {
            buf->slots = static_cast<iwx_reorder_buf_entry *>(
                malloc(sizeof(*buf->slots) * slots, 0, M_NOWAIT | M_ZERO));
            if (!buf->slots) {
                iwx_clear_reorder_buffer(sc, rxba);
                return ENOMEM;
            }
            for (unsigned i = 0; i < slots; i++)
                ml_init(&buf->slots[i].frames);
        }
        timeout_set(&buf->reorder_timer, iwx_reorder_timer_expired, buf);
        iwx_init_reorder_buffer(buf, ssn, winsize);
        rxba->queue_count = q + 1;
    }
    return 0;
}

void ItlIwx::
iwx_clear_reorder_buffer(struct iwx_softc *sc, struct iwx_rxba_data *rxba)
{
    ++rxba->epoch;
    // Q0's timer also exists between device attach and the first ADDBA.
    for (unsigned q = 0; !q || q < rxba->queue_count; q++) {
        auto *buf = iwx_rx_window(rxba, q);
        buf->removed = 1;
        timeout_del(&buf->reorder_timer);
        timeout_free(&buf->reorder_timer);
        for (unsigned i = 0; buf->slots && i <= buf->slot_mask; i++)
            ml_purge(&buf->slots[i].frames);
        if (q)
            ::free(buf->slots);
        buf->slots = nullptr;
        buf->buf_size = 0;
        buf->num_stored = 0;
    }
    rxba->queue_count = 0;
    timerclear(&rxba->last_rx);
    timeout_del(&rxba->session_timer);
    timeout_free(&rxba->session_timer);
    rxba->baid = IWX_RX_REORDER_DATA_INVALID_BAID;
    rxba->sta_mask = 0;
    rxba->start_sn = 0;
}

int ItlIwx::
iwx_rx_ba_config(struct iwx_softc *sc, uint32_t mask, uint32_t mac, uint8_t tid,
                 uint16_t ssn, uint16_t winsize, bool start, uint32_t &baid, uint32_t *reply)
{
    if (!mask)
        return ENXIO;
    const bool station = sc->sc_use_mld_api && !(mask & ~sc->sc_mld_sta_mask);
    IwxMld::Resources::StationCommand command(sc->sc_mld_resources, station);
    if (station && (!command.counted || (start && mask != sc->sc_mld_active_sta_mask)))
        return EBUSY;
    const int generation = sc->sc_generation;
    uint32_t status = UINT32_MAX;
    int err;
    // The BAID interface predates MLD station configuration on AX firmware.
    const bool separate = iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_BAID_ML_SUPPORT);
    if (separate) {
        const uint8_t version = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP,
            IWX_MLD_RX_BAID_CONFIG_CMD);
        if (version != 2 && (version != 1 || sc->sc_use_mld_api))
            return ENOTSUP;
        struct iwx_mld_rx_baid_cfg_cmd cmd = {};
        cmd.action = htole32(start ? IWX_MLD_RX_BAID_ADD : IWX_MLD_RX_BAID_REMOVE);
        if (start) {
            cmd.alloc.sta_id_mask = htole32(mask);
            cmd.alloc.tid = tid;
            cmd.alloc.ssn = htole16(ssn);
            cmd.alloc.win_size = htole16(winsize);
        } else if (version == 1) {
            cmd.remove_v1.baid = htole32(baid);
        } else {
            cmd.remove.sta_id_mask = htole32(mask);
            cmd.remove.tid = htole32(tid);
        }
        err = iwx_send_cmd_pdu_status(sc,
            IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD),
            sizeof(cmd), &cmd, &status);
    } else {
        if (sc->sc_use_mld_api || (mask & (mask - 1)))
            return ENOTSUP;
        struct iwx_add_sta_cmd cmd = {};
        cmd.sta_id = __builtin_ctz(mask);
        cmd.mac_id_n_color = htole32(mac);
        cmd.add_modify = IWX_STA_MODE_MODIFY;
        if (start) {
            cmd.modify_mask = IWX_STA_MODIFY_ADD_BA_TID;
            cmd.add_immediate_ba_tid = tid;
            cmd.add_immediate_ba_ssn = htole16(ssn);
            cmd.rx_ba_window = htole16(winsize);
        } else {
            cmd.modify_mask = IWX_STA_MODIFY_REMOVE_BA_TID;
            cmd.remove_immediate_ba_tid = tid;
        }
        err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd, &status);
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    auto &ledger = sc->sc_mld_resources;
    if (err) {
        if (station && (err == ETIMEDOUT || err == EWOULDBLOCK || err == EINTR)) {
            IwxMld::BaHandle existing = {};
            if (!start && ledger.stationBa(mask, tid, existing) == IwxMld::Result::Ok)
                ledger.markUncertain(existing, IwxMld::Role::Station);
            ledger.isolateStations(mask);
        }
        return err;
    }
    if (reply)
        *reply = status;
    if (!separate) {
        if (start && (status & IWX_ADD_STA_STATUS_MASK) == IWX_ADD_STA_IMMEDIATE_BA_FAILURE)
            return ENOSPC;
        if ((status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS ||
            (start && !(status & IWX_ADD_STA_BAID_VALID_MASK)))
            return EIO;
        status = (status & IWX_ADD_STA_BAID_MASK) >> IWX_ADD_STA_BAID_SHIFT;
    }
    if (start) {
        if (status >= nitems(sc->sc_rxba_data)) {
            if (station) ledger.isolateStations(mask);
            return EIO;
        }
        baid = status;
    }
    if (station) {
        IwxMld::BaHandle claim = {};
        const auto owner = IwxMld::Role::Station;
        auto result = start ? ledger.attachBa(owner, baid, mask, tid, IwxMld::Direction::Rx, claim) :
            ledger.stationBa(mask, tid, claim);
        if (!start && result == IwxMld::Result::Ok)
            result = ledger.confirmRelease(claim, owner);
        if (result != IwxMld::Result::Ok) {
            ledger.isolateStations(mask);
            return EBUSY;
        }
    }
    return 0;
}

int ItlIwx::
iwx_awdl_rx_window_open(iwx_softc *sc, uint32_t baid, uint8_t sta, uint8_t tid,
                        uint16_t ssn, uint16_t winsize, uint8_t dialog)
{
    if (baid >= nitems(sc->sc_rxba_data) ||
        sc->sc_rxba_data[baid].baid != IWX_RX_REORDER_DATA_INVALID_BAID) {
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        return EIO;
    }
    auto *rxba = &sc->sc_rxba_data[baid];
    rxba->sta_mask = 1U << sta;
    rxba->tid = tid;
    rxba->baid = baid;
    rxba->start_sn = ssn;
    rxba->awdl_dialog = dialog;
    rxba->timeout = 0;
    getmicrouptime(&rxba->last_rx);
    timeout_set(&rxba->session_timer, iwx_rx_ba_session_expired, rxba);
    const int err = iwx_setup_rx_windows(sc, rxba, ssn, winsize);
    if (!err)
        ++sc->sc_rx_ba_sessions;
    return err;
}

int ItlIwx::
iwx_awdl_rx_window_close(iwx_softc *sc, uint8_t sta, int tid)
{
    // The command can sleep. Recheck ownership before releasing a window.
    for (auto &ba : sc->sc_rxba_data) {
        if (ba.baid == IWX_RX_REORDER_DATA_INVALID_BAID || ba.sta_mask != (1U << sta) ||
            ba.tid != tid)
            continue;
        const int err = iwx_sync_rx_queues(sc, &ba);
        if (err)
            return err;
        iwx_clear_reorder_buffer(sc, &ba);
        if (sc->sc_rx_ba_sessions > 0)
            --sc->sc_rx_ba_sessions;
        break;
    }
    return 0;
}

#define RX_REORDER_BUF_TIMEOUT_MQ_USEC (100000ULL)
#define RX_REORDER_BUF_TIMEOUT_AWDL_USEC (10000ULL)

static inline int
iwx_rx_reorder_timeout_us(const struct iwx_softc *sc, const struct iwx_rxba_data *rxba)
{
    if (!sc || !rxba)
        return RX_REORDER_BUF_TIMEOUT_MQ_USEC;
    if (sc->sc_use_mld_api) {
        const uint32_t awdlStations = (1U << IWX_AWDL_PEER_STA_ID) |
            (((1U << nitems(sc->sc_awdl_secondary)) - 1) << IWX_AWDL_SECONDARY_STA_ID);
        if (rxba->sta_mask & awdlStations)
            return RX_REORDER_BUF_TIMEOUT_AWDL_USEC;
    } else {
        for (const auto &p : sc->sc_legacy_peers) {
            if (p.used && p.legacy_ba_peer_added && (rxba->sta_mask & (1U << p.station)))
                return RX_REORDER_BUF_TIMEOUT_AWDL_USEC;
        }
    }
    return RX_REORDER_BUF_TIMEOUT_MQ_USEC;
}

void ItlIwx::
iwx_rx_ba_session_expired(void *arg)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_rxba_data *rxba = (struct iwx_rxba_data *)arg;
    struct iwx_softc *sc = rxba->sc;
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    struct timeval now, timeout, expiry;
    int s;

    s = splnet();
    if ((sc->sc_flags & IWX_FLAG_SHUTDOWN) == 0 &&
        ic->ic_state == IEEE80211_S_RUN &&
        rxba->baid != IWX_RX_REORDER_DATA_INVALID_BAID) {
        getmicrouptime(&now);
        USEC_TO_TIMEVAL(rxba->timeout, &timeout);
        timeradd(&rxba->last_rx, &timeout, &expiry);
        if (timercmp(&now, &expiry, <)) {
            timeout_add_usec(&rxba->session_timer, rxba->timeout);
        } else {
            ic->ic_stats.is_ht_rx_ba_timeout++;
            ieee80211_delba_request(ic, ni,
                                    IEEE80211_REASON_TIMEOUT, 0, rxba->tid);
        }
    }
    splx(s);
}

void ItlIwx::
iwx_reorder_timer_expired(void *arg)
{
    XYLog("%s\n", __FUNCTION__);
    struct mbuf_list ml = MBUF_LIST_INITIALIZER();
    struct iwx_reorder_buffer *buf = (struct iwx_reorder_buffer *)arg;
    struct iwx_rxba_data *rxba = buf->session;
    struct iwx_reorder_buf_entry *entries = buf->slots;
    struct iwx_softc *sc = rxba->sc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    int i, s;
    uint16_t sn = 0, index = 0;
    int expired = 0;
    int cont = 0;
    struct timeval now, timeout, expiry;

    if (!buf->num_stored || buf->removed)
        return;

    s = splnet();
    getmicrouptime(&now);
    USEC_TO_TIMEVAL(iwx_rx_reorder_timeout_us(sc, rxba), &timeout);

    for (i = 0; i < buf->buf_size ; i++) {
        index = (buf->head_sn + i) & buf->slot_mask;

        if (ml_empty(&entries[index].frames)) {
            /*
             * If there is a hole and the next frame didn't expire
             * we want to break and not advance SN.
             */
            cont = 0;
            continue;
        }
        timeradd(&entries[index].reorder_time, &timeout, &expiry);
        if (!cont && timercmp(&now, &expiry, <))
            break;

        expired = 1;
        /* continue until next hole after this expired frame */
        cont = 1;
        sn = (buf->head_sn + (i + 1)) & 0xfff;
    }

    if (expired) {
        /* SN is set to the last expired frame + 1 */
        that->iwx_release_frames(sc, ni, rxba, buf, sn, &ml);
        if_input(&sc->sc_ic.ic_if, &ml);
        ic->ic_stats.is_ht_rx_ba_window_gap_timeout++;
    } else {
        /*
         * If no frame expired and there are stored frames, index is now
         * pointing to the first unexpired frame - modify reorder timeout
         * accordingly.
         */
        timersub(&expiry, &now, &timeout);
        int rem_ms = timeout.tv_sec > 0 ?
            (int)(timeout.tv_sec * 1000 + (timeout.tv_usec + 999) / 1000) :
            (int)((timeout.tv_usec + 999) / 1000);
        timeout_add_msec(&buf->reorder_timer, rem_ms > 0 ? rem_ms : 1);
    }

    splx(s);
}

void ItlIwx::
iwx_update_rx_desc(struct iwx_softc *sc, struct iwx_rx_ring *ring,
                   int slot, int data_idx)
{
    const bool paired = ring->rb_size == IWX_RBUF_HALF;
    const auto &page = ring->data[paired ? data_idx / 2 : data_idx];
    const auto address = page.map->dm_segs[0].location +
        (paired && (data_idx & 1) ? IWX_RBUF_HALF : 0);

    const bool pooled = sc->sc_rx_queues > 1 || sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ;
    const uint16_t id = data_idx + unsigned(pooled);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        auto *bd = static_cast<iwx_rx_transfer_desc *>(ring->desc);
        const auto native = ring->data[data_idx].native_address;
        bd[slot].addr = htole64(native ? native : address);
        bd[slot].rbid = htole16(id);
    } else {
        static_cast<uint64_t *>(ring->desc)[slot] =
            htole64(address | id);
    }
}

int ItlIwx::
iwx_rx_addbuf(struct iwx_softc *sc, int size, int idx)
{
    struct iwx_rx_ring *ring = &sc->rxq;
    struct iwx_rx_data *data = &ring->data[idx];
    mbuf_t m = iwx_take_rx_buffer(*ring, size);
    if (!m)
        m = getController()->allocatePacket(size);
    if (m == NULL) {
        XYLog("could not allocate RX mbuf\n");
        return ENOMEM;
    }
    IOPhysicalSegment segment;
    if (bus_dmamap_packet(data->map, m, &segment, 1, true) != 1) {
        mbuf_freem(m);
        return ENOMEM;
    }
    data->map->dm_segs[0] = segment;
    data->map->dm_nsegs = 1;
    data->m = m;
    return 0;
}

int ItlIwx::
iwx_rxmq_get_signal_strength(struct iwx_softc *sc,
                             struct iwx_rx_mpdu_desc *desc)
{
    int energy_a, energy_b;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        energy_a = desc->v3.energy_a;
        energy_b = desc->v3.energy_b;
    } else {
        energy_a = desc->v1.energy_a;
        energy_b = desc->v1.energy_b;
    }
    energy_a = energy_a ? -energy_a : -256;
    energy_b = energy_b ? -energy_b : -256;
    return MAX(energy_a, energy_b);
}

void ItlIwx::
iwx_rx_rx_phy_cmd(struct iwx_softc *sc, struct iwx_rx_packet *pkt,
                  struct iwx_rx_data *data)
{
    struct iwx_rx_phy_info *phy_info = (struct iwx_rx_phy_info *)pkt->data;

    //    bus_dmamap_sync(sc->sc_dmat, data->map, sizeof(*pkt),
    //        sizeof(*phy_info), BUS_DMASYNC_POSTREAD);

    memcpy(&sc->sc_last_phy_info, phy_info, sizeof(sc->sc_last_phy_info));
}

int ItlIwx::
iwx_ccmp_decap(struct iwx_softc *sc, mbuf_t m, struct ieee80211_node *ni,
    struct ieee80211_rxinfo *rxi, struct ieee80211com *selectedIC)
{
   struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
   struct ieee80211_key *k;
   uint64_t pn, *prsc;

   /* find key for decryption */
   k = ieee80211_get_rxkey(ic, m, ni);
   if (k == NULL ||
       (k->k_cipher != IEEE80211_CIPHER_CCMP &&
        k->k_cipher != IEEE80211_CIPHER_GCMP_256))
       return 1;

   if ((k->k_cipher == IEEE80211_CIPHER_CCMP ?
       ieee80211_ccmp_get_pn(&pn, &prsc, m, k) :
       ieee80211_gcmp_get_pn(&pn, &prsc, m, k)) != 0)
       return 1;
    if (rxi->rxi_rxq)
        prsc = &rxi->rxi_rxq->rsc[rxi->rxi_tid];
    if (rxi->rxi_flags & IEEE80211_RXI_HWDEC_SAME_PN) {
        if (pn < *prsc) {
            ic->ic_stats.is_ccmp_replays++;
            return 1;
        }
    } else if (pn <= *prsc) {
       ic->ic_stats.is_ccmp_replays++;
       return 1;
   }
   /* Last seen packet number is updated in ieee80211_inputm(). */

   /*
    * Some firmware versions strip the MIC, and some don't. It is not
    * clear which of the capability flags could tell us what to expect.
    * For now, keep things simple and just leave the MIC in place if
    * it is present.
    *
    * The IV will be stripped by ieee80211_inputm().
    */
   return 0;
}

/* Called after MMIE selection and hardware MIC validation. */
static int
iwx_check_mgmt_replay(struct iwx_softc *sc, mbuf_t m, struct ieee80211_key *key)
{
    const uint8_t *mmie = (const uint8_t *)mbuf_data(m) + mbuf_len(m) -
        ieee80211_cipher_mmie_len(key->k_cipher);
    uint64_t ipn = LE_READ_6(mmie + 4);
    if (ipn <= key->k_mgmt_rsc) {
        sc->sc_ic.ic_stats.is_cmac_replays++;
        return 1;
    }
    key->k_mgmt_rsc = ipn;
    return 0;
}

int ItlIwx::
iwx_rx_hwdecrypt(struct iwx_softc *sc, mbuf_t m, uint32_t rx_pkt_status,
                 struct ieee80211_rxinfo *rxi, struct ieee80211com *selectedIC)
{
    struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    struct ieee80211_frame *wh;
    struct ieee80211_node *ni;
    struct ieee80211_key *key;
    int ret = 0;
    uint8_t type, subtype;
    bool rx_gcmp_256 = false, rx_group_gcmp_256 = false;

    wh = mtod(m, struct ieee80211_frame *);

    type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    if (type == IEEE80211_FC0_TYPE_CTL)
        return 0;

    subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    if (ieee80211_has_qos(wh) && (subtype & IEEE80211_FC0_SUBTYPE_NODATA))
        return 0;

    ni = ieee80211_find_rxnode(ic, wh);
    struct ieee80211_node *security_ni = ieee80211_mld_primary_node(ic, ni);
    rxi->rxi_key_epoch = reinterpret_cast<iwx_node *>(security_ni)->rx_key_epoch;
    if (type == IEEE80211_FC0_TYPE_MGT &&
        subtype == IEEE80211_FC0_SUBTYPE_BEACON &&
        (security_ni->ni_flags & IEEE80211_NODE_BEACON_PROT)) {
        key = ieee80211_get_rxkey(ic, m, ni);
        if (key != NULL) {
            if (!(key->k_flags & IEEE80211_KEY_BIGTK) ||
                key->k_len != ieee80211_cipher_keylen(key->k_cipher) ||
                (rx_pkt_status & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) ==
                    IWX_RX_MPDU_RES_STATUS_SEC_NO_ENC ||
                (rx_pkt_status & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) ==
                    IWX_RX_MPDU_RES_STATUS_SEC_ENC_ERR ||
                !(rx_pkt_status & IWX_RX_MPDU_RES_STATUS_KEY_VALID) ||
                !(rx_pkt_status & IWX_RX_MPDU_RES_STATUS_KEY_PARAM_OK) ||
                !(rx_pkt_status & IWX_RX_MPDU_RES_STATUS_MIC_OK) ||
                (rx_pkt_status & IWX_RX_MPDU_RES_STATUS_MNG_FRAME_REPLAY_ERR)) {
                ret = 1;
                goto out;
            }
            if (iwx_check_mgmt_replay(sc, m, key)) {
                ret = 1;
                goto out;
            }
            rxi->rxi_flags |= IEEE80211_RXI_HWDEC;
        }
    }
    if (sc->sc_use_mld_api && type == IEEE80211_FC0_TYPE_MGT &&
        IEEE80211_IS_MULTICAST(wh->i_addr1) &&
        !(wh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
        (security_ni->ni_flags & IEEE80211_NODE_MFP) &&
        (security_ni->ni_flags & IEEE80211_NODE_RXMGMTPROT) &&
        (subtype == IEEE80211_FC0_SUBTYPE_DISASSOC ||
         subtype == IEEE80211_FC0_SUBTYPE_DEAUTH ||
         subtype == IEEE80211_FC0_SUBTYPE_ACTION) &&
        (security_ni->ni_rsngroupmgmtcipher == IEEE80211_CIPHER_BIP_GMAC_128 ||
         security_ni->ni_rsngroupmgmtcipher == IEEE80211_CIPHER_BIP_GMAC_256)) {
        key = ieee80211_get_rxkey(ic, m, ni);
        if (key == NULL || !(key->k_flags & IEEE80211_KEY_IGTK) ||
            key->k_cipher != security_ni->ni_rsngroupmgmtcipher ||
            key->k_len != ieee80211_cipher_keylen(key->k_cipher) ||
            (rx_pkt_status & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) ==
                IWX_RX_MPDU_RES_STATUS_SEC_NO_ENC ||
            (rx_pkt_status & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) ==
                IWX_RX_MPDU_RES_STATUS_SEC_ENC_ERR ||
            !(rx_pkt_status & IWX_RX_MPDU_RES_STATUS_KEY_VALID) ||
            !(rx_pkt_status & IWX_RX_MPDU_RES_STATUS_KEY_PARAM_OK) ||
            !(rx_pkt_status & IWX_RX_MPDU_RES_STATUS_MIC_OK) ||
            (rx_pkt_status & IWX_RX_MPDU_RES_STATUS_MNG_FRAME_REPLAY_ERR)) {
            ret = 1;
            goto out;
        }
        if (iwx_check_mgmt_replay(sc, m, key)) {
            ret = 1;
            goto out;
        }
        rxi->rxi_flags |= IEEE80211_RXI_HWDEC;
    }
    /* Handle hardware decryption. */
    rx_gcmp_256 = security_ni->ni_rsncipher == IEEE80211_CIPHER_GCMP_256 &&
        (ic->ic_caps & IEEE80211_C_GCMP_256);
    rx_group_gcmp_256 = security_ni->ni_rsngroupcipher ==
        IEEE80211_CIPHER_GCMP_256 && (ic->ic_caps & IEEE80211_C_GCMP_256);
    if (type != IEEE80211_FC0_TYPE_CTL &&
        (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
        (security_ni->ni_flags & IEEE80211_NODE_RXPROT) &&
        ((!IEEE80211_IS_MULTICAST(wh->i_addr1) &&
          (security_ni->ni_rsncipher == IEEE80211_CIPHER_CCMP ||
           rx_gcmp_256)) ||
         (IEEE80211_IS_MULTICAST(wh->i_addr1) &&
          (security_ni->ni_rsngroupcipher == IEEE80211_CIPHER_CCMP ||
           rx_group_gcmp_256)))) {
        uint32_t expected_sec =
            ((!IEEE80211_IS_MULTICAST(wh->i_addr1) &&
              security_ni->ni_rsncipher == IEEE80211_CIPHER_GCMP_256) ||
             (IEEE80211_IS_MULTICAST(wh->i_addr1) &&
              security_ni->ni_rsngroupcipher == IEEE80211_CIPHER_GCMP_256)) ?
            (sc->sc_use_mld_api ? IWX_RX_MPDU_RES_STATUS_SEC_GCM_ENC :
             IWX_RX_MPDU_RES_STATUS_SEC_EXT_ENC) :
            IWX_RX_MPDU_RES_STATUS_SEC_CCM_ENC;
        if ((rx_pkt_status & IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) !=
            expected_sec) {
            ic->ic_stats.is_ccmp_dec_errs++;
            ret = 1;
            goto out;
        }
        /* Check whether decryption was successful or not. */
        if ((rx_pkt_status &
             (IWX_RX_MPDU_RES_STATUS_DEC_DONE |
              IWX_RX_MPDU_RES_STATUS_MIC_OK)) !=
            (IWX_RX_MPDU_RES_STATUS_DEC_DONE |
             IWX_RX_MPDU_RES_STATUS_MIC_OK)) {
            ic->ic_stats.is_ccmp_dec_errs++;
            ret = 1;
            goto out;
        }
        rxi->rxi_flags |= IEEE80211_RXI_HWDEC;
    }
out:
    if (ret)
        ifp->netStat->inputErrors++;
    ieee80211_release_node(ic, ni);
    return ret;
}

void ItlIwx::
iwx_rx_frame(struct iwx_softc *sc, mbuf_t m, int chanidx,
             uint32_t rx_pkt_status, int is_shortpre, int rate_n_flags,
             uint32_t device_timestamp, struct ieee80211_rxinfo *rxi,
             struct mbuf_list *ml, struct ieee80211com *selectedIC)
{
    struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
    struct ieee80211_frame *wh;
    struct ieee80211_node *ni;
    struct _ifnet *ifp = IC2IFP(ic);

    if (chanidx < 0 || chanidx >= nitems(ic->ic_channels))
        chanidx = ieee80211_chan2ieee(ic, ic->ic_ibss_chan);

    wh = mtod(m, struct ieee80211_frame *);
    if (ic == &sc->sc_ic && (wh->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION ||
        wh->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION_NOACK))
        recordRxTiming(sc->sc_pcitag, ic, m, rxi->rxi_chan, ItlRxTiming::Clock::Gp2,
                       device_timestamp);
    /*
     * ForbiddenItlwm forwards AWDL management frames from the receive entry
     * point, before net80211 makes station/BSS decisions. The generic vendor
     * action branch is gated by station state; discovery must survive while
     * the infrastructure station is absent or changing.
     */
    if (ic == &sc->sc_ic && ic->ic_awdl_action_handler &&
        ic->ic_opmode == IEEE80211_M_STA &&
        !mbuf_next(m) && mbuf_len(m) >= sizeof(struct ieee80211_frame)) {
        const uint8_t type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
        const uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
        const size_t hdrlen = ieee80211_get_hdrlen(wh);
        if (type == IEEE80211_FC0_TYPE_MGT &&
            (subtype == IEEE80211_FC0_SUBTYPE_ACTION ||
             subtype == IEEE80211_FC0_SUBTYPE_ACTION_NOACK) &&
            !(wh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
            IEEE80211_ADDR_EQ(wh->i_addr3, itlAWDLBssid(ic)) &&
            mbuf_len(m) > hdrlen &&
            mtod(m, const uint8_t *)[hdrlen] == IEEE80211_CATEG_VENDOR &&
            (*ic->ic_awdl_action_handler)(ic, m, rxi)) {
            mbuf_freem(m);
            return;
        }
    }
    ni = ieee80211_find_rxnode(ic, wh);
    if ((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA &&
        !IEEE80211_IS_MULTICAST(wh->i_addr1)) {
        auto *owner = reinterpret_cast<iwx_node *>(ieee80211_mld_primary_node(ic, ni));
        const unsigned tid = ieee80211_has_qos(wh) ? ieee80211_get_qos(wh) & IEEE80211_QOS_TID : 0;
        // A PTK may have been replaced while this MPDU was waiting for NSSN.
        if (((rxi->rxi_flags & IEEE80211_RXI_HWDEC) && rxi->rxi_key_epoch != owner->rx_key_epoch) ||
            (rxi->rxi_queue && tid >= IWX_MAX_TID_COUNT)) {
            mbuf_freem(m);
            ieee80211_release_node(ic, ni);
            return;
        }
        if (rxi->rxi_queue) {
            rxi->rxi_tid = tid;
            rxi->rxi_rxq = &owner->rss[rxi->rxi_queue - 1];
        }
    }
    if ((rxi->rxi_flags & IEEE80211_RXI_HWDEC) &&
        (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
        iwx_ccmp_decap(sc, m, ni, rxi, ic) != 0) {
        ifp->netStat->inputErrors++;
        mbuf_freem(m);
        ieee80211_release_node(ic, ni);
        return;
    }

#if NBPFILTER > 0
    if (sc->sc_drvbpf != NULL) {
        struct iwx_rx_radiotap_header *tap = &sc->sc_rxtap;
        uint16_t chan_flags;

        tap->wr_flags = 0;
        if (is_shortpre)
            tap->wr_flags |= IEEE80211_RADIOTAP_F_SHORTPRE;
        tap->wr_chan_freq =
        htole16(ic->ic_channels[chanidx].ic_freq);
        chan_flags = ic->ic_channels[chanidx].ic_flags;
        if (ic->ic_curmode != IEEE80211_MODE_11N)
            chan_flags &= ~IEEE80211_CHAN_HT;
        tap->wr_chan_flags = htole16(chan_flags);
        tap->wr_dbm_antsignal = (int8_t)rxi->rxi_rssi;
        tap->wr_dbm_antnoise = (int8_t)getBSSNoise(&ic->ic_channels[chanidx]);
        tap->wr_tsft = device_timestamp;
        if (rate_n_flags & IWX_RATE_MCS_HT_MSK) {
            uint8_t mcs = (rate_n_flags &
                           (IWX_RATE_HT_MCS_RATE_CODE_MSK |
                            IWX_RATE_HT_MCS_NSS_MSK));
            tap->wr_rate = (0x80 | mcs);
        } else {
            uint8_t rate = (rate_n_flags &
                            IWX_RATE_LEGACY_RATE_MSK);
            switch (rate) {
                    /* CCK rates. */
                case  10: tap->wr_rate =   2; break;
                case  20: tap->wr_rate =   4; break;
                case  55: tap->wr_rate =  11; break;
                case 110: tap->wr_rate =  22; break;
                    /* OFDM rates. */
                case 0xd: tap->wr_rate =  12; break;
                case 0xf: tap->wr_rate =  18; break;
                case 0x5: tap->wr_rate =  24; break;
                case 0x7: tap->wr_rate =  36; break;
                case 0x9: tap->wr_rate =  48; break;
                case 0xb: tap->wr_rate =  72; break;
                case 0x1: tap->wr_rate =  96; break;
                case 0x3: tap->wr_rate = 108; break;
                    /* Unknown rate: should not happen. */
                default:  tap->wr_rate =   0;
            }
        }

        bpf_mtap_hdr(sc->sc_drvbpf, tap, sc->sc_rxtap_len,
                     m, BPF_DIRECTION_IN);
    }
#endif
    if (ic == sc->sc_sap.stack) {
        struct mbuf_list sapml = MBUF_LIST_INITIALIZER();
        ieee80211_inputm(IC2IFP(ic), m, ni, rxi, &sapml);
        mbuf_t packet;
        while ((packet = ml_dequeue(&sapml)) != nullptr)
            if (!sc->sc_sap.config.receiveFrame(sc->sc_sap.config.receiveTarget,
                    packet)) {
                if (IC2IFP(ic)->netStat)
                    IC2IFP(ic)->netStat->inputErrors++;
                mbuf_freem(packet);
            }
    } else {
        ieee80211_inputm(IC2IFP(ic), m, ni, rxi, ml);
    }
    ieee80211_release_node(ic, ni);
}

void ItlIwx::
iwx_flip_address(uint8_t *addr)
{
    int i;
    uint8_t mac_addr[ETHER_ADDR_LEN];

    for (i = 0; i < ETHER_ADDR_LEN; i++)
        mac_addr[i] = addr[ETHER_ADDR_LEN - i - 1];
    IEEE80211_ADDR_COPY(addr, mac_addr);
}

/*
 * Drop duplicate 802.11 retransmissions
 * (IEEE 802.11-2012: 9.3.2.10 "Duplicate detection and recovery")
 * and handle pseudo-duplicate frames which result from deaggregation
 * of A-MSDU frames in hardware.
 */
int ItlIwx::
iwx_detect_duplicate(struct iwx_softc *sc, mbuf_t m,
    struct iwx_rx_mpdu_desc *desc, struct ieee80211_rxinfo *rxi)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    struct iwx_rxq_dup_data *dup_data = &in->dup_data[rxi->rxi_queue];
    uint8_t tid = IWX_MAX_TID_COUNT, subframe_idx;
    struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);
    uint8_t type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    int hasqos = ieee80211_has_qos(wh);
    uint16_t seq;

    if (type == IEEE80211_FC0_TYPE_CTL ||
        (hasqos && (subtype & IEEE80211_FC0_SUBTYPE_NODATA)) ||
        IEEE80211_IS_MULTICAST(wh->i_addr1))
        return 0;

    if (hasqos) {
        tid = (ieee80211_get_qos(wh) & IEEE80211_QOS_TID);
        if (tid >= IWX_MAX_TID_COUNT)
            return 1;
    }

    /* If this wasn't a part of an A-MSDU the sub-frame index will be 0 */
    subframe_idx = desc->amsdu_info &
        IWX_RX_MPDU_AMSDU_SUBFRAME_IDX_MASK;

    if (subframe_idx && !(desc->mac_flags2 & IWX_RX_MPDU_MFLG2_AMSDU))
        return 1;
    seq = letoh16(*(u_int16_t *)wh->i_seq);
    if ((wh->i_fc[1] & IEEE80211_FC1_RETRY) &&
        dup_data->last_seq[tid] == seq &&
        dup_data->last_sub_frame[tid] >= subframe_idx) {
        ic->ic_stats.is_rx_dup++;
        return 1;
    }

    /*
     * Allow the same frame sequence number for all A-MSDU subframes
     * following the first subframe.
     * Otherwise these subframes would be discarded as replays.
     */
    if (dup_data->last_seq[tid] == seq &&
        subframe_idx > dup_data->last_sub_frame[tid] &&
        (desc->mac_flags2 & IWX_RX_MPDU_MFLG2_AMSDU)) {
        rxi->rxi_flags |= IEEE80211_RXI_SAME_SEQ | IEEE80211_RXI_HWDEC_SAME_PN;
    }

    dup_data->last_seq[tid] = seq;
    dup_data->last_sub_frame[tid] = subframe_idx;

    return 0;
}

/*
 * Returns true if sn2 - buffer_size < sn1 < sn2.
 * To be used only in order to compare reorder buffer head with NSSN.
 * We fully trust NSSN unless it is behind us due to reorder timeout.
 * Reorder timeout can only bring us up to buffer_size SNs ahead of NSSN.
 */
int ItlIwx::
iwx_is_sn_less(uint16_t sn1, uint16_t sn2, uint16_t buffer_size)
{
    return SEQ_LT(sn1, sn2) && !SEQ_LT(sn1, sn2 - buffer_size);
}

void ItlIwx::
iwx_release_frames(struct iwx_softc *sc, struct ieee80211_node *ni,
    struct iwx_rxba_data *rxba, struct iwx_reorder_buffer *reorder_buf,
    uint16_t nssn, struct mbuf_list *ml)
{
    if (reorder_buf->removed || !reorder_buf->buf_size)
        return;
    const uint32_t epoch = rxba->epoch;
    struct iwx_reorder_buf_entry *entries = reorder_buf->slots;
    uint16_t ssn = reorder_buf->head_sn;
    const int generation = sc->sc_generation;
    const uint8_t baid = rxba->baid;

    /* ignore nssn smaller than head sn - this can happen due to timeout */
    if (iwx_is_sn_less(nssn, ssn, reorder_buf->buf_size))
        goto set_timer;

    // A quiet RSS queue can advance by more than one window between releases.
    while (reorder_buf->num_stored && SEQ_LT(ssn, nssn)) {
        int index = ssn & reorder_buf->slot_mask;
        mbuf_t m;
        int chanidx, is_shortpre;
        uint32_t rx_pkt_status, rate_n_flags, device_timestamp;
        struct ieee80211_rxinfo rxi;

        /* This data is the same for all A-MSDU subframes. */
        chanidx = entries[index].chanidx;
        rx_pkt_status = entries[index].rx_pkt_status;
        is_shortpre = entries[index].is_shortpre;
        rate_n_flags = entries[index].rate_n_flags;
        device_timestamp = entries[index].device_timestamp;
        rxi = entries[index].rxi;

        /*
         * Empty the list. Will have more than one frame for A-MSDU.
         * Empty list is valid as well since nssn indicates frames were
         * received.
         */
        while ((m = ml_dequeue(&entries[index].frames)) != NULL) {
            iwx_rx_frame(sc, m, chanidx, rx_pkt_status, is_shortpre,
                rate_n_flags, device_timestamp, &rxi, ml);
            if (generation != sc->sc_generation || rxba->baid != baid ||
                rxba->epoch != epoch || reorder_buf->removed)
                return;
            reorder_buf->num_stored--;
            // Split A-MSDUs share a sequence number but have distinct RX identities.
            ++rxi.rxi_subframe;

            /*
             * Allow the same frame sequence number and CCMP PN for
             * all A-MSDU subframes following the first subframe.
             * Otherwise they would be discarded as replays.
             */
            rxi.rxi_flags |= IEEE80211_RXI_SAME_SEQ;
            rxi.rxi_flags |= IEEE80211_RXI_HWDEC_SAME_PN;
        }

        ssn = (ssn + 1) & 0xfff;
    }
    reorder_buf->head_sn = nssn;

set_timer:
    if (reorder_buf->num_stored && !reorder_buf->removed) {
        // New frames must not postpone a gap that is already being timed.
        if (!timeout_pending(&reorder_buf->reorder_timer))
            timeout_add_usec(&reorder_buf->reorder_timer, iwx_rx_reorder_timeout_us(sc, rxba));
    } else
        timeout_del(&reorder_buf->reorder_timer);
}

int ItlIwx::
iwx_oldsn_workaround(struct iwx_softc *sc, struct ieee80211_node *ni, int tid,
    struct iwx_reorder_buffer *buffer, uint32_t reorder_data, uint32_t gp2)
{
    struct ieee80211com *ic = &sc->sc_ic;

    if (gp2 != buffer->consec_oldsn_ampdu_gp2) {
        /* we have a new (A-)MPDU ... */

        /*
         * reset counter to 0 if we didn't have any oldsn in
         * the last A-MPDU (as detected by GP2 being identical)
         */
        if (!buffer->consec_oldsn_prev_drop)
            buffer->consec_oldsn_drops = 0;

        /* either way, update our tracking state */
        buffer->consec_oldsn_ampdu_gp2 = gp2;
    } else if (buffer->consec_oldsn_prev_drop) {
        /*
         * tracking state didn't change, and we had an old SN
         * indication before - do nothing in this case, we
         * already noted this one down and are waiting for the
         * next A-MPDU (by GP2)
         */
        return 0;
    }

    /* return unless this MPDU has old SN */
    if (!(reorder_data & IWX_RX_MPDU_REORDER_BA_OLD_SN))
        return 0;

    /* update state */
    buffer->consec_oldsn_prev_drop = 1;
    buffer->consec_oldsn_drops++;

    /* if limit is reached, send del BA and reset state */
    if (buffer->consec_oldsn_drops == IWX_AMPDU_CONSEC_DROPS_DELBA) {
        XYLog("reached %d old SN frames, stopping BA session on TID %d\n",
              IWX_AMPDU_CONSEC_DROPS_DELBA, tid);
        ieee80211_delba_request(ic, ni, IEEE80211_REASON_UNSPECIFIED,
            0, tid);
        buffer->consec_oldsn_prev_drop = 0;
        buffer->consec_oldsn_drops = 0;
        return 1;
    }

    return 0;
}

/*
 * Handle re-ordering of frames which were de-aggregated in hardware.
 * Returns 1 if the MPDU was consumed (buffered or dropped).
 * Returns 0 if the MPDU should be passed to upper layer.
 */
int ItlIwx::
iwx_rx_reorder(struct iwx_softc *sc, mbuf_t m, int chanidx,
    struct iwx_rx_mpdu_desc *desc, int is_shortpre, int rate_n_flags,
    uint32_t device_timestamp, struct ieee80211_rxinfo *rxi,
    struct mbuf_list *ml)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_frame *wh;
    struct ieee80211_node *ni;
    struct iwx_rxba_data *rxba;
    struct iwx_reorder_buffer *buffer;
    uint32_t reorder_data = le32toh(desc->reorder_data);
    int is_amsdu = (desc->mac_flags2 & IWX_RX_MPDU_MFLG2_AMSDU);
    int last_subframe =
        (desc->amsdu_info & IWX_RX_MPDU_AMSDU_LAST_SUBFRAME);
    uint8_t tid;
    uint8_t subframe_idx = (desc->amsdu_info &
        IWX_RX_MPDU_AMSDU_SUBFRAME_IDX_MASK);
    struct iwx_reorder_buf_entry *entries;
    int index;
    uint16_t nssn, sn;
    uint8_t baid, type, subtype;
    int hasqos;

    wh = mtod(m, struct ieee80211_frame *);
    hasqos = ieee80211_has_qos(wh);
    tid = hasqos ? ieee80211_get_qos(wh) & IEEE80211_QOS_TID : 0;

    type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;

    /*
     * We are only interested in Block Ack requests and unicast QoS data.
     */
    if (IEEE80211_IS_MULTICAST(wh->i_addr1))
        return 0;
    if (hasqos) {
        if (subtype & IEEE80211_FC0_SUBTYPE_NODATA)
            return 0;
    } else {
        // MLD advances the receive window from the firmware BAR notification.
        if (sc->sc_use_mld_api || type != IEEE80211_FC0_TYPE_CTL ||
            subtype != IEEE80211_FC0_SUBTYPE_BAR)
            return 0;
    }

    baid = (reorder_data & IWX_RX_MPDU_REORDER_BAID_MASK) >>
    IWX_RX_MPDU_REORDER_BAID_SHIFT;
    if (baid == IWX_RX_REORDER_DATA_INVALID_BAID ||
        baid >= nitems(sc->sc_rxba_data)) {
        // AWDL unicast bypasses net80211's ordinary unknown-BA handling.
        if ((sc->sc_use_mld_api || (iwx_awdl_legacy_ba_enabled() && iwx_awdl_listener_is_up(sc))) &&
            hasqos && type == IEEE80211_FC0_TYPE_DATA &&
            (ieee80211_get_qos(wh) & IEEE80211_QOS_ACK_POLICY_MASK) == IEEE80211_QOS_ACK_POLICY_BA &&
            IEEE80211_ADDR_EQ(wh->i_addr1, ic->ic_awdl_addr))
            iwx_awdl_missing_ba(sc, wh->i_addr2, tid);
        return 0;
    }

    rxba = &sc->sc_rxba_data[baid];
    if (rxi->rxi_queue >= rxba->queue_count || tid != rxba->tid ||
        rxba->sta_mask == 0)
        return 0;
    const uint32_t awdlStations = (1U << IWX_AWDL_PEER_STA_ID) |
        (((1U << nitems(sc->sc_awdl_secondary)) - 1) << IWX_AWDL_SECONDARY_STA_ID);
    const bool awdlBa = sc->sc_use_mld_api ? (rxba->sta_mask & awdlStations) != 0 :
        rxba->sta_mask != (1U << IWX_STATION_ID);
    if (awdlBa) {
        if (!IEEE80211_ADDR_EQ(wh->i_addr1, ic->ic_awdl_addr))
            return 0;
        if (sc->sc_use_mld_api) {
            const uint8_t sta = iwx_awdl_peer_station(sc, wh->i_addr2);
            if (sta == 0xff || rxba->sta_mask != (1U << sta))
                return 0;
        } else {
            const auto *peer = iwx_legacy_peer_find(sc, wh->i_addr2);
            if (!peer || !peer->legacy_ba_peer_added || rxba->sta_mask != (1U << peer->station))
                return 0;
        }
    }

    if (rxba->timeout != 0)
        getmicrouptime(&rxba->last_rx);

    /* Bypass A-MPDU re-ordering in net80211. */
    rxi->rxi_flags |= IEEE80211_RXI_AMPDU_DONE;

    nssn = reorder_data & IWX_RX_MPDU_REORDER_NSSN_MASK;
    sn = (reorder_data & IWX_RX_MPDU_REORDER_SN_MASK) >>
        IWX_RX_MPDU_REORDER_SN_SHIFT;

    buffer = iwx_rx_window(rxba, rxi->rxi_queue);
    entries = buffer->slots;

    if (!buffer->valid) {
        if (reorder_data & IWX_RX_MPDU_REORDER_BA_OLD_SN)
            return 0;
        buffer->valid = 1;
    }

    ni = ieee80211_find_rxnode(ic, wh);
    if (type == IEEE80211_FC0_TYPE_CTL &&
        subtype == IEEE80211_FC0_SUBTYPE_BAR) {
        iwx_release_frames(sc, ni, rxba, buffer, nssn, ml);
        goto drop;
    }

    if ((le32toh(desc->status) & IWX_RX_MPDU_RES_STATUS_DUPLICATE) ||
        (rxba->queue_count > 1 && (reorder_data & IWX_RX_MPDU_REORDER_BA_OLD_SN)))
        goto drop;

    // Other traffic on the same TID can advance NSSN while this queue is idle.
    if (rxba->queue_count > 1 && !buffer->num_stored && SEQ_LT(sn, nssn)) {
        if (!is_amsdu || last_subframe)
            buffer->head_sn = nssn;
        ieee80211_release_node(ic, ni);
        return 0;
    }

    /*
     * If there was a significant jump in the nssn - adjust.
     * If the SN is smaller than the NSSN it might need to first go into
     * the reorder buffer, in which case we just release up to it and the
     * rest of the function will take care of storing it and releasing up to
     * the nssn.
     */
    if (!iwx_is_sn_less(nssn, buffer->head_sn + buffer->buf_size,
        buffer->buf_size) ||
        !SEQ_LT(sn, buffer->head_sn + buffer->buf_size)) {
        uint16_t min_sn = SEQ_LT(sn, nssn) ? sn : nssn;
        ic->ic_stats.is_ht_rx_frame_above_ba_winend++;
        const uint32_t epoch = rxba->epoch;
        iwx_release_frames(sc, ni, rxba, buffer, min_sn, ml);
        if (rxba->epoch != epoch)
            goto drop;
    }

    if (!awdlBa &&
        iwx_oldsn_workaround(sc, ni, tid, buffer, reorder_data,
        device_timestamp)) {
         /* BA session will be torn down. */
        ic->ic_stats.is_ht_rx_ba_window_jump++;
        goto drop;

    }

    /* drop any outdated packets */
    if (SEQ_LT(sn, buffer->head_sn)) {
        ic->ic_stats.is_ht_rx_frame_below_ba_winstart++;
        goto drop;
    }

    /* release immediately if allowed by nssn and no stored frames */
    if (!buffer->num_stored && SEQ_LT(sn, nssn)) {
        if (iwx_is_sn_less(buffer->head_sn, nssn, buffer->buf_size) &&
           (!is_amsdu || last_subframe))
            buffer->head_sn = nssn;
        ieee80211_release_node(ic, ni);
        return 0;
    }

    /*
     * release immediately if there are no stored frames, and the sn is
     * equal to the head.
     * This can happen due to reorder timer, where NSSN is behind head_sn.
     * When we released everything, and we got the next frame in the
     * sequence, according to the NSSN we can't release immediately,
     * while technically there is no hole and we can move forward.
     */
    if (!buffer->num_stored && sn == buffer->head_sn) {
        if (!is_amsdu || last_subframe)
            buffer->head_sn = (buffer->head_sn + 1) & 0xfff;
        ieee80211_release_node(ic, ni);
        return 0;
    }

    index = sn & buffer->slot_mask;

    /*
     * Check if we already stored this frame
     * As AMSDU is either received or not as whole, logic is simple:
     * If we have frames in that position in the buffer and the last frame
     * originated from AMSDU had a different SN then it is a retransmission.
     * If it is the same SN then if the subframe index is incrementing it
     * is the same AMSDU - otherwise it is a retransmission.
     */
    if (!ml_empty(&entries[index].frames)) {
        if (!is_amsdu) {
            ic->ic_stats.is_ht_rx_ba_no_buf++;
            goto drop;
        } else if (sn != buffer->last_amsdu ||
            buffer->last_sub_index >= subframe_idx) {
            ic->ic_stats.is_ht_rx_ba_no_buf++;
            goto drop;
        }
    } else {
        /* This data is the same for all A-MSDU subframes. */
        entries[index].rx_pkt_status = le32toh(desc->status);
        entries[index].chanidx = chanidx;
        entries[index].is_shortpre = is_shortpre;
        entries[index].rate_n_flags = rate_n_flags;
        entries[index].device_timestamp = device_timestamp;
        memcpy(&entries[index].rxi, rxi, sizeof(entries[index].rxi));
        getmicrouptime(&entries[index].reorder_time);
    }

    /* put in reorder buffer */
    ml_enqueue(&entries[index].frames, m);
    buffer->num_stored++;

    if (is_amsdu) {
        buffer->last_amsdu = sn;
        buffer->last_sub_index = subframe_idx;
    }

    /*
     * We cannot trust NSSN for AMSDU sub-frames that are not the last.
     * The reason is that NSSN advances on the first sub-frame, and may
     * cause the reorder buffer to advance before all the sub-frames arrive.
     * Example: reorder buffer contains SN 0 & 2, and we receive AMSDU with
     * SN 1. NSSN for first sub frame will be 3 with the result of driver
     * releasing SN 0,1, 2. When sub-frame 1 arrives - reorder buffer is
     * already ahead and it will be dropped.
     * If the last sub-frame is not on this queue - we will get frame
     * release notification with up to date NSSN.
     */
    if (!is_amsdu || last_subframe)
        iwx_release_frames(sc, ni, rxba, buffer, nssn, ml);
    else {
        if (rxba->queue_count > 1 && buffer->num_stored == 1)
            buffer->head_sn = nssn;
        if (!timeout_pending(&buffer->reorder_timer))
            timeout_add_usec(&buffer->reorder_timer, iwx_rx_reorder_timeout_us(sc, rxba));
    }

    ieee80211_release_node(ic, ni);
    return 1;

drop:
    mbuf_freem(m);
    ieee80211_release_node(ic, ni);
    return 1;
}

static void
iwx_trace_hotspot_rx(struct iwx_softc *sc, struct iwx_rx_mpdu_desc *desc,
    size_t desc_size, size_t packet_len)
{
    if (!sc->sc_pcitag->getProperty("AirportItlwm-HotspotScanRequest"))
        return;
    const uint8_t channel = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
        desc->v3.channel : desc->v1.channel;
    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_BAND_IN_RX_DATA) &&
        ((desc->mac_phy_idx & IWX_RX_MPDU_BAND_MASK) >> IWX_RX_MPDU_BAND_POS) != IWX_PHY_BAND_5)
        return;
    const size_t length = le16toh(desc->mpdu_len);
    if (channel != 149 || length < sizeof(struct ieee80211_frame) + 2 ||
        length > packet_len - desc_size)
        return;
    auto frame = reinterpret_cast<uint8_t *>(desc) + desc_size;
    auto wh = reinterpret_cast<struct ieee80211_frame *>(frame);
    const uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    if ((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) != IEEE80211_FC0_TYPE_MGT ||
        (subtype != IEEE80211_FC0_SUBTYPE_BEACON &&
         subtype != IEEE80211_FC0_SUBTYPE_PROBE_RESP &&
#if defined(AIRPORT_WCL) && defined(DEBUG)
         subtype != IEEE80211_FC0_SUBTYPE_ASSOC_RESP &&
         subtype != IEEE80211_FC0_SUBTYPE_REASSOC_RESP &&
         (subtype != IEEE80211_FC0_SUBTYPE_ACTION ||
          !sc->sc_ic.ic_bss || !IEEE80211_ADDR_EQ(wh->i_addr3, sc->sc_ic.ic_bss->ni_bssid)) &&
#endif
         subtype != IEEE80211_FC0_SUBTYPE_DISASSOC &&
         subtype != IEEE80211_FC0_SUBTYPE_DEAUTH))
        return;
    auto records = OSDynamicCast(OSDictionary,
        sc->sc_pcitag->getProperty("AirportItlwm-HotspotRx149"));
    if (!records) {
        records = OSDictionary::withCapacity(128);
        if (!records)
            return;
        sc->sc_pcitag->setProperty("AirportItlwm-HotspotRx149", records);
        records->release();
    }
    char key[40];
    snprintf(key, sizeof(key), "%02x%02x%02x%02x%02x%02x-%02x-%08x",
        wh->i_addr3[0], wh->i_addr3[1], wh->i_addr3[2], wh->i_addr3[3],
        wh->i_addr3[4], wh->i_addr3[5], subtype, le32toh(desc->status));
    // Preserve the first frame of each BSSID/subtype/status across firmware recovery.
    if (records->getObject(key) || records->getCount() >= 128)
        return;
    auto record = OSDictionary::withCapacity(8);
    if (!record)
        return;
    auto bytes = [&](const char *name, const void *data, unsigned size) {
        auto value = OSData::withBytes(data, size);
        if (value) {
            record->setObject(name, value);
            value->release();
        }
    };
    bytes("Frame", frame, (unsigned)length);
    bytes("RxDescriptor", desc, (unsigned)desc_size);
    bytes("BSSID", wh->i_addr3, 6);
    struct timeval now;
    getmicrouptime(&now);
    char state[144];
    snprintf(state, sizeof(state), "uptime_us=%llu gen=%d channel=149 subtype=0x%x status=0x%x",
        (unsigned long long)now.tv_sec * 1000000 + now.tv_usec, sc->sc_generation, subtype,
        le32toh(desc->status));
    auto text = OSString::withCString(state);
    if (text) {
        record->setObject("State", text);
        text->release();
    }
    auto request = sc->sc_pcitag->getProperty("AirportItlwm-HotspotScanState");
    if (request)
        record->setObject("ScanState", request);
    const unsigned fixed = subtype == IEEE80211_FC0_SUBTYPE_ASSOC_RESP ||
        subtype == IEEE80211_FC0_SUBTYPE_REASSOC_RESP ? 6 : 12;
    size_t offset = sizeof(struct ieee80211_frame) + fixed +
        ((desc->mac_flags2 & IWX_RX_MPDU_MFLG2_PAD) ? 2 : 0);
    const unsigned trailer = (desc->mac_flags1 & IWX_RX_MPDU_MFLG1_MIC_CRC_LEN_MASK) >>
        IWX_RX_MPDU_MFLG1_MIC_CRC_LEN_SHIFT;
    const size_t end = length >= trailer ? length - trailer : 0;
    if (subtype == IEEE80211_FC0_SUBTYPE_DISASSOC || subtype == IEEE80211_FC0_SUBTYPE_DEAUTH ||
        subtype == IEEE80211_FC0_SUBTYPE_ACTION)
        offset = end;
    auto apple = OSDictionary::withCapacity(4);
    while (offset + 2 <= end) {
        const size_t size = size_t(frame[offset + 1]) + 2;
        if (size > end - offset)
            break;
        if (frame[offset] == IEEE80211_ELEMID_SSID)
            bytes("SSID", frame + offset + 2, (unsigned)size - 2);
        if (apple && frame[offset] == IEEE80211_ELEMID_VENDOR && size >= 5 &&
            frame[offset + 2] == 0 &&
            ((frame[offset + 3] == 0x17 && frame[offset + 4] == 0xf2) ||
             (frame[offset + 3] == 0x03 && frame[offset + 4] == 0x93))) {
            char ieKey[16];
            snprintf(ieKey, sizeof(ieKey), "%u", (unsigned)offset);
            auto value = OSData::withBytes(frame + offset, (unsigned)size);
            if (value) {
                apple->setObject(ieKey, value);
                value->release();
            }
        }
        offset += size;
    }
    if (apple) {
        record->setObject("AppleIE", apple);
        apple->release();
    }
    auto updated = OSDictionary::withDictionary(records);
    if (updated) {
        updated->setObject(key, record);
        sc->sc_pcitag->setProperty("AirportItlwm-HotspotRx149", updated);
        updated->release();
    }
    record->release();
}

enum : unsigned {
    IWX_AWDL_RX_UNICAST = 1 << 0,
    IWX_AWDL_RX_GROUP_DATA = 1 << 1,
    IWX_AWDL_RX_CLEAR_GROUP_SYNC = 1 << 2,
};

unsigned
iwx_awdl_rx_mpdu(struct iwx_softc *sc, const void *pktdata, size_t packet_len)
{
    struct ieee80211com *ic = &sc->sc_ic;
    const size_t desc_size = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
        sizeof(struct iwx_rx_mpdu_desc) : IWX_RX_DESC_SIZE_V1;
    if (!ic->ic_awdl_addr_gen || packet_len < desc_size)
        return 0;
    const auto *desc = static_cast<const struct iwx_rx_mpdu_desc *>(pktdata);
    unsigned flags = 0;
    const uint16_t mpdu_len = le16toh(desc->mpdu_len);
    if (mpdu_len < sizeof(struct ieee80211_frame) || mpdu_len > packet_len - desc_size)
        return 0;

    const struct ieee80211_frame *awh =
        (const struct ieee80211_frame *)((const uint8_t *)pktdata + desc_size);
    const unsigned padding = (desc->mac_flags2 & IWX_RX_MPDU_MFLG2_PAD) ? 2 : 0;
    if (ic->ic_awdl_ty89 && awh->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION)
        __sync_fetch_and_add(&ic->ic_awdl_ty_action, 1);
    const auto group = itlAWDLClassifyGroupRx(ic, awh, mpdu_len, padding);
    const uint8_t channel = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
        desc->v3.channel : desc->v1.channel;
    // A coexisting AUX ROC runs while the IBSS listener remains up.
    bool onRoc = iwx_awdl_roc_running(sc) && channel == sc->sc_p2p_roc_chan;
    if (onRoc && isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_BAND_IN_RX_DATA)) {
        const uint8_t rxBand = (desc->mac_phy_idx & IWX_RX_MPDU_BAND_MASK) >>
            IWX_RX_MPDU_BAND_POS;
        // AWDL listen channels use the 2.4/5 GHz channel table entries.
        const uint8_t listenBand = channel > 14 ? IWX_PHY_BAND_5 : IWX_PHY_BAND_24;
        onRoc = rxBand == listenBand;
    }
    itlAWDLCountGroupRx(ic, group, onRoc);
    if (group == ItlAWDLGroupRx::Data)
        flags |= IWX_AWDL_RX_GROUP_DATA;
    if (IEEE80211_ADDR_EQ(awh->i_addr1, ic->ic_awdl_addr)) {
        uint8_t at = awh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
        flags |= IWX_AWDL_RX_UNICAST;
        if (at == IEEE80211_FC0_TYPE_DATA)
            ic->ic_awdl_fw_uc_data++;
        else
            ic->ic_awdl_fw_uc_mgmt++;
        ic->ic_awdl_fw_uc_last_fc = (uint16_t)(awh->i_fc[0] | (awh->i_fc[1] << 8));
        ic->ic_awdl_fw_uc_last_chan = channel;
        if (!(desc->status & htole32(IWX_RX_MPDU_RES_STATUS_CRC_OK)))
            ic->ic_awdl_fw_uc_badcrc++;
#ifdef DEBUG
        else if (sc->sc_use_mld_api && at == IEEE80211_FC0_TYPE_DATA) {
            // Firmware descriptors, before host reordering or A-MSDU delivery.
            auto &sample = sc->sc_awdl_ba_sample;
            sample.rx_data++;
            if (le16toh(desc->phy_info) & IWX_RX_MPDU_PHY_AMPDU)
                sample.rx_ampdu++;
            const uint32_t baid = (le32toh(desc->reorder_data) & IWX_RX_MPDU_REORDER_BAID_MASK) >>
                IWX_RX_MPDU_REORDER_BAID_SHIFT;
            if (baid < nitems(sc->sc_rxba_data))
                sample.rx_baid++;
            sample.rx_rate = le32toh(desc->v3.rate_n_flags);
        }
#endif
    } else if (IEEE80211_IS_MULTICAST(awh->i_addr1) &&
               (awh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_MGT) {
        const unsigned v = sc->sc_awdl_mc_variant & 3;
        if (iwx_awdl_window_active(sc))
            ic->ic_awdl_fw_mc_mgmt[v]++;
        if (group == ItlAWDLGroupRx::Sync) {
            if (!(awh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
                IEEE80211_ADDR_EQ(awh->i_addr3, itlAWDLBssid(ic)))
                flags |= IWX_AWDL_RX_CLEAR_GROUP_SYNC;
            if (iwx_awdl_window_active(sc))
                ic->ic_awdl_fw_mc_awdl[v]++;
        }
    } else if ((awh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA &&
               !IEEE80211_IS_MULTICAST(awh->i_addr1) &&
               !IEEE80211_ADDR_EQ(awh->i_addr1, ic->ic_myaddr)) {
        ic->ic_awdl_fw_foreign_data++;
    }
    return flags;
}

void ItlIwx::
iwx_rx_mpdu_mq(struct iwx_softc *sc, mbuf_t m, void *pktdata,
               size_t packet_len, unsigned awdl_flags, struct mbuf_list *ml, unsigned rxq)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_rxinfo rxi;
    struct iwx_rx_mpdu_desc *desc;
    uint32_t len, hdrlen, rate_n_flags, device_timestamp;
    int rssi;
    uint8_t chanidx;
    uint16_t phy_info;
    size_t desc_size;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        desc_size = sizeof(struct iwx_rx_mpdu_desc);
    else
        desc_size = IWX_RX_DESC_SIZE_V1;
    if (packet_len < desc_size) {
        IC2IFP(ic)->netStat->inputErrors++;
        mbuf_freem(m);
        return;
    }
    desc = (struct iwx_rx_mpdu_desc *)pktdata;
    iwx_trace_hotspot_rx(sc, desc, desc_size, packet_len);
    bool scanManagement = false;
    if (sc->sc_scan_batch_pending && packet_len - desc_size >= sizeof(struct ieee80211_frame) &&
        le16toh(desc->mpdu_len) >= sizeof(struct ieee80211_frame)) {
        const uint8_t fc = static_cast<const uint8_t *>(pktdata)[desc_size];
        const uint8_t type = fc & (IEEE80211_FC0_TYPE_MASK | IEEE80211_FC0_SUBTYPE_MASK);
        scanManagement = type == (IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_BEACON) ||
            type == (IEEE80211_FC0_TYPE_MGT | IEEE80211_FC0_SUBTYPE_PROBE_RESP);
        if (scanManagement) {
            sc->sc_scan_rx_mgmt++;
            sc->sc_scan_zero_mgmt_streak = 0;
        }
    }

    const bool awdlUc = awdl_flags & IWX_AWDL_RX_UNICAST;
    const bool awdlGroup = awdl_flags & IWX_AWDL_RX_GROUP_DATA;

    if (!(desc->status & htole32(IWX_RX_MPDU_RES_STATUS_CRC_OK)) ||
        !(desc->status & htole32(IWX_RX_MPDU_RES_STATUS_OVERRUN_OK))) {
        if (scanManagement)
            sc->sc_scan_rx_drop[0]++;
        const bool offHomeCrcNoise = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 &&
            (sc->sc_scan_active || iwx_awdl_roc_running(sc) || iwx_awdl_listener_is_up(sc)) &&
            (ic->ic_state != IEEE80211_S_RUN || !ic->ic_bss || !ic->ic_bss->ni_chan ||
             ic->ic_bss->ni_chan == IEEE80211_CHAN_ANYC ||
             desc->v3.channel != ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan));
        mbuf_freem(m);
        if (!offHomeCrcNoise)
            IC2IFP(ic)->netStat->inputErrors++;
        return; /* drop */
    }

    sc->sc_ever_heard_rx = 1;
    sc->sc_flr_auto_disarmed = 0;

    len = le16toh(desc->mpdu_len);
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        /* Allow control frames in monitor mode. */
        if (len < sizeof(struct ieee80211_frame_cts)) {
            ic->ic_stats.is_rx_tooshort++;
            IC2IFP(ic)->netStat->inputErrors++;
            mbuf_freem(m);
            return;
        }
    } else if (len < sizeof(struct ieee80211_frame)) {
        /*
         * ACK/CTS/RTS/BA delivered because the P2P MAC passes control frames
         * (IN_CONTROL_AND_MGMT); they are not receive errors.
         */
        if ((((const uint8_t *)pktdata)[desc_size] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_CTL)
            ic->ic_stats.is_rx_ctl++;
        else {
            ic->ic_stats.is_rx_tooshort++;
            IC2IFP(ic)->netStat->inputErrors++;
        }
        mbuf_freem(m);
        return;
    }
    if (len > packet_len - desc_size) {
        IC2IFP(ic)->netStat->inputErrors++;
        mbuf_freem(m);
        return;
    }

    //    m->m_data = pktdata + sizeof(*desc);
    //    m->m_pkthdr.len = m->m_len = len;
    mbuf_setdata(m, (uint8_t*)pktdata + desc_size, len);
    mbuf_pkthdr_setlen(m, len);
    mbuf_setlen(m, len);

    struct ieee80211_frame *rxwh = mtod(m, struct ieee80211_frame *);
    const bool sapFrame = iwx_rx_ic(sc, rxwh) == sc->sc_sap.stack;
    if (sapFrame)
        ic = sc->sc_sap.stack;

    /* Match iwl_mvm_create_skb: remove the trailer retained by RADA. */
    if (ic->ic_opmode != IEEE80211_M_MONITOR) {
        const unsigned trailer =
            (desc->mac_flags1 & IWX_RX_MPDU_MFLG1_MIC_CRC_LEN_MASK) >>
                IWX_RX_MPDU_MFLG1_MIC_CRC_LEN_SHIFT;
        if (len < ieee80211_get_hdrlen(mtod(m, struct ieee80211_frame *)) + trailer) {
            IC2IFP(ic)->netStat->inputErrors++;
            mbuf_freem(m);
            return;
        }
        mbuf_adj(m, -int(trailer));
        len -= trailer;
    }

    /* Account for padding following the frame header. */
    if (desc->mac_flags2 & IWX_RX_MPDU_MFLG2_PAD) {
        struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);
        int type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
        if (type == IEEE80211_FC0_TYPE_CTL) {
            switch (wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK) {
                case IEEE80211_FC0_SUBTYPE_CTS:
                    hdrlen = sizeof(struct ieee80211_frame_cts);
                    break;
                case IEEE80211_FC0_SUBTYPE_ACK:
                    hdrlen = sizeof(struct ieee80211_frame_ack);
                    break;
                default:
                    hdrlen = sizeof(struct ieee80211_frame_min);
                    break;
            }
        } else
            hdrlen = ieee80211_get_hdrlen(wh);

        if ((le32toh(desc->status) &
             IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK) ==
            IWX_RX_MPDU_RES_STATUS_SEC_CCM_ENC) {
            /* Padding is inserted after the IV. */
            hdrlen += IEEE80211_CCMP_HDRLEN;
        }

        if (hdrlen + 2 > len) {
            IC2IFP(ic)->netStat->inputErrors++;
            mbuf_freem(m);
            return;
        }
        memmove((uint8_t*)mbuf_data(m) + 2, mbuf_data(m), hdrlen);
        mbuf_adj(m, 2);
    }

#ifdef ITL_WFD_IWX
    if (displayRadio && !sapFrame && wfdReceive((const uint8_t *)mbuf_data(m), mbuf_len(m),
            le32toh(desc->status), sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
            desc->v3.channel : desc->v1.channel)) {
        mbuf_freem(m);
        return;
    }
#endif
    if (sc->sc_timing.active && !sapFrame) {
        const auto *frame = static_cast<const uint8_t *>(mbuf_data(m));
        if (frame[0] == IEEE80211_FC0_SUBTYPE_ACTION) {
            const auto *local = awdlUc ? ic->ic_awdl_addr : ic->ic_myaddr;
            sc->sc_timing.record(frame, mbuf_len(m), false, local, sc->sc_generation, iwx_uptime_us());
        }
    }

    memset(&rxi, 0, sizeof(rxi));
    rxi.rxi_queue = rxq;

    /*
     * Hardware de-aggregates A-MSDUs and copies the same MAC header
     * in place for each subframe. But it leaves the 'A-MSDU present'
     * bit set in the frame header. We need to clear this bit ourselves.
     * (XXX This workaround is not required on AX200/AX201 devices that
     * have been tested by me, but it's unclear when this problem was
     * fixed in the hardware. It definitely affects the 9k generation.
     * Leaving this in place for now since some 9k/AX200 hybrids seem
     * to exist that we may eventually add support for.)
     *
     * And we must allow the same CCMP PN for subframes following the
     * first subframe. Otherwise they would be discarded as replays.
     */
    if (desc->mac_flags2 & IWX_RX_MPDU_MFLG2_AMSDU) {
        struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);
        uint8_t subframe_idx = (desc->amsdu_info &
                                IWX_RX_MPDU_AMSDU_SUBFRAME_IDX_MASK);
        rxi.rxi_subframe = subframe_idx;
        if (subframe_idx > 0 && (sapFrame || awdlUc || awdlGroup))
            rxi.rxi_flags |= IEEE80211_RXI_HWDEC_SAME_PN;
        if (ieee80211_has_qos(wh) && ieee80211_has_addr4(wh) &&
            mbuf_len(m) >= sizeof(struct ieee80211_qosframe_addr4)) {
            struct ieee80211_qosframe_addr4 *qwh4 = mtod(m,
                                                         struct ieee80211_qosframe_addr4 *);
            qwh4->i_qos[0] &= htole16(~IEEE80211_QOS_AMSDU);
        } else if (ieee80211_has_qos(wh) &&
                   mbuf_len(m) >= sizeof(struct ieee80211_qosframe)) {
            struct ieee80211_qosframe *qwh = mtod(m,
                                                  struct ieee80211_qosframe *);
            qwh->i_qos[0] &= htole16(~IEEE80211_QOS_AMSDU);
        }
    }

    if (!sapFrame && !awdlUc && !awdlGroup &&
        !(awdl_flags & IWX_AWDL_RX_CLEAR_GROUP_SYNC) &&
        ieee80211_sta_rx_is_foreign_promisc(ic, mtod(m, const struct ieee80211_frame *), len)) {
        if (ic->ic_awdl_ty89 && ic->ic_awdl_addr_gen &&
            mtod(m, const struct ieee80211_frame *)->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION)
            __sync_fetch_and_add(&ic->ic_awdl_ty_foreign_action, 1);
        ic->ic_stats.is_rx_mgtdiscard++;
        mbuf_freem(m);
        return;
    }

    /*
     * Verify decryption before duplicate detection. The latter uses
     * the TID supplied in QoS frame headers and this TID is implicitly
     * verified as part of the CCMP nonce.
     */
    // AWDL discovery uses unprotected vendor actions outside the AP's PMF context.
    const uint32_t rxStatus = le32toh(desc->status);
    if ((!sapFrame && !awdlUc && !awdlGroup &&
            !(awdl_flags & IWX_AWDL_RX_CLEAR_GROUP_SYNC) &&
            iwx_rx_hwdecrypt(sc, m, rxStatus, &rxi)) ||
        (sapFrame && iwx_rx_hwdecrypt(sc, m, rxStatus, &rxi, ic))) {
        if (scanManagement)
            sc->sc_scan_rx_drop[1]++;
        mbuf_freem(m);
        return;
    }

    /*
     * The duplicate cache belongs to the station's AP; frames for awdl0 come
     * from other transmitters, so their sequence numbers must not be checked
     * against it.
     */
    if (!sapFrame && !awdlUc && !awdlGroup &&
        iwx_detect_duplicate(sc, m, desc, &rxi)) {
        if (scanManagement)
            sc->sc_scan_rx_drop[2]++;
        mbuf_freem(m);
        return;
    }

    rssi = iwx_rxmq_get_signal_strength(sc, desc);
    rssi = (0 - IWX_MIN_DBM) + rssi;    /* normalize */
    rssi = MIN(rssi, ic->ic_max_rssi);    /* clip to max. 100% */

    rxi.rxi_rssi = rssi;

    phy_info = le16toh(desc->phy_info);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        rate_n_flags = le32toh(desc->v3.rate_n_flags);
        uint8_t channel_number = desc->v3.channel;
        uint32_t band = channel_number > 14 ? IEEE80211_CHAN_5GHZ :
            IEEE80211_CHAN_2GHZ;
        if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_BAND_IN_RX_DATA)) {
            switch ((desc->mac_phy_idx & IWX_RX_MPDU_BAND_MASK) >>
                IWX_RX_MPDU_BAND_POS) {
            case IWX_PHY_BAND_24:
                band = IEEE80211_CHAN_2GHZ;
                break;
            case IWX_PHY_BAND_5:
                band = IEEE80211_CHAN_5GHZ;
                break;
            case IWX_PHY_BAND_6:
                band = IEEE80211_CHAN_6GHZ;
                break;
            default:
                if (scanManagement)
                    sc->sc_scan_rx_bad_channel++;
                if (ic->ic_if.netStat)
                    ic->ic_if.netStat->inputErrors++;
                mbuf_freem(m);
                return;
            }
        }
        chanidx = ieee80211_ieee2chanidx(ic, channel_number, band);
        if (chanidx == 0) {
            if (scanManagement)
                sc->sc_scan_rx_bad_channel++;
            if (ic->ic_if.netStat)
                ic->ic_if.netStat->inputErrors++;
            mbuf_freem(m);
            return;
        }
        rxi.rxi_chan = channel_number;
        rxi.rxi_band = band;
        device_timestamp = le32toh(desc->v3.gp2_on_air_rise);
        if (!(phy_info & IWX_RX_MPDU_PHY_TSF_OVERLOAD))
            rxi.rxi_tstamp = (uint32_t)le64toh(desc->v3.tsf_on_air_rise);
    } else {
        rate_n_flags = le32toh(desc->v1.rate_n_flags);
        rxi.rxi_chan = desc->v1.channel;
        rxi.rxi_band = rxi.rxi_chan > 14 ? IEEE80211_CHAN_5GHZ :
            IEEE80211_CHAN_2GHZ;
        chanidx = ieee80211_ieee2chanidx(ic, rxi.rxi_chan, rxi.rxi_band);
        if (chanidx == 0) {
            if (scanManagement)
                sc->sc_scan_rx_bad_channel++;
            if (ic->ic_if.netStat)
                ic->ic_if.netStat->inputErrors++;
            mbuf_freem(m);
            return;
        }
        device_timestamp = le32toh(desc->v1.gp2_on_air_rise);
        if (!(phy_info & IWX_RX_MPDU_PHY_TSF_OVERLOAD))
            rxi.rxi_tstamp = (uint32_t)le64toh(desc->v1.tsf_on_air_rise);
    }

    if (iwx_awdl_roc_running(sc) || iwx_awdl_listener_active(sc)) {
        /* Inside an aux ROC: did the radio move, and does anything come up? */
        uint8_t home = ic->ic_bss ? ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan) : 0;
        if (chanidx == ic->ic_awdl_listen_chan)
            ic->ic_awdl_roc_rx_target++;
        else if (chanidx == home)
            ic->ic_awdl_roc_rx_home++;
        else
            ic->ic_awdl_roc_rx_other++;
        ic->ic_awdl_roc_rx_last_chan = (uint8_t)chanidx;
    }
    if (ic == &sc->sc_ic && iwx_awdl_window_active(sc) &&
        chanidx == ic->ic_awdl_listen_chan &&
        mbuf_len(m) >= sizeof(struct ieee80211_frame)) {
        /* Shows whether the radio moved and which frames the scan filter passes. */
        const struct ieee80211_frame *lwh = mtod(m, const struct ieee80211_frame *);
        uint8_t ltype = lwh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
        uint8_t lsub = lwh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
        ic->ic_awdl_listen_rx_all++;
        if (ltype == IEEE80211_FC0_TYPE_MGT && lsub == IEEE80211_FC0_SUBTYPE_BEACON)
            ic->ic_awdl_listen_rx_beacon++;
        else if (ltype == IEEE80211_FC0_TYPE_MGT && lsub == IEEE80211_FC0_SUBTYPE_ACTION)
            ic->ic_awdl_listen_rx_action++;
        ic->ic_awdl_rx_fc[((ltype >> 2) << 4) | (lsub >> 4)]++;
        /* What kind of frame arrives at all: keep the header of the latest of each kind. */
        const int kind = (ltype == IEEE80211_FC0_TYPE_MGT && (lsub == IEEE80211_FC0_SUBTYPE_ACTION ||
            lsub == IEEE80211_FC0_SUBTYPE_ACTION_NOACK)) ? 0 :
            (ltype == IEEE80211_FC0_TYPE_MGT && lsub == IEEE80211_FC0_SUBTYPE_PROBE_REQ) ? 1 : 2;
        const size_t keep = MIN(mbuf_len(m), sizeof(ic->ic_awdl_rx_last_hdr[kind]));
        memcpy(ic->ic_awdl_rx_last_hdr[kind], lwh, keep);
        ic->ic_awdl_rx_last_len[kind] = (uint8_t)keep;
    }

    if (ic == &sc->sc_ic && sc->sc_use_mld_api && awdlUc && iwx_awdl_listener_is_up(sc)) {
        const auto *frame = mtod(m, const struct ieee80211_frame *);
        if ((frame->i_fc[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA) {
            const uint8_t sta = iwx_awdl_peer_station(sc, frame->i_addr2);
            if (sta != 0xff)
                iwx_awdl_peer_activity(sc, sta, iwx_uptime_us(), iwx_awdl_neighbor(frame, mbuf_len(m)));
        }
    }
    if (ic == &sc->sc_ic && !sc->sc_use_mld_api && awdlUc && iwx_awdl_listener_is_up(sc))
        if (auto *peer = iwx_legacy_peer_find(sc, mtod(m, const struct ieee80211_frame *)->i_addr2))
            iwx_legacy_tx_ba_rx(sc, *peer, mtod(m, const struct ieee80211_frame *), mbuf_len(m), rxi.rxi_chan);
    if (!sapFrame && iwx_rx_reorder(sc, m, chanidx, desc,
                       (phy_info & IWX_RX_MPDU_PHY_SHORT_PREAMBLE),
                       rate_n_flags, device_timestamp, &rxi, ml))
        return;

    iwx_rx_frame(sc, m, chanidx, le32toh(desc->status),
                 (phy_info & IWX_RX_MPDU_PHY_SHORT_PREAMBLE),
                 rate_n_flags, device_timestamp, &rxi, ml, ic);
}
