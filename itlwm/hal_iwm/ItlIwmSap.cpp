//
//  ItlIwmSap.cpp
//  AirportItlwm
//
//  HostAP firmware role for the pre-MLD Intel command API.
//

#include "ItlIwm.hpp"

#include <Airport/apple80211_var.h>
#include <Airport/apple80211_ioctl.h>
#include <crypto/sha1.h>
#include <net/if_llc.h>
#include <net80211/ieee80211_crypto.h>
#include <net80211/ieee80211_node.h>
#include <net80211/ieee80211_proto.h>
#include <net80211/ieee80211_priv.h>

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

int
sapConfigureSecurity(struct ieee80211com *ic, const ItlSapConfig &config)
{
    if (!ic || config.security == ItlSapSecurityMode::Open)
        return 0;

    struct ieee80211_wpaparams wpa = {};
    wpa.i_enabled = 1;
    wpa.i_protos = IEEE80211_WPA_PROTO_WPA2;
    wpa.i_ciphers = IEEE80211_WPA_CIPHER_CCMP;
    wpa.i_groupcipher = IEEE80211_WPA_CIPHER_CCMP;
    const bool sae = config.security == ItlSapSecurityMode::Wpa3Sae ||
        config.security == ItlSapSecurityMode::Wpa3Transition;
    const bool psk = config.security == ItlSapSecurityMode::Wpa2Psk ||
        config.security == ItlSapSecurityMode::Wpa3Transition;
    wpa.i_akms = (psk ? IEEE80211_WPA_AKM_PSK : 0) |
        (sae ? IEEE80211_WPA_AKM_SAE : 0);
    if (ieee80211_ioctl_setwpaparms(ic, &wpa) != ENETRESET)
        return EINVAL;

    ic->ic_sap_sae_mode = config.security == ItlSapSecurityMode::Wpa3Sae ? 2 :
        config.security == ItlSapSecurityMode::Wpa3Transition ? 1 : 0;
    if (config.security == ItlSapSecurityMode::Wpa3Sae)
        ic->ic_flags |= IEEE80211_F_MFPR;
    else
        ic->ic_flags &= ~IEEE80211_F_MFPR;

    if (psk) {
        if (config.credentialLength == 32 &&
            config.key.cipher == APPLE80211_CIPHER_PMK) {
            memcpy(ic->ic_psk, config.credential, sizeof(ic->ic_psk));
        } else if (config.credentialLength >= 8 &&
                   config.credentialLength <= 64) {
            char passphrase[65] = {};
            memcpy(passphrase, config.credential, config.credentialLength);
            const int error = pbkdf2_sha1(passphrase, config.ssid,
                config.ssidLength, 4096, ic->ic_psk, sizeof(ic->ic_psk));
            explicit_bzero(passphrase, sizeof(passphrase));
            if (error)
                return error;
        } else {
            return EINVAL;
        }
        ic->ic_flags |= IEEE80211_F_PSK;
    }

    if (sae) {
        if (config.credentialLength < 8 || config.credentialLength > 63)
            return EINVAL;
        memcpy(ic->ic_sae_password, config.credential,
            config.credentialLength);
        ic->ic_sae_password_len = config.credentialLength;
        if (ieee80211_sae_password_to_pt(ic->ic_sae_pt, config.credential,
                config.credentialLength, config.ssid, config.ssidLength) != 0)
            return EINVAL;
        ic->ic_sae_pt_valid = 1;
    } else {
        explicit_bzero(ic->ic_sae_password, sizeof(ic->ic_sae_password));
        explicit_bzero(ic->ic_sae_pt, sizeof(ic->ic_sae_pt));
        ic->ic_sae_password_len = 0;
        ic->ic_sae_pt_valid = 0;
    }
    if (ic->ic_bss) {
        ic->ic_bss->ni_rsnprotos = ic->ic_rsnprotos;
        ic->ic_bss->ni_rsnakms = ic->ic_rsnakms;
        ic->ic_bss->ni_rsnciphers = ic->ic_rsnciphers;
        ic->ic_bss->ni_rsngroupcipher = ic->ic_rsngroupcipher;
        ic->ic_bss->ni_rsngroupmgmtcipher = ic->ic_rsngroupmgmtcipher;
        ic->ic_bss->ni_rsncaps = (ic->ic_caps & IEEE80211_C_MFP) ?
            IEEE80211_RSNCAP_MFPC : 0;
        if (ic->ic_flags & IEEE80211_F_MFPR)
            ic->ic_bss->ni_rsncaps |= IEEE80211_RSNCAP_MFPR;
    }
    return 0;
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
    return ItlSapAllocTsf(sc->sc_sap.tsf_bitmap, 2, IWM_NUM_TSF_IDS);
}

