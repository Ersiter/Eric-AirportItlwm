// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"
#include "if_iwxapi86.h"

void
iwx_scan_state_reset(struct iwx_softc *sc)
{
    sc->sc_scan_generation++;
    sc->sc_scan_task_generation = 0;
    sc->sc_scan_task_device_generation = 0;
    sc->sc_scan_next_channel = 0;
    sc->sc_scan_batch = 0;
    sc->sc_scan_active = 0;
    sc->sc_scan_batch_pending = 0;
    sc->sc_scan_batch_channels = 0;
    sc->sc_scan_bgscan = 0;
    sc->sc_scan_wcl_owned = 0;
    sc->sc_scan_wcl_join = 0;
}

uint8_t ItlIwx::
iwx_umac_scan_fill_channels(struct iwx_softc *sc,
                            struct iwx_scan_channel_cfg_umac *chan, int n_ssids, int bgscan)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_channel *c;
    uint8_t nchan;

#ifdef AIRPORT_WCL
    const bool wclRestricted = ic->ic_wcl_scan_restricted &&
        (ic->ic_wcl_scan_requested || (ic->ic_wcl_join_requested && !bgscan));
#endif

    for (nchan = 0, c = &ic->ic_channels[1];
         c <= &ic->ic_channels[IEEE80211_CHAN_MAX] &&
         nchan < sc->sc_capa_n_scan_channels;
         c++) {
        uint8_t channel_num;

        if (c->ic_flags == 0)
            continue;
#ifdef AIRPORT_WCL
        if (!AirportWCL::scanChannelSelected(ic->ic_wcl_scan_channels,
                ic->ic_wcl_scan_channels6GHz, IEEE80211_IS_CHAN_6GHZ(c),
                wclRestricted,
                ieee80211_chan2number(ic, c)))
            continue;
        /* An unrestricted background 6 GHz sweep stays on the PSC grid. */
        if (IEEE80211_IS_CHAN_6GHZ(c) && bgscan && !wclRestricted &&
            !AirportWCL::is6GHzPsc(ieee80211_chan2number(ic, c)))
            continue;
#endif

        if (IEEE80211_IS_CHAN_6GHZ(c) &&
            !isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
            continue;
        channel_num = ieee80211_mhz2ieee(c->ic_freq, c->ic_flags);
        if (isset(sc->sc_ucode_api,
                  IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER)) {
            chan->v2.channel_num = channel_num;
            if (IEEE80211_IS_CHAN_6GHZ(c))
                chan->v2.band = IWX_PHY_BAND_6;
            else if (IEEE80211_IS_CHAN_2GHZ(c))
                chan->v2.band = IWX_PHY_BAND_24;
            else
                chan->v2.band = IWX_PHY_BAND_5;
            chan->v2.iter_count = 1;
            chan->v2.iter_interval = 0;
        } else {
            chan->v1.channel_num = channel_num;
            chan->v1.iter_count = 1;
            chan->v1.iter_interval = htole16(0);
        }

#ifdef AIRPORT_WCL
        /* UMAC decides whether it may transmit; every active-scan channel
         * must still select the directed SSID in the command. */
        if (n_ssids != 0)
#else
        if (n_ssids != 0 && !bgscan)
#endif
            chan->flags = htole32(1 << 0); /* select SSID 0 */
        chan++;
        nchan++;
    }

    return nchan;
}

int ItlIwx::
iwx_fill_probe_req_v1(struct iwx_softc *sc, struct iwx_scan_probe_req_v1 *preq1)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_scan_probe_req preq2;
    int err, i;

    err = iwx_fill_probe_req(sc, &preq2);
    if (err)
        return err;

    preq1->mac_header = preq2.mac_header;
    for (i = 0; i < nitems(preq1->band_data); i++)
        preq1->band_data[i] = preq2.band_data[i];
    preq1->common_data = preq2.common_data;
    memcpy(preq1->buf, preq2.buf, sizeof(preq1->buf));
    return 0;
}

int ItlIwx::
iwx_fill_probe_req(struct iwx_softc *sc, struct iwx_scan_probe_req *preq)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_frame *wh = (struct ieee80211_frame *)preq->buf;
    struct ieee80211_rateset *rs;
    size_t remain = sizeof(preq->buf);
    uint8_t *frm, *pos;

    memset(preq, 0, sizeof(*preq));

    if (remain < sizeof(*wh) + 2)
        return ENOBUFS;

    /*
     * Build a probe request frame.  Most of the following code is a
     * copy & paste of what is done in net80211.
     */
    wh->i_fc[0] = IEEE80211_FC0_VERSION_0 | IEEE80211_FC0_TYPE_MGT |
    IEEE80211_FC0_SUBTYPE_PROBE_REQ;
    wh->i_fc[1] = IEEE80211_FC1_DIR_NODS;
    IEEE80211_ADDR_COPY(wh->i_addr1, etherbroadcastaddr);
    IEEE80211_ADDR_COPY(wh->i_addr2, ic->ic_myaddr);
    IEEE80211_ADDR_COPY(wh->i_addr3, etherbroadcastaddr);
    *(uint16_t *)&wh->i_dur[0] = 0;    /* filled by HW */
    *(uint16_t *)&wh->i_seq[0] = 0;    /* filled by HW */

    frm = (uint8_t *)(wh + 1);
    *frm++ = IEEE80211_ELEMID_SSID;
    *frm++ = 0;
    /* hardware inserts SSID */

    /* Tell the firmware where the MAC header is. */
    preq->mac_header.offset = 0;
    preq->mac_header.len = htole16(frm - (uint8_t *)wh);
    remain -= frm - (uint8_t *)wh;

    /* Fill in 2GHz IEs and tell firmware where they are. */
    rs = &ic->ic_sup_rates[IEEE80211_MODE_11G];
    if (rs->rs_nrates > IEEE80211_RATE_SIZE) {
        if (remain < 4 + rs->rs_nrates)
            return ENOBUFS;
    } else if (remain < 2 + rs->rs_nrates)
        return ENOBUFS;
    preq->band_data[0].offset = htole16(frm - (uint8_t *)wh);
    pos = frm;
    frm = ieee80211_add_rates(frm, rs);
    if (rs->rs_nrates > IEEE80211_RATE_SIZE)
        frm = ieee80211_add_xrates(frm, rs);
    remain -= frm - pos;

    if (isset(sc->sc_enabled_capa,
              IWX_UCODE_TLV_CAPA_DS_PARAM_SET_IE_SUPPORT)) {
        if (remain < 3)
            return ENOBUFS;
        *frm++ = IEEE80211_ELEMID_DSPARMS;
        *frm++ = 1;
        *frm++ = 0;
        remain -= 3;
    }
    preq->band_data[0].len = htole16(frm - pos);

    if (sc->sc_nvm.sku_cap_band_52GHz_enable) {
        /* Fill in 5GHz IEs. */
        rs = &ic->ic_sup_rates[IEEE80211_MODE_11A];
        if (rs->rs_nrates > IEEE80211_RATE_SIZE) {
            if (remain < 4 + rs->rs_nrates)
                return ENOBUFS;
        } else if (remain < 2 + rs->rs_nrates)
            return ENOBUFS;
        preq->band_data[1].offset = htole16(frm - (uint8_t *)wh);
        pos = frm;
        frm = ieee80211_add_rates(frm, rs);
        if (rs->rs_nrates > IEEE80211_RATE_SIZE)
            frm = ieee80211_add_xrates(frm, rs);
        preq->band_data[1].len = htole16(frm - pos);
        remain -= frm - pos;
        if (ic->ic_flags & IEEE80211_F_VHTON) {
            if (remain < sizeof(struct ieee80211_ie_vhtcap))
                return ENOBUFS;
            frm = ieee80211_add_vhtcaps(frm, ic);
            remain -= frm - pos;
            preq->band_data[1].len = htole16(frm - pos);
        }
    }

    /* Send 11n IEs on both 2GHz and 5GHz bands. */
    preq->common_data.offset = htole16(frm - (uint8_t *)wh);
    pos = frm;
    if (ic->ic_flags & IEEE80211_F_HTON) {
        if (remain < sizeof(struct ieee80211_ie_htcap))
            return ENOBUFS;
        frm = ieee80211_add_htcaps(frm, ic);
        /* XXX add WME info? */
    }
