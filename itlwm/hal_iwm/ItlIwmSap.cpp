//
//  ItlIwmSap.cpp
//  AirportItlwm
//
//  HostAP firmware role for the pre-MLD Intel command API.
//

#include "ItlIwm.hpp"

#include <Airport/apple80211_var.h>
#include <Airport/apple80211_ioctl.h>
#include <net/if_llc.h>
#include <net80211/ieee80211_crypto.h>
#include <net80211/ieee80211_node.h>
#include <net80211/ieee80211_proto.h>
#include <net80211/ieee80211_priv.h>

#include <HAL/ItlSapChannel.hpp>
#include <HAL/ItlSapSecurity.hpp>

namespace {

struct iwm_sap_beacon_cmd {
    uint16_t length;
    uint16_t flags;
    uint32_t short_ssid;
    uint32_t reserved;
    uint32_t link_id;
    uint32_t tim_offset;
    uint32_t tim_length;
    uint32_t ecsa_offset;
    uint32_t csa_offset;
    uint8_t frame[1024];
} __packed;

static_assert(offsetof(iwm_sap_beacon_cmd, frame) == 32,
    "IWM Beacon Template ABI");

const uint8_t kSapDefaultRsnIe[] = {
    IEEE80211_ELEMID_RSN, 20,
    1, 0,
    0x00, 0x0f, 0xac, 0x04,
    1, 0,
    0x00, 0x0f, 0xac, 0x04,
    1, 0,
    0x00, 0x0f, 0xac, 0x02,
    0, 0,
};

IOReturn
sapIOReturn(int error)
{
    switch (error) {
    case 0:
        return kIOReturnSuccess;
    case EINVAL:
        return kIOReturnBadArgument;
    case ENOMEM:
        return kIOReturnNoMemory;
    case ENOSPC:
    case EUSERS:
        return kIOReturnNoResources;
    case EAGAIN:
    case EBUSY:
        return kIOReturnNotReady;
    case ENOENT:
    case ENXIO:
        return kIOReturnNotFound;
    case ENOTSUP:
        return kIOReturnBadArgument;
    default:
        return kIOReturnError;
    }
}

bool
sapAddressMatch(const uint8_t *a, const uint8_t *b)
{
    return a && b && !memcmp(a, b, IEEE80211_ADDR_LEN);
}

bool
sapValidIeList(const uint8_t *bytes, uint32_t length)
{
    if (!length)
        return true;
    if (!bytes)
        return false;
    for (uint32_t cursor = 0; cursor < length;) {
        if (cursor + 2 > length)
            return false;
        const uint32_t elementLength = 2 + bytes[cursor + 1];
        if (cursor + elementLength > length)
            return false;
        cursor += elementLength;
    }
    return true;
}

struct iwm_sap_client *
sapClient(struct iwm_softc *sc, const uint8_t *address)
{
    for (auto &client : sc->sc_sap.clients)
        if (client.used && sapAddressMatch(client.address, address))
            return &client;
    return nullptr;
}

struct iwm_sap_client *
sapFreeClient(struct iwm_softc *sc)
{
    for (auto &client : sc->sc_sap.clients) {
        if (!client.used) {
            memset(&client, 0, sizeof(client));
            client.qid = -1;
            return &client;
        }
    }
    return nullptr;
}

int
sapRemoveStation(struct ItlIwm *that, struct iwm_softc *sc, uint8_t station)
{
    struct iwm_rm_sta_cmd cmd = {};
    cmd.sta_id = station;
    return that->iwm_send_cmd_pdu(sc, IWM_REMOVE_STA, 0, sizeof(cmd), &cmd);
}

int
sapRemoveQueue(struct ItlIwm *that, struct iwm_softc *sc, int &qid,
               uint8_t station, uint8_t tid)
{
    if (qid < 0)
        return 0;
    int err = that->iwm_flush_tx_path(sc, 1U << qid);
    if (err)
        return err;
    struct iwm_scd_txq_cfg_cmd cmd = {};
    cmd.scd_queue = qid;
    cmd.enable = IWM_SCD_CFG_DISABLE_QUEUE;
    cmd.sta_id = station;
    cmd.tid = tid;
    err = that->iwm_send_cmd_pdu(sc, IWM_SCD_QUEUE_CFG, 0, sizeof(cmd), &cmd);
    if (err)
        return err;
    that->iwm_reset_tx_ring(sc, &sc->txq[qid]);
    qid = -1;
    return 0;
}

}

struct ieee80211com *
ItlIwm::getSoftAPController()
{
    return com.sc_sap.active ? com.sc_sap.stack : nullptr;
}

uint8_t
ItlIwm::iwm_sap_alloc_tsf(struct iwm_softc *sc)
{
    return ItlSapAllocTsf(sc->sc_sap.tsf_bitmap, IWM_TSF_ID_C, IWM_NUM_TSF_IDS);
}

void
ItlIwm::iwm_sap_free_tsf(struct iwm_softc *sc, uint8_t id)
{
    ItlSapFreeTsf(sc->sc_sap.tsf_bitmap, id, IWM_NUM_TSF_IDS);
}

uint8_t
ItlIwm::iwm_sap_channel(struct iwm_softc *sc, uint8_t requested)
{
    return ItlSapPreferredChannel(&sc->sc_ic, requested,
        !sc->sc_nvm.lar_enabled || sc->sc_mcc_fixed, sc->sc_sap.config.flags);
}

int
ItlIwm::iwm_sap_update_quota(struct iwm_softc *sc)
{
    if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA))
        return 0;
    return iwm_update_quotas(sc, reinterpret_cast<struct iwm_node *>(sc->sc_ic.ic_bss),
        sc->sc_ic.ic_state == IEEE80211_S_RUN);
}