void
ItlIwm::iwm_sap_free_tsf(struct iwm_softc *sc, uint8_t id)
{
    ItlSapFreeTsf(sc->sc_sap.tsf_bitmap, id, IWM_NUM_TSF_IDS);
}

uint8_t
ItlIwm::iwm_sap_channel(struct iwm_softc *sc, uint8_t requested)
{
    auto larUsable = [sc](uint8_t channel) {
        if (!channel || !sc->sc_ic.ic_channels[channel].ic_freq)
            return false;
        if (channel > 14 && sc->sc_nvm.lar_enabled &&
            !sc->sc_mcc_fixed)
            return false;
        return ItlSapChannelUsable(&sc->sc_ic.ic_channels[channel], true);
    };
    if (requested && larUsable(requested))
        return requested;
    static const uint8_t preferred[] = {1, 6, 11};
    for (uint8_t channel : preferred)
        if (larUsable(channel))
            return channel;
    for (uint8_t channel = 1; channel <= 14; channel++)
        if (larUsable(channel))
            return channel;
    return 0;
}

int
ItlIwm::iwm_sap_update_quota(struct iwm_softc *sc)
{
    struct iwm_time_quota_cmd_v1 cmd = {};
    int colors[IWM_MAX_BINDINGS] = {-1, -1, -1, -1};
    int interfaces[IWM_MAX_BINDINGS] = {};

    auto addPhy = [&](struct iwm_phy_ctxt *phy, bool active) {
        if (!phy || phy->id >= IWM_MAX_BINDINGS)
            return;
        colors[phy->id] = phy->color;
        if (active)
            interfaces[phy->id] = 1;
    };
    auto *mainBss = reinterpret_cast<struct iwm_node *>(sc->sc_ic.ic_bss);
    if (mainBss)
        addPhy(mainBss->in_phyctxt,
            sc->sc_ic.ic_state == IEEE80211_S_RUN);
    if (sc->sc_awdl_binding_up && sc->sc_awdl_node)
        addPhy(sc->sc_awdl_node->in_phyctxt, sc->sc_awdl_listener_up != 0);
    if (sc->sc_sap.active || sc->sc_sap.stack)
        addPhy(&sc->sc_sap.phy, sc->sc_sap.active);

    unsigned active = 0;
    for (unsigned i = 0; i < IWM_MAX_BINDINGS; i++) {
        cmd.quotas[i].id_and_color = htole32(IWM_FW_CTXT_INVALID);
        active += interfaces[i];
    }
    const unsigned quota = active ? IWM_MAX_QUOTA / active : 0;
    const unsigned remainder = active ? IWM_MAX_QUOTA % active : 0;
    unsigned index = 0;
    for (unsigned i = 0; i < IWM_MAX_BINDINGS; i++) {
        if (colors[i] < 0)
            continue;
        cmd.quotas[index].id_and_color =
            htole32(IWM_FW_CMD_ID_AND_COLOR(i, colors[i]));
        cmd.quotas[index].quota =
            htole32(interfaces[i] ? quota * interfaces[i] : 0);
        cmd.quotas[index].max_duration = 0;
        index++;
    }
    if (index)
        cmd.quotas[0].quota =
            htole32(le32toh(cmd.quotas[0].quota) + remainder);

    if (isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_QUOTA_LOW_LATENCY)) {
        struct iwm_time_quota_cmd cmdV2 = {};
        for (unsigned i = 0; i < IWM_MAX_BINDINGS; i++) {
            cmdV2.quotas[i].id_and_color = cmd.quotas[i].id_and_color;
            cmdV2.quotas[i].quota = cmd.quotas[i].quota;
            cmdV2.quotas[i].max_duration = cmd.quotas[i].max_duration;
        }
        if (sc->sc_awdl_low_latency && sc->sc_awdl_listener_up &&
            sc->sc_awdl_node && sc->sc_awdl_node->in_phyctxt) {
            const uint32_t binding = htole32(IWM_FW_CMD_ID_AND_COLOR(
                sc->sc_awdl_node->in_phyctxt->id,
                sc->sc_awdl_node->in_phyctxt->color));
            for (auto &quota : cmdV2.quotas) {
                if (quota.id_and_color == binding) {
                    quota.low_latency = htole32(IWM_QUOTA_LOW_LATENCY_TX |
                        IWM_QUOTA_LOW_LATENCY_RX);
                    break;
                }
            }
        }
        return iwm_send_cmd_pdu(sc, IWM_TIME_QUOTA_CMD, 0,
            sizeof(cmdV2), &cmdV2);
    }
    return iwm_send_cmd_pdu(sc, IWM_TIME_QUOTA_CMD, 0, sizeof(cmd), &cmd);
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
    iwm_sap_beacon_cmd cmd = {};
    cmd.length = htole16((uint16_t)length);
    if (mbuf_copydata(beacon, 0, length, cmd.frame) != 0) {
        mbuf_freem(beacon);
        return EIO;
    }
    mbuf_freem(beacon);
    uint32_t timOffset = 0, timSize = 0;
    if (!ItlSapFindTim(cmd.frame, length, timOffset, timSize))
        return EINVAL;
    cmd.tim_offset = htole32(timOffset);
    cmd.tim_length = htole32(timSize);
    err = iwm_send_cmd_pdu(sc, IWM_BEACON_TEMPLATE_CMD, 0,
        offsetof(iwm_sap_beacon_cmd, frame) + length, &cmd);
    sc->sc_pcitag->setProperty("SoftAPBeaconTim", timOffset, 32);
    sc->sc_pcitag->setProperty("SoftAPBeaconTimSize", timSize, 32);
    return err;
}