#ifdef AIRPORT_WCL
    /*
     * Joining an AP MLD probes the target BSSID for all of its links, as
     * wpa_supplicant_connect_ml_missing() does before an MLO connection.
     * The other links then come from the ML probe response even when they
     * were not heard in this scan.
     */
    if (ic->ic_wcl_join_requested && ic->ic_wcl_peer_is_mlo &&
        ic->ic_state != IEEE80211_S_RUN &&
        !IEEE80211_IS_MULTICAST(ic->ic_des_bssid)) {
        struct ieee80211_node *target =
            ieee80211_find_node(ic, ic->ic_des_bssid);

        if (remain < (size_t)(frm - pos) + 5)
            return ENOBUFS;
        IEEE80211_ADDR_COPY(wh->i_addr3, ic->ic_des_bssid);
        frm = ieee80211_add_ml_probe_req(frm,
            target != NULL && target->ni_mbssid_index != 0 ? -1 : 0);
    }
#endif

    preq->common_data.len = htole16(frm - pos);


    return 0;
}

int ItlIwx::
iwx_config_umac_scan(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_scan_config *scan_config;
    int err;
    size_t cmd_size;
    struct iwx_host_cmd hcmd = {
        .flags = 0,
        .id = iwx_cmd_id(IWX_SCAN_CFG_CMD, IWX_LONG_GROUP, 0),
    };
    uint8_t cmdver;

    if (!isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_REDUCED_SCAN_CONFIG))
        return iwx_config_legacy_umac_scan(sc);

    cmd_size = sizeof(*scan_config);

    scan_config = (struct iwx_scan_config *)malloc(cmd_size, 0, M_ZERO);
    if (scan_config == NULL)
        return ENOMEM;

    scan_config->tx_chains = htole32(iwx_fw_valid_tx_ant(sc));
    scan_config->rx_chains = htole32(iwx_fw_valid_rx_ant(sc));

    if (sc->sc_use_mld_api) {
        cmdver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_CFG_CMD);
        if (cmdver == IWX_FW_CMD_VER_UNKNOWN || cmdver < 5)
            scan_config->bcast_sta_id = 0xFF;
    } else {
        cmdver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_ADD_STA);
        if (cmdver == IWX_FW_CMD_VER_UNKNOWN || cmdver < 12) {
            scan_config->bcast_sta_id = IWX_AUX_STA_ID;
        } else {
            const uint8_t cfgver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_CFG_CMD);
            if (cfgver == IWX_FW_CMD_VER_UNKNOWN || cfgver < 5)
                scan_config->bcast_sta_id = 0xFF;
        }
    }

    hcmd.data[0] = scan_config;
    hcmd.len[0] = cmd_size;

    err = iwx_send_cmd(sc, &hcmd);
    ::free(scan_config);
    return err;
}

int ItlIwx::
iwx_config_legacy_umac_scan(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_scan_config_v2 *scan_config;
    struct ieee80211com *ic = &sc->sc_ic;
    int err, nchan;
    struct ieee80211_channel *c;
    size_t cmd_size;
    struct iwx_host_cmd hcmd = {
        .flags = 0,
        .id = iwx_cmd_id(IWX_SCAN_CFG_CMD, IWX_LONG_GROUP, 0),
    };
    static const uint32_t rates = (IWX_SCAN_CONFIG_RATE_1M |
                                   IWX_SCAN_CONFIG_RATE_2M | IWX_SCAN_CONFIG_RATE_5M |
                                   IWX_SCAN_CONFIG_RATE_11M | IWX_SCAN_CONFIG_RATE_6M |
                                   IWX_SCAN_CONFIG_RATE_9M | IWX_SCAN_CONFIG_RATE_12M |
                                   IWX_SCAN_CONFIG_RATE_18M | IWX_SCAN_CONFIG_RATE_24M |
                                   IWX_SCAN_CONFIG_RATE_36M | IWX_SCAN_CONFIG_RATE_48M |
                                   IWX_SCAN_CONFIG_RATE_54M);

    cmd_size = sizeof(*scan_config) + sc->sc_capa_n_scan_channels;

    scan_config = (struct iwx_scan_config_v2 *)malloc(cmd_size, 0, M_ZERO);
    if (scan_config == NULL)
        return ENOMEM;

    scan_config->tx_chains = htole32(iwx_fw_valid_tx_ant(sc));
    scan_config->rx_chains = htole32(iwx_fw_valid_rx_ant(sc));
    scan_config->legacy_rates = htole32(rates |
                                        IWX_SCAN_CONFIG_SUPPORTED_RATE(rates));

    /* These timings correspond to iwlwifi's UNASSOC scan. */
    scan_config->dwell.active = 10;
    scan_config->dwell.passive = 110;
    scan_config->dwell.fragmented = 44;
    scan_config->dwell.extended = 90;
    scan_config->out_of_channel_time[IWX_SCAN_LB_LMAC_IDX] = htole32(0);
    scan_config->out_of_channel_time[IWX_SCAN_HB_LMAC_IDX] = htole32(0);
    scan_config->suspend_time[IWX_SCAN_LB_LMAC_IDX] = htole32(0);
    scan_config->suspend_time[IWX_SCAN_HB_LMAC_IDX] = htole32(0);

    IEEE80211_ADDR_COPY(scan_config->mac_addr, sc->sc_ic.ic_myaddr);

    scan_config->bcast_sta_id = IWX_AUX_STA_ID;
    scan_config->channel_flags = 0;

    for (c = &ic->ic_channels[1], nchan = 0;
         c <= &ic->ic_channels[IEEE80211_CHAN_MAX] &&
         nchan < sc->sc_capa_n_scan_channels; c++) {
        if (c->ic_flags == 0)
            continue;
        if (IEEE80211_IS_CHAN_6GHZ(c))
            continue;
        scan_config->channel_array[nchan++] =
        ieee80211_mhz2ieee(c->ic_freq, c->ic_flags);
    }

    scan_config->flags = htole32(IWX_SCAN_CONFIG_FLAG_ACTIVATE |
                                 IWX_SCAN_CONFIG_FLAG_ALLOW_CHUB_REQS |
                                 IWX_SCAN_CONFIG_FLAG_SET_TX_CHAINS |
                                 IWX_SCAN_CONFIG_FLAG_SET_RX_CHAINS |
                                 IWX_SCAN_CONFIG_FLAG_SET_AUX_STA_ID |
                                 IWX_SCAN_CONFIG_FLAG_SET_ALL_TIMES |
                                 IWX_SCAN_CONFIG_FLAG_SET_LEGACY_RATES |
                                 IWX_SCAN_CONFIG_FLAG_SET_MAC_ADDR |
                                 IWX_SCAN_CONFIG_FLAG_SET_CHANNEL_FLAGS|
                                 IWX_SCAN_CONFIG_N_CHANNELS(nchan) |
                                 IWX_SCAN_CONFIG_FLAG_CLEAR_FRAGMENTED);

    scan_config->channel_flags = IWX_CHANNEL_FLAG_EBS |
    IWX_CHANNEL_FLAG_ACCURATE_EBS |
    IWX_CHANNEL_FLAG_EBS_ADD |
    IWX_CHANNEL_FLAG_PRE_SCAN_PASSIVE2ACTIVE;

    hcmd.data[0] = scan_config;
    hcmd.len[0] = cmd_size;

    err = iwx_send_cmd(sc, &hcmd);
    ::free(scan_config);
    return err;
}

