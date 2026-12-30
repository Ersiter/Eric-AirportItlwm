// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"

#ifdef AIRPORT_WCL
bool iwx_awdl_wildcard_scan(const struct ieee80211com *ic)
{
    if (ic->ic_wcl_scan_ssid_length)
        return false;
    if (!ic->ic_wcl_scan_restricted)
        return true;
    unsigned channels = 0;
    for (unsigned i = 0; i < sizeof(ic->ic_wcl_scan_channels); ++i) {
        channels += __builtin_popcount(ic->ic_wcl_scan_channels[i]);
        channels += __builtin_popcount(ic->ic_wcl_scan_channels6GHz[i]);
        if (channels > 1)
            return true;
    }
    return false;
}
#endif

int ItlIwx::
iwx_add_sta_cmd(struct iwx_softc *sc, struct iwx_node *in, int update)
{
    if (sc->sc_use_mld_api)
        return iwx_mld_add_sta_cmd(sc, in, update);
    struct iwx_add_sta_cmd add_sta_cmd;
    int err;
    uint32_t status, agg_size = 0;
    uint32_t max_aggsize = (IWX_STA_FLG_MAX_AGG_SIZE_4M >> IWX_STA_FLG_MAX_AGG_SIZE_SHIFT);
    struct ieee80211com *ic = &sc->sc_ic;

    if (!update && (sc->sc_flags & IWX_FLAG_STA_ACTIVE)) {
        XYLog("STA already added\n");
        return 0;
    }

    if (!update)
        iwx_rs_reset_amsdu(in);
    memset(&add_sta_cmd, 0, sizeof(add_sta_cmd));

    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        add_sta_cmd.sta_id = IWX_MONITOR_STA_ID;
        add_sta_cmd.station_type = IWX_STA_GENERAL_PURPOSE;
    } else {
        add_sta_cmd.sta_id = IWX_STATION_ID;
        add_sta_cmd.station_type = IWX_STA_LINK;
    }
    add_sta_cmd.mac_id_n_color
    = htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
    if (!update) {
        if (ic->ic_opmode == IEEE80211_M_MONITOR)
            IEEE80211_ADDR_COPY(&add_sta_cmd.addr,
                                etheranyaddr);
        else
            IEEE80211_ADDR_COPY(&add_sta_cmd.addr,
                                in->in_macaddr);
    }
    add_sta_cmd.add_modify = update ? 1 : 0;
    add_sta_cmd.station_flags_msk
    |= htole32(IWX_STA_FLG_FAT_EN_MSK | IWX_STA_FLG_MIMO_EN_MSK);
    add_sta_cmd.tid_disable_tx = htole16(0xffff);

    if ((in->in_ni.ni_flags & IEEE80211_NODE_HT) ||
        (in->in_ni.ni_flags & IEEE80211_NODE_VHT) ||
        (in->in_ni.ni_flags & IEEE80211_NODE_HE)) {
        add_sta_cmd.station_flags_msk
        |= htole32(IWX_STA_FLG_MAX_AGG_SIZE_MSK |
                   IWX_STA_FLG_AGG_MPDU_DENS_MSK);

        if (ic->ic_state >= IEEE80211_S_ASSOC) {
            switch (in->in_ni.ni_chw) {
                case IEEE80211_CHAN_WIDTH_80P80:
                case IEEE80211_CHAN_WIDTH_160:
                    add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_FAT_EN_160MHZ);
                case IEEE80211_CHAN_WIDTH_80:
                    add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_FAT_EN_80MHZ);
                case IEEE80211_CHAN_WIDTH_40:
                    add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_FAT_EN_40MHZ);
                case IEEE80211_CHAN_WIDTH_20:
                default:
                    add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_FAT_EN_20MHZ);
                    break;
            }
        }

        if (iwx_mimo_enabled(sc) && ic->ic_bss->ni_rx_nss > 1)
            add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_MIMO_EN_MIMO2);
        else
            add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_MIMO_EN_SISO);

        if (in->in_ni.ni_flags & IEEE80211_NODE_HE) {
            agg_size = in->in_ni.ni_vhtcaps &
            IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK;
            agg_size >>=
            IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT;
            agg_size += u8_get_bits(in->in_ni.ni_he_cap_elem.mac_cap_info[3],
                                    IEEE80211_HE_MAC_CAP3_MAX_AMPDU_LEN_EXP_MASK);
            add_sta_cmd.station_flags |=
            htole32(min(max_aggsize, agg_size) << IWX_STA_FLG_MAX_AGG_SIZE_SHIFT);
        } else if (in->in_ni.ni_flags & IEEE80211_NODE_VHT) {
            agg_size = in->in_ni.ni_vhtcaps &
            IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_MASK;
            agg_size >>=
            IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT;
            add_sta_cmd.station_flags |=
            htole32(min(max_aggsize, agg_size) << IWX_STA_FLG_MAX_AGG_SIZE_SHIFT);
        } else if (in->in_ni.ni_flags & IEEE80211_NODE_HT)
            add_sta_cmd.station_flags |= htole32(IWX_STA_FLG_MAX_AGG_SIZE_64K);

        switch (ic->ic_ampdu_params & IEEE80211_AMPDU_PARAM_SS) {
            case IEEE80211_AMPDU_PARAM_SS_2:
                add_sta_cmd.station_flags
                |= htole32(IWX_STA_FLG_AGG_MPDU_DENS_2US);
                break;
            case IEEE80211_AMPDU_PARAM_SS_4:
                add_sta_cmd.station_flags
                |= htole32(IWX_STA_FLG_AGG_MPDU_DENS_4US);
                break;
            case IEEE80211_AMPDU_PARAM_SS_8:
                add_sta_cmd.station_flags
                |= htole32(IWX_STA_FLG_AGG_MPDU_DENS_8US);
                break;
            case IEEE80211_AMPDU_PARAM_SS_16:
                add_sta_cmd.station_flags
                |= htole32(IWX_STA_FLG_AGG_MPDU_DENS_16US);
                break;
            default:
                break;
        }
    }

    status = IWX_ADD_STA_SUCCESS;
    err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(add_sta_cmd),
                                  &add_sta_cmd, &status);
    if (!err && (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
        err = EIO;
    else
        sc->sc_flags |= IWX_FLAG_STA_ACTIVE;

    return err;
}

int ItlIwx::
iwx_add_aux_sta(struct iwx_softc *sc)
{

    XYLog("%s\n", __FUNCTION__);
    struct iwx_add_sta_cmd cmd;
    int err;
    uint32_t status;
    uint8_t cmdver;

    /*
     * Add auxiliary station for scanning.
     * Newer versions of this command implies that the fw uses
     * internal aux station for all aux activities that don't
     * requires a dedicated data queue.
     * In old version the aux station uses mac id like other
     * station and not lmac id
     */
    cmdver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_ADD_STA);
    if (cmdver != IWX_FW_CMD_VER_UNKNOWN && cmdver >= 12)
        return 0;

    memset(&cmd, 0, sizeof(cmd));
    cmd.sta_id = IWX_AUX_STA_ID;
    cmd.station_type = IWX_STA_AUX_ACTIVITY;
    cmd.mac_id_n_color =
    htole32(IWX_FW_CMD_ID_AND_COLOR(IWX_MAC_INDEX_AUX, 0));
    cmd.tid_disable_tx = htole16(0xffff);

    status = IWX_ADD_STA_SUCCESS;
    err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, sizeof(cmd), &cmd,
                                  &status);
    if (err)
        return err;
    if ((status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
        return EIO;

    const int qid = iwx_tvqm_enable_txq(sc, IWX_MGMT_TID, 0,
        IWX_DEFAULT_QUEUE_SIZE, IWX_AUX_STA_ID);
    return qid < 0 ? -qid : 0;
}

int ItlIwx::
iwx_rm_sta_cmd(struct iwx_softc *sc, struct iwx_node *in)
{
    if (sc->sc_use_mld_api)
        return iwx_mld_rm_sta_cmd(sc, in);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_rm_sta_cmd rm_sta_cmd;
    int err;

    if ((sc->sc_flags & IWX_FLAG_STA_ACTIVE) == 0) {
        XYLog("sta already removed\n");
        return 0;
    }

    memset(&rm_sta_cmd, 0, sizeof(rm_sta_cmd));
    if (ic->ic_opmode == IEEE80211_M_MONITOR)
        rm_sta_cmd.sta_id = IWX_MONITOR_STA_ID;
    else
        rm_sta_cmd.sta_id = IWX_STATION_ID;

    const int generation = sc->sc_generation;
    err = iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, 0, sizeof(rm_sta_cmd),
                           &rm_sta_cmd);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err) {
        // Legacy firmware releases all station queues with REMOVE_STA.
        sc->sc_flags &= ~IWX_FLAG_STA_ACTIVE;
        const int mgmt = sc->first_data_qid;
        sc->first_data_qid = IWX_INVALID_QUEUE;
        if (mgmt != IWX_INVALID_QUEUE)
            iwx_free_tx_ring(sc, &sc->txq[mgmt]);
        for (auto &tid : sc->sc_tid_data) {
            const uint16_t qid = tid.qid;
            tid.qid = IWX_INVALID_QUEUE;
            if (qid != IWX_INVALID_QUEUE)
                iwx_free_tx_ring(sc, &sc->txq[qid]);
        }
        iwx_rs_reset_amsdu(in);
    }

    return err;
}