int
ItlIwm::iwm_sap_update_ies(struct iwm_softc *sc)
{
    struct ieee80211com *ic = sc->sc_sap.stack;
    if (!ic)
        return EAGAIN;
    auto &sap = sc->sc_sap;
    if (sap.config.ieLength > sizeof(sap.config.ie) ||
        !sapValidIeList(sap.config.ie, sap.config.ieLength) ||
        sap.config.rsnIeLength > sizeof(sap.config.rsnIe) ||
        (sap.config.rsnIeLength &&
         !sapValidIeList(sap.config.rsnIe, sap.config.rsnIeLength)))
        return EINVAL;

    uint8_t normalized[sizeof(sap.config.ie)] = {};
    uint32_t length = 0;
    for (uint32_t cursor = 0; cursor < sap.config.ieLength;) {
        const uint32_t elementLength = 2 + sap.config.ie[cursor + 1];
        if (sap.config.ie[cursor] == IEEE80211_ELEMID_RSN &&
            !sap.config.rsnIeLength) {
            if (elementLength > sizeof(sap.config.rsnIe))
                return EINVAL;
            sap.config.rsnIeLength = elementLength;
            memcpy(sap.config.rsnIe, sap.config.ie + cursor, elementLength);
        } else {
            memcpy(normalized + length, sap.config.ie + cursor, elementLength);
            length += elementLength;
        }
        cursor += elementLength;
    }
    sap.config.ieLength = length;
    memcpy(sap.config.ie, normalized, length);
    ic->ic_sap_ie_len = length;
    memcpy(ic->ic_sap_ie, normalized, length);
    if (sap.config.rsnIeLength) {
        ic->ic_sap_rsn_ie_len = sap.config.rsnIeLength;
        memcpy(ic->ic_sap_rsn_ie, sap.config.rsnIe,
            ic->ic_sap_rsn_ie_len);
    } else if (sap.config.wpa2) {
        ic->ic_sap_rsn_ie_len = sizeof(kSapDefaultRsnIe);
        memcpy(ic->ic_sap_rsn_ie, kSapDefaultRsnIe,
            sizeof(kSapDefaultRsnIe));
    } else {
        ic->ic_sap_rsn_ie_len = 0;
    }
    return 0;
}

int
ItlIwm::iwm_sap_beacon(struct iwm_softc *sc)
{
    struct ieee80211com *ic = sc->sc_sap.stack;
    if (!ic || !ic->ic_bss)
        return EAGAIN;
    ic->ic_bss->ni_chw = IEEE80211_CHAN_WIDTH_20;
    int err = iwm_sap_update_ies(sc);
    if (err)
        return err;
    mbuf_t beacon = ieee80211_beacon_alloc(ic, ic->ic_bss);
    if (!beacon)
        return ENOMEM;
    const size_t length = mbuf_pkthdr_len(beacon);
    if (length > sizeof(((iwm_sap_beacon_cmd *)nullptr)->frame)) {
        mbuf_freem(beacon);
        return EMSGSIZE;
    }
    // The extended v7 template includes a TX command. API bit 34 selects compact v9.
    struct BeaconV7 {
        iwm_mac_beacon_cmd base;
        uint32_t ecsa_offset;
        uint32_t csa_offset;
        uint8_t frame[sizeof(iwm_sap_beacon_cmd::frame)];
    };
    static_assert(offsetof(BeaconV7, frame) == 76, "v7 beacon header");
    union {
        BeaconV7 v7;
        iwm_sap_beacon_cmd v9;
    } cmd = {};
    const bool compact = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_NEW_BEACON_TEMPLATE);
    uint8_t *frame = compact ? cmd.v9.frame : cmd.v7.frame;
    if (mbuf_copydata(beacon, 0, length, frame) != 0) {
        mbuf_freem(beacon);
        return EIO;
    }
    mbuf_freem(beacon);
    uint32_t timOffset = 0, timSize = 0;
    if (!ItlSapFindTim(frame, length, timOffset, timSize))
        return EINVAL;
    const bool cck = sc->sc_sap.channel <= 14;
    const uint32_t rate = cck ? IWL_RATE_1M_PLCP : IWL_RATE_6M_PLCP;
    const uint32_t templateId = htole32(sc->sc_sap.mac_id);
    if (compact) {
        constexpr uint16_t beaconCckV1 = 1U << 8;
        cmd.v9.length = htole16((uint16_t)length);
        cmd.v9.flags = htole16((uint16_t)(rate | (cck ? beaconCckV1 : 0)));
        cmd.v9.link_id = templateId;
        cmd.v9.tim_offset = htole32(timOffset);
        cmd.v9.tim_length = htole32(timSize);
    } else {
        auto &tx = cmd.v7.base.tx;
        tx.len = htole16((uint16_t)length);
        tx.sta_id = IWM_SAP_BCAST_STA_ID;
        tx.life_time = htole32(IWM_TX_CMD_LIFE_TIME_INFINITE);
        const uint32_t priority = iwm_coex_tx_prio(sc,
            reinterpret_cast<ieee80211_frame *>(frame), EDCA_AC_BE, cck);
        tx.tx_flags = htole32(IWM_TX_CMD_FLG_SEQ_CTL | IWM_TX_CMD_FLG_TSF |
            (priority << IWM_TX_CMD_FLG_BT_PRIO_POS));
        uint32_t rateFlags = rate | (cck ? RATE_MCS_CCK_MSK : 0);
        if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_BEACON_ANT_SELECTION)) {
            const uint32_t antennas = iwm_fw_valid_tx_ant(sc);
            rateFlags |= (antennas & -antennas) << IWM_RATE_MCS_ANT_POS;
        }
        tx.rate_n_flags = htole32(rateFlags);
        cmd.v7.base.template_id = templateId;
        cmd.v7.base.tim_idx = htole32(timOffset);
        cmd.v7.base.tim_size = htole32(timSize);
    }
    const size_t header = compact ? offsetof(iwm_sap_beacon_cmd, frame) : offsetof(BeaconV7, frame);
    err = iwm_send_cmd_pdu(sc, IWM_BEACON_TEMPLATE_CMD, 0, header + length, &cmd);
    sc->sc_pcitag->setProperty("SoftAPBeaconTim", timOffset, 32);
    sc->sc_pcitag->setProperty("SoftAPBeaconTimSize", timSize, 32);
    return err;
}