int ItlIwx::
iwx_umac_scan_size(struct iwx_softc *sc)
{
    int base_size = IWX_SCAN_REQ_UMAC_SIZE_V1;
    int tail_size;
    uint8_t scan_ver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC);

    if (scan_ver == 12)
        return sizeof(iwx_scan_req_umac_v12);
    else if (scan_ver == 14 || scan_ver == 15)
        return sizeof(iwx_scan_req_umac_v14);
    else if (scan_ver == 17)
        return sizeof(iwx_api86_scan_req);
    else if (scan_ver == 18)
        return sizeof(iwx_api86_scan_req_v18);

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL_V2))
        base_size = IWX_SCAN_REQ_UMAC_SIZE_V8;
    else if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL))
        base_size = IWX_SCAN_REQ_UMAC_SIZE_V7;
    else
        base_size = IWX_SCAN_REQ_UMAC_SIZE_V6;

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
        tail_size = sizeof(struct iwx_scan_req_umac_tail_v2);
    else
        tail_size = sizeof(struct iwx_scan_req_umac_tail_v1);

    return base_size + sizeof(struct iwx_scan_channel_cfg_umac) *
    sc->sc_capa_n_scan_channels + tail_size;
}

struct iwx_scan_umac_chan_param *ItlIwx::
iwx_get_scan_req_umac_chan_param(struct iwx_softc *sc,
                                 struct iwx_scan_req_umac *req)
{
    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL_V2))
        return &req->v8.channel;

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL))
        return &req->v7.channel;

    return &req->v6.channel;
}

void *ItlIwx::
iwx_get_scan_req_umac_data(struct iwx_softc *sc, struct iwx_scan_req_umac *req)
{
    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL_V2))
        return (void *)&req->v8.data;

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL))
        return (void *)&req->v7.data;

    return (void *)&req->v6.data;
}

#define IWL_SCAN_DWELL_ACTIVE        10
#define IWL_SCAN_DWELL_PASSIVE        110
#define IWL_SCAN_DWELL_FRAGMENTED    44
#define IWL_SCAN_DWELL_EXTENDED        90
#define IWL_SCAN_NUM_OF_FRAGS        3
#define IWL_SCAN_LAST_2_4_CHN        14

/* adaptive dwell max budget time [TU] for full scan */
#define IWX_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN 300
/* adaptive dwell max budget time [TU] for directed scan */
#define IWX_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN 100
/* adaptive dwell default high band APs number */
#define IWX_SCAN_ADWELL_DEFAULT_HB_N_APS 8
/* adaptive dwell default low band APs number */
#define IWX_SCAN_ADWELL_DEFAULT_LB_N_APS 2
/* adaptive dwell default APs number in social channels (1, 6, 11) */
#define IWX_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL 10
/* number of scan channels */
#define IWX_SCAN_NUM_CHANNELS 112
/* adaptive dwell number of APs override mask for p2p friendly GO */
#define IWX_SCAN_ADWELL_N_APS_GO_FRIENDLY_BIT (1 << 20)
/* adaptive dwell number of APs override mask for social channels */
#define IWX_SCAN_ADWELL_N_APS_SOCIAL_CHS_BIT (1 << 21)
/* adaptive dwell number of APs override for p2p friendly GO channels */
#define IWX_SCAN_ADWELL_N_APS_GO_FRIENDLY 10
/* adaptive dwell number of APs override for social channels */
#define IWX_SCAN_ADWELL_N_APS_SOCIAL_CHS 2

static bool
iwx_awdl_scan_respect_go(struct iwx_softc *sc)
{
    return sc->sc_use_mld_api && iwx_awdl_listener_is_up(sc) && sc->sc_listener_go;
}

static bool
iwx_awdl_scan_p2p_go_concurrent(struct iwx_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    return iwx_awdl_scan_respect_go(sc) && ic->ic_bss &&
        ic->ic_bss->ni_chan && ic->ic_bss->ni_chan != IEEE80211_CHAN_ANYC &&
        ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan) != sc->sc_listener_chan;
}

int ItlIwx::
iwx_umac_scan(struct iwx_softc *sc, int bgscan)
{
    if (sc->sc_monitor.active)
        return EBUSY;
#ifdef AIRPORT_WCL
    if (sc->sc_ic.ic_wcl_scan_restart) {
        if (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)) {
            int err = iwx_scan_abort(sc);
            if (err)
                return err;
        }
        sc->sc_ic.ic_wcl_scan_restart = false;
    }
#endif
    const uint8_t top_scan_ver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC);
    if (top_scan_ver == 17 || top_scan_ver == 18) {
        bool start = !sc->sc_scan_active;
        if (start) {
            iwx_scan_state_reset(sc);
            if (sc->sc_use_mld_api)
                sc->sc_scan_uid ^= 2; // Keep UID 1 reserved for AWDL.
            sc->sc_scan_active = 1;
            sc->sc_scan_next_channel = 1;
            sc->sc_scan_bgscan = bgscan;
#ifdef AIRPORT_WCL
            sc->sc_scan_wcl_owned = sc->sc_ic.ic_wcl_scan_requested ||
                (sc->sc_ic.ic_wcl_join_requested && !bgscan);
            sc->sc_scan_wcl_join = sc->sc_ic.ic_wcl_join_requested && !bgscan &&
                !sc->sc_ic.ic_wcl_scan_requested;
#endif
        }
        int err = iwx_umac_scan_v17(sc, bgscan);
        if (err || (start && !sc->sc_scan_batch_sent)) {
            iwx_scan_state_reset(sc);
            return err ? err : ENOENT;
        }
        return 0;
    }
#ifdef AIRPORT_WCL
    sc->sc_scan_wcl_owned = sc->sc_ic.ic_wcl_scan_requested ||
        (sc->sc_ic.ic_wcl_join_requested && !bgscan);
    sc->sc_scan_wcl_join = sc->sc_ic.ic_wcl_join_requested && !bgscan &&
        !sc->sc_ic.ic_wcl_scan_requested;
#endif
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    int scanSSIDLength = ic->ic_des_esslen;
    const uint8_t *scanSSID = ic->ic_des_essid;
    bool scanActive = scanSSIDLength != 0 && !bgscan;
#ifdef AIRPORT_WCL
    scanActive = AirportWCL::scanUsesProbes(ic->ic_wcl_scan_requested,
        ic->ic_wcl_scan_active);
    if (ic->ic_wcl_scan_requested) {
        scanSSIDLength = ic->ic_wcl_scan_ssid_length;
        scanSSID = ic->ic_wcl_scan_ssid;
    }
