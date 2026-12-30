// Included by the shared Wi-Fi Display service. IWM uses fixed DQA queues
// and an existing PHY context instead of TVQM and MLD link commands.
static_assert(IWM_RX_MPDU_RES_STATUS_SEC_CCM_ENC == IWX_RX_MPDU_RES_STATUS_SEC_CCM_ENC &&
              IWM_RX_MPDU_RES_STATUS_SEC_ENC_MSK == IWX_RX_MPDU_RES_STATUS_SEC_ENC_MSK &&
              IWM_RX_MPDU_RES_STATUS_DEC_DONE == IWX_RX_MPDU_RES_STATUS_DEC_DONE &&
              IWM_RX_MPDU_RES_STATUS_MIC_OK == IWX_RX_MPDU_RES_STATUS_MIC_OK, "CCMP RX status");
static_assert(IWM_FW_CTXT_ACTION_ADD == IWX_FW_CTXT_ACTION_ADD &&
              IWM_FW_CTXT_ACTION_MODIFY == IWX_FW_CTXT_ACTION_MODIFY &&
              IWM_FW_CTXT_ACTION_REMOVE == IWX_FW_CTXT_ACTION_REMOVE, "MAC actions");

int ItlDisplayRadio::acPhy(uint8_t ch) {
    auto sc = &ac->com;
    auto &ic = sc->sc_ic;
    if (!ch || ch > 165 || !ItlSapPreferredChannel(&ic, ch, !sc->sc_nvm.lar_enabled ||
            sc->sc_mcc_fixed, 0) || ic.ic_opmode != IEEE80211_M_STA ||
        ic.ic_state != sc->ns_nstate || ic.ic_wcl_join_requested || ic.ic_awdl_transfer_busy ||
        ic.ic_awdl_airdrop_active || ic.ic_awdl_want_data || ic.ic_awdl_tx_pending ||
        sc->sc_sap.stack || sc->sc_awdl_setting_up || sc->sc_awdl_stopping ||
        sc->sc_awdl_context_up || sc->sc_awdl_listener_up || sc->sc_awdl_mac_up ||
        sc->sc_awdl_binding_up || sc->sc_awdl_sta_up ||
        sc->sc_awdl_mgmt_qid >= 0 || sc->sc_awdl_data_qid >= 0)
        return -1;
    if (sc->sc_flags & IWM_FLAG_BINDING_ACTIVE) {
        auto home = reinterpret_cast<iwm_node *>(ic.ic_bss);
        if (!home || !home->in_phyctxt || home->in_phyctxt->id != IWM_STA_PHY ||
            ic.ic_state != IEEE80211_S_RUN || ((ic.ic_flags & IEEE80211_F_RSNON) && !ic.ic_bss->ni_port_valid))
            return -1;
        if (home->in_phyctxt->channel == &ic.ic_channels[ch])
            return IWM_STA_PHY;
    }
    return IWM_AWDL_PHY;
}

int ItlDisplayRadio::acQuota() {
    auto sc = &ac->com;
    if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA))
        return 0;
    return check(ac->iwm_update_quotas(sc, reinterpret_cast<iwm_node *>(sc->sc_ic.ic_bss),
                                        sc->sc_ic.ic_state == IEEE80211_S_RUN));
}

int ItlDisplayRadio::acMac(uint32_t action) {
    iwm_mac_ctx_cmd cmd = {};
    cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_AWDL_MAC_ID, 0));
    cmd.action = htole32(action);
    cmd.tsf_id = htole32(IWM_TSF_ID_B);
    const bool client = unicast(c.owner);
    cmd.mac_type = htole32(client ? IWM_FW_MAC_TYPE_P2P_STA : IWM_FW_MAC_TYPE_P2P_DEVICE);
    memcpy(cmd.node_addr, local, 6);
    memcpy(cmd.bssid_addr, client ? c.owner : broadcast, 6);
    cmd.cck_rates = htole32(0xf);
    cmd.ofdm_rates = htole32(0x15);
    cmd.filter_flags = htole32(IWM_MAC_FILTER_IN_CONTROL_AND_MGMT | IWM_MAC_FILTER_ACCEPT_GRP |
        IWM_MAC_FILTER_IN_BEACON | (client ? 0 : IWM_MAC_FILTER_IN_PROBE_REQUEST));
    if (client) {
        cmd.sta.bi = cmd.sta.dtim_interval = htole32(100);
        cmd.sta.bi_reciprocal = cmd.sta.dtim_reciprocal = htole32(iwm_reciprocal(100));
        cmd.sta.listen_interval = htole32(10);
        cmd.sta.is_assoc = htole32(c.aid != 0);
        cmd.sta.assoc_id = htole32(c.aid);
    }
    if (c.tx.negotiated(c.aid))
        c.tx.configure(cmd, iwm_ac_to_tx_fifo, IWM_MAC_QOS_FLG_UPDATE_EDCA |
            (c.tx.supported ? IWM_MAC_QOS_FLG_TGN : 0), IWM_MAC_FLG_SHORT_SLOT);
    if (c.channel > 14) {
        cmd.cck_rates = 0;
        cmd.short_slot = htole32(IWM_MAC_FLG_SHORT_SLOT);
    }
    return check(ac->iwm_send_cmd_pdu(&ac->com, IWM_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd));
}