int
ItlIwm::iwm_sap_setup(struct iwm_softc *sc)
{
#ifdef ITL_WFD_IWM
    if (displayRadio && (wfdReserved() || wfdYield()))
        return EBUSY;
#endif
    auto &sap = sc->sc_sap;
    const size_t staSize = isset(sc->sc_ucode_api,
        IWM_UCODE_TLV_API_STA_TYPE) ? sizeof(struct iwm_add_sta_cmd) :
        sizeof(struct iwm_add_sta_cmd_v7);
    auto addInternalSta = [&](uint8_t id, uint8_t qid, bool multicast) {
        struct iwm_add_sta_cmd cmd = {};
        uint32_t status = IWM_ADD_STA_SUCCESS;
        cmd.sta_id = id;
        cmd.station_type = multicast ? IWM_STA_MULTICAST :
            IWM_STA_GENERAL_PURPOSE;
        cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        if (multicast) {
            static const uint8_t address[6] = {0x03, 0, 0, 0, 0, 0};
            IEEE80211_ADDR_COPY(cmd.addr, address);
        } else {
            memset(cmd.addr, 0xff, sizeof(cmd.addr));
        }
        cmd.tid_disable_tx = htole16(0xffff);
        cmd.tfd_queue_msk = htole32(1U << qid);
        const int error = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA,
            staSize, &cmd, &status);
        return error ? error : ((status & IWM_ADD_STA_STATUS_MASK) ==
            IWM_ADD_STA_SUCCESS ? 0 : EIO);
    };
    if (sap.active)
        return 0;
    auto *bss = reinterpret_cast<struct iwm_node *>(sap.stack->ic_bss);
    if (!bss)
        return EINVAL;
    sap.channel = iwm_sap_channel(sc, sap.config.channel);
    if (!sap.channel)
        return EINVAL;
    const uint8_t tsf = iwm_sap_alloc_tsf(sc);
    if (tsf == UINT8_MAX)
        return EUSERS;
    sap.tsf_id = tsf;

    // init_hw has already added every PHY. Keep STA and AWDL in their own slots.
    sap.phy = &sc->sc_phyctxt[IWM_SAP_PHY];
    int err = iwm_phy_ctxt_update(sc, sap.phy, &sc->sc_ic.ic_channels[sap.channel], 1, 1, 0);
    if (err)
        goto fail_tsf;

    sap.mac_id = 2;
    sap.mac_color = (sap.mac_color + 1) & 0xff;
    bss->in_id = sap.mac_id;
    bss->in_color = sap.mac_color;
    bss->in_phyctxt = sap.phy;
    {
        struct iwm_mac_ctx_cmd cmd = {};
        iwm_mac_ctxt_cmd_common(sc, bss, &cmd, IWM_FW_CTXT_ACTION_ADD);
        IEEE80211_ADDR_COPY(cmd.node_addr, sap.config.address);
        IEEE80211_ADDR_COPY(cmd.bssid_addr, sap.config.address);
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        cmd.mac_type = htole32(IWM_FW_MAC_TYPE_GO);
        cmd.tsf_id = htole32(sap.tsf_id);
        cmd.filter_flags = htole32(IWM_MAC_FILTER_IN_CONTROL_AND_MGMT |
            IWM_MAC_FILTER_ACCEPT_GRP | IWM_MAC_FILTER_IN_BEACON |
            IWM_MAC_FILTER_IN_PROBE_REQUEST);
        cmd.go.ap.bi = htole32(sap.config.beaconInterval);
        cmd.go.ap.bi_reciprocal = htole32(
            iwm_reciprocal(sap.config.beaconInterval));
        cmd.go.ap.dtim_interval = htole32(sap.config.beaconInterval);
        cmd.go.ap.dtim_reciprocal = cmd.go.ap.bi_reciprocal;
        cmd.go.ap.beacon_template = htole32(sap.mac_id);
        err = iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0,
            sizeof(cmd), &cmd);
    }
    if (err)
        goto fail_tsf;

    {
        struct iwm_binding_cmd cmd = {};
        uint32_t status = 0;
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.phy->id, sap.phy->color));
        cmd.action = htole32(IWM_FW_CTXT_ACTION_ADD);
        cmd.phy = cmd.id_and_color;
        cmd.macs[0] = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        for (unsigned i = 1; i < IWM_MAX_MACS_IN_BINDING; i++)
            cmd.macs[i] = htole32(IWM_FW_CTXT_INVALID);
        cmd.lmac_id = htole32(IEEE80211_IS_CHAN_2GHZ(sap.phy->channel) ?
            IWM_LMAC_24G_INDEX : IWM_LMAC_5G_INDEX);
        const size_t size = isset(sc->sc_enabled_capa,
            IWM_UCODE_TLV_CAPA_BINDING_CDB_SUPPORT) ?
            sizeof(cmd) : sizeof(struct iwm_binding_cmd_v1);
        err = iwm_send_cmd_pdu_status(sc, IWM_BINDING_CONTEXT_CMD,
            size, &cmd, &status);
        if (!err && status)
            err = EIO;
    }
    if (err)
        goto fail_mac;

    sap.mgmt_qid = IWM_DQA_AP_PROBE_RESP_QUEUE;
    sap.mcast_qid = IWM_DQA_GCAST_QUEUE;
    err = addInternalSta(IWM_SAP_MCAST_STA_ID, sap.mcast_qid, true);
    if (err)
        goto fail_binding;
    err = addInternalSta(IWM_SAP_BCAST_STA_ID, sap.mgmt_qid, false);
    if (err)
        goto fail_mcast;
    if (!iwm_nic_lock(sc)) {
        err = EBUSY;
        goto fail_bcast;
    }
    err = iwm_enable_txq(sc, IWM_SAP_MCAST_STA_ID, sap.mcast_qid,
        IWM_TX_FIFO_MCAST, 0, IWM_TID_NON_QOS, 0);
    if (!err)
        err = iwm_enable_txq(sc, IWM_SAP_BCAST_STA_ID, sap.mgmt_qid,
            iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, IWM_MAX_TID_COUNT, 0);
    iwm_nic_unlock(sc);
    if (err)
        goto fail_bcast;
    err = iwm_sap_beacon(sc);
    if (err)
        goto fail_queues;
    sap.mcast_ready = true;
    sap.active = true;
    err = iwm_sap_update_quota(sc);
    if (err)
        goto fail_active;
    for (auto &key : sap.early_keys)
        if (key.valid) {
            const int keyError = iwm_sap_install_key(sc, key, false);
            if (keyError) {
                err = keyError;
                goto fail_active;
            }
        }
    sc->sc_pcitag->setProperty("SoftAPBTCoex", sap.channel <= 14 ? "CORUN" : "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwm_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPEarlyKeyCount", (uint64_t)0, 32);
    sc->sc_pcitag->setProperty("SoftAPState", "RUN");
    sc->sc_pcitag->setProperty("SoftAPChannel", sap.channel, 32);
    sc->sc_pcitag->setProperty("SoftAPTsfId", sap.tsf_id, 32);
    sc->sc_pcitag->setProperty("SoftAPTsfBitmap", sap.tsf_bitmap, 32);
    sc->sc_pcitag->setProperty("SoftAPMacColor", sap.mac_color, 32);
    sc->sc_pcitag->setProperty("SoftAPPhyColor", sap.phy->color, 32);
    return 0;