int
ItlIwm::iwm_sap_setup(struct iwm_softc *sc)
{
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

    uint8_t phyId = UINT8_MAX;
    auto *mainBss = reinterpret_cast<struct iwm_node *>(sc->sc_ic.ic_bss);
    for (uint8_t i = 0; i < IWM_NUM_PHY_CTX; i++) {
        const bool mainPhy = mainBss && mainBss->in_phyctxt == &sc->sc_phyctxt[i];
        const bool awdlPhy = sc->sc_awdl_node &&
            sc->sc_awdl_node->in_phyctxt == &sc->sc_phyctxt[i];
        if (!mainPhy && !awdlPhy) {
            phyId = i;
            break;
        }
    }
    if (phyId == UINT8_MAX) {
        iwm_sap_free_tsf(sc, sap.tsf_id);
        return EUSERS;
    }
    memset(&sap.phy, 0, sizeof(sap.phy));
    sap.phy.id = phyId;
    sap.phy_color = (sap.phy_color + 1) & 0xff;
    sap.phy.color = sap.phy_color;
    sap.phy.channel = &sc->sc_ic.ic_channels[sap.channel];
    int err = iwm_phy_ctxt_cmd(sc, &sap.phy, 1, 1,
        IWM_FW_CTXT_ACTION_ADD, 0);
    if (err)
        goto fail_tsf;

    sap.mac_id = 2;
    sap.mac_color = (sap.mac_color + 1) & 0xff;
    bss->in_id = sap.mac_id;
    bss->in_color = sap.mac_color;
    bss->in_phyctxt = &sap.phy;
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
        err = iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0,
            sizeof(cmd), &cmd);
    }
    if (err)
        goto fail_phy;

    {
        struct iwm_binding_cmd cmd = {};
        uint32_t status = 0;
        cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.phy.id, sap.phy.color));
        cmd.action = htole32(IWM_FW_CTXT_ACTION_ADD);
        cmd.phy = cmd.id_and_color;
        cmd.macs[0] = htole32(IWM_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        for (unsigned i = 1; i < IWM_MAX_MACS_IN_BINDING; i++)
            cmd.macs[i] = htole32(IWM_FW_CTXT_INVALID);
        cmd.lmac_id = htole32(IEEE80211_IS_CHAN_2GHZ(sap.phy.channel) ?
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
    sc->sc_pcitag->setProperty("SoftAPPhyColor", sap.phy.color, 32);
    sap.config.linkChanged(sap.config.receiveTarget, true);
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
            sap.phy.id, sap.phy.color));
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
fail_phy:
    {
        int rbErr = iwm_phy_ctxt_cmd(sc, &sap.phy, 1, 1, IWM_FW_CTXT_ACTION_REMOVE, 0);
        if (rbErr)
            XYLogE("%s: phy rollback failed err=%d\n", __FUNCTION__, rbErr);
    }