int ItlIwx::
iwx_rm_sta(struct iwx_softc *sc, struct iwx_node *in)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    int err, i;

    err = iwx_flush_sta(sc, in);
    if (err) {
        XYLogE("%s: could not flush Tx path (error %d)\n",
            __FUNCTION__, err);
        return err;
    }
    err = iwx_rm_sta_cmd(sc, in);
    if (err) {
        printf("%s: could not remove STA (error %d)\n",
            DEVNAME(sc), err);
        return err;
    }

    int activeBa = 0;
    for (const auto &rxba : sc->sc_rxba_data)
        if (rxba.baid != IWX_RX_REORDER_DATA_INVALID_BAID)
            activeBa++;
    sc->sc_rx_ba_sessions = activeBa;
    sc->ba_rx.start_tidmask = 0;
    sc->ba_rx.stop_tidmask = 0;
    sc->ba_tx.start_tidmask = 0;
    sc->ba_tx.stop_tidmask = 0;
    for (i = 0; i < IEEE80211_NUM_TID; i++) {
        struct ieee80211_tx_ba *ba = &ni->ni_tx_ba[i];
        if (ba->ba_state != IEEE80211_BA_AGREED)
            continue;
        ieee80211_delba_request(ic, ni, 0, 1, i);
    }

    return 0;
}

static uint32_t itlLeaveSent, itlLeaveProtected, itlLeaveDrained, itlLeaveTimedOut;
static int itlLeaveWait;
static bool itlLeaving;

void ItlIwx::
leaveNetwork()
{
    IOWorkLoop *loop = getMainWorkLoop();
    IOCommandGate *gate = getMainCommandGate();
    if (!loop || !gate)
        return;
    if (!loop->inGate()) {
        gate->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                static_cast<ItlIwx *>(arg0)->leaveNetwork();
                return kIOReturnSuccess;
            }, this);
        return;
    }
    iwx_leave_bss(&com);
}

void ItlIwx::
iwx_leave_bss(struct iwx_softc *sc)
{
    memset(&wowConfig.rekey, 0, sizeof(wowConfig.rekey));
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    struct _ifnet *ifp = IC2IFP(ic);
    const int qid = sc->first_data_qid;
    if (itlLeaving || ic->ic_opmode != IEEE80211_M_STA || ic->ic_state != IEEE80211_S_RUN ||
        !ni || !ni->ni_port_valid || !(ifp->if_flags & IFF_RUNNING) ||
        !(sc->sc_flags & IWX_FLAG_STA_ACTIVE) ||
        (sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL | IWX_FLAG_SHUTDOWN)) ||
        qid < 0 || qid >= int(nitems(sc->txq)))
        return;

    const uint32_t saved = ni->ni_flags;
    const bool protect = (ni->ni_flags & IEEE80211_NODE_MFP) &&
        (ni->ni_flags & IEEE80211_NODE_TXRXPROT) == IEEE80211_NODE_TXRXPROT &&
        ni->ni_pairwise_key.k_cipher == IEEE80211_CIPHER_CCMP;
    if (protect)
        ni->ni_flags |= IEEE80211_NODE_TXMGMTPROT;
    IEEE80211_SEND_MGMT(ic, ni, IEEE80211_FC0_SUBTYPE_DEAUTH, IEEE80211_REASON_AUTH_LEAVE);
    ni->ni_flags = (ni->ni_flags & ~IEEE80211_NODE_TXMGMTPROT) |
        (saved & IEEE80211_NODE_TXMGMTPROT);
    ++itlLeaveSent;
    if (protect)
        ++itlLeaveProtected;

    const int generation = sc->sc_generation;
    const uint64_t deadlineUs = iwx_uptime_us() + 100000ULL;
    bool drained = !sc->txq[qid].queued;
    itlLeaving = true;
    while (!drained && generation == sc->sc_generation && iwx_uptime_us() < deadlineUs) {
        AbsoluteTime step = {};
        clock_interval_to_deadline(5, kMillisecondScale, reinterpret_cast<uint64_t *>(&step));
        (void)getMainCommandGate()->commandSleep(&itlLeaveWait, step, THREAD_UNINT);
        drained = !sc->txq[qid].queued;
    }
    itlLeaving = false;
    ++(drained ? itlLeaveDrained : itlLeaveTimedOut);
    char text[96];
    snprintf(text, sizeof(text), "deauth sent %u (protected %u); sent in time %u, timed out %u",
        itlLeaveSent, itlLeaveProtected, itlLeaveDrained, itlLeaveTimedOut);
    if (sc->sc_pcitag)
        sc->sc_pcitag->setProperty("AirportItlwm-LeaveNetwork", text);
}