fail_active:
    sap.active = false;
    sap.mcast_ready = false;
fail_queues:
    sapRemoveQueue(this, sc, sap.mcast_qid, IWM_SAP_MCAST_STA_ID,
        IWM_TID_NON_QOS);
    sapRemoveQueue(this, sc, sap.mgmt_qid, IWM_SAP_BCAST_STA_ID,
        IWM_MAX_TID_COUNT);
fail_bcast:
    sapRemoveStation(this, sc, IWM_SAP_BCAST_STA_ID);
fail_mcast:
    sapRemoveStation(this, sc, IWM_SAP_MCAST_STA_ID);
fail_binding: {
        struct iwm_binding_cmd cmd = {};
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.phy->id, sap.phy->color));
        cmd.action = htole32(IWM_FW_CTXT_ACTION_REMOVE);
        cmd.phy = cmd.id_and_color;
        const size_t size = isset(sc->sc_enabled_capa,
            IWM_UCODE_TLV_CAPA_BINDING_CDB_SUPPORT) ?
            sizeof(cmd) : sizeof(struct iwm_binding_cmd_v1);
        int rbErr = iwm_send_cmd_pdu(sc, IWM_BINDING_CONTEXT_CMD, 0, size, &cmd);
        if (rbErr)
            XYLogE("%s: binding rollback failed err=%d\n", __FUNCTION__, rbErr);
    }
fail_mac: {
        struct iwm_mac_ctx_cmd cmd = {};
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        cmd.action = htole32(IWM_FW_CTXT_ACTION_REMOVE);
        int rbErr = iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
        if (rbErr)
            XYLogE("%s: mac rollback failed err=%d\n", __FUNCTION__, rbErr);
    }
fail_tsf:
    iwm_sap_free_tsf(sc, sap.tsf_id);
    sap.mac_id = sap.tsf_id = UINT8_MAX;
    sap.phy = nullptr;
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.mcast_ready = false;
    return err;
}

void
ItlIwm::iwm_sap_reset_soft_state(struct iwm_softc *sc, bool notifyLink)
{
    auto &sap = sc->sc_sap;
    const bool wasActive = sap.active;
    sap.active = false;
    sap.mcast_ready = false;
    if (notifyLink && wasActive && sap.config.linkChanged)
        sap.config.linkChanged(sap.config.receiveTarget, false);
    if (sap.stack) {
        sap.stack->ic_state = IEEE80211_S_INIT;
        sap.stack->ic_defer_eapol_key_input = nullptr;
#ifdef AIRPORT_WCL
        sap.stack->ic_wcl_defer_user_eapol = nullptr;
        sap.stack->ic_wcl_user_eapol_arg = nullptr;
#endif
        sap.stack->ic_schedule_m4_authorize = nullptr;
        sap.stack->ic_wait_rekey_m4 = nullptr;
        sap.stack->ic_wake_rekey_m4 = nullptr;
        sap.stack->ic_eapol_worker = nullptr;
        ieee80211_new_state(sap.stack, IEEE80211_S_INIT, -1);
        ieee80211_ifdetach(&sap.stack->ic_if);
        bzero(sap.stack, sizeof(*sap.stack));
        ::free(sap.stack);
        sap.stack = nullptr;
    }
    sap.mac_id = sap.tsf_id = UINT8_MAX;
    sap.phy = nullptr;
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.client_count = 0;
    memset(sap.clients, 0, sizeof(sap.clients));
    for (auto &client : sap.clients)
        client.qid = -1;
    explicit_bzero(sap.early_keys, sizeof(sap.early_keys));
    explicit_bzero(&sap.config, sizeof(sap.config));
}

int
ItlIwm::iwm_sap_teardown(struct iwm_softc *sc)
{
    auto &sap = sc->sc_sap;
    if (!sap.stack && !sap.active)
        return 0;
    sap.active = false;
    sap.config.linkChanged(sap.config.receiveTarget, false);
    iwm_sap_update_quota(sc);

    for (auto &client : sap.clients)
        if (client.used)
            iwm_sap_remove_client(sc, client.address,
                IEEE80211_REASON_ASSOC_LEAVE);
    sapRemoveQueue(this, sc, sap.mcast_qid, IWM_SAP_MCAST_STA_ID,
        IWM_TID_NON_QOS);
    sapRemoveQueue(this, sc, sap.mgmt_qid, IWM_SAP_BCAST_STA_ID,
        IWM_MAX_TID_COUNT);
    sapRemoveStation(this, sc, IWM_SAP_MCAST_STA_ID);
    sapRemoveStation(this, sc, IWM_SAP_BCAST_STA_ID);
    {
        struct iwm_binding_cmd cmd = {};
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.phy->id, sap.phy->color));
        cmd.action = htole32(IWM_FW_CTXT_ACTION_REMOVE);
        cmd.phy = cmd.id_and_color;
        const size_t size = isset(sc->sc_enabled_capa,
            IWM_UCODE_TLV_CAPA_BINDING_CDB_SUPPORT) ?
            sizeof(cmd) : sizeof(struct iwm_binding_cmd_v1);
        int tdErr = iwm_send_cmd_pdu(sc, IWM_BINDING_CONTEXT_CMD, 0, size, &cmd);
        if (tdErr)
            XYLogE("%s: remove binding failed err=%d\n", __FUNCTION__, tdErr);
    }
    {
        struct iwm_mac_ctx_cmd cmd = {};
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        cmd.action = htole32(IWM_FW_CTXT_ACTION_REMOVE);
        int tdErr = iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
        if (tdErr)
            XYLogE("%s: remove mac failed err=%d\n", __FUNCTION__, tdErr);
    }
    iwm_sap_free_tsf(sc, sap.tsf_id);
    iwm_sap_reset_soft_state(sc, false);
    sc->sc_pcitag->setProperty("SoftAPBTCoex", "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwm_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPState", "STOPPED");
    return 0;
}