int ItlDisplayRadio::acBind(bool add) {
    auto sc = &ac->com;
    auto &phy = sc->sc_phyctxt[c.phy.id];
    iwm_binding_cmd cmd = {};
    cmd.id_and_color = cmd.phy = htole32(IWM_FW_CMD_ID_AND_COLOR(phy.id, phy.color));
    cmd.action = htole32(c.shared ? IWM_FW_CTXT_ACTION_MODIFY :
                         add ? IWM_FW_CTXT_ACTION_ADD : IWM_FW_CTXT_ACTION_REMOVE);
    for (unsigned i = 0; i < IWM_MAX_MACS_IN_BINDING; ++i)
        cmd.macs[i] = htole32(IWM_FW_CTXT_INVALID);
    if (c.shared)
        cmd.macs[0] = c.homeMac;
    if (add)
        cmd.macs[c.shared ? 1 : 0] = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_AWDL_MAC_ID, 0));
    cmd.lmac_id = htole32(IEEE80211_IS_CHAN_2GHZ(phy.channel) ? IWM_LMAC_24G_INDEX : IWM_LMAC_5G_INDEX);
    size_t len = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_BINDING_CDB_SUPPORT) ?
        sizeof(cmd) : sizeof(iwm_binding_cmd_v1);
    uint32_t status = 0;
    int err = ac->iwm_send_cmd_pdu_status(sc, IWM_BINDING_CONTEXT_CMD, len, &cmd, &status);
    return check(err ? err : (status ? EIO : 0));
}

int ItlDisplayRadio::acTune(uint8_t ch, const uint8_t *owner) {
    auto sc = &ac->com;
    int id = acPhy(ch);
    if (id < 0 || (sc->sc_flags & (IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN)))
        return EBUSY;
    int err = releaseContext();
    if (err || revoked) {
        revoked = true;
        return err ?: ENXIO;
    }
    if (id != acPhy(ch))
        return EBUSY;
    auto &phy = sc->sc_phyctxt[id];
    auto node = ac->displayNode;
    c.generation = sc->sc_generation;
    c.channel = ch;
    c.phy.id = id;
    c.mgmt = c.data = -1;
    c.shared = id == IWM_STA_PHY;
    memcpy(c.owner, owner, 6);
    node->in_ni.ni_chan = &sc->sc_ic.ic_channels[ch];
    if (c.shared) {
        auto home = reinterpret_cast<iwm_node *>(sc->sc_ic.ic_bss);
        c.homeMac = htole32(IWM_FW_CMD_ID_AND_COLOR(home->in_id, home->in_color));
    } else {
        err = check(ac->iwm_phy_ctxt_update(sc, &phy, node->in_ni.ni_chan, 1, 1, 0));
    }
    if (!err) {
        err = acMac(IWM_FW_CTXT_ACTION_ADD);
        c.mac = !err;
    }
    if (!err) {
        err = acBind(true);
        c.link = !err;
    }
    if (!err) {
        iwm_add_sta_cmd sta = {};
        sta.sta_id = IWM_WFD_STA_ID;
        sta.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_AWDL_MAC_ID, 0));
        sta.station_type = unicast(owner) ? IWM_STA_LINK : IWM_STA_GENERAL_PURPOSE;
        memcpy(sta.addr, unicast(owner) ? owner : broadcast, 6);
        sta.tid_disable_tx = htole16(0xffff);
        sta.tfd_queue_msk = htole32((1u << IWM_AWDL_MGMT_QUEUE) | (1u << IWM_AWDL_DATA_QUEUE));
        size_t len = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_STA_TYPE) ?
            sizeof(sta) : sizeof(iwm_add_sta_cmd_v7);
        uint32_t status = IWM_ADD_STA_SUCCESS;
        err = check(ac->iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, len, &sta, &status));
        if (!err && (status & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS)
            err = EIO;
        c.sta = !err;
    }
    if (!err) {
        if (!ac->iwm_nic_lock(sc))
            err = EBUSY;
        else {
            err = check(ac->iwm_enable_txq(sc, IWM_WFD_STA_ID, IWM_AWDL_MGMT_QUEUE,
                iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, IWM_MAX_TID_COUNT, 0));
            if (!err) {
                c.mgmt = IWM_AWDL_MGMT_QUEUE;
                err = check(ac->iwm_enable_txq(sc, IWM_WFD_STA_ID, IWM_AWDL_DATA_QUEUE,
                    iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, IWM_TID_NON_QOS, 0));
                if (!err) c.data = IWM_AWDL_DATA_QUEUE;
            }
            ac->iwm_nic_unlock(sc);
        }
    }
    if (!err) {
        node->in_phyctxt = &phy;
        c.active = true;
        err = acQuota();
    }
    if (err || revoked) {
        revoked = true;
        releaseContext();
        return err ?: ENXIO;
    }
    return 0;
}