int ItlIwx::
iwx_auth(struct iwx_softc *sc, bool reuseMac)
{
#ifdef ITL_WFD_IWX
    if (displayRadio && wfdYield())
        return EBUSY;
#endif
    sc->sc_noise_next_us = 0;
    struct iwx_node *rx_in = (struct iwx_node *)sc->sc_ic.ic_bss;
    for (auto &dup : rx_in->dup_data) {
        memset(dup.last_seq, 0xff, sizeof(dup.last_seq));
        memset(dup.last_sub_frame, 0, sizeof(dup.last_sub_frame));
    }
    for (auto &queue : rx_in->rss)
        memset(queue.seq, 0xff, sizeof(queue.seq));
    if (sc->sc_use_mld_api)
        return iwx_mld_auth(sc, reuseMac);
    XYLog("%s\n", __FUNCTION__);
    const int generation = sc->sc_generation;
    int err = iwx_awdl_listen_abort(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        return err;
    iwx_awdl_listener_refit(sc);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    uint32_t duration;

    splassert(IPL_NET);

    in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20_NOHT;
    in->in_ni.ni_flags &= ~(IEEE80211_NODE_HT |
                            IEEE80211_NODE_HT_SGI20 |
                            IEEE80211_NODE_HT_SGI40 |
                            IEEE80211_NODE_VHT |
                            IEEE80211_NODE_VHT_SGI80 |
                            IEEE80211_NODE_VHT_SGI160 |
                            IEEE80211_NODE_HE);
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        err = iwx_phy_ctxt_update(sc, &sc->sc_phyctxt[0],
                                  ic->ic_ibss_chan, 1, 1, 0);
        if (err)
            return err;
    } else {
        err = iwx_phy_ctxt_update(sc, &sc->sc_phyctxt[0],
                                  in->in_ni.ni_chan, 1, 1, 0);
        if (err)
            return err;
    }
    in->in_phyctxt = &sc->sc_phyctxt[0];
    IEEE80211_ADDR_COPY(in->in_macaddr, in->in_ni.ni_macaddr);

    err = iwx_mac_ctxt_cmd(sc, in, IWX_FW_CTXT_ACTION_ADD, 0);
    if (err) {
        XYLogE("%s: could not add MAC context (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    sc->sc_flags |= IWX_FLAG_MAC_ACTIVE;

    err = iwx_binding_cmd(sc, in, IWX_FW_CTXT_ACTION_ADD);
    if (err) {
        XYLogE("%s: could not add binding (error %d)\n",
              DEVNAME(sc), err);
        goto rm_mac_ctxt;
    }
    sc->sc_flags |= IWX_FLAG_BINDING_ACTIVE;

    err = iwx_add_sta_cmd(sc, in, 0);
    if (err) {
        XYLogE("%s: could not add sta (error %d)\n",
              DEVNAME(sc), err);
        goto rm_binding;
    }

    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        err = iwx_enable_mgmt_queue(sc, IWX_MONITOR_STA_ID);
        if (err)
            goto rm_sta;
        return 0;
    }

    err = iwx_enable_mgmt_queue(sc);
    if (err)
        goto rm_sta;

    err = iwx_clear_statistics(sc);
    if (err)
        goto rm_sta;

    /*
     * Prevent the FW from wandering off channel during association
     * by "protecting" the session with a time event.
     */
    if (in->in_ni.ni_intval)
        duration = in->in_ni.ni_intval * 2;
    else
        duration = IEEE80211_DUR_TU;

    /* Try really hard to protect the session and hear a beacon
     * The new session protection command allows us to protect the
     * session for a much longer time since the firmware will internally
     * create two events: a 300TU one with a very high priority that
     * won't be fragmented which should be enough for 99% of the cases,
     * and another one (which we configure here to be 900TU long) which
     * will have a slightly lower priority, but more importantly, can be
     * fragmented so that it'll allow other activities to run.
     */
    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_SESSION_PROT_CMD))
        err = iwx_schedule_protect_session(sc, in, 900);
    else
        iwx_protect_session(sc, in, duration, in->in_ni.ni_intval / 2);

    return err;

rm_sta:
    if (generation == sc->sc_generation)
        iwx_rm_sta_cmd(sc, in);
rm_binding:
    if (generation == sc->sc_generation) {
        iwx_binding_cmd(sc, in, IWX_FW_CTXT_ACTION_REMOVE);
        sc->sc_flags &= ~IWX_FLAG_BINDING_ACTIVE;
    }
rm_mac_ctxt:
    if (generation == sc->sc_generation) {
        iwx_mac_ctxt_cmd(sc, in, IWX_FW_CTXT_ACTION_REMOVE, 0);
        sc->sc_flags &= ~IWX_FLAG_MAC_ACTIVE;
    }
    return err;
}