int
ItlIwm::iwm_sap_change_channel(struct iwm_softc *sc, uint8_t requested)
{
    auto &sap = sc->sc_sap;
    const uint8_t selected = iwm_sap_channel(sc, requested);
    if (!selected)
        return EINVAL;
    if (!sap.active)
        return ENXIO;
    if (selected == sap.channel)
        return 0;
    int err = iwm_phy_ctxt_update(sc, sap.phy, &sc->sc_ic.ic_channels[selected], 1, 1, 0);
    if (err)
        return err;
    sap.channel = selected;
    sap.config.channel = selected;
    if (sap.stack) {
        sap.stack->ic_curmode = selected <= 14 ? IEEE80211_MODE_11G : IEEE80211_MODE_11A;
        sap.stack->ic_des_chan = &sap.stack->ic_channels[selected];
        sap.stack->ic_ibss_chan = sap.stack->ic_des_chan;
        if (sap.stack->ic_bss) {
            sap.stack->ic_bss->ni_chan = sap.stack->ic_des_chan;
            sap.stack->ic_bss->ni_rates = sap.stack->ic_sup_rates[
                ieee80211_chan2mode(sap.stack, sap.stack->ic_des_chan)];
        }
    }
    sc->sc_pcitag->setProperty("SoftAPBTCoex",
        selected <= 14 ? "CORUN" : "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwm_send_bt_init_conf(sc), 32);
    return iwm_sap_beacon(sc);
}

int
ItlIwm::iwm_sap_add_client(struct iwm_softc *sc, const uint8_t *address,
                           uint16_t aid)
{
    auto *client = sapClient(sc, address);
    if (client)
        return client->qid >= 0 ? 0 : EAGAIN;
    if (sc->sc_sap.client_count >= MIN(sc->sc_sap.config.maxStations ?:
        IWM_SAP_CLIENT_MAX, (uint16_t)IWM_SAP_CLIENT_MAX))
        return ENOSPC;
    client = sapFreeClient(sc);
    if (!client)
        return ENOSPC;
    const uint8_t index = (uint8_t)(client - sc->sc_sap.clients);
    const uint8_t staId = IWM_SAP_CLIENT_STA_BASE + index;
    const int qid = IWM_SAP_FIRST_CLIENT_QUEUE + index;
    const size_t staSize = isset(sc->sc_ucode_api,
        IWM_UCODE_TLV_API_STA_TYPE) ? sizeof(struct iwm_add_sta_cmd) :
        sizeof(struct iwm_add_sta_cmd_v7);
    struct iwm_add_sta_cmd cmd = {};
    uint32_t status = IWM_ADD_STA_SUCCESS;
    cmd.sta_id = staId;
    cmd.station_type = IWM_STA_LINK;
    cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
        sc->sc_sap.mac_id, sc->sc_sap.mac_color));
    IEEE80211_ADDR_COPY(cmd.addr, address);
    cmd.tfd_queue_msk = htole32(1U << qid);
    int err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, staSize,
        &cmd, &status);
    if (!err && (status & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS)
        err = EIO;
    if (err)
        return err;
    if (!iwm_nic_lock(sc)) {
        sapRemoveStation(this, sc, staId);
        return EBUSY;
    }
    err = iwm_enable_txq(sc, staId, qid, iwm_ac_to_tx_fifo[EDCA_AC_BE],
        0, IWM_TID_NON_QOS, 0);
    iwm_nic_unlock(sc);
    if (err) {
        sapRemoveStation(this, sc, staId);
        return err;
    }
    client->used = true;
    client->aid = aid;
    client->sta_id = staId;
    client->qid = qid;
    memcpy(client->address, address, IEEE80211_ADDR_LEN);
    sc->sc_sap.client_count++;
    sc->sc_sap.config.stationChanged(sc->sc_sap.config.receiveTarget,
        address, true);
    sc->sc_pcitag->setProperty("SoftAPStationCount",
        sc->sc_sap.client_count, 32);
    return 0;
}

int
ItlIwm::iwm_sap_remove_client(struct iwm_softc *sc, const uint8_t *address,
                              uint16_t)
{
    auto *client = sapClient(sc, address);
    if (!client)
        return 0;
    int err = sapRemoveQueue(this, sc, client->qid, client->sta_id,
        IWM_TID_NON_QOS);
    if (!err)
        err = sapRemoveStation(this, sc, client->sta_id);
    if (err && err != ENOENT)
        return err;
    sc->sc_sap.config.stationChanged(sc->sc_sap.config.receiveTarget,
        address, false);
    if (sc->sc_sap.client_count)
        sc->sc_sap.client_count--;
    memset(client, 0, sizeof(*client));
    client->qid = -1;
    sc->sc_pcitag->setProperty("SoftAPStationCount",
        sc->sc_sap.client_count, 32);
    return 0;
}

int
ItlIwm::iwm_sap_install_key(struct iwm_softc *sc, const ItlSapKey &key,
                            bool remove)
{
    if (!key.valid || key.index >= 8)
        return EINVAL;
    uint8_t station = 0;
    uint16_t flags = 0;
    if (key.flags & APPLE80211_KEY_FLAG_MULTICAST) {
        station = IWM_SAP_MCAST_STA_ID;
        flags |= IWM_STA_KEY_MULTICAST;
        if (!sc->sc_sap.mcast_ready) {
            if (remove) {
                memset(&sc->sc_sap.early_keys[key.index], 0,
                    sizeof(sc->sc_sap.early_keys[key.index]));
                return 0;
            }
            sc->sc_sap.early_keys[key.index] = key;
            sc->sc_sap.early_keys[key.index].valid = true;
            return 0;
        }
    } else {
        auto *client = sapClient(sc, key.address);
        if (!client || client->qid < 0)
            return EAGAIN;
        station = client->sta_id;
    }
    flags |= IWM_STA_KEY_FLG_CCM | IWM_STA_KEY_FLG_WEP_KEY_MAP |
        (((uint16_t)key.index << IWM_STA_KEY_FLG_KEYID_POS) &
         IWM_STA_KEY_FLG_KEYID_MSK) |
        (remove ? IWM_STA_KEY_NOT_VALID | IWM_STA_KEY_FLG_NO_ENC : 0);
    struct iwm_add_sta_key_cmd cmd = {};
    cmd.common.sta_id = station;
    cmd.common.key_flags = htole16(flags);
    memcpy(cmd.common.key, key.key, MIN(key.length,
        (uint32_t)sizeof(cmd.common.key)));
    cmd.transmit_seq_cnt = htole64(key.txSequence);
    uint32_t status = IWM_ADD_STA_SUCCESS;
    const int err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA_KEY,
        sizeof(cmd), &cmd, &status);
    if (!err && !remove && (key.flags & APPLE80211_KEY_FLAG_MULTICAST))
        sc->sc_sap.early_keys[key.index].valid = false;
    return err ? err : ((status == IWM_ADD_STA_SUCCESS) ? 0 : EIO);
}