fail_tsf:
    iwm_sap_free_tsf(sc, sap.tsf_id);
    sap.mac_id = sap.tsf_id = UINT8_MAX;
    memset(&sap.phy, 0, sizeof(sap.phy));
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
    memset(&sap.phy, 0, sizeof(sap.phy));
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.client_count = 0;
    memset(sap.clients, 0, sizeof(sap.clients));
    for (auto &client : sap.clients)
        client.qid = -1;
    explicit_bzero(sap.early_keys, sizeof(sap.early_keys));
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
            sap.phy.id, sap.phy.color));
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
    {
        int tdErr = iwm_phy_ctxt_cmd(sc, &sap.phy, 1, 1, IWM_FW_CTXT_ACTION_REMOVE, 0);
        if (tdErr)
            XYLogE("%s: remove phy failed err=%d\n", __FUNCTION__, tdErr);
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
    if (selected == sap.channel)
        return 0;
    if (!sap.active)
        return 0;
    auto *old = sap.phy.channel;
    sap.phy.channel = &sc->sc_ic.ic_channels[selected];
    int err = iwm_phy_ctxt_cmd(sc, &sap.phy, 1, 1,
        IWM_FW_CTXT_ACTION_MODIFY, 0);
    if (err) {
        sap.phy.channel = old;
        return err;
    }
    sap.channel = selected;
    sap.config.channel = selected;
    if (sap.stack) {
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
    if (com.sc_sap.active)
        return kIOReturnSuccess;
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
    ic->ic_des_chan = &ic->ic_channels[sap.config.channel];
    ic->ic_ibss_chan = ic->ic_des_chan;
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
    ic->ic_node_alloc = iwm_node_alloc;
    ic->ic_newassoc = iwm_sap_newassoc;
    ic->ic_node_leave = iwm_sap_node_leave;
    ic->ic_set_key = iwm_sap_set_key;
    ic->ic_delete_key = iwm_sap_delete_key;
    ic->ic_max_aid = IEEE80211_AID_DEF;
    ieee80211_ifattach(&ic->ic_if, getController());
#ifdef AIRPORT_WCL
    ic->ic_wcl_enterprise = true;
    ic->ic_wcl_defer_user_eapol = ItlSapDeliverUserEapol;
    ic->ic_wcl_user_eapol_arg = &sap.config;
#endif
    enableEapolWorker(ic, com.sc_nswq);
    ieee80211_media_init(&ic->ic_if);

    err = sapConfigureSecurity(ic, sap.config);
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
    case ItlSapSetChannel:
        return sapIOReturn(iwm_sap_change_channel(&com,
            (uint8_t)static_cast<const apple80211_channel_data *>(data)->
                channel.channel));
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
            const int error = sapConfigureSecurity(sap.stack, sap.config);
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
    auto *that = container_of(sc, ItlIwm, com);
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
    auto *that = container_of(sc, ItlIwm, com);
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
        in->in_phyctxt = &sc->sc_sap.phy;
    }
}

void
ItlIwm::iwm_sap_node_leave(struct ieee80211com *ic, struct ieee80211_node *ni)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = container_of(sc, ItlIwm, com);
    that->iwm_sap_remove_client(sc, ni->ni_macaddr,
        IEEE80211_REASON_ASSOC_LEAVE);
}

int
ItlIwm::iwm_sap_set_key(struct ieee80211com *ic, struct ieee80211_node *ni,
                        struct ieee80211_key *key)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = container_of(sc, ItlIwm, com);
    ItlSapKey converted = {};
    converted.cipher = key->k_cipher == IEEE80211_CIPHER_CCMP ?
        APPLE80211_CIPHER_AES_CCM : APPLE80211_CIPHER_TKIP;
    converted.flags = (key->k_flags & IEEE80211_KEY_GROUP) ?
        APPLE80211_KEY_FLAG_MULTICAST : APPLE80211_KEY_FLAG_UNICAST;
    converted.flags |= APPLE80211_KEY_FLAG_RX;
    if (key->k_flags & IEEE80211_KEY_TX)
        converted.flags |= APPLE80211_KEY_FLAG_TX;
    converted.index = key->k_id;
    converted.length = key->k_len;
    converted.txSequence = key->k_tsc;
    converted.rxSequence = key->k_rsc[0];
    memcpy(converted.key, key->k_key, MIN(key->k_len, (uint32_t)32));
    if (ni)
        memcpy(converted.address, ni->ni_macaddr, IEEE80211_ADDR_LEN);
    converted.valid = true;
    return that->iwm_sap_install_key(sc, converted, false);
}

void
ItlIwm::iwm_sap_delete_key(struct ieee80211com *ic,
                           struct ieee80211_node *ni,
                           struct ieee80211_key *key)
{
    auto *sc = static_cast<struct iwm_softc *>(ic->ic_softc);
    auto *that = container_of(sc, ItlIwm, com);
    ItlSapKey converted = {};
    converted.cipher = key->k_cipher == IEEE80211_CIPHER_CCMP ?
        APPLE80211_CIPHER_AES_CCM : APPLE80211_CIPHER_TKIP;
    converted.flags = (key->k_flags & IEEE80211_KEY_GROUP) ?
        APPLE80211_KEY_FLAG_MULTICAST : APPLE80211_KEY_FLAG_UNICAST;
    converted.index = key->k_id;
    converted.valid = true;
    if (ni)
        memcpy(converted.address, ni->ni_macaddr, IEEE80211_ADDR_LEN);
    that->iwm_sap_install_key(sc, converted, true);
}