int ItlDisplayRadio::acKey(int index, const uint8_t *bytes) {
    auto sc = &ac->com;
    iwm_add_sta_key_cmd cmd = {};
    cmd.common.sta_id = IWM_WFD_STA_ID;
    cmd.common.key_offset = 10 + index;
    cmd.common.key_flags = htole16(IWM_STA_KEY_FLG_CCM | IWM_STA_KEY_FLG_WEP_KEY_MAP |
        ((index << IWM_STA_KEY_FLG_KEYID_POS) & IWM_STA_KEY_FLG_KEYID_MSK) |
        (index ? IWM_STA_KEY_MULTICAST : 0) | (bytes ? 0 : IWM_STA_KEY_NOT_VALID));
    uint64_t seq = 0;
    if (bytes) {
        memcpy(cmd.common.key, bytes, 16);
        memcpy(&seq, bytes + 16, 6);
    }
    size_t len = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_TKIP_MIC_KEYS) ?
        sizeof(cmd) : sizeof(iwm_add_sta_key_cmd_v1);
    uint32_t status = IWM_ADD_STA_SUCCESS;
    int err = check(ac->iwm_send_cmd_pdu_status(sc, IWM_ADD_STA_KEY, len, &cmd, &status));
    explicit_bzero(&cmd, sizeof(cmd));
    if (err || status != IWM_ADD_STA_SUCCESS)
        return err ?: EIO;
    c.keys ^= 1u << index;
    for (auto &pn : c.pn[index]) pn = seq;
    if (!index) {
        auto &ptk = ac->displayNode->in_ni.ni_pairwise_key;
        explicit_bzero(&ptk, sizeof(ptk));
        if (bytes) {
            ptk.k_cipher = IEEE80211_CIPHER_CCMP;
            ptk.k_len = 16;
            memcpy(ptk.k_key, bytes, 16);
        }
    }
    return 0;
}

int ItlDisplayRadio::acRelease() {
    auto sc = &ac->com;
    int err;
    if (c.sta) {
        auto drop = [&](int &qid, int tid) {
            if (qid < 0) return 0;
            int e = check(ac->iwm_flush_tx_path(sc, 1u << qid));
            if (e) return e;
            iwm_scd_txq_cfg_cmd cmd = {};
            cmd.scd_queue = qid;
            cmd.enable = IWM_SCD_CFG_DISABLE_QUEUE;
            cmd.sta_id = IWM_WFD_STA_ID;
            cmd.tid = tid;
            e = check(ac->iwm_send_cmd_pdu(sc, IWM_SCD_QUEUE_CFG, 0, sizeof(cmd), &cmd));
            if (e) return e;
            ac->iwm_reset_tx_ring(sc, &sc->txq[qid]);
            qid = -1;
            return 0;
        };
        if ((err = drop(c.data, IWM_TID_NON_QOS))) return err;
        if ((err = drop(c.mgmt, IWM_MAX_TID_COUNT))) return err;
        for (int i = 0; i < 4; ++i)
            if ((err = key(i, nullptr))) return err;
        iwm_rm_sta_cmd sta = {};
        sta.sta_id = IWM_WFD_STA_ID;
        err = check(ac->iwm_send_cmd_pdu(sc, IWM_REMOVE_STA, 0, sizeof(sta), &sta));
        if (err) return err;
        c.sta = false;
    }
    if (c.active) {
        ac->displayNode->in_phyctxt = nullptr;
        if ((err = acQuota())) return err;
        c.active = false;
    }
    if (c.link) {
        if ((err = acBind(false))) return err;
        c.link = false;
    }
    if (c.mac && (err = acMac(IWM_FW_CTXT_ACTION_REMOVE))) return err;
    c = {};
    return 0;
}

int ItlDisplayRadio::acSend(const wfd_packet &in, bool data, bool secure) {
    int q = data ? c.data : c.mgmt;
    if (q < 0) return ENXIO;
    auto sc = &ac->com;
    auto &ring = sc->txq[q];
    if ((!data && ring.queued) || ring.queued >= IWM_TX_RING_HIMARK) return EBUSY;
    mbuf_t m = nullptr;
    unsigned chunks = 1;
    if (mbuf_allocpacket(MBUF_DONTWAIT, in.size, &chunks, &m) || !m) return ENOMEM;
    if (mbuf_copyback(m, 0, in.size, in.bytes, MBUF_DONTWAIT)) {
        mbuf_freem(m);
        return ENOMEM;
    }
    auto header = (uint8_t *)mbuf_data(m);
    header[1] = data ? (secure ? 0x41 : 1) : 0;
    header[2] = header[3] = header[22] = header[23] = 0;
    auto ni = ieee80211_ref_node(&ac->displayNode->in_ni);
    const int slot = ring.cur;
    int err = ac->iwm_tx(sc, m, ni, EDCA_AC_BE);
    if (err)
        ieee80211_release_node(&sc->sc_ic, ni);
    else if (!data) {
        c.ack = in.token;
        c.ackSlot = slot;
    }
    return err;
}