int
ItlIwm::iwm_sap_queue(struct iwm_softc *sc,
                      const struct ieee80211_frame *wh)
{
    const uint8_t type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    if (type == IEEE80211_FC0_TYPE_MGT)
        return sc->sc_sap.mgmt_qid;
    if (IEEE80211_IS_MULTICAST(wh->i_addr1))
        return sc->sc_sap.mcast_qid;
    auto *client = sapClient(sc, wh->i_addr1);
    return client ? client->qid : -1;
}

struct ieee80211com *
ItlIwm::iwm_rx_ic(struct iwm_softc *sc, const struct ieee80211_frame *wh)
{
    if (!sc->sc_sap.active || !sc->sc_sap.stack || !wh)
        return &sc->sc_ic;
    const uint8_t type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    const uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    const bool broadcastProbeReq = type == IEEE80211_FC0_TYPE_MGT &&
        subtype == IEEE80211_FC0_SUBTYPE_PROBE_REQ &&
        IEEE80211_IS_MULTICAST(wh->i_addr1) &&
        (IEEE80211_IS_MULTICAST(wh->i_addr3) ||
         IEEE80211_ADDR_EQ(wh->i_addr3, sc->sc_sap.config.address));
    const bool destination = IEEE80211_ADDR_EQ(wh->i_addr1,
        sc->sc_sap.config.address) || broadcastProbeReq;
    const bool bssid = IEEE80211_ADDR_EQ(wh->i_addr3,
        sc->sc_sap.config.address);
    if (destination || bssid || sapClient(sc, wh->i_addr2) ||
        sapClient(sc, wh->i_addr1))
        return sc->sc_sap.stack;
    return &sc->sc_ic;
}

IOReturn
ItlIwm::startSoftAP(const ItlSapConfig &config)
{
#ifdef ITL_WFD_IWM
    if (wfdReserved())
        return kIOReturnBusy;
#endif
    if (com.sc_sap.stack)
        return kIOReturnBusy;
    if (!config.receiveFrame || !config.linkChanged || !config.stationChanged ||
        !config.ssidLength || config.ssidLength > sizeof(config.ssid))
        return kIOReturnBadArgument;
    auto *ic = (struct ieee80211com *)malloc(sizeof(struct ieee80211com), 0, 0);
    if (!ic)
        return kIOReturnNoMemory;
    bzero(ic, sizeof(*ic));
    auto &sap = com.sc_sap;
    int err = 0;
    sap.stack = ic;
    sap.config = config;
    sap.config.channel = iwm_sap_channel(&com, config.channel);
    if (!sap.config.channel) {
        ::free(ic);
        sap.stack = nullptr;
        explicit_bzero(&sap.config, sizeof(sap.config));
        return kIOReturnBadArgument;
    }
    const auto &base = com.sc_ic;
    memcpy(ic->ic_myaddr, config.address, sizeof(ic->ic_myaddr));
    memcpy(ic->ic_channels, base.ic_channels, sizeof(ic->ic_channels));
    memcpy(ic->ic_sup_rates, base.ic_sup_rates, sizeof(ic->ic_sup_rates));
    ic->ic_caps = base.ic_caps | IEEE80211_C_HOSTAP | IEEE80211_C_APPMGT;
    ic->ic_modecaps = base.ic_modecaps;
    ic->ic_curmode = sap.config.channel <= 14 ? IEEE80211_MODE_11G :
        IEEE80211_MODE_11A;
    ic->ic_opmode = IEEE80211_M_HOSTAP;
    ic->ic_state = IEEE80211_S_INIT;
    ic->ic_htcaps = base.ic_htcaps;
    ic->ic_htxcaps = base.ic_htxcaps;
    ic->ic_txbfcaps = base.ic_txbfcaps;
    ic->ic_aselcaps = base.ic_aselcaps;
    ic->ic_ampdu_params = base.ic_ampdu_params;
    ic->ic_max_rssi = base.ic_max_rssi;
    ic->ic_softc = &com;
    ic->ic_des_esslen = sap.config.ssidLength;
    ic->ic_lintval = sap.config.beaconInterval;
    memcpy(ic->ic_des_essid, sap.config.ssid, sap.config.ssidLength);
    if (sap.config.hidden)
        ic->ic_userflags |= IEEE80211_F_HIDENWID;
    ic->ic_if.if_softc = &com;
    ic->ic_if.netStat = &sap.stats;
    ic->ic_if.if_flags = IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST |
        IFF_RUNNING;
    ic->ic_if.if_start = iwm_sap_start;
    ic->ic_max_aid = IEEE80211_AID_DEF;
    ieee80211_ifattach(&ic->ic_if, getController());
    // ifattach installs defaults. media_init allocates the BSS through the HAL.
    ic->ic_des_chan = &ic->ic_channels[sap.config.channel];
    ic->ic_ibss_chan = ic->ic_des_chan;
    ic->ic_node_alloc = iwm_node_alloc;
    ic->ic_newassoc = iwm_sap_newassoc;
    ic->ic_node_leave = iwm_sap_node_leave;
    ic->ic_set_key = iwm_sap_set_key;
    ic->ic_delete_key = iwm_sap_delete_key;
#ifdef AIRPORT_WCL
    ic->ic_wcl_enterprise = true;
    ic->ic_wcl_defer_user_eapol = ItlSapDeliverUserEapol;
    ic->ic_wcl_user_eapol_arg = &sap.config;
#endif
    enableEapolWorker(ic, com.sc_nswq);
    ieee80211_media_init(&ic->ic_if);

    err = ItlSapConfigureSecurity(ic, sap.config);
    if (err)
        goto fail_stack;
    ieee80211_create_ibss(ic, ic->ic_des_chan);
    err = iwm_sap_setup(&com);
    if (err) {
        ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
        goto fail_stack;
    }
    return kIOReturnSuccess;

fail_stack:
    ieee80211_ifdetach(&ic->ic_if);
    bzero(ic, sizeof(*ic));
    ::free(ic);
    sap.stack = nullptr;
    explicit_bzero(sap.early_keys, sizeof(sap.early_keys));
    explicit_bzero(&sap.config, sizeof(sap.config));
    return sapIOReturn(err ? err : EINVAL);
}