#endif
    struct iwx_host_cmd hcmd = {
        .data = { NULL, },
        .flags = 0,
        .len = { 0, },
        .id = iwx_cmd_id(IWX_SCAN_REQ_UMAC, IWX_LONG_GROUP, 0),
    };
    struct iwx_scan_req_umac *req;
    void *cmd_data, *tail_data;
    struct iwx_scan_req_umac_tail_v2 *tail;
    struct iwx_scan_req_umac_tail_v1 *tailv1;
    struct iwx_scan_umac_chan_param *chanparam;
    size_t req_len;
    int err, async = bgscan;
#ifdef AIRPORT_WCL
    const auto timing = AirportWCL::scanTiming(ic->ic_wcl_scan_away_time_ms, bgscan,
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_FRAGMENTED_SCAN), false,
        ic->ic_wcl_scan_high_traffic);
    const uint32_t timeout = htole32(timing.suspendTU);
    const uint32_t maxOut = htole32(timing.maxOutTU);
#else
    const uint32_t timeout = bgscan ?  htole32(120) : htole32(0);
    const uint32_t maxOut = timeout;
#endif
    uint8_t scan_ver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC);

    if (scan_ver == 12)
        return iwx_umac_scan_v12(sc, bgscan);
    else if (scan_ver == 14 || scan_ver == 15)
        return iwx_umac_scan_v14(sc, bgscan);

    req_len = iwx_umac_scan_size(sc);
    if ((req_len < IWX_SCAN_REQ_UMAC_SIZE_V1 +
         sizeof(struct iwx_scan_req_umac_tail_v1)) ||
        req_len > IWX_MAX_CMD_PAYLOAD_SIZE)
        return ERANGE;
    req = (struct iwx_scan_req_umac *)malloc(req_len, 0,
                                             (async ? M_NOWAIT : M_WAITOK) | M_ZERO);
    if (req == NULL)
        return ENOMEM;

    hcmd.len[0] = (uint16_t)req_len;
    hcmd.data[0] = (void *)req;
    hcmd.flags |= async ? IWX_CMD_ASYNC : 0;

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL)) {
        req->v7.adwell_default_n_aps_social =
        IWX_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL;
        req->v7.adwell_default_n_aps =
        IWX_SCAN_ADWELL_DEFAULT_LB_N_APS;

        if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADWELL_HB_DEF_N_AP))
            req->v9.adwell_default_hb_n_aps = IWX_SCAN_ADWELL_DEFAULT_HB_N_APS;

        if (scanActive && scanSSIDLength != 0)
            req->v7.adwell_max_budget =
            htole16(IWX_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN);
        else
            req->v7.adwell_max_budget =
            htole16(IWX_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN);

        req->v7.scan_priority = htole32(IWX_SCAN_PRIORITY_EXT_6);
        req->v7.max_out_time[IWX_SCAN_LB_LMAC_IDX] = maxOut;
        req->v7.suspend_time[IWX_SCAN_LB_LMAC_IDX] = timeout;

        if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
            req->v7.max_out_time[IWX_SCAN_HB_LMAC_IDX] =
                maxOut;
            req->v7.suspend_time[IWX_SCAN_HB_LMAC_IDX] =
                timeout;
        }

        if (isset(sc->sc_ucode_api,
                  IWX_UCODE_TLV_API_ADAPTIVE_DWELL_V2)) {
            req->v8.active_dwell[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_DWELL_ACTIVE;
            req->v8.passive_dwell[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_DWELL_PASSIVE;
            if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
                req->v8.active_dwell[IWX_SCAN_HB_LMAC_IDX] =
                    IWL_SCAN_DWELL_ACTIVE;
                req->v8.passive_dwell[IWX_SCAN_HB_LMAC_IDX] =
                    IWL_SCAN_DWELL_PASSIVE;
            }
        } else {
            req->v7.active_dwell = IWL_SCAN_DWELL_ACTIVE;
            req->v7.passive_dwell = IWL_SCAN_DWELL_PASSIVE;
            req->v7.fragmented_dwell = IWL_SCAN_DWELL_FRAGMENTED;
        }
    } else {
        /* These timings correspond to iwlwifi's UNASSOC scan. */
        req->v1.active_dwell = IWL_SCAN_DWELL_ACTIVE;
        req->v1.passive_dwell = IWL_SCAN_DWELL_PASSIVE;
        req->v1.fragmented_dwell = IWL_SCAN_DWELL_FRAGMENTED;
        req->v1.extended_dwell = IWL_SCAN_DWELL_EXTENDED;

        if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
            req->v6.max_out_time[IWX_SCAN_HB_LMAC_IDX] =
                maxOut;
            req->v6.suspend_time[IWX_SCAN_HB_LMAC_IDX] =
                timeout;
        }

        req->v6.scan_priority =
            htole32(IWX_SCAN_PRIORITY_EXT_6);
        req->v6.max_out_time[IWX_SCAN_LB_LMAC_IDX] =
            maxOut;
        req->v6.suspend_time[IWX_SCAN_LB_LMAC_IDX] =
            timeout;
    }

    req->ooc_priority = htole32(bgscan ? IWX_SCAN_PRIORITY_EXT_2 : IWX_SCAN_PRIORITY_EXT_6);

    cmd_data = iwx_get_scan_req_umac_data(sc, req);
    chanparam = iwx_get_scan_req_umac_chan_param(sc, req);
    chanparam->count = iwx_umac_scan_fill_channels(sc,
                                                   (struct iwx_scan_channel_cfg_umac *)cmd_data,
                                                   scanActive, bgscan);
    chanparam->flags = 0;

    tail_data = (uint8_t*)cmd_data + sizeof(struct iwx_scan_channel_cfg_umac) *
    sc->sc_capa_n_scan_channels;
    tail = (struct iwx_scan_req_umac_tail_v2 *)tail_data;
    /* tail v1 layout differs in preq and direct_scan member fields. */
    tailv1 = (struct iwx_scan_req_umac_tail_v1 *)tail_data;

    req->general_flags = htole16(IWX_UMAC_SCAN_GEN_FLAGS_PASS_ALL |
                                 IWX_UMAC_SCAN_GEN_FLAGS_ITER_COMPLETE);
    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL_V2)) {
        req->v8.general_flags2 =
        IWX_UMAC_SCAN_GEN_FLAGS2_ALLOW_CHNL_REORDER;
    }

    /* Check if we're doing an active directed scan. */
    if (scanActive) {
        if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER)) {
            tail->direct_scan[0].id = IEEE80211_ELEMID_SSID;
            tail->direct_scan[0].len = scanSSIDLength;
            memcpy(tail->direct_scan[0].ssid, scanSSID,
                   scanSSIDLength);
        } else {
            tailv1->direct_scan[0].id = IEEE80211_ELEMID_SSID;
            tailv1->direct_scan[0].len = scanSSIDLength;
            memcpy(tailv1->direct_scan[0].ssid, scanSSID,
                   scanSSIDLength);
        }
        if (scanSSIDLength != 0)
            req->general_flags |= htole16(IWX_UMAC_SCAN_GEN_FLAGS_PRE_CONNECT);
    } else
        req->general_flags |= htole16(IWX_UMAC_SCAN_GEN_FLAGS_PASSIVE);

    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_DS_PARAM_SET_IE_SUPPORT) &&
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_WFA_TPC_REP_IE_SUPPORT))
        req->general_flags |=
        htole16(IWX_UMAC_SCAN_GEN_FLAGS_RRM_ENABLED);

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL)) {
        req->general_flags |=
        htole32(IWX_UMAC_SCAN_GEN_FLAGS_ADAPTIVE_DWELL);
    } else {
        req->general_flags |=
        htole32(IWX_UMAC_SCAN_GEN_FLAGS_EXTENDED_DWELL);
    }