int ItlIwx::
iwx_deauth(struct iwx_softc *sc, bool retainMac)
{
#ifdef ITL_WFD_IWX
    if (displayRadio && wfdYield())
        return EBUSY;
#endif
    if (sc->sc_monitor.active)
        return 0;
    if (sc->sc_use_mld_api)
        return iwx_mld_deauth(sc, retainMac);
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    int err, generation = sc->sc_generation;

    splassert(IPL_NET);

    if (!isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_SESSION_PROT_CMD))
        iwx_unprotect_session(sc, in);
    else {
        err = iwx_cancel_session_protection(sc, in);
        if (err)
            return err;
    }
    if (generation != sc->sc_generation)
        return ENXIO;

    if (sc->sc_flags & IWX_FLAG_STA_ACTIVE) {
        err = iwx_rm_sta(sc, in);
        if (err)
            return err;
    }

    if (sc->sc_flags & IWX_FLAG_BINDING_ACTIVE) {
        err = iwx_binding_cmd(sc, in, IWX_FW_CTXT_ACTION_REMOVE);
        if (err) {
            XYLogE("%s: could not remove binding (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
        sc->sc_flags &= ~IWX_FLAG_BINDING_ACTIVE;
    }

    if (sc->sc_flags & IWX_FLAG_MAC_ACTIVE) {
        err = iwx_mac_ctxt_cmd(sc, in, IWX_FW_CTXT_ACTION_REMOVE, 0);
        if (err) {
            XYLogE("%s: could not remove MAC context (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
        sc->sc_flags &= ~IWX_FLAG_MAC_ACTIVE;
    }

    in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20_NOHT;
    in->in_ni.ni_flags &= ~(IEEE80211_NODE_HT |
                            IEEE80211_NODE_QOS |
                            IEEE80211_NODE_HT_SGI20 |
                            IEEE80211_NODE_HT_SGI40 |
                            IEEE80211_NODE_VHT |
                            IEEE80211_NODE_VHT_SGI80 |
                            IEEE80211_NODE_VHT_SGI160 |
                            IEEE80211_NODE_HE);
    /* Move unused PHY context to a default channel. */
    err = iwx_phy_ctxt_update(sc, &sc->sc_phyctxt[0],
                              &ic->ic_channels[1], 1, 1, 0);
    if (err)
        return err;

    return 0;
}

int ItlIwx::
iwx_run(struct iwx_softc *sc)
{
    if (sc->sc_use_mld_api)
        return iwx_mld_run(sc);
#ifdef ITL_WFD_IWX
    if (displayRadio && wfdYield())
        return EBUSY;
#endif
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    int err;
    int chains = iwx_mimo_enabled(sc) ? 2 : 1;

    splassert(IPL_NET);

    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        /* Add a MAC context and a sniffing STA. */
        err = iwx_auth(sc);
        if (err)
            return err;
    }

    if (in->in_ni.ni_chw == IEEE80211_CHAN_WIDTH_80P80) {
        /* Fallback to 20mhz VHT */
        in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20;
    }

    /* Configure Rx chains for MIMO. */
    if ((ic->ic_opmode == IEEE80211_M_MONITOR ||
         (in->in_ni.ni_flags & IEEE80211_NODE_HT) ||
         (in->in_ni.ni_flags & IEEE80211_NODE_VHT) ||
         (in->in_ni.ni_flags & IEEE80211_NODE_HE))) {
        err = iwx_phy_ctxt_update(sc, &sc->sc_phyctxt[0],
                                  in->in_ni.ni_chan, chains, chains, 0);
        if (err) {
            XYLogE("%s: failed to update PHY\n",
                  DEVNAME(sc));
            return err;
        }
    }

    if (ic->ic_opmode == IEEE80211_M_STA) {
        err = iwx_bt_station(sc, &in->in_ni);
        if (err)
            return err;
    }
    /* We have now been assigned an associd by the AP. */
    err = iwx_mac_ctxt_cmd(sc, in, IWX_FW_CTXT_ACTION_MODIFY, 1);
    if (err) {
        XYLogE("%s: failed to update MAC\n", DEVNAME(sc));
        return err;
    }

    err = iwx_sf_config(sc, IWX_SF_FULL_ON);
    if (err) {
        XYLogE("%s: could not set sf full on (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }

    err = iwx_allow_mcast(sc);
    if (err) {
        XYLogE("%s: could not allow mcast (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }

    err = iwx_power_update_device(sc);
    if (err) {
        XYLogE("%s: could not send power command (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
#ifdef notyet
    /*
     * Disabled for now. Default beacon filter settings
     * prevent net80211 from getting ERP and HT protection
     * updates from beacons.
     */
    err = iwx_enable_beacon_filter(sc, in);
    if (err) {
        XYLog("%s: could not enable beacon filter\n",
              DEVNAME(sc));
        return err;
    }
#endif
    err = iwx_power_mac_update_mode(sc, in);
    if (err) {
        XYLogE("%s: could not update MAC power (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }

    if (!isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) {
        err = iwx_update_quotas(sc, in, 1);
        if (err) {
            XYLogE("%s: could not update quotas (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
    }

    if (ic->ic_opmode == IEEE80211_M_MONITOR)
        return 0;

    /* Start at lowest available bit-rate. Firmware will raise. */
    in->in_ni.ni_txrate = 0;
    in->in_ni.ni_txmcs = 0;

    err = iwx_add_sta_cmd(sc, in, 1);
    if (err) {
        XYLogE("%s: could not update sta (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }

    err = iwx_config_he_sta(sc, &in->in_ni);
    if (err)
        return err;
    err = iwx_rs_init(sc, in, true);
    if (err) {
        XYLogE("%s: could not update rate scaling (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    return 0;
}

int ItlIwx::
iwx_run_stop(struct iwx_softc *sc, bool peerDisconnected)
{
    if (sc->sc_monitor.active)
        return 0;
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *bss = ic->ic_bss;

    /*
     * A PMF AP ignores a deauth that is not protected, so it keeps this
     * station's MFP state until it times out - and refuses the next handshake
     * while it does. Send the deauth while the station is still programmed;
     * TX_MGMT_ONLY holds data frames back until the transition completes, and
     * ieee80211_newstate() clears it there.
     */
    if (!peerDisconnected && bss != NULL && (ic->ic_flags & IEEE80211_F_RSNON) &&
        (bss->ni_flags & IEEE80211_NODE_MFP)) {
        ic->ic_xflags |= IEEE80211_F_TX_MGMT_ONLY;
        if (IEEE80211_SEND_MGMT(ic, bss, IEEE80211_FC0_SUBTYPE_DEAUTH,
            IEEE80211_REASON_AUTH_LEAVE) != 0)
            ic->ic_xflags &= ~IEEE80211_F_TX_MGMT_ONLY;
    }

    if (sc->sc_use_mld_api)
        return iwx_mld_run_stop(sc);
    struct iwx_node *in = (struct iwx_node *)ic->ic_bss;
    int err, i;

    splassert(IPL_NET);
    err = iwx_bt_station(sc, nullptr);
    if (err)
        return err;


    err = iwx_flush_sta(sc, in);
    if (err) {
        XYLogE("%s: could not flush Tx path (error %d)\n",
              __FUNCTION__, err);
        return err;
    }

    /*
     * Stop Rx BA sessions now. We cannot rely on the BA task
     * for this when moving out of RUN state since it runs in a
     * separate thread.
     * Note that in->in_ni (struct ieee80211_node) already represents
     * our new access point in case we are roaming between APs.
     * This means we cannot rely on struct ieee802111_node to tell
     * us which BA sessions exist.
     */
    for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwx_rxba_data *rxba = &sc->sc_rxba_data[i];
        if (rxba->baid == IWX_RX_REORDER_DATA_INVALID_BAID ||
            !(rxba->sta_mask & (1U << IWX_STATION_ID)))
            continue;
        err = iwx_sta_rx_agg(sc, ic->ic_bss, rxba->tid, 0, 0, 0, 0);
        if (err)
            return err;
    }

    err = iwx_sf_config(sc, IWX_SF_INIT_OFF);
    if (err)
        return err;

    err = iwx_disable_beacon_filter(sc);
    if (err) {
        XYLogE("%s: could not disable beacon filter (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }

    if (!isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) {
        err = iwx_update_quotas(sc, in, 0);
        if (err) {
            XYLogE("%s: could not update quotas (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
    }

    err = iwx_mac_ctxt_cmd(sc, in, IWX_FW_CTXT_ACTION_MODIFY, 0);
    if (err) {
        XYLogE("%s: failed to update MAC\n", DEVNAME(sc));
        return err;
    }

    /* Reset Tx chains in case MIMO was enabled. */
    if ((in->in_ni.ni_flags & IEEE80211_NODE_HT) &&
        iwx_mimo_enabled(sc)) {
        err = iwx_phy_ctxt_update(sc, &sc->sc_phyctxt[0],
                                  in->in_ni.ni_chan, 1, 1, 0);
        if (err) {
            XYLogE("%s: failed to update PHY\n", DEVNAME(sc));
            return err;
        }
    }

    return 0;
}

struct ieee80211_node *ItlIwx::
iwx_node_alloc(struct ieee80211com *ic)
{
    return (struct ieee80211_node *)malloc(sizeof (struct iwx_node), 0, M_NOWAIT | M_ZERO);
}

int ItlIwx::
iwx_set_key(struct ieee80211com *ic, struct ieee80211_node *ni,
            struct ieee80211_key *k)
{
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;

    if (k->k_cipher != IEEE80211_CIPHER_CCMP &&
        k->k_cipher != IEEE80211_CIPHER_GCMP_256 &&
        !ieee80211_is_bip_cipher(k->k_cipher))
        return ieee80211_set_key(ic, ni, k);

    /* Upload synchronously before M3 authorizes the port. Only temporary
     * failures enter the worker, which retains the node and exact key identity. */
    // Read before the call: a failed BIP install clears the key on its way out.
    bool mgmt_key = ieee80211_is_bip_cipher(k->k_cipher);

    const uint32_t assoc_gen = ni->ni_assoc_gen;
    int err = iwx_set_key_hw(ic, ni, k);
    if (ni->ni_assoc_gen != assoc_gen)
        return ECANCELED;
    if (err == 0) {
        if (k == &ni->ni_pairwise_key)
            iwx_rx_seed_rsc(ni);
        return 0;
    }

    /*
     * net80211 raises TXMGMTPROT/RXMGMTPROT and records ic_igtk_kid from the
     * value this call returns, so a retry that succeeds later has no way to
     * report it. Deferring a group management key therefore leaves the port
     * unauthorised with nothing left to authorise it; let the handshake fail
     * and restart instead.
     */
    if (mgmt_key || (k->k_flags & IEEE80211_KEY_MLO) ||
        (err != EBUSY && err != EAGAIN) || ni != ic->ic_bss)
        return err == EBUSY ? EAGAIN : err;
    for (unsigned i = 0; i < sc->sc_setkey_nkeys; ++i) {
        auto &queued = sc->sc_setkey_arg[(sc->sc_setkey_tail + i) % IWX_SETKEY_NKEYS];
        if (queued.ni == ni && queued.k == k && queued.assoc_gen == assoc_gen) {
            queued.expected = *k;
            return EBUSY;
        }
    }

    // net80211 reserves EBUSY for an accepted asynchronous install.
    if (sc->sc_setkey_nkeys >= nitems(sc->sc_setkey_arg))
        return EAGAIN;

    struct iwx_setkey_arg *a = &sc->sc_setkey_arg[sc->sc_setkey_cur];
    a->ni = ieee80211_ref_node(ni);
    a->k = k;
    a->assoc_gen = ni->ni_assoc_gen;
    a->expected = *k;
    ++ni->ni_m4.deferred_keys;
    sc->sc_setkey_cur = (sc->sc_setkey_cur + 1) % nitems(sc->sc_setkey_arg);
    sc->sc_setkey_nkeys++;
    static_cast<ItlIwx *>(sc->sc_dev.hal)->iwx_add_task(sc, systq, &sc->sc_setkey_task);
    return EBUSY;
}

int ItlIwx::
iwx_set_key_hw(struct ieee80211com *ic, struct ieee80211_node *ni,
               struct ieee80211_key *k)
{
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    struct iwx_add_sta_key_cmd cmd;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    // TKIP uses the existing net80211 software key and packet processing.
    if (sc->sc_use_mld_api &&
        (k->k_cipher == IEEE80211_CIPHER_CCMP ||
         k->k_cipher == IEEE80211_CIPHER_GCMP_256))
        return that->iwx_mld_set_key(sc, ni, k, 0);
    if (sc->sc_use_mld_api && ieee80211_is_bip_cipher(k->k_cipher) &&
        (k->k_flags & (IEEE80211_KEY_IGTK | IEEE80211_KEY_BIGTK))) {
        int err = 0;
        if (k->k_cipher == IEEE80211_CIPHER_BIP &&
            (k->k_flags & IEEE80211_KEY_IGTK)) {
            err = ieee80211_set_key(ic, ni, k);
            if (err)
                return err;
        }
        err = that->iwx_mld_set_key(sc, ni, k, 0);
        /*
         * Leave the slot empty for every BIP cipher, not just BIP-CMAC: a
         * half-populated slot still reads as "the same key" to
         * ieee80211_must_update_group_key() and the next message 3 would skip
         * the install instead of retrying it.
         */
        if (err)
            ieee80211_delete_key(ic, ni, k);
        return err;
    }

    if (k->k_cipher == IEEE80211_CIPHER_GCMP_256 &&
        !(ic->ic_caps & IEEE80211_C_GCMP_256))
        return ieee80211_set_key(ic, ni, k);
    if (k->k_cipher != IEEE80211_CIPHER_CCMP &&
        k->k_cipher != IEEE80211_CIPHER_GCMP_256) {
        /* Fallback to software crypto for other ciphers. */
        return (ieee80211_set_key(ic, ni, k));
    }

    memset(&cmd, 0, sizeof(cmd));

    cmd.common.key_flags = htole16(
                                   (k->k_cipher == IEEE80211_CIPHER_GCMP_256 ?
                                    IWX_STA_KEY_FLG_GCMP : IWX_STA_KEY_FLG_CCM) |
                                   IWX_STA_KEY_FLG_WEP_KEY_MAP |
                                   ((k->k_id << IWX_STA_KEY_FLG_KEYID_POS) &
                                    IWX_STA_KEY_FLG_KEYID_MSK));
    if (k->k_flags & IEEE80211_KEY_GROUP) {
        cmd.common.key_offset = 1;
        cmd.common.key_flags |= htole16(IWX_STA_KEY_MULTICAST);
    } else
        cmd.common.key_offset = 0;

    if (k->k_cipher == IEEE80211_CIPHER_GCMP_256)
        cmd.common.key_flags |= htole16(IWX_STA_KEY_FLG_KEY_32BYTES);
    if (ni != NULL && !(k->k_flags & IEEE80211_KEY_GROUP) &&
        (ni->ni_flags & IEEE80211_NODE_MFP))
        cmd.common.key_flags |= htole16(IWX_STA_KEY_MFP);
    memcpy(cmd.common.key, k->k_key, MIN(sizeof(cmd.common.key), k->k_len));
    cmd.common.sta_id = IWX_STATION_ID;

    cmd.transmit_seq_cnt = htole64(k->k_tsc);

    uint32_t status = IWX_ADD_STA_SUCCESS;
    int err = that->iwx_send_cmd_pdu_status(sc, IWX_ADD_STA_KEY,
        sizeof(cmd), &cmd, &status);
    return err ? err : (status == IWX_ADD_STA_SUCCESS ? 0 : EIO);
}

void
iwx_setkey_queue_reset(struct iwx_softc *sc)
{
    task_del(systq, &sc->sc_setkey_task);
    for (auto &entry : sc->sc_setkey_arg)
        if (entry.ni)
            ieee80211_release_node(&sc->sc_ic, entry.ni);
    memset(sc->sc_setkey_arg, 0, sizeof(sc->sc_setkey_arg));
    sc->sc_setkey_cur = sc->sc_setkey_tail = sc->sc_setkey_nkeys = 0;
    sc->sc_setkey_epoch++;
}

void ItlIwx::
iwx_setkey_task(void *arg)
{
    struct iwx_softc *sc = (struct iwx_softc *)arg;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwx_setkey_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }

    const unsigned epoch = sc->sc_setkey_epoch;
    const int generation = sc->sc_generation;
    auto *ic = &sc->sc_ic;
    int s = splnet();
    while (sc->sc_setkey_nkeys && !(sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
        auto entry = sc->sc_setkey_arg[sc->sc_setkey_tail];
        memset(&sc->sc_setkey_arg[sc->sc_setkey_tail], 0, sizeof(entry));
        sc->sc_setkey_tail = (sc->sc_setkey_tail + 1) % IWX_SETKEY_NKEYS;
        --sc->sc_setkey_nkeys;
        const auto current = [&]() {
            return epoch == sc->sc_setkey_epoch && generation == sc->sc_generation &&
                ic->ic_state == IEEE80211_S_RUN && sc->ns_nstate == IEEE80211_S_RUN &&
                entry.ni == ic->ic_bss && entry.assoc_gen == entry.ni->ni_assoc_gen &&
                entry.k->k_cipher == entry.expected.k_cipher &&
                entry.k->k_id == entry.expected.k_id && entry.k->k_len == entry.expected.k_len &&
                entry.k->k_flags == entry.expected.k_flags &&
                !memcmp(entry.k->k_key, entry.expected.k_key, entry.expected.k_len);
        };
        const int error = current() ? that->iwx_set_key_hw(ic, entry.ni, entry.k) : 0;
        // The command sleeps: re-check the association and key before publishing authorization.
        if (current()) {
            if (error) {
                IEEE80211_SEND_MGMT(ic, entry.ni, IEEE80211_FC0_SUBTYPE_DEAUTH,
                    IEEE80211_REASON_AUTH_LEAVE);
                ieee80211_new_state(ic, IEEE80211_S_SCAN, -1);
            } else {
                if (entry.k == &entry.ni->ni_pairwise_key)
                    iwx_rx_seed_rsc(entry.ni);
                ieee80211_deferred_key_done(ic, entry.ni);
            }
        } else if (entry.ni == ic->ic_bss &&
            entry.assoc_gen == entry.ni->ni_assoc_gen && epoch == sc->sc_setkey_epoch) {
            // A newer install owns the same slot and has its own pending count.
            ieee80211_deferred_key_done(ic, entry.ni);
        }
        ieee80211_release_node(ic, entry.ni);
        memset(&entry, 0, sizeof(entry));
        if (error || epoch != sc->sc_setkey_epoch || generation != sc->sc_generation)
            break;
    }
    splx(s);
}

void ItlIwx::
iwx_delete_key(struct ieee80211com *ic, struct ieee80211_node *ni,
               struct ieee80211_key *k)
{
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_softc;
    struct iwx_add_sta_key_cmd cmd;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);

    if (sc->sc_use_mld_api &&
        (k->k_cipher == IEEE80211_CIPHER_CCMP ||
         k->k_cipher == IEEE80211_CIPHER_GCMP_256)) {
        int err = that->iwx_mld_set_key(sc, ni, k, 1);
        if (err)
            XYLogE("MLD key removal failed: %d\n", err);
        ieee80211_delete_key(ic, ni, k);
        return;
    }
    if (sc->sc_use_mld_api && ieee80211_is_bip_cipher(k->k_cipher) &&
        (k->k_flags & (IEEE80211_KEY_IGTK | IEEE80211_KEY_BIGTK))) {
        int err = that->iwx_mld_set_key(sc, ni, k, 1);
        if (err)
            XYLogE("MLD management key removal failed: %d\n", err);
        ieee80211_delete_key(ic, ni, k);
        return;
    }

    if (k->k_cipher != IEEE80211_CIPHER_CCMP &&
        k->k_cipher != IEEE80211_CIPHER_GCMP_256) {
        /* Fallback to software crypto for other ciphers. */
        ieee80211_delete_key(ic, ni, k);
        return;
    }

    memset(&cmd, 0, sizeof(cmd));

    cmd.common.key_flags = htole16(IWX_STA_KEY_NOT_VALID |
                                   IWX_STA_KEY_FLG_NO_ENC | IWX_STA_KEY_FLG_WEP_KEY_MAP |
                                   ((k->k_id << IWX_STA_KEY_FLG_KEYID_POS) &
                                    IWX_STA_KEY_FLG_KEYID_MSK));
    memcpy(cmd.common.key, k->k_key, MIN(sizeof(cmd.common.key), k->k_len));
    if (k->k_flags & IEEE80211_KEY_GROUP)
        cmd.common.key_offset = 1;
    else
        cmd.common.key_offset = 0;
    cmd.common.sta_id = IWX_STATION_ID;

    int err = that->iwx_send_cmd_pdu(sc, IWX_ADD_STA_KEY, IWX_CMD_ASYNC, sizeof(cmd), &cmd);
    if (err)
        XYLogE("%s: IWX_ADD_STA_KEY delete failed err=%d\n", __FUNCTION__, err);
    ieee80211_delete_key(ic, ni, k);
}

void ItlIwx::
iwx_newstate_task(void *psc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_softc *sc = (struct iwx_softc *)psc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_newstate_task(arg0);
                return kIOReturnSuccess;
            }, psc);
        return;
    }
    // The setup owner requeues the latest infrastructure transition after publishing or rolling back.
    if (iwx_awdl_listener_setting_up(sc) || iwx_awdl_ch6_roc_preparing(sc))
        return;
    struct ieee80211com *ic = &sc->sc_ic;
    enum ieee80211_state nstate = sc->ns_nstate;
    enum ieee80211_state ostate = ic->ic_state;
    int generation = sc->sc_generation;
    int arg = sc->ns_arg;
    int err = 0, s = splnet();
    bool reuseMac = false;
#ifdef AIRPORT_WCL
    iwx_publish_diagnostics(sc);
#endif

    XYLog("%s sc->sc_flags & IWX_FLAG_SHUTDOWN %s\n", __FUNCTION__, sc->sc_flags & IWX_FLAG_SHUTDOWN ? "true" : "false");
    if (sc->sc_flags & IWX_FLAG_SHUTDOWN) {
        /* iwx_stop() is waiting for us. */
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }

    if (ostate == IEEE80211_S_SCAN) {
        if (nstate == ostate) {
            if (sc->sc_flags & IWX_FLAG_SCANNING) {
#ifdef AIRPORT_WCL
                if ((ic->ic_wcl_join_requested && !ic->ic_wcl_scan_requested &&
                     !sc->sc_scan_wcl_join) ||
                    (ic->ic_wcl_scan_requested &&
                     (!sc->sc_scan_wcl_owned || ic->ic_wcl_scan_restart))) {
                    err = that->iwx_scan_abort(sc);
                    if (err)
                        goto out;
                } else
#endif
                {
                    //                refcnt_rele_wake(&sc->task_refs);
                    splx(s);
                    return;
                }
            }
        }
    }

    if (!sc->sc_use_mld_api && ostate == IEEE80211_S_RUN && nstate <= ostate && ic->ic_awdl_shared_phy) {
        // Keep the station binding alive through peer removal and the handle's delayed END.
        sc->sc_awdl_legacy_share.leaving = false;
        that->iwx_awdl_stop(ic);
        if (generation != sc->sc_generation || (sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
            splx(s);
            return;
        }
        if (ic->ic_awdl_shared_phy) {
            if (iwx_awdl_listener_is_up(sc)) {
                sc->sc_awdl_legacy_share.leaving = true;
                if (!timeout_add_msec(&sc->sc_legacy_timer, 10))
                    iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
            }
            splx(s);
            return;
        }
        if (nstate != sc->ns_nstate || arg != sc->ns_arg) {
            that->iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);
            splx(s);
            return;
        }
    }

    if (nstate <= ostate) {
        switch (ostate) {
            case IEEE80211_S_RUN:
                if (sc->sc_use_mld_api &&
                    (sc->sc_flags & IWX_FLAG_BGSCAN)) {
                    err = that->iwx_scan_abort(sc);
                    if (err)
                        goto out;
                }
                // A direct reassociation can hand MAC 0 to AUTH in this
                // worker. Never park it across a scan or an address change.
#ifdef AIRPORT_WCL
                reuseMac = nstate == IEEE80211_S_AUTH && sc->sc_use_mld_api &&
                    ic->ic_opmode == IEEE80211_M_STA && !sc->sc_monitor.active && !sc->sc_sap.stack &&
                    sc->sc_mld_mac_associated && sc->sc_mld_active_links == 1 &&
                    !ic->ic_wcl_peer_is_mlo && !sc->sc_mld_link_updates &&
                    !(sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)) &&
                    (sc->sc_flags & IWX_FLAG_MAC_ACTIVE) && ic->ic_bss &&
                    reinterpret_cast<iwx_node *>(ic->ic_bss)->in_id == 0 &&
                    IEEE80211_ADDR_EQ(sc->sc_mld_mac_addr, ic->ic_myaddr);
#endif
                err = that->iwx_run_stop(sc, arg == IEEE80211_FC0_SUBTYPE_DISASSOC ||
                    arg == IEEE80211_FC0_SUBTYPE_DEAUTH);
                if (err)
                    goto out;
                /* FALLTHROUGH */
            case IEEE80211_S_ASSOC:
            case IEEE80211_S_AUTH:
                if (nstate <= IEEE80211_S_AUTH) {
                    err = that->iwx_deauth(sc, reuseMac);
                    if (err)
                        goto out;
                }
                /* FALLTHROUGH */
            case IEEE80211_S_SCAN:
            case IEEE80211_S_INIT:
                break;
        }

        /* Die now if iwx_stop() was called while we were sleeping. */
        if (generation != sc->sc_generation || (sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
            //            refcnt_rele_wake(&sc->task_refs);
            splx(s);
            return;
        }

        // Stop and deauth sleep. A replacement request must not inherit
        // ownership of the old firmware MAC.
        if (reuseMac && (!ic->ic_bss || reinterpret_cast<iwx_node *>(ic->ic_bss)->in_id != 0 ||
            (sc->sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)))) {
            err = ENXIO;
            goto out;
        }
        if (reuseMac && (nstate != sc->ns_nstate || arg != sc->ns_arg ||
            !IEEE80211_ADDR_EQ(sc->sc_mld_mac_addr, ic->ic_myaddr))) {
            err = that->iwx_mld_mac_ctxt_cmd(sc, reinterpret_cast<iwx_node *>(ic->ic_bss),
                IWX_FW_CTXT_ACTION_REMOVE, 0);
            if (err || generation != sc->sc_generation)
                goto out;
            sc->sc_flags &= ~IWX_FLAG_MAC_ACTIVE;
            reuseMac = false;
        }
        if (nstate != sc->ns_nstate || arg != sc->ns_arg) {
            that->iwx_del_task(sc, sc->sc_nswq, &sc->newstate_task);
            nstate = sc->ns_nstate;
            arg = sc->ns_arg;
        }
    }

    switch (nstate) {
        case IEEE80211_S_INIT:
            break;

        case IEEE80211_S_SCAN:
#ifdef AIRPORT_WCL
            {
                const uint64_t scanNow = iwx_uptime_us();
                const bool transferHold = !ic->ic_wcl_join_requested &&
                    (!ic->ic_wcl_scan_requested || iwx_awdl_wildcard_scan(ic)) &&
                    iwx_awdl_transfer_active(sc, scanNow);
                const auto resume = __atomic_load_n(&sc->sc_awdl_scan_resume_us, __ATOMIC_RELAXED);
                const bool discoveryHold = ic->ic_awdl_want_data && scanNow < resume &&
                    (!ic->ic_wcl_scan_requested || (iwx_awdl_wildcard_scan(ic) &&
                        (ic->ic_awdl_peer_cycle_tu || sc->sc_use_mld_api)));
                if (ostate == IEEE80211_S_SCAN && !ic->ic_wcl_join_requested &&
                    (transferHold || discoveryHold)) {
                    if (transferHold && !discoveryHold)
                        __atomic_store_n(&sc->sc_awdl_scan_resume_us,
                            scanNow + 1000000ULL, __ATOMIC_RELAXED);
                    IC2IFP(ic)->if_timer = 1;
                    splx(s);
                    return;
                }
                __atomic_store_n(&sc->sc_awdl_scan_resume_us, 0, __ATOMIC_RELAXED);

            }
#endif
            {
                const bool wclJoin =
#ifdef AIRPORT_WCL
                    ic->ic_wcl_join_requested;
#else
                    false;
#endif
                if (sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc) && sc->sc_listener_go &&
                    ic->ic_state != IEEE80211_S_RUN &&
                    (wclJoin || !iwx_awdl_transfer_active(sc, iwx_uptime_us()))) {
                    // Disconnected full-band UMAC scans return 0 beacons on BE200 FW92 while a
                    // standalone IBSS GO holds the radio; tear down the idle/yielding GO first.
                    err = that->iwx_awdl_mld_standing_stop(sc, false);
                    if (generation != sc->sc_generation || (sc->sc_flags & IWX_FLAG_SHUTDOWN)) {
                        splx(s);
                        return;
                    }
                    if (err == EBUSY) {
                        sc->sc_listener_stop_pending = true;
                        IC2IFP(ic)->if_timer = 1;
                        splx(s);
                        return;
                    }
                    if (err)
                        break;
                }
            }
            err = that->iwx_scan(sc);
            if (err)
                break;
            //        refcnt_rele_wake(&sc->task_refs);
            splx(s);
            return;

        case IEEE80211_S_AUTH:
            err = that->iwx_auth(sc, reuseMac);
            break;

        case IEEE80211_S_ASSOC:
            err = that->iwx_rs_init(sc, (iwx_node *)ic->ic_bss, false);
            if (err) {
                XYLogE("%s: could not init rate scaling (error %d)\n",
                      DEVNAME(sc), err);
                goto out;
            }
            break;

        case IEEE80211_S_RUN:
            err = that->iwx_run(sc);
            break;
    }

out:
    if (generation == sc->sc_generation && (sc->sc_flags & IWX_FLAG_SHUTDOWN) == 0) {
        if (err) {
#ifdef AIRPORT_WCL
            iwx_record_diagnostic(sc, "state-error", __FUNCTION__, __LINE__, err, 0, ostate, nstate);
            iwx_publish_diagnostics(sc);
#endif
            /* A scan refused before LAR settled is a deferral, not a fault:
             * restarting the firmware here is exactly what upstream's gate
             * exists to avoid. The flag stays set so the request can be issued
             * once the domain arrives; clearing it here dropped the scan. */
            if (!sc->sc_scan_lar_deferred)
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        }
        else if (nstate == sc->ns_nstate && arg == sc->ns_arg) {
            sc->sc_newstate(ic, nstate, arg);
            if (nstate == IEEE80211_S_RUN && sc->sc_listener_failed_chan &&
                iwx_awdl_station_channel(sc) != sc->sc_listener_failed_home) {
                sc->sc_listener_failed_chan = 0;
                sc->sc_listener_failed_home = 0;
            }
            if (nstate == IEEE80211_S_RUN && sc->sc_mcc_request_pending)
                that->iwx_add_task(sc, systq, &sc->mcc_task);
        }
    }
    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

int ItlIwx::
iwx_newstate(struct ieee80211com *ic, enum ieee80211_state nstate, int arg)
{
    struct _ifnet *ifp = IC2IFP(ic);
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    struct ieee80211_node *ni = ic->ic_bss;

    if (sc->sc_monitor.active && nstate != IEEE80211_S_RUN && nstate != IEEE80211_S_INIT)
        return EBUSY;

    /*
     * Prevent attemps to transition towards the same state, unless
     * we are scanning in which case a SCAN -> SCAN transition
     * triggers another scan iteration. And AUTH -> AUTH is needed
     * to support band-steering.
     */
    if (sc->ns_nstate == nstate && nstate != IEEE80211_S_SCAN &&
        nstate != IEEE80211_S_AUTH)
        return 0;

    if (nstate != IEEE80211_S_RUN) {
        sc->sc_ext_cca_request = 0;
        ieee80211_beacon_miss_reset(ic);
    }
    if (nstate == IEEE80211_S_AUTH && ni) {
        static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
        if (!IEEE80211_ADDR_EQ(sc->sc_ext_cca_peer, zero) &&
            IEEE80211_ADDR_EQ(ni->ni_bssid, sc->sc_ext_cca_peer))
            ic->ic_xflags |= IEEE80211_F_EXT_CCA20;
        else {
            memset(sc->sc_ext_cca_peer, 0, sizeof(sc->sc_ext_cca_peer));
            ic->ic_xflags &= ~IEEE80211_F_EXT_CCA20;
        }
    } else if (nstate == IEEE80211_S_INIT || (ic->ic_state == IEEE80211_S_RUN &&
        nstate != IEEE80211_S_RUN && (ic->ic_xflags & IEEE80211_F_EXT_CCA20))) {
        memset(sc->sc_ext_cca_peer, 0, sizeof(sc->sc_ext_cca_peer));
        ic->ic_xflags &= ~IEEE80211_F_EXT_CCA20;
    }

    if (ic->ic_state == IEEE80211_S_RUN) {
        if (nstate == IEEE80211_S_SCAN) {
            /*
             * During RUN->SCAN we don't call sc_newstate() so
             * we must stop A-MPDU Tx ourselves in this case.
             */
            ieee80211_stop_ampdu_tx(ic, ni, -1);
            ieee80211_ba_del(ni);
        }
        that->iwx_del_task(sc, iwx_ba_task_queue(sc), &sc->ba_task);
        that->iwx_del_task(sc, systq, &sc->mac_ctxt_task);
        that->iwx_del_task(sc, systq, &sc->chan_ctxt_task);
    }
    if (nstate != IEEE80211_S_RUN)
        iwx_setkey_queue_reset(sc);

#ifdef AIRPORT_WCL
    if (nstate != IEEE80211_S_SCAN || ic->ic_wcl_join_requested) {
        __atomic_store_n(&sc->sc_awdl_scan_resume_us, 0, __ATOMIC_RELAXED);
    } else if (ic->ic_wcl_scan_requested) {
        // An offline MLD hunt can use the remainder of a completed scan's
        // window. Only a known peer may start one on an incoming request.
        const uint16_t peerCycle = ic->ic_awdl_peer_cycle_tu;
        const bool protect = ic->ic_state == IEEE80211_S_SCAN &&
            iwx_awdl_standalone_roc(sc) && itlAWDLStandingFlag() && ic->ic_awdl_want_data &&
            iwx_awdl_wildcard_scan(ic);
        if (!protect || (!peerCycle && !sc->sc_use_mld_api)) {
            __atomic_store_n(&sc->sc_awdl_scan_resume_us, 0, __ATOMIC_RELAXED);
        } else if (peerCycle) {
            // A replacement can shorten a cold-search deadline, never extend it.
            const auto resume = __atomic_load_n(&sc->sc_awdl_scan_resume_us, __ATOMIC_RELAXED);
            const uint64_t peerEnd = iwx_uptime_us() + peerCycle * IEEE80211_DUR_TU;
            if (!resume || peerEnd < resume)
                __atomic_store_n(&sc->sc_awdl_scan_resume_us, peerEnd, __ATOMIC_RELAXED);
        }
    }
#endif
    sc->ns_nstate = nstate;
    sc->ns_arg = arg;

    that->iwx_add_task(sc, sc->sc_nswq, &sc->newstate_task);

    return 0;
}

void ItlIwx::
iwx_sae_join_task(void *psc)
{
    struct iwx_softc *sc = static_cast<struct iwx_softc *>(psc);
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    struct SaeJoinWork {
        struct ieee80211_node *node;
        uint8_t bssid[IEEE80211_ADDR_LEN];
#ifdef IEEE80211_SAE_HNP_COMPAT
        uint8_t password[63];
#endif
        uint8_t pt[64];
        uint8_t ownaddr[IEEE80211_ADDR_LEN];
        struct ieee80211_sae_auth auth;
        bool auth_valid;
        uint8_t pwe[64];
#ifdef IEEE80211_SAE_HNP_COMPAT
        size_t password_len;
#endif
        uint32_t request_generation;
        uint32_t device_generation;
        uint32_t scan_generation;
        uint32_t password_generation;
        int expected_state;
        int force_reauth;
        int error;
        bool h2e;
        bool pt_valid;
        bool current;
    } work = {};
    work.error = -1;

    IOReturn result = that->getMainCommandGate()->runAction(
        [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
            ItlIwx *self = static_cast<ItlIwx *>(arg0);
            struct iwx_softc *softc = &self->com;
            struct ieee80211com *controller = &softc->sc_ic;
            auto *w = static_cast<SaeJoinWork *>(arg1);
            int s = splnet();
            if (!softc->sc_sae_join_pending) {
                splx(s);
                return kIOReturnNotReady;
            }
            softc->sc_sae_join_pending = 0;
            w->request_generation = softc->sc_sae_join_generation;
            w->device_generation = softc->sc_sae_join_device_generation;
            w->scan_generation = softc->sc_sae_join_scan_generation;
            w->password_generation = softc->sc_sae_join_password_generation;
            w->expected_state = softc->sc_sae_join_state;
            w->force_reauth = softc->sc_sae_join_force_reauth;
            memcpy(w->bssid, softc->sc_sae_join_bssid, sizeof(w->bssid));
            w->current = !(softc->sc_flags & IWX_FLAG_SHUTDOWN) &&
                softc->sc_generation == w->device_generation &&
                softc->sc_scan_generation == w->scan_generation &&
                controller->ic_sae_generation == w->password_generation &&
                controller->ic_state == w->expected_state &&
                (controller->ic_if.if_flags & IFF_RUNNING) != 0;
            if (w->current) {
                w->node = ieee80211_find_node(controller, w->bssid);
                if (w->node != nullptr) {
                    w->node = ieee80211_ref_node(w->node);
                    w->h2e = (w->node->ni_rsnxecaps &
                        IEEE80211_RSNXECAP_H2E) != 0;
                    memcpy(w->ownaddr, controller->ic_myaddr,
                        sizeof(w->ownaddr));
                    w->auth_valid = ieee80211_sae_select_auth(controller,
                        w->node, &w->auth) == 0;
                    if (w->h2e && controller->ic_sae_pt_valid) {
                        memcpy(w->pt, controller->ic_sae_pt,
                            sizeof(w->pt));
                        w->pt_valid = true;
#ifdef IEEE80211_SAE_HNP_COMPAT
                    } else if (w->node->ni_chan != nullptr &&
                        ieee80211_sae_hnp_compat_allowed(w->h2e,
                            w->node->ni_chan->ic_freq)) {
                        w->password_len = controller->ic_sae_password_len;
                        if (w->password_len <= sizeof(w->password))
                            memcpy(w->password, controller->ic_sae_password,
                                w->password_len);
                        else
                            w->password_len = 0;
#endif
                    }
                }
            }
            splx(s);
            return kIOReturnSuccess;
        }, that, &work);
    if (result == kIOReturnSuccess && work.current && work.node != nullptr && work.auth_valid) {
        if (work.h2e && work.pt_valid)
            work.error = ieee80211_sae_derive_password_elem(work.pwe,
                work.pt, work.auth.ownaddr, work.auth.peeraddr);
#ifdef IEEE80211_SAE_HNP_COMPAT
        else if (!work.h2e && work.password_len != 0 &&
            work.node->ni_chan != nullptr &&
            ieee80211_sae_hnp_compat_allowed(work.h2e,
                work.node->ni_chan->ic_freq))
            work.error = ieee80211_sae_derive_password_elem_hnp(work.pwe,
                work.password, work.password_len, work.auth.ownaddr, work.auth.peeraddr);
        explicit_bzero(work.password, sizeof(work.password));
        work.password_len = 0;
#endif
    }

    if (result == kIOReturnSuccess) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
                ItlIwx *self = static_cast<ItlIwx *>(arg0);
                struct iwx_softc *softc = &self->com;
                struct ieee80211com *controller = &softc->sc_ic;
                auto *w = static_cast<SaeJoinWork *>(arg1);
                int s = splnet();
                struct ieee80211_sae_auth auth;
                bool auth_current = w->auth_valid && w->node != nullptr &&
                    ieee80211_sae_select_auth(controller, w->node, &auth) == 0 &&
                    memcmp(&auth, &w->auth, sizeof(auth)) == 0;
                bool current = w->current && auth_current &&
                    !(softc->sc_flags & IWX_FLAG_SHUTDOWN) &&
                    softc->sc_generation == w->device_generation &&
                    softc->sc_scan_generation == w->scan_generation &&
                    softc->sc_sae_join_generation == w->request_generation &&
                    controller->ic_sae_generation == w->password_generation &&
                    controller->ic_state == w->expected_state &&
                    ieee80211_find_node(controller, w->bssid) == w->node &&
                    w->node != nullptr &&
                    (((w->node->ni_rsnxecaps & IEEE80211_RSNXECAP_H2E) != 0) ==
                        w->h2e) &&
                    memcmp(controller->ic_myaddr, w->ownaddr,
                        sizeof(w->ownaddr)) == 0;
                if (current && w->error == 0) {
                    memcpy(controller->ic_sae_pwe, w->pwe,
                        sizeof(controller->ic_sae_pwe));
                    controller->ic_sae_auth = w->auth;
                    controller->ic_sae_pwe_valid = 1;
                    controller->ic_xflags |= IEEE80211_F_SAE_PWE;
                    controller->ic_sae_defer_active = 1;
                    ieee80211_node_join_bss(controller, w->node,
                        w->force_reauth);
                    controller->ic_sae_defer_active = 0;
                } else if (current) {
                    explicit_bzero(controller->ic_sae_pwe,
                        sizeof(controller->ic_sae_pwe));
                    controller->ic_sae_pwe_valid = 0;
                    controller->ic_xflags &= ~IEEE80211_F_SAE_PWE;
                    ieee80211_new_state(controller, IEEE80211_S_SCAN, -1);
                } else if (softc->sc_sae_join_generation == w->request_generation &&
                    !(softc->sc_flags & IWX_FLAG_SHUTDOWN) &&
                    controller->ic_state == w->expected_state &&
                    (controller->ic_if.if_flags & IFF_UP)) {
                    /*
                     * Still the newest request and the state machine is where we
                     * left it, so nothing else will ever issue this join. The
                     * usual cause is the private address rotating while the
                     * element was being derived; start over from the scan so it
                     * is derived again for the address that is current now.
                     */
                    ieee80211_new_state(controller, IEEE80211_S_SCAN, -1);
                }
                splx(s);
                return kIOReturnSuccess;
            }, that, &work);
    }

    if (work.node != nullptr)
        ieee80211_unref_node(&work.node);
    explicit_bzero(&work, sizeof(work));
}

int ItlIwx::
iwx_defer_sae_join(struct ieee80211com *ic, const uint8_t *bssid,
    int force_reauth)
{
    struct iwx_softc *sc = (struct iwx_softc *)ic->ic_if.if_softc;
    int s;

    if (sc == nullptr || bssid == nullptr || sc->sc_nswq == nullptr)
        return EINVAL;
    s = splnet();
    if (sc->sc_flags & IWX_FLAG_SHUTDOWN) {
        splx(s);
        return EBUSY;
    }
    memcpy(sc->sc_sae_join_bssid, bssid, sizeof(sc->sc_sae_join_bssid));
    ++sc->sc_sae_join_generation;
    sc->sc_sae_join_device_generation = sc->sc_generation;
    sc->sc_sae_join_scan_generation = sc->sc_scan_generation;
    sc->sc_sae_join_password_generation = ic->ic_sae_generation;
    sc->sc_sae_join_state = ic->ic_state;
    sc->sc_sae_join_force_reauth = force_reauth;
    sc->sc_sae_join_pending = 1;
    task_add(sc->sc_nswq, &sc->sc_sae_join_task);
    splx(s);
    return 0;
}