IOReturn
ItlIwm::stopSoftAP()
{
    if (!getMainWorkLoop()->inGate()) {
        return getMainCommandGate()->runAction(
            [](OSObject *owner, void *, void *, void *, void *) -> IOReturn {
                return static_cast<ItlIwm *>(owner)->stopSoftAP();
            });
    }
    return sapIOReturn(iwm_sap_teardown(&com));
}

IOReturn
ItlIwm::configureSoftAP(ItlSapAction action, const void *data)
{
    if (!data)
        return kIOReturnBadArgument;
    if (!getMainWorkLoop()->inGate()) {
        return getMainCommandGate()->runAction(
            [](OSObject *owner, void *act, void *d, void *, void *) -> IOReturn {
                return static_cast<ItlIwm *>(owner)->configureSoftAP(
                    *static_cast<ItlSapAction *>(act), d);
            }, &action, const_cast<void *>(data));
    }
    if (!com.sc_sap.stack)
        return kIOReturnNotReady;
    auto &sap = com.sc_sap;
    switch (action) {
    case ItlSapSetSsid: {
        auto *ssid = static_cast<const apple80211_ssid_data *>(data);
        if (ssid->ssid_len > sizeof(sap.config.ssid))
            return kIOReturnBadArgument;
        sap.config.ssidLength = ssid->ssid_len;
        memcpy(sap.config.ssid, ssid->ssid_bytes, ssid->ssid_len);
        if (sap.stack->ic_bss) {
            sap.stack->ic_des_esslen = ssid->ssid_len;
            memcpy(sap.stack->ic_des_essid, ssid->ssid_bytes, ssid->ssid_len);
            sap.stack->ic_bss->ni_esslen = ssid->ssid_len;
            memcpy(sap.stack->ic_bss->ni_essid, ssid->ssid_bytes,
                ssid->ssid_len);
        }
        return iwm_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetChannel: {
        auto &config = com.sc_sap.config;
        const auto &channel = static_cast<const apple80211_channel_data *>(data)->channel;
        const auto oldFlags = config.flags;
        const auto oldWidth = config.bandwidth;
        config.flags = channel.flags;
        config.bandwidth = ItlSapBandwidth(channel.flags);
        const int err = iwm_sap_change_channel(&com, channel.channel);
        if (err) {
            config.flags = oldFlags;
            config.bandwidth = oldWidth;
        }
        return sapIOReturn(err);
    }
    case ItlSapSetHidden:
        sap.config.hidden = *static_cast<const bool *>(data);
        if (sap.config.hidden)
            sap.stack->ic_userflags |= IEEE80211_F_HIDENWID;
        else
            sap.stack->ic_userflags &= ~IEEE80211_F_HIDENWID;
        return iwm_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    case ItlSapSetBeaconIe: {
        auto *update = static_cast<const ItlSapIeUpdate *>(data);
        if (update->length > sizeof(sap.config.ie) ||
            !sapValidIeList(update->bytes, update->length))
            return kIOReturnBadArgument;
        sap.config.ieLength = update->length;
        memcpy(sap.config.ie, update->bytes, update->length);
        return iwm_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetRsnIe: {
        auto *update = static_cast<const ItlSapRsnUpdate *>(data);
        if (update->length > sizeof(sap.config.rsnIe) ||
            !sapValidIeList(update->bytes, update->length))
            return kIOReturnBadArgument;
        sap.config.rsnIeLength = update->length;
        memcpy(sap.config.rsnIe, update->bytes, update->length);
        sap.config.wpa2 = update->length != 0;
        if (sap.config.wpa2) {
            const int error = ItlSapConfigureSecurity(sap.stack, sap.config);
            if (error)
                return sapIOReturn(error);
        }
        return iwm_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetBeaconInterval:
        sap.config.beaconInterval = (uint16_t)MIN(
            *static_cast<const uint32_t *>(data), 1000U);
        if (sap.stack->ic_bss)
            sap.stack->ic_bss->ni_intval = sap.config.beaconInterval;
        return iwm_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    case ItlSapSetMaxStations:
        sap.config.maxStations = (uint16_t)MIN(
            *static_cast<const uint32_t *>(data), (uint32_t)IWM_SAP_CLIENT_MAX);
        return sap.config.maxStations ? kIOReturnSuccess :
            kIOReturnBadArgument;
    case ItlSapSetCsa:
        return sapIOReturn(iwm_sap_change_channel(&com,
            static_cast<const ItlSapCsaUpdate *>(data)->channel));
    }
    return kIOReturnBadArgument;
}

IOReturn
ItlIwm::configureSoftAPMulticast(const ether_addr *addresses, uint32_t count,
                                 bool allMulti)
{
    auto &sap = com.sc_sap;
    if (!sap.active || !sap.stack || sap.stack->ic_state != IEEE80211_S_RUN ||
        !sap.stack->ic_bss)
        return kIOReturnNotReady;
    if (!allMulti && count && !addresses)
        return kIOReturnBadArgument;
    uint32_t addressCount = allMulti ? 0 : count;
    if (addressCount > UINT8_MAX)
        addressCount = 0;
    const size_t length = roundup(sizeof(struct iwm_mcast_filter_cmd) +
        addressCount * ETHER_ADDR_LEN, 4);
    auto *cmd = static_cast<struct iwm_mcast_filter_cmd *>(
        malloc(length, 0, 0));
    if (!cmd)
        return kIOReturnNoMemory;
    memset(cmd, 0, length);
    cmd->pass_all = addressCount == 0;
    cmd->count = (uint8_t)addressCount;
    IEEE80211_ADDR_COPY(cmd->bssid, sap.stack->ic_bss->ni_bssid);
    for (uint32_t i = 0; i < addressCount; i++)
        IEEE80211_ADDR_COPY(&cmd->addr_list[i * ETHER_ADDR_LEN],
            addresses[i].octet);
    const int error = iwm_send_cmd_pdu(&com, IWM_MCAST_FILTER_CMD,
        IWM_CMD_ASYNC, length, cmd);
    ::free(cmd);
    com.sc_pcitag->setProperty("SoftAPMulticastCount", addressCount, 32);
    com.sc_pcitag->setProperty("SoftAPMulticastAll", allMulti ||
        addressCount == 0);
    return sapIOReturn(error);
}

IOReturn
ItlIwm::installSoftAPKey(const ItlSapKey &key, bool remove)
{
    return sapIOReturn(iwm_sap_install_key(&com, key, remove));
}

IOReturn
ItlIwm::addSoftAPStation(const uint8_t *address, uint16_t aid)
{
    return sapIOReturn(iwm_sap_add_client(&com, address, aid));
}

IOReturn
ItlIwm::removeSoftAPStation(const uint8_t *address, uint16_t reason)
{
    return sapIOReturn(iwm_sap_remove_client(&com, address, reason));
}

IOReturn
ItlIwm::transmitSoftAP(mbuf_t packet)
{
    if (!com.sc_sap.active || !com.sc_sap.stack) {
        if (packet)
            mbuf_freem(packet);
        return kIOReturnNotReady;
    }
    if (!packet)
        return kIOReturnBadArgument;
    struct ieee80211_node *ni = nullptr;
    packet = ieee80211_encap(&com.sc_sap.stack->ic_if, packet, &ni);
    if (!packet || !ni) {
        if (packet)
            mbuf_freem(packet);
        if (ni)
            ieee80211_release_node(com.sc_sap.stack, ni);
        return kIOReturnError;
    }
    if (iwm_tx(&com, packet, ni, EDCA_AC_BE, com.sc_sap.stack)) {
        ieee80211_release_node(com.sc_sap.stack, ni);
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

IOReturn
ItlIwm::kickSoftAPStation(const uint8_t *address, uint16_t reason)
{
    return removeSoftAPStation(address, reason);
}

void
ItlIwm::iwm_sap_start(struct _ifnet *ifp)
{
    auto *sc = static_cast<struct iwm_softc *>(ifp->if_softc);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    auto *ic = reinterpret_cast<struct ieee80211com *>(ifp);
    mbuf_t m;
    while ((m = mq_dequeue(&ic->ic_mgtq)) != nullptr) {
        auto *ni = (struct ieee80211_node *)mbuf_pkthdr_rcvif(m);
        if (!ni)
            ni = ic->ic_bss ? ieee80211_ref_node(ic->ic_bss) : nullptr;
        if (!ni) {
            if (ifp->netStat)
                ifp->netStat->outputErrors++;
            DPRINTFN(1, ("%s: mgtq packet missing node\n", __FUNCTION__));
            mbuf_freem(m);
            continue;
        }
        if (that->iwm_tx(sc, m, ni, EDCA_AC_BE, ic)) {
            if (ifp->netStat)
                ifp->netStat->outputErrors++;
            DPRINTFN(1, ("%s: mgtq iwm_tx failed\n", __FUNCTION__));
            ieee80211_release_node(ic, ni);
        }
    }
    while ((m = ifq_dequeue(&ifp->if_snd)) != nullptr) {
        struct ieee80211_node *ni = nullptr;
        m = ieee80211_encap(ifp, m, &ni);
        if (!m || !ni) {
            if (ifp->netStat)
                ifp->netStat->outputErrors++;
            if (m)
                mbuf_freem(m);
            if (ni)
                ieee80211_release_node(ic, ni);
            continue;
        }
        if (that->iwm_tx(sc, m, ni, EDCA_AC_BE, ic)) {
            if (ifp->netStat)
                ifp->netStat->outputErrors++;
            DPRINTFN(1, ("%s: data iwm_tx failed\n", __FUNCTION__));
            ieee80211_release_node(ic, ni);
        }
    }
}

void
ItlIwm::iwm_sap_newassoc(struct ieee80211com *ic, struct ieee80211_node *ni,
                         int)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    auto *in = reinterpret_cast<struct iwm_node *>(ni);
    ni->ni_inact = 0;
    if (that->iwm_sap_add_client(sc, ni->ni_macaddr,
            ni->ni_associd & ~0xc000) != 0) {
        IEEE80211_SEND_MGMT(ic, ni, IEEE80211_FC0_SUBTYPE_DEAUTH,
            IEEE80211_REASON_UNSPECIFIED);
        return;
    }
    auto *client = sapClient(sc, ni->ni_macaddr);
    if (client) {
        client->node = ni;
        in->in_sta_id = client->sta_id;
        in->in_id = sc->sc_sap.mac_id;
        in->in_color = sc->sc_sap.mac_color;
        in->in_phyctxt = sc->sc_sap.phy;
    }
}

void
ItlIwm::iwm_sap_node_leave(struct ieee80211com *ic, struct ieee80211_node *ni)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    that->iwm_sap_remove_client(sc, ni->ni_macaddr,
        IEEE80211_REASON_ASSOC_LEAVE);
}

int
ItlIwm::iwm_sap_set_key(struct ieee80211com *ic, struct ieee80211_node *ni,
                        struct ieee80211_key *key)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (key->k_cipher != IEEE80211_CIPHER_CCMP)
        return ieee80211_set_key(ic, ni, key);
    if (key->k_len != ieee80211_cipher_keylen(IEEE80211_CIPHER_CCMP))
        return EINVAL;
    return that->iwm_sap_install_key(sc, ItlSapCcmpKey(ni, key), false);
}

void
ItlIwm::iwm_sap_delete_key(struct ieee80211com *ic,
                           struct ieee80211_node *ni,
                           struct ieee80211_key *key)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (key->k_cipher == IEEE80211_CIPHER_CCMP && sc->sc_sap.stack == ic)
        that->iwm_sap_install_key(sc, ItlSapCcmpKey(ni, key), true);
    ieee80211_delete_key(ic, ni, key);
}