#ifdef AIRPORT_WCL
    if (timing.fragmented) {
        req->general_flags &= ~htole16(IWX_UMAC_SCAN_GEN_FLAGS_EXTENDED_DWELL);
        req->general_flags |= htole16(IWX_UMAC_SCAN_GEN_FLAGS_FRAGMENTED);
        bool cdb = isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT);
        if (cdb)
            req->general_flags |= htole16(IWX_UMAC_SCAN_GEN_FLAGS_LMAC2_FRAGMENTED);
        if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_ADAPTIVE_DWELL_V2)) {
            req->v8.num_of_fragments[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_NUM_OF_FRAGS;
            if (cdb)
                req->v8.num_of_fragments[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_NUM_OF_FRAGS;
        }
    }
#endif

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER))
        err = iwx_fill_probe_req(sc, &tail->preq);
    else
        err = iwx_fill_probe_req_v1(sc, &tailv1->preq);
    if (err) {
        ::free(req);
        return err;
    }

    /* Specify the scan plan: We'll do one iteration. */
    tail->schedule[0].interval = 0;
    tail->schedule[0].iter_count = 1;

    err = iwx_send_cmd(sc, &hcmd);
    ::free(req);
    return err;
}

int ItlIwx::
iwx_umac_scan_v12(struct iwx_softc *sc, int bgscan)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    int scanSSIDLength = ic->ic_des_esslen;
    const uint8_t *scanSSID = ic->ic_des_essid;
    bool scanActive = scanSSIDLength != 0 && !bgscan;
#ifdef AIRPORT_WCL
    scanActive = AirportWCL::scanUsesProbes(ic->ic_wcl_scan_requested,
        ic->ic_wcl_scan_active);
    if (ic->ic_wcl_scan_requested) {
        scanSSIDLength = ic->ic_wcl_scan_ssid_length;
        scanSSID = ic->ic_wcl_scan_ssid;
    }
#endif
    int err = 0, async = bgscan;
    struct iwx_scan_req_umac_v12 *req;
    size_t req_len;
    uint16_t gen_flags = 0;
#ifdef AIRPORT_WCL
    const auto timing = AirportWCL::scanTiming(ic->ic_wcl_scan_away_time_ms, bgscan,
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_FRAGMENTED_SCAN),
        iwx_awdl_scan_p2p_go_concurrent(sc), ic->ic_wcl_scan_high_traffic);
    const uint32_t timeout = htole32(timing.suspendTU);
    const uint32_t maxOut = htole32(timing.maxOutTU);
#else
    const uint32_t timeout = bgscan ?  htole32(120) : htole32(0);
    const uint32_t maxOut = timeout;
#endif
    struct iwx_scan_general_params_v10 *general_params;
    struct iwx_scan_channel_params_v4 *cp;
    struct iwx_host_cmd hcmd = {
        .data = { NULL, },
        .flags = 0,
        .len = { 0, },
        .id = iwx_cmd_id(IWX_SCAN_REQ_UMAC, IWX_LONG_GROUP, 0),
    };

    req_len = iwx_umac_scan_size(sc);
    req = (struct iwx_scan_req_umac_v12 *)malloc(req_len, 0,
                                             (async ? M_NOWAIT : M_WAITOK) | M_ZERO);
    if (req == NULL)
        return ENOMEM;

    hcmd.len[0] = (uint16_t)req_len;
    hcmd.data[0] = (void *)req;
    hcmd.flags |= async ? IWX_CMD_ASYNC : 0;

    general_params = &req->scan_params.general_params;

    req->ooc_priority = htole32(bgscan ? IWX_SCAN_PRIORITY_EXT_2 : IWX_SCAN_PRIORITY_EXT_6);

    if (!scanActive)
        gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_FORCE_PASSIVE;

    gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_PASS_ALL |
    IWX_UMAC_SCAN_GEN_FLAGS_V2_ADAPTIVE_DWELL;

#ifdef AIRPORT_WCL
    if (timing.fragmented) {
        gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_FRAGMENTED_LMAC1;
        general_params->num_of_fragments[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_NUM_OF_FRAGS;
        if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
            gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_FRAGMENTED_LMAC2;
            general_params->num_of_fragments[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_NUM_OF_FRAGS;
        }
    }
#endif
    req->scan_params.general_params.flags = gen_flags;
    if (iwx_awdl_scan_respect_go(sc))
        general_params->flags2 |= IWX_UMAC_SCAN_GEN_PARAMS_FLAGS2_RESPECT_P2P_GO_LB |
            IWX_UMAC_SCAN_GEN_PARAMS_FLAGS2_RESPECT_P2P_GO_HB;

    general_params->adwell_default_social_chn =
        IWX_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL;
    general_params->adwell_default_2g = IWX_SCAN_ADWELL_DEFAULT_LB_N_APS;
    general_params->adwell_default_5g = IWX_SCAN_ADWELL_DEFAULT_HB_N_APS;

    if (scanActive && scanSSIDLength != 0)
        general_params->adwell_max_budget =
            cpu_to_le16(IWX_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN);
    else
        general_params->adwell_max_budget =
            cpu_to_le16(IWX_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN);

    general_params->scan_priority = htole32(IWX_SCAN_PRIORITY_EXT_6);
    general_params->max_out_of_time[IWX_SCAN_LB_LMAC_IDX] =
        maxOut;
    general_params->suspend_time[IWX_SCAN_LB_LMAC_IDX] =
        timeout;

    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
        general_params->max_out_of_time[IWX_SCAN_HB_LMAC_IDX] = maxOut;
        general_params->suspend_time[IWX_SCAN_HB_LMAC_IDX] = timeout;
    }

    general_params->active_dwell[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_DWELL_ACTIVE;
    general_params->passive_dwell[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_DWELL_PASSIVE;
    general_params->active_dwell[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_DWELL_ACTIVE;
    general_params->passive_dwell[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_DWELL_PASSIVE;

    /* Specify the scan plan: We'll do one iteration. */
    req->scan_params.periodic_params.schedule[0].interval = 0;
    req->scan_params.periodic_params.schedule[0].iter_count = 1;

    err = iwx_fill_probe_req(sc, &req->scan_params.probe_params.preq);
    if (err)
        return err;

    if (scanActive) {
        req->scan_params.probe_params.ssid_num = 1;
        req->scan_params.probe_params.direct_scan[0].id = IEEE80211_ELEMID_SSID;
        req->scan_params.probe_params.direct_scan[0].len = scanSSIDLength;
        memcpy(req->scan_params.probe_params.direct_scan[0].ssid, scanSSID,
               scanSSIDLength);
    } else
        req->scan_params.probe_params.ssid_num = 0;

    cp = &req->scan_params.channel_params;

    cp->flags = IWX_SCAN_CHANNEL_FLAG_ENABLE_CHAN_ORDER;
    if (iwx_awdl_scan_p2p_go_concurrent(sc) &&
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_FRAGMENTED_SCAN))
        cp->flags |= IWX_SCAN_CHANNEL_FLAG_FORCE_EBS;
    cp->count = iwx_umac_scan_fill_channels(sc,
                                            (struct iwx_scan_channel_cfg_umac *)cp->channel_config,
                                            scanActive, bgscan);
    cp->num_of_aps_override = IWX_SCAN_ADWELL_N_APS_GO_FRIENDLY;

    err = iwx_send_cmd(sc, &hcmd);
    ::free(req);
    return err;
}

int ItlIwx::
iwx_umac_scan_v14(struct iwx_softc *sc, int bgscan)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    int scanSSIDLength = ic->ic_des_esslen;
    const uint8_t *scanSSID = ic->ic_des_essid;
    bool scanActive = scanSSIDLength != 0 && !bgscan;
#ifdef AIRPORT_WCL
    scanActive = AirportWCL::scanUsesProbes(ic->ic_wcl_scan_requested,
        ic->ic_wcl_scan_active);
    if (ic->ic_wcl_scan_requested) {
        scanSSIDLength = ic->ic_wcl_scan_ssid_length;
        scanSSID = ic->ic_wcl_scan_ssid;
    }
#endif
    int err = 0, async = bgscan;
    struct iwx_scan_req_umac_v14 *req;
    size_t req_len;
    uint16_t gen_flags = 0;
    struct iwx_scan_general_params_v10 *general_params;
    struct iwx_scan_channel_params_v6 *cp;
#ifdef AIRPORT_WCL
    const auto timing = AirportWCL::scanTiming(ic->ic_wcl_scan_away_time_ms, bgscan,
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_FRAGMENTED_SCAN),
        iwx_awdl_scan_p2p_go_concurrent(sc), ic->ic_wcl_scan_high_traffic);
    const uint32_t timeout = htole32(timing.suspendTU);
    const uint32_t maxOut = htole32(timing.maxOutTU);
#else
    const uint32_t timeout = bgscan ?  htole32(120) : htole32(0);
    const uint32_t maxOut = timeout;
#endif
    struct iwx_host_cmd hcmd = {
        .data = { NULL, },
        .flags = 0,
        .len = { 0, },
        .id = iwx_cmd_id(IWX_SCAN_REQ_UMAC, IWX_LONG_GROUP, 0),
    };

    req_len = iwx_umac_scan_size(sc);
    req = (struct iwx_scan_req_umac_v14 *)malloc(req_len, 0,
                                             (async ? M_NOWAIT : M_WAITOK) | M_ZERO);
    if (req == NULL)
        return ENOMEM;

    hcmd.len[0] = (uint16_t)req_len;
    hcmd.data[0] = (void *)req;
    hcmd.flags |= async ? IWX_CMD_ASYNC : 0;

    general_params = &req->scan_params.general_params;

    req->ooc_priority = htole32(bgscan ? IWX_SCAN_PRIORITY_EXT_2 : IWX_SCAN_PRIORITY_EXT_6);

    if (!scanActive)
        gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_FORCE_PASSIVE;

    gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_PASS_ALL |
    IWX_UMAC_SCAN_GEN_FLAGS_V2_ADAPTIVE_DWELL;

#ifdef AIRPORT_WCL
    if (timing.fragmented) {
        gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_FRAGMENTED_LMAC1;
        general_params->num_of_fragments[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_NUM_OF_FRAGS;
        if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
            gen_flags |= IWX_UMAC_SCAN_GEN_FLAGS_V2_FRAGMENTED_LMAC2;
            general_params->num_of_fragments[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_NUM_OF_FRAGS;
        }
    }
#endif
    req->scan_params.general_params.flags = gen_flags;
    if (iwx_awdl_scan_respect_go(sc))
        general_params->flags2 |= IWX_UMAC_SCAN_GEN_PARAMS_FLAGS2_RESPECT_P2P_GO_LB |
            IWX_UMAC_SCAN_GEN_PARAMS_FLAGS2_RESPECT_P2P_GO_HB;

    general_params->adwell_default_social_chn =
        IWX_SCAN_ADWELL_DEFAULT_N_APS_SOCIAL;
    general_params->adwell_default_2g = IWX_SCAN_ADWELL_DEFAULT_LB_N_APS;
    general_params->adwell_default_5g = IWX_SCAN_ADWELL_DEFAULT_HB_N_APS;
    if (scanActive && scanSSIDLength != 0)
        general_params->adwell_max_budget =
            cpu_to_le16(IWX_SCAN_ADWELL_MAX_BUDGET_DIRECTED_SCAN);
    else
        general_params->adwell_max_budget =
            cpu_to_le16(IWX_SCAN_ADWELL_MAX_BUDGET_FULL_SCAN);

    general_params->scan_priority = htole32(IWX_SCAN_PRIORITY_EXT_6);
    general_params->max_out_of_time[IWX_SCAN_LB_LMAC_IDX] =
        maxOut;
    general_params->suspend_time[IWX_SCAN_LB_LMAC_IDX] =
        timeout;

    if (isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT)) {
        general_params->max_out_of_time[IWX_SCAN_HB_LMAC_IDX] = maxOut;
        general_params->suspend_time[IWX_SCAN_HB_LMAC_IDX] = timeout;
    }

    general_params->active_dwell[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_DWELL_ACTIVE;
    general_params->passive_dwell[IWX_SCAN_LB_LMAC_IDX] = IWL_SCAN_DWELL_PASSIVE;
    general_params->active_dwell[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_DWELL_ACTIVE;
    general_params->passive_dwell[IWX_SCAN_HB_LMAC_IDX] = IWL_SCAN_DWELL_PASSIVE;

    /* Specify the scan plan: We'll do one iteration. */
    req->scan_params.periodic_params.schedule[0].interval = 0;
    req->scan_params.periodic_params.schedule[0].iter_count = 1;

    err = iwx_fill_probe_req(sc, &req->scan_params.probe_params.preq);
    if (err)
        return err;
    if (scanActive) {
        req->scan_params.probe_params.direct_scan[0].id = IEEE80211_ELEMID_SSID;
        req->scan_params.probe_params.direct_scan[0].len = scanSSIDLength;
        memcpy(req->scan_params.probe_params.direct_scan[0].ssid, scanSSID,
               scanSSIDLength);
    }

    cp = &req->scan_params.channel_params;

    cp->flags = IWX_SCAN_CHANNEL_FLAG_ENABLE_CHAN_ORDER;
    if (iwx_awdl_scan_p2p_go_concurrent(sc) &&
        isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_FRAGMENTED_SCAN))
        cp->flags |= IWX_SCAN_CHANNEL_FLAG_FORCE_EBS;
    cp->count = iwx_umac_scan_fill_channels(sc,
                                            (struct iwx_scan_channel_cfg_umac *)cp->channel_config,
                                            scanActive, bgscan);
    {
        bool extended = isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_SCAN_EXT_CHAN_VER);
        const struct iwx_scan_channel_cfg_umac *cfg =
            (const struct iwx_scan_channel_cfg_umac *)cp->channel_config;
        char channels[96];
        size_t offset = 0;
        channels[0] = '\0';
        for (uint32_t i = 0; i < cp->count && i < 12 && offset + 8 < sizeof(channels); i++) {
            int written = snprintf(channels + offset, sizeof(channels) - offset, "%s%u%s",
                                   i ? "," : "",
                                   extended ? cfg[i].v2.channel_num : cfg[i].v1.channel_num,
                                   extended && cfg[i].v2.band == IWX_PHY_BAND_5 ? "g" : "");
            if (written <= 0)
                break;
            offset += (size_t)written;
        }
    }
    cp->n_aps_override[0] = IWX_SCAN_ADWELL_N_APS_GO_FRIENDLY;
    cp->n_aps_override[1] = IWX_SCAN_ADWELL_N_APS_SOCIAL_CHS;

    err = iwx_send_cmd(sc, &hcmd);
    ::free(req);
    return err;
}

int ItlIwx::
iwx_umac_scan_abort(struct iwx_softc *sc)
{
    struct iwx_umac_scan_abort cmd = { 0 };

    return iwx_send_cmd_pdu(sc,
                            IWX_WIDE_ID(IWX_LONG_GROUP, IWX_SCAN_ABORT_UMAC),
                            0, sizeof(cmd), &cmd);
}

int ItlIwx::
iwx_scan_abort(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    const int generation = sc->sc_generation;
    const bool scan_v17 = sc->sc_scan_active;
    const bool batch_pending = sc->sc_scan_batch_pending;
    struct iwx_umac_scan_abort cmd = { 0 };
    struct iwx_host_cmd hcmd = {
        .data = { &cmd, },
        .flags = 0,
        .len = { sizeof(cmd), },
        .id = IWX_WIDE_ID(IWX_LONG_GROUP, IWX_SCAN_ABORT_UMAC),
    };
    uint32_t status = UINT32_MAX;
    AbsoluteTime deadline;
    int err;

    sc->sc_flags |= IWX_FLAG_SCAN_ABORTING;
    if (scan_v17) {
        iwx_del_task(sc, sc->sc_nswq, &sc->sc_scan_task);
    iwx_del_task(sc, sc->sc_nswq, &sc->sc_scan_abort_task);
        iwx_scan_state_reset(sc);
        if (!batch_pending) {
            iwx_endscan(sc, IWX_SCAN_OFFLOAD_COMPLETED, false);
            sc->sc_flags &= ~IWX_FLAG_SCAN_ABORTING;
            return 0;
        }
    }

    if (sc->sc_use_mld_api) {
        cmd.uid = htole32(sc->sc_scan_uid);
        err = iwx_send_cmd_status(sc, &hcmd, &status);
        if (!err && status > IWX_UMAC_SCAN_ABORT_STATUS_NOT_FOUND)
            err = EIO;
        // iwlmld ends an absent scan without waiting for another completion.
        if (!err && status == IWX_UMAC_SCAN_ABORT_STATUS_NOT_FOUND &&
            generation == sc->sc_generation && !(sc->sc_flags & IWX_FLAG_SHUTDOWN))
            iwx_endscan(sc, IWX_SCAN_OFFLOAD_COMPLETED, false);
    } else {
        err = iwx_umac_scan_abort(sc);
    }
    if (err)
        goto out;

    clock_interval_to_deadline(1, kSecondScale,
        reinterpret_cast<uint64_t *>(&deadline));
    while ((sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)) &&
           generation == sc->sc_generation &&
           (sc->sc_flags & IWX_FLAG_SHUTDOWN) == 0) {
        int result = getMainCommandGate()->commandSleep(&sc->sc_flags,
            deadline, THREAD_UNINT);
        if (result != THREAD_AWAKENED &&
            (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN))) {
            err = (result == THREAD_TIMED_OUT) ? EWOULDBLOCK : EINTR;
            break;
        }
    }
    if (generation != sc->sc_generation ||
        (sc->sc_flags & IWX_FLAG_SHUTDOWN))
        err = ENXIO;
out:
    if (generation == sc->sc_generation) {
#ifdef AIRPORT_WCL
        if (err)
            iwx_record_diagnostic(sc, "scan-abort-error", __FUNCTION__, __LINE__,
                err, hcmd.id, -1, -1, nullptr, status);
#endif
        sc->sc_flags &= ~IWX_FLAG_SCAN_ABORTING;
    }
    return err;
}

void ItlIwx::
iwx_wcl_scan_abort(struct ieee80211com *ic)
{
    struct iwx_softc *sc = (struct iwx_softc *)IC2IFP(ic)->if_softc;
    if (!sc || (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_SCAN_ABORTING)))
        return;
    if (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN))
        static_cast<ItlIwx *>(sc->sc_dev.hal)->iwx_add_task(sc, sc->sc_nswq, &sc->sc_scan_abort_task);
}

void ItlIwx::
iwx_scan_abort_task(void *arg)
{
    struct iwx_softc *sc = (struct iwx_softc *)arg;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwx_scan_abort_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    int s = splnet();
    if ((sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_SCAN_ABORTING)) ||
        !(sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN))) {
        splx(s);
        return;
    }
#ifdef AIRPORT_WCL
    if (ic->ic_wcl_scan_requested || ic->ic_wcl_join_requested) {
        splx(s);
        return;
    }
#endif
    int err = that->iwx_scan_abort(sc);
    if (err && !(sc->sc_flags & IWX_FLAG_SHUTDOWN) &&
        (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)))
        that->iwx_endscan(sc, IWX_SCAN_OFFLOAD_ABORTED, false);
    splx(s);
}

void ItlIwx::
iwx_scan_task(void *psc)
{
    struct iwx_softc *sc = (struct iwx_softc *)psc;
    ItlIwx *that = static_cast<ItlIwx *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *, void *, void *) -> IOReturn {
                iwx_scan_task(arg0);
                return kIOReturnSuccess;
            }, psc);
        return;
    }

    struct ieee80211com *ic = &sc->sc_ic;
    int scanGeneration = sc->sc_scan_task_generation;
    int deviceGeneration = sc->sc_scan_task_device_generation;
    int err;
    int s = splnet();
    if ((sc->sc_flags & IWX_FLAG_SHUTDOWN) || !sc->sc_scan_active ||
        sc->sc_scan_batch_pending ||
        scanGeneration != sc->sc_scan_generation ||
        deviceGeneration != sc->sc_generation ||
        !(sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)))
        goto out;

#ifdef AIRPORT_WCL
    if (sc->sc_scan_wcl_owned &&
        (sc->sc_scan_wcl_join ? !ic->ic_wcl_join_requested :
                                !ic->ic_wcl_scan_requested)) {
        that->iwx_scan_abort(sc);
        goto out;
    }
#endif

    err = that->iwx_umac_scan_v17(sc, sc->sc_scan_bgscan);
    if (!err && !sc->sc_scan_batch_sent) {
        that->iwx_endscan(sc, IWX_SCAN_OFFLOAD_COMPLETED, false);
    } else if (err) {
#ifdef AIRPORT_WCL
        iwx_record_diagnostic(sc, "scan-batch-error", __FUNCTION__, __LINE__,
                              err, 0, sc->sc_scan_batch);
        iwx_publish_diagnostics(sc);
#endif
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }

out:
    splx(s);
}

void ItlIwx::
iwx_endscan(struct iwx_softc *sc, uint8_t status, bool allowContinuation)
{
    struct ieee80211com *ic = &sc->sc_ic;

    if ((sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)) == 0)
        return;


    if (sc->sc_scan_active && sc->sc_scan_batch_pending) {
        XYLog("scan v17 generation=%u status=%u next=%u rx_mgmt=%u rx_bad_channel=%u\n",
            sc->sc_scan_generation, status, sc->sc_scan_next_channel,
            sc->sc_scan_rx_mgmt, sc->sc_scan_rx_bad_channel);
#ifdef AIRPORT_WCL
        {
            auto sat = [](uint32_t v) { return v > 255 ? 255u : v; };
            iwx_record_diagnostic(sc, "scan-batch-end", __FUNCTION__, __LINE__, status, sc->sc_scan_rx_mgmt,
                -1, -1, nullptr,
                sat(sc->sc_scan_rx_bad_channel) << 16 | sat(sc->sc_scan_rx_drop[0]) << 8 | sat(sc->sc_scan_rx_drop[1]));
            struct iwx_diagnostic *record =
                &sc->sc_diagnostics[(__atomic_load_n(&sc->sc_diagnostic_sequence, __ATOMIC_RELAXED) - 1) % 32];
            record->response_word0 = sat(sc->sc_scan_rx_drop[2]) << 16 |
                ((ic->ic_stats.is_rx_badchan - sc->sc_scan_rx_base_badchan) & 0xffff);
            record->response_word1 = ic->ic_stats.is_rx_chanmismatch - sc->sc_scan_rx_base_mismatch;
            iwx_publish_diagnostics(sc);
        }
#endif
        const uint64_t awdlRxNow =
            (uint64_t)ic->ic_awdl_listen_rx_all + ic->ic_awdl_rx_uc_action +
            ic->ic_awdl_rx_uc_data + ic->ic_awdl_rx_uc_other;
        const bool heardAnyRx = sc->sc_scan_rx_mgmt > 0 || awdlRxNow > sc->sc_scan_awdl_rx_base;
        bool scheduleFlrRecovery = false;
        if (heardAnyRx) {
            sc->sc_scan_zero_mgmt_streak = 0;
            sc->sc_ever_heard_rx = 1;
            sc->sc_flr_auto_disarmed = 0;
        } else if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ &&
                   status == IWX_SCAN_OFFLOAD_COMPLETED &&
                   !(sc->sc_flags & IWX_FLAG_SCAN_ABORTING) &&
                   !(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_RFKILL)) &&
                   (IC2IFP(ic)->if_flags & IFF_UP) &&
                   sc->sc_scan_batch_channels >= 10 &&
                   sc->sc_scan_rx_bad_channel == 0 &&
                   ic->ic_state < IEEE80211_S_RUN) {
            const bool newFwErr = sc->sc_fw_error_count > sc->sc_flr_last_fw_err;
            const bool eligible = (sc->sc_ever_heard_rx || newFwErr) &&
                (!sc->sc_flr_auto_disarmed || newFwErr);
            if (eligible) {
                if (sc->sc_scan_zero_mgmt_streak < 255)
                    sc->sc_scan_zero_mgmt_streak++;
                if (sc->sc_scan_zero_mgmt_streak >= 2)
                    sc->sc_flr_pending = 1;
                if (sc->sc_scan_zero_mgmt_streak >= 3) {
                    uint64_t now_us = iwx_uptime_us();
                    if (sc->sc_flr_last_us == 0 ||
                        now_us - sc->sc_flr_last_us >= 120ULL * 1000000ULL) {
                        sc->sc_flr_last_us = now_us;
                        sc->sc_flr_auto_disarmed = 1;
                        sc->sc_flr_last_fw_err = sc->sc_fw_error_count;
                        scheduleFlrRecovery = true;
                        XYLog("%s: BE200 zero-rx scan streak=%u (ch=%u fwErr=%u), scheduling one-shot PCIe FLR recovery\n",
                              DEVNAME(sc), sc->sc_scan_zero_mgmt_streak,
                              sc->sc_scan_batch_channels, sc->sc_fw_error_count);
                        task_add(systq, &sc->init_task);
                    }
                }
            }
        }
        sc->sc_scan_batch_pending = 0;
        bool wclRequestActive = true;
#ifdef AIRPORT_WCL
        wclRequestActive = !sc->sc_scan_wcl_owned ||
            (sc->sc_scan_wcl_join ? ic->ic_wcl_join_requested :
                                    ic->ic_wcl_scan_requested);
#endif
        if (!scheduleFlrRecovery && allowContinuation && status == IWX_SCAN_OFFLOAD_COMPLETED &&
            sc->sc_scan_next_channel <= IEEE80211_CHAN_MAX &&
            !(sc->sc_flags & IWX_FLAG_SCAN_ABORTING) && wclRequestActive) {
            sc->sc_scan_task_generation = sc->sc_scan_generation;
            sc->sc_scan_task_device_generation = sc->sc_generation;
            iwx_add_task(sc, sc->sc_nswq, &sc->sc_scan_task);
            return;
        }
    }

    bool scan_aborting = sc->sc_flags & IWX_FLAG_SCAN_ABORTING;
    if (sc->sc_scan_active && status != IWX_SCAN_OFFLOAD_COMPLETED)
        scan_aborting = true;
    if (sc->sc_scan_active) {
        iwx_del_task(sc, sc->sc_nswq, &sc->sc_scan_task);
    iwx_del_task(sc, sc->sc_nswq, &sc->sc_scan_abort_task);
        iwx_scan_state_reset(sc);
    }
    sc->sc_flags &= ~(IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN);
    getMainCommandGate()->commandWakeup(&sc->sc_flags);
    const bool mlo_scan = sc->sc_scan_mlo;
    sc->sc_scan_mlo = 0;
    if (sc->sc_scan_noise) {
        sc->sc_scan_noise = false;
        ic->ic_flags &= ~IEEE80211_F_BGSCAN;
        return;
    }
    if (scan_aborting) {
        ic->ic_flags &= ~(IEEE80211_F_BGSCAN |
                          IEEE80211_F_DISABLE_BG_AUTO_CONNECT);
        return;
    }
#ifdef AIRPORT_WCL
    // Between automatic scans a cold listener gets one local sequence after scan settling.
    const uint64_t scanEnd = iwx_uptime_us();
    const bool cold = iwx_awdl_standalone_roc(sc) && !iwx_awdl_listener_is_up(sc);
    ic->ic_awdl_scan_end_us = cold ? scanEnd : 0;
    const uint16_t cycle = ic->ic_awdl_peer_cycle_tu ?: ic->ic_awdl_local_cycle_tu;
    if (cycle && iwx_awdl_standalone_roc(sc) && itlAWDLStandingFlag() &&
        ic->ic_awdl_want_data && !ic->ic_wcl_join_requested &&
        !ic->ic_wcl_scan_requested) {
        __atomic_store_n(&sc->sc_awdl_scan_resume_us,
            scanEnd + (cold ? IEEE80211_AWDL_SCAN_SETTLE_US : 0) + cycle * IEEE80211_DUR_TU, __ATOMIC_RELAXED);
        iwx_record_diagnostic(sc, "awdl-scan-gap", __FUNCTION__, __LINE__, 0, 0);
        IC2IFP(ic)->if_timer = 1;
    }
#endif
    ieee80211_end_scan(&ic->ic_if);
    if (ic->ic_bmiss_probe == 1)
        ieee80211_beacon_miss(ic);
    if (sc->sc_mcc_request_pending)
        iwx_add_task(sc, systq, &sc->mcc_task);
#ifdef AIRPORT_WCL
    if (mlo_scan)
        iwx_mld_mlo_scan_done(sc);
#else
    (void)mlo_scan;
#endif
}
