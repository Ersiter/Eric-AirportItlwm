//
//  ItlIwxSap.cpp
//  AirportItlwm
//
//  HostAP role support for the MLD firmware API.
//

#include "ItlIwx.hpp"

#include <crypto/sha1.h>
#include <Airport/apple80211_var.h>
#include <Airport/apple80211_ioctl.h>
#include <HAL/ItlAWDLBootArg.hpp>
#include <net80211/ieee80211_crypto.h>
#include <net80211/ieee80211_ioctl.h>
#include <net80211/ieee80211_node.h>
#include <net80211/ieee80211_proto.h>
#include <net80211/ieee80211_priv.h>
#include <net/if_llc.h>
#include <sys/_netstat.h>

namespace {

struct iwx_sap_beacon_cmd {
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

static_assert(offsetof(struct iwx_sap_beacon_cmd, frame) == 32,
    "Beacon Template v13 frame offset");

constexpr uint8_t kSapManagementTid = IWX_MGMT_TID;
constexpr uint8_t kSapDataTid = 0;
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

struct iwx_sap_client *
sapClient(struct iwx_softc *sc, const uint8_t *address)
{
    for (auto &client : sc->sc_sap.clients)
        if (client.used && sapAddressMatch(client.address, address))
            return &client;
    return nullptr;
}

struct iwx_sap_client *
sapFreeClient(struct iwx_softc *sc)
{
    for (auto &client : sc->sc_sap.clients)
        if (!client.used) {
            memset(&client, 0, sizeof(client));
            client.qid = -1;
            return &client;
        }
    return nullptr;
}

int
sapSendLink(struct ItlIwx *that, struct iwx_softc *sc, uint32_t action,
            uint32_t changes, uint32_t active)
{
    struct iwx_mld_link_config_cmd cmd = {};
    cmd.action = htole32(action);
    cmd.link_id = htole32(sc->sc_sap.link_id);
    cmd.mac_id = htole32(sc->sc_sap.mac_id);
    cmd.phy_id = htole32(action == IWX_FW_CTXT_ACTION_ADD ?
        IWX_FW_CTXT_INVALID : sc->sc_sap.phy.id);
    IEEE80211_ADDR_COPY(cmd.local_link_addr, sc->sc_sap.config.address);
    cmd.bi = htole32(sc->sc_sap.config.beaconInterval);
    cmd.dtim_interval = htole32(sc->sc_sap.config.beaconInterval);
    if (action != IWX_FW_CTXT_ACTION_ADD) {
        const bool g24 = sc->sc_sap.channel <= 14;
        cmd.active = htole32(active);
        cmd.cck_rates = htole32(g24 ? 0x0f : 0);
        cmd.ofdm_rates = htole32(0x15);
        cmd.short_slot = htole32(1);
        cmd.qos_flags = htole32(IWX_MAC_QOS_FLG_UPDATE_EDCA | IWX_MAC_QOS_FLG_TGN);
        const auto mode = g24 ? IEEE80211_MODE_11G : IEEE80211_MODE_11A;
        const auto *edca = g24 ? ieee80211_qap_edca_table[mode] :
            ieee80211_qap_edca_table[mode];
        static const uint8_t fifo[] = {1, 0, 2, 3};
        for (int i = 0; i < EDCA_NUM_AC; i++) {
            const int tx = fifo[i];
            cmd.ac[tx].cw_min = htole16((1U << edca[i].ac_ecwmin) - 1);
            cmd.ac[tx].cw_max = htole16((1U << edca[i].ac_ecwmax) - 1);
            cmd.ac[tx].aifsn = edca[i].ac_aifsn;
            cmd.ac[tx].fifos_mask = 1U << tx;
            cmd.ac[tx].edca_txop = htole16(edca[i].ac_txoplimit * 32);
            if (i == EDCA_AC_VO)
                cmd.ac[tx].fifos_mask |= 1U << IWX_TX_FIFO_MCAST;
        }
        cmd.modify_mask = htole32(changes);
    }
    return that->iwx_mld_send_link_cfg(sc, &cmd);
}

int
sapRemoveStation(struct ItlIwx *that, struct iwx_softc *sc, uint8_t station)
{
    if (!sc->sc_use_mld_api) {
        struct iwx_rm_sta_cmd cmd = {};
        cmd.sta_id = station;
        return that->iwx_send_cmd_pdu(sc, IWX_REMOVE_STA, 0,
            sizeof(cmd), &cmd);
    }
    struct iwx_mld_mvm_remove_sta_cmd cmd = {};
    cmd.sta_id = htole32(station);
    return that->iwx_send_cmd_pdu(sc,
        IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_STA_REMOVE_CMD),
        0, sizeof(cmd), &cmd);
}

int
sapRemoveQueue(struct ItlIwx *that, struct iwx_softc *sc, int &qid,
               uint8_t station, uint8_t tid)
{
    if (qid < 0)
        return 0;
    const int err = that->iwx_flush_sta_tids(sc, station, 0xffff);
    if (err)
        return err;
    if (sc->txq[qid].queued)
        return EBUSY;
    if (!sc->sc_use_mld_api) {
        struct iwx_tx_queue_cfg_cmd cmd = {};
        cmd.sta_id = station;
        cmd.tid = tid;
        cmd.flags = 0;
        const int remove = that->iwx_send_cmd_pdu(sc, IWX_SCD_QUEUE_CFG,
            0, sizeof(cmd), &cmd);
        if (remove)
            return remove;
        that->iwx_reset_tx_ring(sc, &sc->txq[qid]);
        qid = -1;
        return 0;
    }
    const int remove = that->iwx_mld_queue_cmd(sc, 1U << station, tid,
        1, 0, 0, 0, nullptr, nullptr);
    if (remove)
        return remove;
    that->iwx_free_tx_ring(sc, &sc->txq[qid]);
    qid = -1;
    return 0;
}

}

struct ieee80211com *
ItlIwx::getSoftAPController()
{
    return com.sc_sap.active ? com.sc_sap.stack : nullptr;
}

uint8_t
ItlIwx::iwx_sap_alloc_tsf(struct iwx_softc *sc)
{
    // Infrastructure owns TSF A and the AWDL GO owns TSF B.
    return ItlSapAllocTsf(sc->sc_sap.tsf_bitmap, 2, IWX_NUM_TSF_IDS);
}

void
ItlIwx::iwx_sap_free_tsf(struct iwx_softc *sc, uint8_t id)
{
    ItlSapFreeTsf(sc->sc_sap.tsf_bitmap, id, IWX_NUM_TSF_IDS);
}

uint8_t
ItlIwx::iwx_sap_channel(struct iwx_softc *sc, uint8_t requested)
{
    auto larUsable = [sc](uint8_t channel) {
        if (!channel || !sc->sc_ic.ic_channels[channel].ic_freq)
            return false;
        if (channel > 14 && sc->sc_nvm.lar_enabled &&
            !sc->sc_mcc_profile_synced)
            return false;
        return ItlSapChannelUsable(&sc->sc_ic.ic_channels[channel], true);
    };
    if (requested && larUsable(requested))
        return requested;
    static const uint8_t preferred[] = {1, 6, 11};
    for (uint8_t channel : preferred)
        if (larUsable(channel))
            return channel;
    return 0;
}

int
ItlIwx::iwx_sap_update_quota(struct iwx_softc *sc)
{
    struct iwx_time_quota_cmd cmd = {};
    const uint8_t sapPhy = sc->sc_sap.phy_id;
    uint8_t phys[IWX_MAX_BINDINGS];
    bool present[IWX_MAX_BINDINGS] = {};
    unsigned count = 0;
    for (uint8_t i = 0; i < nitems(sc->sc_phyctxt); i++) {
        const auto *mainNode = reinterpret_cast<const struct iwx_node *>(
            sc->sc_ic.ic_bss);
        const bool stationPhy = !!(sc->sc_mld_phy_active & (1U << i)) ||
            (mainNode && mainNode->in_phyctxt == &sc->sc_phyctxt[i] &&
             sc->sc_ic.ic_state == IEEE80211_S_RUN);
        const bool awdlPhy = iwx_awdl_listener_is_up(sc) && !sc->sc_sap.awdl_demoted &&
            &sc->sc_listener_phy == &sc->sc_phyctxt[i];
        if ((stationPhy || awdlPhy ||
             (sc->sc_sap.active && i == sapPhy)) && !present[i]) {
            present[i] = true;
            phys[count++] = i;
        }
    }
    for (unsigned i = 0; i < nitems(cmd.quotas); i++)
        cmd.quotas[i].id_and_color = htole32(IWX_FW_CTXT_INVALID);
    const unsigned split = count ? IWX_MAX_QUOTA / count : 0;
    for (unsigned i = 0; i < count; i++) {
        const uint8_t phy = phys[i];
        const uint8_t color = sc->sc_sap.active && phy == sapPhy ?
            sc->sc_sap.phy.color :
            (iwx_awdl_listener_is_up(sc) && &sc->sc_listener_phy == &sc->sc_phyctxt[phy] ?
             sc->sc_listener_phy.color : sc->sc_phyctxt[phy].color);
        cmd.quotas[i].id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(phy, color));
        cmd.quotas[i].quota = htole32(split);
        cmd.quotas[i].max_duration = htole32(0);
    }
    return iwx_send_cmd_pdu(sc, IWX_TIME_QUOTA_CMD, 0, sizeof(cmd), &cmd);
}

int
ItlIwx::iwx_sap_demote_awdl(struct iwx_softc *sc)
{
    if (!sc->sc_use_mld_api) {
        sc->sc_sap.awdl_demoted = false;
        return 0;
    }
    if (!sc->sc_listener_go)
        return 0;
    const int generation = sc->sc_generation;
    sc->sc_listener_stop_pending = 1;
    sc->sc_sap.awdl_demoted = true;
    sc->sc_sap.awdl_color = (sc->sc_sap.awdl_color + 1) & 0xff;
    int err = iwx_sap_update_quota(sc);
    if (!err)
        err = iwx_awdl_mld_standing_stop(sc, true);
    sc->sc_listener_stop_pending = 0;
    if (generation != sc->sc_generation) {
        sc->sc_sap.awdl_demoted = false;
        return ENXIO;
    }
    if (err) {
        const int restore = iwx_sap_restore_awdl(sc);
        sc->sc_pcitag->setProperty("SoftAPAWDLRestoreError", restore, 32);
        return err;
    }
    err = iwx_mld_p2p_setup(sc);
    if (err) {
        const int restore = iwx_sap_restore_awdl(sc);
        sc->sc_pcitag->setProperty("SoftAPAWDLRestoreError", restore, 32);
        return err;
    }
    sc->sc_pcitag->setProperty("SoftAPAWDLDowngraded", true);
    return 0;
}

int
ItlIwx::iwx_sap_restore_awdl(struct iwx_softc *sc)
{
    sc->sc_pcitag->setProperty("SoftAPAWDLDowngraded", false);
    if (!sc->sc_sap.awdl_demoted)
        return 0;
    int err = iwx_mld_p2p_stop(sc);
    if (err)
        return err;
    sc->sc_sap.awdl_demoted = false;
    if (!sc->sc_ic.ic_awdl_addr_gen || !itlAWDLStandingFlag())
        return 0;
    const uint8_t channel = iwx_awdl_standing_channel(sc);
    if (!channel)
        return EAGAIN;
    err = iwx_mld_listener_setup(sc, channel);
    if (!err)
        sc->sc_sap.awdl_color = (sc->sc_sap.awdl_color + 1) & 0xff;
    return err;
}

int
ItlIwx::iwx_sap_beacon(struct iwx_softc *sc)
{
    struct ieee80211com *ic = sc->sc_sap.stack;
    if (!ic || !ic->ic_bss)
        return EAGAIN;
    const int ieError = iwx_sap_update_ies(sc);
    if (ieError)
        return ieError;
    mbuf_t beacon = ieee80211_beacon_alloc(ic, ic->ic_bss);
    if (!beacon)
        return ENOMEM;
    const size_t length = mbuf_pkthdr_len(beacon);
    if (length > sizeof(((iwx_sap_beacon_cmd *)nullptr)->frame)) {
        mbuf_freem(beacon);
        return EMSGSIZE;
    }
    struct iwx_sap_beacon_cmd cmd = {};
    cmd.length = htole16((uint16_t)length);
    cmd.link_id = htole32(sc->sc_sap.link_id);
    if (mbuf_copydata(beacon, 0, length, cmd.frame) != 0) {
        mbuf_freem(beacon);
        return EIO;
    }
    mbuf_freem(beacon);
    uint32_t timOffset = 0, timSize = 0;
    if (!ItlSapFindTim(cmd.frame, length, timOffset, timSize))
        return EINVAL;
    cmd.tim_offset = htole32(timOffset);
    /* v14+ repurposed offset 20 from tim_size to btwt_offset (0 = none). */
    const uint8_t bcnVer = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP,
        IWX_BEACON_TEMPLATE_CMD);
    if (bcnVer == IWX_FW_CMD_VER_UNKNOWN || bcnVer < 14)
        cmd.tim_length = htole32(timSize);
    sc->sc_sap.sequence++;
    const int err = iwx_send_cmd_pdu(sc, IWX_BEACON_TEMPLATE_CMD, 0,
        offsetof(struct iwx_sap_beacon_cmd, frame) + length, &cmd);
    sc->sc_pcitag->setProperty("SoftAPBeaconTim", timOffset, 32);
    sc->sc_pcitag->setProperty("SoftAPBeaconTimSize", timSize, 32);
    return err;
}

int
ItlIwx::iwx_sap_update_ies(struct iwx_softc *sc)
{
    struct ieee80211com *ic = sc->sc_sap.stack;
    if (!ic)
        return EAGAIN;
    auto &sap = sc->sc_sap;
    if (sap.config.ieLength > sizeof(sap.config.ie) ||
        !sapValidIeList(sap.config.ie, sap.config.ieLength))
        return EINVAL;
    if (sap.config.rsnIeLength > sizeof(sap.config.rsnIe) ||
        (sap.config.rsnIeLength &&
         !sapValidIeList(sap.config.rsnIe, sap.config.rsnIeLength)))
        return EINVAL;
    uint8_t normalizedIes[sizeof(sap.config.ie)] = {};
    uint32_t normalizedLength = 0;
    for (uint32_t cursor = 0; cursor < sap.config.ieLength;) {
        const uint32_t length = 2 + sap.config.ie[cursor + 1];
        if (sap.config.ie[cursor] == IEEE80211_ELEMID_RSN &&
            !sap.config.rsnIeLength) {
            if (length > sizeof(sap.config.rsnIe))
                return EINVAL;
            sap.config.rsnIeLength = length;
            memcpy(sap.config.rsnIe, sap.config.ie + cursor, length);
        } else {
            memcpy(normalizedIes + normalizedLength, sap.config.ie + cursor,
                length);
            normalizedLength += length;
        }
        cursor += length;
    }
    sap.config.ieLength = normalizedLength;
    memcpy(sap.config.ie, normalizedIes, normalizedLength);
    ic->ic_sap_ie_len = normalizedLength;
    if (ic->ic_sap_ie_len)
        memcpy(ic->ic_sap_ie, normalizedIes, ic->ic_sap_ie_len);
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
        memset(ic->ic_sap_rsn_ie, 0, sizeof(ic->ic_sap_rsn_ie));
    }
    return 0;
}

int
ItlIwx::iwx_sap_change_channel(struct iwx_softc *sc, uint8_t requested)
{
    auto &sap = sc->sc_sap;
    const uint8_t selected = iwx_sap_channel(sc, requested);
    if (!selected)
        return EINVAL;
    if (selected == sap.channel)
        return 0;
    if (!sap.active || !sap.phy.channel)
        return 0;
    auto *selectedChannel = &sc->sc_ic.ic_channels[selected];
    uint8_t width = 20;
    if (sap.config.bandwidth >= 80 && IEEE80211_IS_CHAN_VHT80(selectedChannel))
        width = 80;
    else if (sap.config.bandwidth >= 40 && IEEE80211_IS_CHAN_HT40(selectedChannel))
        width = 40;
    const struct iwx_phy_ctxt oldPhy = sap.phy;
    const bool oldOwned = sap.phy_owned;
    if (!oldOwned) {
        uint8_t phyId = UINT8_MAX;
        for (uint8_t i = 0; i < IWX_NUM_PHY_CTX; i++) {
            if (!(sc->sc_mld_phy_active & (1U << i)) && i != oldPhy.id) {
                phyId = i;
                break;
            }
        }
        if (phyId == UINT8_MAX)
            return ENOSPC;
        memset(&sap.phy, 0, sizeof(sap.phy));
        sap.phy.id = phyId;
        sap.phy_id = phyId;
        sap.phy_color = (sap.phy_color + 1) & 0xff;
        sap.phy.color = sap.phy_color;
        sap.phy_owned = true;
    }
    sap.phy.channel = selectedChannel;
    sap.phy.mld_config_valid = 1;
    sap.phy.mld_width = width == 80 ? IEEE80211_CHAN_WIDTH_80 :
        width == 40 ? IEEE80211_CHAN_WIDTH_40 : IEEE80211_CHAN_WIDTH_20;
    sap.phy.mld_center_freq = 0;
    int err = iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1,
        oldOwned ? IWX_FW_CTXT_ACTION_MODIFY : IWX_FW_CTXT_ACTION_ADD, 0);
    if (!err && !oldOwned) {
        err = sapSendLink(this, sc, IWX_FW_CTXT_ACTION_MODIFY,
            IWX_MLD_LINK_CONTEXT_MODIFY_ALL &
                ~(IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE |
                  IWX_MLD_LINK_CONTEXT_MODIFY_EHT_PARAMS), 1);
    }
    if (err) {
        if (!oldOwned)
            iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1,
                IWX_FW_CTXT_ACTION_REMOVE, 0);
        sap.phy = oldPhy;
        sap.phy_owned = oldOwned;
        sap.phy_id = oldPhy.id;
        return err;
    }
    sap.width = width;
    sap.channel = selected;
    sap.config.channel = selected;
    if (sap.stack) {
        sap.stack->ic_des_chan = &sap.stack->ic_channels[selected];
        sap.stack->ic_ibss_chan = sap.stack->ic_des_chan;
        if (sap.stack->ic_bss) {
            sap.stack->ic_bss->ni_chan = sap.stack->ic_des_chan;
            sap.stack->ic_bss->ni_rates =
                sap.stack->ic_sup_rates[ieee80211_chan2mode(
                    sap.stack, sap.stack->ic_des_chan)];
        }
    }
    sc->sc_pcitag->setProperty("SoftAPBTCoex",
        selected <= 14 ? "CORUN" : "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwx_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPChannel", selected, 32);
    return iwx_sap_beacon(sc);
}

int
ItlIwx::iwx_sap_add_client(struct iwx_softc *sc, const uint8_t *address,
                           uint16_t aid)
{
    if (!sc->sc_use_mld_api)
        return iwx_sap_add_client_legacy(sc, address, aid);
    struct iwx_sap_client *client = sapClient(sc, address);
    if (client)
        return client->qid >= 0 ? 0 : EAGAIN;
    const uint16_t maximum = sc->sc_sap.config.maxStations ?:
        IWX_SAP_CLIENT_MAX;
    if (sc->sc_sap.client_count >= MIN(maximum, IWX_SAP_CLIENT_MAX))
        return ENOSPC;
    client = sapFreeClient(sc);
    if (!client)
        return ENOSPC;
    struct iwx_mld_sta_cfg_cmd_v2 cmd = {};
    const uint8_t staId = IWX_SAP_CLIENT_STA_BASE +
        (unsigned)(client - sc->sc_sap.clients);
    cmd.sta_id = htole32(staId);
    cmd.link_id = htole32(sc->sc_sap.link_id);
    cmd.station_type = htole32(IWX_STA_LINK);
    cmd.assoc_id = htole16(aid);
    IEEE80211_ADDR_COPY(cmd.peer_mld_address, address);
    IEEE80211_ADDR_COPY(cmd.peer_link_address, address);
    iwx_record_sta_config(sc, "sap-client", &cmd);
    int err = iwx_mld_send_sta_cfg(sc, &cmd);
    if (err)
        return err;
    if (!iwx_nic_lock(sc)) {
        sapRemoveStation(this, sc, staId);
        return EBUSY;
    }
    const int qid = iwx_tvqm_enable_txq(sc, kSapDataTid, 0,
        IWX_DEFAULT_QUEUE_SIZE, staId);
    iwx_nic_unlock(sc);
    if (qid < 0) {
        sapRemoveStation(this, sc, staId);
        return -qid;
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
ItlIwx::iwx_sap_remove_client(struct iwx_softc *sc, const uint8_t *address,
                              uint16_t)
{
    struct iwx_sap_client *client = sapClient(sc, address);
    if (!client)
        return 0;
    int err = sapRemoveQueue(this, sc, client->qid, client->sta_id,
        kSapDataTid);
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
ItlIwx::iwx_sap_install_key(struct iwx_softc *sc, const ItlSapKey &key,
                            bool remove)
{
    if (!sc->sc_use_mld_api)
        return iwx_sap_install_key_legacy(sc, key, remove);
    if (!key.valid || key.index >= 8)
        return EINVAL;
    uint32_t flags = IWX_MLD_SEC_KEY_FLAG_CIPHER_CCMP;
    uint32_t stations = 0;
    if (key.flags & APPLE80211_KEY_FLAG_MULTICAST) {
        flags |= IWX_MLD_SEC_KEY_FLAG_MCAST_KEY;
        stations = 1U << IWX_SAP_MCAST_STA_ID;
        if (!sc->sc_sap.mcast_ready) {
            if (remove) {
                memset(&sc->sc_sap.early_keys[key.index], 0,
                    sizeof(sc->sc_sap.early_keys[key.index]));
                return 0;
            }
            if (sc->sc_sap.early_keys[key.index].valid &&
                !memcmp(sc->sc_sap.early_keys[key.index].key, key.key, 32))
                return 0;
            sc->sc_sap.early_keys[key.index] = key;
            sc->sc_sap.early_keys[key.index].valid = true;
            unsigned count = 0;
            for (const auto &entry : sc->sc_sap.early_keys)
                count += entry.valid ? 1 : 0;
            sc->sc_pcitag->setProperty("SoftAPEarlyKeyCount", count, 32);
            return 0;
        }
    } else {
        struct iwx_sap_client *client = sapClient(sc, key.address);
        if (!client || client->qid < 0)
            return EAGAIN;
        stations = 1U << client->sta_id;
    }
    struct iwx_mld_sec_key_cmd cmd = {};
    cmd.action = htole32(remove ? IWX_FW_CTXT_ACTION_REMOVE :
        IWX_FW_CTXT_ACTION_ADD);
    if (remove) {
        cmd.u.remove.sta_mask = htole32(stations);
        cmd.u.remove.key_id = htole32(key.index);
        cmd.u.remove.key_flags = htole32(flags);
    } else {
        cmd.u.add.sta_mask = htole32(stations);
        cmd.u.add.key_id = htole32(key.index);
        cmd.u.add.key_flags = htole32(flags);
        cmd.u.add.rx_seq = htole64(key.rxSequence);
        cmd.u.add.tx_seq = htole64(key.txSequence);
        memcpy(cmd.u.add.key, key.key, MIN(key.length, (uint32_t)32));
    }
    const int err = iwx_send_cmd_pdu(sc,
        IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_SEC_KEY_CMD),
        0, sizeof(cmd), &cmd);
    if (!err && !remove && (key.flags & APPLE80211_KEY_FLAG_MULTICAST))
        sc->sc_sap.early_keys[key.index].valid = false;
    return err;
}

int
ItlIwx::iwx_sap_add_client_legacy(struct iwx_softc *sc,
                                  const uint8_t *address, uint16_t aid)
{
    auto *client = sapClient(sc, address);
    if (client)
        return client->qid >= 0 ? 0 : EAGAIN;
    if (sc->sc_sap.client_count >= MIN(sc->sc_sap.config.maxStations ?:
        IWX_SAP_CLIENT_MAX, (uint16_t)IWX_SAP_CLIENT_MAX))
        return ENOSPC;
    client = sapFreeClient(sc);
    if (!client)
        return ENOSPC;
    const uint8_t index = (uint8_t)(client - sc->sc_sap.clients);
    const uint8_t staId = IWX_SAP_CLIENT_STA_BASE + index;
    const int qid = IWX_DQA_MIN_DATA_QUEUE + index;
    const size_t size = sizeof(struct iwx_add_sta_cmd);
    struct iwx_add_sta_cmd cmd = {};
    uint32_t status = IWX_ADD_STA_SUCCESS;
    cmd.sta_id = staId;
    cmd.station_type = IWX_STA_LINK;
    cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
        sc->sc_sap.mac_id, sc->sc_sap.mac_color));
    IEEE80211_ADDR_COPY(cmd.addr, address);
    cmd.assoc_id = htole16(aid);
    cmd.tfd_queue_msk = htole32(1U << qid);
    int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA, size, &cmd, &status);
    if (!err && (status & IWX_ADD_STA_STATUS_MASK) != IWX_ADD_STA_SUCCESS)
        err = EIO;
    if (err)
        return err;
    if (!iwx_nic_lock(sc)) {
        sapRemoveStation(this, sc, staId);
        return EBUSY;
    }
    err = iwx_enable_txq(sc, staId, qid, 0, IWX_DEFAULT_QUEUE_SIZE);
    iwx_nic_unlock(sc);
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
ItlIwx::iwx_sap_install_key_legacy(struct iwx_softc *sc,
                                   const ItlSapKey &key, bool remove)
{
    if (!key.valid || key.index >= 8)
        return EINVAL;
    uint8_t station = 0;
    uint16_t flags = 0;
    if (key.flags & APPLE80211_KEY_FLAG_MULTICAST) {
        station = IWX_SAP_MCAST_STA_ID;
        flags |= IWX_STA_KEY_MULTICAST;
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
    flags |= IWX_STA_KEY_FLG_CCM | IWX_STA_KEY_FLG_WEP_KEY_MAP |
        (((uint16_t)key.index << IWX_STA_KEY_FLG_KEYID_POS) &
         IWX_STA_KEY_FLG_KEYID_MSK) |
        (remove ? IWX_STA_KEY_NOT_VALID | IWX_STA_KEY_FLG_NO_ENC : 0);
    struct iwx_add_sta_key_cmd cmd = {};
    cmd.common.sta_id = station;
    cmd.common.key_flags = htole16(flags);
    memcpy(cmd.common.key, key.key, MIN(key.length,
        (uint32_t)sizeof(cmd.common.key)));
    cmd.transmit_seq_cnt = htole64(key.txSequence);
    uint32_t status = IWX_ADD_STA_SUCCESS;
    const int err = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA_KEY,
        sizeof(cmd), &cmd, &status);
    if (!err && !remove && (key.flags & APPLE80211_KEY_FLAG_MULTICAST))
        sc->sc_sap.early_keys[key.index].valid = false;
    return err ? err : ((status == IWX_ADD_STA_SUCCESS) ? 0 : EIO);
}

int
ItlIwx::iwx_sap_setup_legacy(struct iwx_softc *sc)
{
    auto &sap = sc->sc_sap;
    const size_t staSize = sizeof(struct iwx_add_sta_cmd);
    auto addInternalSta = [&](uint8_t id, uint8_t qid, bool multicast) {
        struct iwx_add_sta_cmd cmd = {};
        uint32_t status = IWX_ADD_STA_SUCCESS;
        cmd.sta_id = id;
        cmd.station_type = multicast ? IWX_STA_MULTICAST :
            IWX_STA_GENERAL_PURPOSE;
        cmd.mac_id_n_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        if (multicast) {
            static const uint8_t address[6] = {0x03, 0, 0, 0, 0, 0};
            IEEE80211_ADDR_COPY(cmd.addr, address);
        } else {
            memset(cmd.addr, 0xff, sizeof(cmd.addr));
        }
        cmd.tid_disable_tx = htole16(0xffff);
        cmd.tfd_queue_msk = htole32(1U << qid);
        const int error = iwx_send_cmd_pdu_status(sc, IWX_ADD_STA,
            staSize, &cmd, &status);
        return error ? error : ((status & IWX_ADD_STA_STATUS_MASK) ==
            IWX_ADD_STA_SUCCESS ? 0 : EIO);
    };
    if (sap.active)
        return 0;
    auto *bss = reinterpret_cast<struct iwx_node *>(sap.stack->ic_bss);
    if (!bss)
        return EINVAL;
    sap.channel = iwx_sap_channel(sc, sap.config.channel);
    if (!sap.channel)
        return EINVAL;
    const uint8_t tsf = iwx_sap_alloc_tsf(sc);
    if (tsf == UINT8_MAX)
        return EUSERS;
    sap.tsf_id = tsf;
    uint8_t phyId = UINT8_MAX;
    auto *mainBss = reinterpret_cast<struct iwx_node *>(sc->sc_ic.ic_bss);
    const auto *listenerPhy = iwx_awdl_listener_is_up(sc) ? &sc->sc_listener_phy : nullptr;
    for (uint8_t i = 0; i < IWX_NUM_PHY_CTX; i++) {
        const bool mainPhy = mainBss && mainBss->in_phyctxt == &sc->sc_phyctxt[i];
        if (!mainPhy && listenerPhy != &sc->sc_phyctxt[i]) {
            phyId = i;
            break;
        }
    }
    if (phyId == UINT8_MAX) {
        iwx_sap_free_tsf(sc, sap.tsf_id);
        return EUSERS;
    }
    memset(&sap.phy, 0, sizeof(sap.phy));
    sap.phy.id = phyId;
    sap.phy_color = (sap.phy_color + 1) & 0xff;
    sap.phy.color = sap.phy_color;
    sap.phy.channel = &sc->sc_ic.ic_channels[sap.channel];
    int err = iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1,
        IWX_FW_CTXT_ACTION_ADD, 0);
    if (err)
        goto fail_tsf;
    sap.mac_id = IWX_LISTENER_MAC_ID;
    sap.mac_color = (sap.mac_color + 1) & 0xff;
    bss->in_id = sap.mac_id;
    bss->in_color = sap.mac_color;
    bss->in_phyctxt = &sap.phy;
    {
        struct iwx_mac_ctx_cmd cmd = {};
        iwx_mac_ctxt_cmd_common(sc, bss, &cmd, IWX_FW_CTXT_ACTION_ADD);
        IEEE80211_ADDR_COPY(cmd.node_addr, sap.config.address);
        IEEE80211_ADDR_COPY(cmd.bssid_addr, sap.config.address);
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        cmd.mac_type = htole32(IWX_FW_MAC_TYPE_GO);
        cmd.tsf_id = htole32(sap.tsf_id);
        cmd.filter_flags = htole32(IWX_MAC_FILTER_IN_CONTROL_AND_MGMT |
            IWX_MAC_FILTER_ACCEPT_GRP | IWX_MAC_FILTER_IN_BEACON |
            IWX_MAC_FILTER_IN_PROBE_REQUEST);
        cmd.go.ap.bi = htole32(sap.config.beaconInterval);
        cmd.go.ap.bi_reciprocal = htole32(
            iwx_reciprocal(sap.config.beaconInterval));
        cmd.go.ap.dtim_interval = htole32(sap.config.beaconInterval);
        cmd.go.ap.dtim_reciprocal = cmd.go.ap.bi_reciprocal;
        err = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0,
            sizeof(cmd), &cmd);
    }
    if (err)
        goto fail_phy;
    {
        struct iwx_binding_cmd cmd = {};
        uint32_t status = 0;
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.phy.id, sap.phy.color));
        cmd.action = htole32(IWX_FW_CTXT_ACTION_ADD);
        cmd.phy = cmd.id_and_color;
        cmd.macs[0] = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        for (unsigned i = 1; i < IWX_MAX_MACS_IN_BINDING; i++)
            cmd.macs[i] = htole32(IWX_FW_CTXT_INVALID);
        cmd.lmac_id = htole32(IEEE80211_IS_CHAN_2GHZ(sap.phy.channel) ?
            IWX_LMAC_24G_INDEX : IWX_LMAC_5G_INDEX);
        const size_t size = sizeof(cmd);
        err = iwx_send_cmd_pdu_status(sc, IWX_BINDING_CONTEXT_CMD,
            size, &cmd, &status);
        if (!err && status)
            err = EIO;
    }
    if (err)
        goto fail_mac;
    sap.mgmt_qid = IWX_DQA_MAX_MGMT_QUEUE;
    sap.mcast_qid = IWX_DQA_GCAST_QUEUE;
    err = addInternalSta(IWX_SAP_MCAST_STA_ID, sap.mcast_qid, true);
    if (err)
        goto fail_binding;
    err = addInternalSta(IWX_SAP_BCAST_STA_ID, sap.mgmt_qid, false);
    if (err)
        goto fail_mcast;
    if (!iwx_nic_lock(sc)) {
        err = EBUSY;
        goto fail_bcast;
    }
    err = iwx_enable_txq(sc, IWX_SAP_MCAST_STA_ID, sap.mcast_qid,
        0, IWX_DEFAULT_QUEUE_SIZE);
    if (!err)
        err = iwx_enable_txq(sc, IWX_SAP_BCAST_STA_ID, sap.mgmt_qid,
            IWX_MGMT_TID, IWX_DEFAULT_QUEUE_SIZE);
    iwx_nic_unlock(sc);
    if (err)
        goto fail_bcast;
    err = iwx_sap_beacon(sc);
    if (err)
        goto fail_queues;
    sap.mcast_ready = true;
    sap.active = true;
    sap.legacy = true;
    err = iwx_sap_update_quota(sc);
    if (err)
        goto fail_active;
    for (auto &key : sap.early_keys)
        if (key.valid && (err = iwx_sap_install_key_legacy(sc, key, false)))
            goto fail_active;
    sc->sc_pcitag->setProperty("SoftAPBTCoex", sap.channel <= 14 ? "CORUN" : "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwx_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPState", "RUN");
    sc->sc_pcitag->setProperty("SoftAPChannel", sap.channel, 32);
    sc->sc_pcitag->setProperty("SoftAPTsfId", sap.tsf_id, 32);
    sc->sc_pcitag->setProperty("SoftAPLegacyMode", true);
    sap.config.linkChanged(sap.config.receiveTarget, true);
    return 0;
fail_active:
    sap.active = false;
    sap.legacy = false;
    sap.mcast_ready = false;
fail_queues:
    sapRemoveQueue(this, sc, sap.mcast_qid, IWX_SAP_MCAST_STA_ID, 0);
    sapRemoveQueue(this, sc, sap.mgmt_qid, IWX_SAP_BCAST_STA_ID, IWX_MGMT_TID);
fail_bcast:
    sapRemoveStation(this, sc, IWX_SAP_BCAST_STA_ID);
fail_mcast:
    sapRemoveStation(this, sc, IWX_SAP_MCAST_STA_ID);
fail_binding:
    {
        struct iwx_binding_cmd cmd = {};
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.phy.id, sap.phy.color));
        cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        cmd.phy = cmd.id_and_color;
        int rbErr = iwx_send_cmd_pdu(sc, IWX_BINDING_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
        if (rbErr)
            XYLogE("%s: binding rollback failed err=%d\n", __FUNCTION__, rbErr);
    }
fail_mac:
    {
        struct iwx_mac_ctx_cmd cmd = {};
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        int rbErr = iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
        if (rbErr)
            XYLogE("%s: mac rollback failed err=%d\n", __FUNCTION__, rbErr);
    }
fail_phy:
    {
        int rbErr = iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);
        if (rbErr)
            XYLogE("%s: phy rollback failed err=%d\n", __FUNCTION__, rbErr);
    }
fail_tsf:
    iwx_sap_free_tsf(sc, sap.tsf_id);
    sap.mac_id = sap.phy_id = sap.tsf_id = UINT8_MAX;
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.mcast_ready = false;
    return err;
}

void
ItlIwx::iwx_sap_reset_soft_state(struct iwx_softc *sc, bool notifyLink)
{
    auto &sap = sc->sc_sap;
    const bool wasActive = sap.active;
    sap.active = false;
    sap.legacy = false;
    sap.mcast_ready = false;
    sap.phy_owned = false;
    sap.awdl_demoted = false;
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
    sap.mac_id = sap.link_id = sap.phy_id = sap.tsf_id = UINT8_MAX;
    memset(&sap.phy, 0, sizeof(sap.phy));
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.client_count = 0;
    bzero(sap.clients, sizeof(sap.clients));
    for (auto &client : sap.clients)
        client.qid = -1;
    explicit_bzero(sap.early_keys, sizeof(sap.early_keys));
}

int
ItlIwx::iwx_sap_teardown_legacy(struct iwx_softc *sc)
{
    auto &sap = sc->sc_sap;
    sap.active = false;
    sap.legacy = false;
    sap.config.linkChanged(sap.config.receiveTarget, false);
    iwx_sap_update_quota(sc);
    for (auto &client : sap.clients)
        if (client.used)
            iwx_sap_remove_client(sc, client.address,
                IEEE80211_REASON_ASSOC_LEAVE);
    int firstErr = 0;
    auto recordErr = [&](int rc, const char *step) {
        if (rc) {
            XYLogE("%s: %s failed err=%d\n", __FUNCTION__, step, rc);
            if (!firstErr)
                firstErr = rc;
        }
    };
    recordErr(sapRemoveQueue(this, sc, sap.mcast_qid, IWX_SAP_MCAST_STA_ID, 0), "remove mcast queue");
    recordErr(sapRemoveQueue(this, sc, sap.mgmt_qid, IWX_SAP_BCAST_STA_ID, IWX_MGMT_TID), "remove mgmt queue");
    recordErr(sapRemoveStation(this, sc, IWX_SAP_MCAST_STA_ID), "remove mcast sta");
    recordErr(sapRemoveStation(this, sc, IWX_SAP_BCAST_STA_ID), "remove bcast sta");
    {
        struct iwx_binding_cmd cmd = {};
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.phy.id, sap.phy.color));
        cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        cmd.phy = cmd.id_and_color;
        recordErr(iwx_send_cmd_pdu(sc, IWX_BINDING_CONTEXT_CMD, 0, sizeof(cmd), &cmd), "remove binding");
    }
    {
        struct iwx_mac_ctx_cmd cmd = {};
        cmd.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(
            sap.mac_id, sap.mac_color));
        cmd.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
        recordErr(iwx_send_cmd_pdu(sc, IWX_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd), "remove mac");
    }
    recordErr(iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0), "remove phy");
    iwx_sap_free_tsf(sc, sap.tsf_id);
    iwx_sap_reset_soft_state(sc, false);
    sc->sc_pcitag->setProperty("SoftAPBTCoex", "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwx_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPState", "STOPPED");
    return firstErr;
}

int
ItlIwx::iwx_sap_setup(struct iwx_softc *sc)
{
    auto &sap = sc->sc_sap;
    struct iwx_mld_mac_config_cmd mac = {};
    struct iwx_mld_mac_config_cmd removeMac = {};
    struct iwx_mld_sta_cfg_cmd_v2 bcast = {};
    struct iwx_mld_sta_cfg_cmd_v2 mcast = {};
    if (sap.active)
        return 0;
    if (!sc->sc_use_mld_api)
        return iwx_sap_setup_legacy(sc);
    sap.channel = iwx_sap_channel(sc, sap.config.channel);
    if (!sap.channel)
        return EINVAL;
    sap.config.channel = sap.channel;
    const auto &channel = sc->sc_ic.ic_channels[sap.channel];
    sap.width = 20;
    if (sap.config.bandwidth >= 80 && IEEE80211_IS_CHAN_VHT80(&channel))
        sap.width = 80;
    else if (sap.config.bandwidth >= 40 && IEEE80211_IS_CHAN_HT40(&channel))
        sap.width = 40;

    int err = iwx_sap_demote_awdl(sc);
    if (err)
        return err;

    sap.phy_owned = false;
    sap.phy_id = UINT8_MAX;
    for (uint8_t i = 0; i < IWX_NUM_PHY_CTX; i++) {
        if (!(sc->sc_mld_phy_active & (1U << i)) ||
            sc->sc_phyctxt[i].channel != &channel)
            continue;
        sap.phy = sc->sc_phyctxt[i];
        sap.phy_id = i;
        sap.width = sap.phy.mld_width == IEEE80211_CHAN_WIDTH_160 ? 160 :
            sap.phy.mld_width == IEEE80211_CHAN_WIDTH_80 ? 80 :
            sap.phy.mld_width == IEEE80211_CHAN_WIDTH_40 ? 40 : 20;
        break;
    }
    if (sap.phy_id == UINT8_MAX) {
        for (uint8_t i = 0; i < IWX_NUM_PHY_CTX; i++) {
            if (!(sc->sc_mld_phy_active & (1U << i))) {
                sap.phy_id = i;
                sap.phy_owned = true;
                break;
            }
        }
    }
    if (sap.phy_id == UINT8_MAX) {
        iwx_sap_restore_awdl(sc);
        return EUSERS;
    }

    const uint8_t tsf = iwx_sap_alloc_tsf(sc);
    if (tsf == UINT8_MAX) {
        iwx_sap_restore_awdl(sc);
        return EUSERS;
    }
    sap.tsf_id = tsf;

    if (!sap.phy_owned && !sap.phy.channel) {
        iwx_sap_free_tsf(sc, sap.tsf_id);
        iwx_sap_restore_awdl(sc);
        return EINVAL;
    }
    sap.mac_id = IWX_LISTENER_MAC_ID;
    sap.link_id = IWX_LISTENER_LINK_ID;
    sap.mac_color = (sap.mac_color + 1) & 0xff;
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.mcast_ready = false;

    if (sap.phy_owned) {
        memset(&sap.phy, 0, sizeof(sap.phy));
        sap.phy.id = sap.phy_id;
        sap.phy_color = (sap.phy_color + 1) & 0xff;
        sap.phy.color = sap.phy_color;
        sap.phy.channel = &sc->sc_ic.ic_channels[sap.channel];
        sap.phy.mld_config_valid = 1;
        sap.phy.mld_width = sap.width == 80 ? IEEE80211_CHAN_WIDTH_80 :
            sap.width == 40 ? IEEE80211_CHAN_WIDTH_40 : IEEE80211_CHAN_WIDTH_20;
        sap.phy.mld_center_freq = 0;
        err = iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1,
            IWX_FW_CTXT_ACTION_ADD, 0);
        if (err)
            goto fail_tsf;
    }

    mac.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(sap.mac_id,
        sap.mac_color));
    mac.action = htole32(IWX_FW_CTXT_ACTION_ADD);
    mac.mac_type = htole32(IWX_FW_MAC_TYPE_GO);
    IEEE80211_ADDR_COPY(mac.local_mld_addr, sap.config.address);
    mac.filter_flags = htole32(IWX_MLD_MAC_CFG_FILTER_ACCEPT_CONTROL_AND_MGMT |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_GRP |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_BEACON |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_BCAST_PROBE_RESP |
        IWX_MLD_MAC_CFG_FILTER_ACCEPT_PROBE_REQ);
    err = iwx_mld_send_mac_cfg(sc, &mac);
    if (err)
        goto fail_phy;

    err = sapSendLink(this, sc, IWX_FW_CTXT_ACTION_ADD, 0, 0);
    if (err)
        goto fail_mac;
    err = sapSendLink(this, sc, IWX_FW_CTXT_ACTION_MODIFY,
        IWX_MLD_LINK_CONTEXT_MODIFY_RATES_INFO, 0);
    if (err)
        goto fail_link;
    err = sapSendLink(this, sc, IWX_FW_CTXT_ACTION_MODIFY,
        IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 1);
    if (err)
        goto fail_link;

    bcast.sta_id = htole32(IWX_SAP_BCAST_STA_ID);
    bcast.link_id = htole32(sap.link_id);
    bcast.station_type = htole32(IWX_STA_GENERAL_PURPOSE);
    memset(bcast.peer_mld_address, 0xff, IEEE80211_ADDR_LEN);
    memset(bcast.peer_link_address, 0xff, IEEE80211_ADDR_LEN);
    iwx_record_sta_config(sc, "sap-bcast", &bcast);
    err = iwx_mld_send_sta_cfg(sc, &bcast);
    if (err)
        goto fail_link;

    memcpy(&mcast, &bcast, sizeof(mcast));
    static const uint8_t multicastAddress[IEEE80211_ADDR_LEN] =
        {0x03, 0, 0, 0, 0, 0};
    mcast.sta_id = htole32(IWX_SAP_MCAST_STA_ID);
    mcast.station_type = htole32(IWX_STA_MULTICAST);
    IEEE80211_ADDR_COPY(mcast.peer_mld_address, multicastAddress);
    IEEE80211_ADDR_COPY(mcast.peer_link_address, multicastAddress);
    iwx_record_sta_config(sc, "sap-mcast", &mcast);
    err = iwx_mld_send_sta_cfg(sc, &mcast);
    if (err)
        goto fail_bcast;

    if (!iwx_nic_lock(sc)) {
        err = EBUSY;
        goto fail_mcast_sta;
    }
    sap.mgmt_qid = iwx_tvqm_enable_txq(sc, kSapManagementTid, 0,
        IWX_DEFAULT_QUEUE_SIZE, IWX_SAP_BCAST_STA_ID);
    sap.mcast_qid = iwx_tvqm_enable_txq(sc, kSapDataTid, 0,
        IWX_DEFAULT_QUEUE_SIZE, IWX_SAP_MCAST_STA_ID);
    iwx_nic_unlock(sc);
    if (sap.mgmt_qid < 0 || sap.mcast_qid < 0) {
        err = EIO;
        goto fail_queues;
    }

    err = iwx_sap_beacon(sc);
    if (err)
        goto fail_queues;
    err = sapSendLink(this, sc, IWX_FW_CTXT_ACTION_MODIFY,
        IWX_MLD_LINK_CONTEXT_MODIFY_ALL &
            ~(IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE |
              IWX_MLD_LINK_CONTEXT_MODIFY_EHT_PARAMS), 1);
    if (err)
        goto fail_queues;

    sap.mcast_ready = true;
    sap.active = true;
    err = iwx_sap_update_quota(sc);
    if (err)
        goto fail_active;
    for (auto &key : sap.early_keys)
        if (key.valid && (err = iwx_sap_install_key(sc, key, false)))
            goto fail_active;
    sc->sc_pcitag->setProperty("SoftAPBTCoex", sap.channel <= 14 ? "CORUN" : "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwx_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPEarlyKeyCount", (uint64_t)0, 32);
    sc->sc_pcitag->setProperty("SoftAPState", "RUN");
    sc->sc_pcitag->setProperty("SoftAPChannel", sap.channel, 32);
    sc->sc_pcitag->setProperty("SoftAPTsfId", sap.tsf_id, 32);
    sc->sc_pcitag->setProperty("SoftAPTsfBitmap", sap.tsf_bitmap, 32);
    sc->sc_pcitag->setProperty("SoftAPAwdlColor", sap.awdl_color, 32);
    sc->sc_pcitag->setProperty("SoftAPMacColor", sap.mac_color, 32);
    sc->sc_pcitag->setProperty("SoftAPPhyShared", !sap.phy_owned);
    sc->sc_sap.config.linkChanged(sc->sc_sap.config.receiveTarget, true);
    return 0;

fail_active:
    sap.active = false;
    sap.mcast_ready = false;
fail_queues:
    if (sap.mcast_qid >= 0)
        sapRemoveQueue(this, sc, sap.mcast_qid, IWX_SAP_MCAST_STA_ID, 0);
    if (sap.mgmt_qid >= 0)
        sapRemoveQueue(this, sc, sap.mgmt_qid, IWX_SAP_BCAST_STA_ID,
            IWX_MGMT_TID);
fail_mcast_sta:
    sapRemoveStation(this, sc, IWX_SAP_MCAST_STA_ID);
fail_bcast:
    sapRemoveStation(this, sc, IWX_SAP_BCAST_STA_ID);
fail_link:
    sapSendLink(this, sc, IWX_FW_CTXT_ACTION_REMOVE, 0, 0);
fail_mac:
    removeMac.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(sap.mac_id,
        sap.mac_color));
    removeMac.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
    iwx_mld_send_mac_cfg(sc, &removeMac);
fail_phy:
    if (sap.phy_owned)
        iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);
fail_tsf:
    iwx_sap_free_tsf(sc, sap.tsf_id);
    sap.mac_id = sap.link_id = sap.phy_id = sap.tsf_id = UINT8_MAX;
    memset(&sap.phy, 0, sizeof(sap.phy));
    sap.mgmt_qid = sap.mcast_qid = -1;
    sap.mcast_ready = false;
    sap.phy_owned = false;
    iwx_sap_restore_awdl(sc);
    return err;
}

int
ItlIwx::iwx_sap_teardown(struct iwx_softc *sc)
{
    auto &sap = sc->sc_sap;
    if (sap.legacy)
        return iwx_sap_teardown_legacy(sc);
    if (!sap.stack && !sap.active)
        return 0;
    sap.active = false;
    sap.config.linkChanged(sap.config.receiveTarget, false);
    iwx_sap_update_quota(sc);
    sapSendLink(this, sc, IWX_FW_CTXT_ACTION_MODIFY,
        IWX_MLD_LINK_CONTEXT_MODIFY_ACTIVE, 0);

    for (auto &client : sap.clients)
        if (client.used)
            iwx_sap_remove_client(sc, client.address, IEEE80211_REASON_ASSOC_LEAVE);
    sapRemoveQueue(this, sc, sap.mcast_qid, IWX_SAP_MCAST_STA_ID, 0);
    sapRemoveQueue(this, sc, sap.mgmt_qid, IWX_SAP_BCAST_STA_ID, IWX_MGMT_TID);
    sapRemoveStation(this, sc, IWX_SAP_MCAST_STA_ID);
    sapRemoveStation(this, sc, IWX_SAP_BCAST_STA_ID);
    sapSendLink(this, sc, IWX_FW_CTXT_ACTION_REMOVE, 0, 0);
    struct iwx_mld_mac_config_cmd mac = {};
    mac.id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(sap.mac_id,
        sap.mac_color));
    mac.action = htole32(IWX_FW_CTXT_ACTION_REMOVE);
    iwx_mld_send_mac_cfg(sc, &mac);
    if (sap.phy_owned)
        iwx_phy_ctxt_cmd(sc, &sap.phy, 1, 1, IWX_FW_CTXT_ACTION_REMOVE, 0);

    iwx_sap_free_tsf(sc, sap.tsf_id);
    const int restore = iwx_sap_restore_awdl(sc);
    iwx_sap_reset_soft_state(sc, false);
    sc->sc_pcitag->setProperty("SoftAPBTCoex", "NORMAL");
    sc->sc_pcitag->setProperty("SoftAPBTCoexError",
        iwx_send_bt_init_conf(sc), 32);
    sc->sc_pcitag->setProperty("SoftAPState", "STOPPED");
    sc->sc_pcitag->setProperty("SoftAPRestoreAWDL", restore, 32);
    return restore;
}

IOReturn
ItlIwx::startSoftAP(const ItlSapConfig &config)
{
    if (com.sc_sap.active)
        return kIOReturnSuccess;
    if (!config.receiveFrame || !config.linkChanged || !config.stationChanged ||
        !config.ssidLength || config.ssidLength > sizeof(config.ssid))
        return kIOReturnBadArgument;

    int err = 0;
    auto *ic = (struct ieee80211com *)malloc(sizeof(struct ieee80211com), 0, 0);
    if (!ic)
        return kIOReturnNoMemory;
    bzero(ic, sizeof(*ic));
    auto &sap = com.sc_sap;
    sap.stack = ic;
    sap.config = config;
    sap.config.channel = iwx_sap_channel(&com, config.channel);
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
    memcpy(ic->ic_des_essid, sap.config.ssid, sap.config.ssidLength);
    if (sap.config.hidden)
        ic->ic_userflags |= IEEE80211_F_HIDENWID;
    ic->ic_if.if_softc = &com;
    ic->ic_if.netStat = &sap.stats;
    ic->ic_if.if_flags = IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST |
        IFF_RUNNING;
    ic->ic_if.if_start = iwx_sap_start;
    ic->ic_node_alloc = iwx_node_alloc;
    ic->ic_newassoc = iwx_sap_newassoc;
    ic->ic_node_leave = iwx_sap_node_leave;
    ic->ic_set_key = iwx_sap_set_key;
    ic->ic_delete_key = iwx_sap_delete_key;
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
    err = iwx_sap_setup(&com);
    if (err) {
        const int restore = iwx_sap_restore_awdl(&com);
        com.sc_pcitag->setProperty("SoftAPSetupError", err, 32);
        com.sc_pcitag->setProperty("SoftAPAWDLRestoreError", restore, 32);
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

int
ItlIwx::iwx_sap_tx_mpdu(struct iwx_softc *sc, struct ieee80211com *ic,
                        mbuf_t m, struct ieee80211_node *ni, int)
{
    if (!sc->sc_sap.active || !m || !ni || !mbuf_len(m)) {
        mbuf_freem(m);
        if (ni)
            ieee80211_release_node(ic, ni);
        return EINVAL;
    }
    struct ieee80211_frame *wh = mtod(m, struct ieee80211_frame *);
    const uint8_t type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    const uint8_t subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    const bool multicast = IEEE80211_IS_MULTICAST(wh->i_addr1);
    int qid = -1;
    if (type == IEEE80211_FC0_TYPE_MGT)
        qid = sc->sc_sap.mgmt_qid;
    else if (multicast)
        qid = sc->sc_sap.mcast_qid;
    else {
        struct iwx_sap_client *client = sapClient(sc, wh->i_addr1);
        if (client)
            qid = client->qid;
    }
    if (qid <= 0 || qid >= (int)nitems(sc->txq)) {
        mbuf_freem(m);
        ieee80211_release_node(ic, ni);
        return ENXIO;
    }
    struct iwx_tx_ring *ring = &sc->txq[qid];
    if (!ring->ring_count || !ring->desc || !ring->cmd ||
        ring->queued >= ring->hi_mark) {
        mbuf_freem(m);
        ieee80211_release_node(ic, ni);
        return ENOBUFS;
    }
    const int idx = ring->cur & (ring->ring_count - 1);
    struct iwx_tx_data *data = &ring->data[idx];
    if (data->m) {
        mbuf_freem(m);
        ieee80211_release_node(ic, ni);
        return ENOBUFS;
    }

    uint32_t txFlags = IWX_TX_FLAGS_ENCRYPT_DIS;
    struct ieee80211_key *key = nullptr;
    if ((wh->i_fc[1] & IEEE80211_FC1_PROTECTED) &&
        !(type == IEEE80211_FC0_TYPE_DATA &&
          subtype == IEEE80211_FC0_SUBTYPE_DATA &&
          mbuf_len(m) >= ieee80211_get_hdrlen(wh) + LLC_SNAPFRAMELEN &&
          ((const struct llc *)((const uint8_t *)wh +
              ieee80211_get_hdrlen(wh)))->llc_snap.ether_type ==
                  htons(ETHERTYPE_PAE))) {
        key = ieee80211_get_txkey(ic, wh, ni);
        if (!key || key->k_cipher != IEEE80211_CIPHER_CCMP) {
            if (key && (m = ieee80211_encrypt(ic, m, key)) == nullptr) {
                ieee80211_release_node(ic, ni);
                return ENOBUFS;
            }
            wh = mtod(m, struct ieee80211_frame *);
        } else {
            key->k_tsc++;
            txFlags = 0;
        }
    }

    struct iwx_tx_cmd_gen2 *txGen2 = nullptr;
    struct iwx_tx_cmd_gen3 *txGen3 = nullptr;
    uint16_t cmdSize;
    struct iwx_device_cmd *cmd = &ring->cmd[idx];
    cmd->hdr.cmd = IWX_TX_CMD;
    cmd->hdr.group_id = 0;
    cmd->hdr.qid = ring->qid;
    cmd->hdr.idx = idx;
    uint32_t rateFlags = 0;
    uint32_t commandFlags = 0;
    const struct iwx_rate *rate = iwx_tx_fill_cmd(sc, (struct iwx_node *)ni,
        wh, &commandFlags, &rateFlags);
    if (!rate) {
        mbuf_freem(m);
        ieee80211_release_node(ic, ni);
        return EINVAL;
    }
    commandFlags |= txFlags;
    const uint32_t totalLength = mbuf_pkthdr_len(m);
    const uint32_t headerLength = ieee80211_get_hdrlen(wh);
    const uint16_t offload = itlTxOffloadHeader(headerLength, false);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        txGen3 = (struct iwx_tx_cmd_gen3 *)cmd->data;
        cmdSize = sizeof(*txGen3);
        memset(txGen3, 0, cmdSize);
        txGen3->len = htole16((uint16_t)totalLength);
        txGen3->offload_assist = htole32(offload);
        memcpy((uint8_t *)txGen3 + sizeof(*txGen3), wh, headerLength);
        txGen3->flags = htole16(commandFlags);
        txGen3->rate_n_flags = htole32(rateFlags);
    } else {
        txGen2 = (struct iwx_tx_cmd_gen2 *)cmd->data;
        cmdSize = sizeof(*txGen2);
        memset(txGen2, 0, cmdSize);
        txGen2->len = htole16((uint16_t)totalLength);
        txGen2->offload_assist = htole16(offload);
        memcpy((uint8_t *)txGen2 + sizeof(*txGen2), wh, headerLength);
        txGen2->flags = htole32(commandFlags);
        txGen2->rate_n_flags = htole32(rateFlags);
    }
    mbuf_adj(m, headerLength);
    IOPhysicalSegment segments[IWX_TFH_NUM_TBS - 2];
    int segmentCount = 0;
    if (mbuf_pkthdr_len(m) > 0) {
        segmentCount = bus_dmamap_packet(data->map, m, segments,
            nitems(segments), false);
        if (!segmentCount) {
            mbuf_freem(m);
            ieee80211_release_node(ic, ni);
            return ENOMEM;
        }
    }
    struct iwx_tfh_tfd *descriptor = &ring->desc[idx];
    memset(descriptor, 0, sizeof(*descriptor));
    const uint16_t numTbs = 2 + segmentCount;
    descriptor->num_tbs = htole16(numTbs);
    descriptor->tbs[0].tb_len = htole16(IWX_FIRST_TB_SIZE);
    uint64_t address = htole64(data->cmd_paddr);
    memcpy(&descriptor->tbs[0].addr, &address, sizeof(address));
    descriptor->tbs[1].tb_len = htole16(_ALIGN(
        sizeof(struct iwx_cmd_header) + cmdSize + headerLength -
            IWX_FIRST_TB_SIZE, 4));
    address = htole64(data->cmd_paddr + IWX_FIRST_TB_SIZE);
    memcpy(&descriptor->tbs[1].addr, &address, sizeof(address));
    for (int i = 0; i < segmentCount; i++) {
        descriptor->tbs[i + 2].tb_len = htole16(segments[i].length);
        address = htole64(segments[i].location);
        memcpy(&descriptor->tbs[i + 2].addr, &address, sizeof(address));
    }
    data->m = m;
    data->in = (struct iwx_node *)ni;
    data->ic = ic;
    data->type = type;
    data->tx_key_id = key ? key->k_id : 0xff;
    data->host_tx_pn = key ? key->k_tsc : 0;
    iwx_tx_update_byte_tbl(sc, ring, idx, totalLength, numTbs);
    ring->cur = (ring->cur + 1) % getTxQueueSize();
    IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR, ring->qid << 16 | ring->cur);
    if (++ring->queued > ring->hi_mark)
        sc->qfullmsk.set(ring->qid);
    return 0;
}

IOReturn
ItlIwx::stopSoftAP()
{
    if (!getMainWorkLoop()->inGate()) {
        return getMainCommandGate()->runAction(
            [](OSObject *owner, void *, void *, void *, void *) -> IOReturn {
                return static_cast<ItlIwx *>(owner)->stopSoftAP();
            });
    }
    const int err = iwx_sap_teardown(&com);
    return sapIOReturn(err);
}

IOReturn
ItlIwx::configureSoftAP(ItlSapAction action, const void *data)
{
    if (!data)
        return kIOReturnBadArgument;
    if (!getMainWorkLoop()->inGate()) {
        return getMainCommandGate()->runAction(
            [](OSObject *owner, void *act, void *d, void *, void *) -> IOReturn {
                return static_cast<ItlIwx *>(owner)->configureSoftAP(
                    *static_cast<ItlSapAction *>(act), d);
            }, &action, const_cast<void *>(data));
    }
    if (!com.sc_sap.stack)
        return kIOReturnNotReady;
    switch (action) {
    case ItlSapSetSsid: {
        auto *ssid = static_cast<const apple80211_ssid_data *>(data);
        if (ssid->ssid_len > sizeof(com.sc_sap.config.ssid))
            return kIOReturnBadArgument;
        com.sc_sap.config.ssidLength = ssid->ssid_len;
        memcpy(com.sc_sap.config.ssid, ssid->ssid_bytes, ssid->ssid_len);
        com.sc_sap.stack->ic_des_esslen = ssid->ssid_len;
        memcpy(com.sc_sap.stack->ic_des_essid, ssid->ssid_bytes,
            ssid->ssid_len);
        if (com.sc_sap.stack->ic_bss) {
            com.sc_sap.stack->ic_bss->ni_esslen = ssid->ssid_len;
            memcpy(com.sc_sap.stack->ic_bss->ni_essid, ssid->ssid_bytes,
                ssid->ssid_len);
        }
        return iwx_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetChannel: {
        auto *channel = static_cast<const apple80211_channel_data *>(data);
        return sapIOReturn(iwx_sap_change_channel(&com,
            (uint8_t)channel->channel.channel));
    }
    case ItlSapSetHidden:
        com.sc_sap.config.hidden = *static_cast<const bool *>(data);
        if (com.sc_sap.config.hidden)
            com.sc_sap.stack->ic_userflags |= IEEE80211_F_HIDENWID;
        else
            com.sc_sap.stack->ic_userflags &= ~IEEE80211_F_HIDENWID;
        return iwx_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    case ItlSapSetBeaconIe: {
        auto *update = static_cast<const ItlSapIeUpdate *>(data);
        if (update->length > sizeof(com.sc_sap.config.ie) ||
            !sapValidIeList(update->bytes, update->length))
            return kIOReturnBadArgument;
        com.sc_sap.config.ieLength = update->length;
        memcpy(com.sc_sap.config.ie, update->bytes, update->length);
        return iwx_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetRsnIe: {
        auto *update = static_cast<const ItlSapRsnUpdate *>(data);
        if (update->length > sizeof(com.sc_sap.config.rsnIe) ||
            !sapValidIeList(update->bytes, update->length))
            return kIOReturnBadArgument;
        com.sc_sap.config.rsnIeLength = update->length;
        memcpy(com.sc_sap.config.rsnIe, update->bytes, update->length);
        com.sc_sap.config.wpa2 = update->length != 0;
        if (com.sc_sap.config.wpa2) {
            const int error = sapConfigureSecurity(com.sc_sap.stack,
                com.sc_sap.config);
            if (error)
                return sapIOReturn(error);
        }
        return iwx_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetBeaconInterval: {
        const auto interval = *static_cast<const uint32_t *>(data);
        if (interval < 20 || interval > 1000)
            return kIOReturnBadArgument;
        com.sc_sap.config.beaconInterval = (uint16_t)interval;
        com.sc_sap.stack->ic_lintval = (uint16_t)interval;
        if (com.sc_sap.stack->ic_bss)
            com.sc_sap.stack->ic_bss->ni_intval = (uint16_t)interval;
        return iwx_sap_beacon(&com) ? kIOReturnError : kIOReturnSuccess;
    }
    case ItlSapSetMaxStations:
        com.sc_sap.config.maxStations = MIN(
            *static_cast<const uint32_t *>(data), (uint32_t)IWX_SAP_CLIENT_MAX);
        return com.sc_sap.config.maxStations ? kIOReturnSuccess :
            kIOReturnBadArgument;
    case ItlSapSetCsa: {
        auto *csa = static_cast<const ItlSapCsaUpdate *>(data);
        return sapIOReturn(iwx_sap_change_channel(&com, csa->channel));
    }
    }
    return kIOReturnBadArgument;
}

IOReturn
ItlIwx::configureSoftAPMulticast(const ether_addr *addresses, uint32_t count,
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
    const size_t length = roundup(sizeof(struct iwx_mcast_filter_cmd) +
        addressCount * ETHER_ADDR_LEN, 4);
    auto *cmd = static_cast<struct iwx_mcast_filter_cmd *>(
        malloc(length, 0, M_NOWAIT | M_ZERO));
    if (!cmd)
        return kIOReturnNoMemory;
    cmd->pass_all = addressCount == 0;
    cmd->count = (uint8_t)addressCount;
    IEEE80211_ADDR_COPY(cmd->bssid, sap.stack->ic_bss->ni_bssid);
    for (uint32_t i = 0; i < addressCount; i++)
        IEEE80211_ADDR_COPY(&cmd->addr_list[i * ETHER_ADDR_LEN],
            addresses[i].octet);
    const int error = iwx_send_cmd_pdu(&com, IWX_MCAST_FILTER_CMD,
        IWX_CMD_ASYNC, length, cmd);
    ::free(cmd);
    com.sc_pcitag->setProperty("SoftAPMulticastCount", addressCount, 32);
    com.sc_pcitag->setProperty("SoftAPMulticastAll", allMulti ||
        addressCount == 0);
    return sapIOReturn(error);
}

IOReturn
ItlIwx::installSoftAPKey(const ItlSapKey &key, bool remove)
{
    const int err = iwx_sap_install_key(&com, key, remove);
    return sapIOReturn(err);
}

IOReturn
ItlIwx::addSoftAPStation(const uint8_t *address, uint16_t aid)
{
    const int err = iwx_sap_add_client(&com, address, aid);
    return sapIOReturn(err);
}

IOReturn
ItlIwx::removeSoftAPStation(const uint8_t *address, uint16_t reason)
{
    const int err = iwx_sap_remove_client(&com, address, reason);
    return sapIOReturn(err);
}

IOReturn
ItlIwx::kickSoftAPStation(const uint8_t *address, uint16_t reason)
{
    return removeSoftAPStation(address, reason);
}

IOReturn
ItlIwx::transmitSoftAP(mbuf_t packet)
{
    if (!com.sc_sap.active || !com.sc_sap.stack) {
        if (packet)
            mbuf_freem(packet);
        return kIOReturnNotReady;
    }
    if (!packet)
        return kIOReturnBadArgument;
    struct ether_header *ether = mtod(packet, struct ether_header *);
    if (!ether) {
        mbuf_freem(packet);
        return kIOReturnBadArgument;
    }
    struct ieee80211_node *ni = nullptr;
    packet = ieee80211_encap(&com.sc_sap.stack->ic_if, packet, &ni);
    if (!packet || !ni) {
        if (packet)
            mbuf_freem(packet);
        if (ni)
            ieee80211_release_node(com.sc_sap.stack, ni);
        return kIOReturnError;
    }
    return iwx_sap_tx_mpdu(&com, com.sc_sap.stack, packet, ni,
        EDCA_AC_BE) ? kIOReturnError : kIOReturnSuccess;
}

struct ieee80211com *
ItlIwx::iwx_rx_ic(struct iwx_softc *sc, const struct ieee80211_frame *wh)
{
    if (!sc->sc_sap.active || !sc->sc_sap.stack || !wh)
        return &sc->sc_ic;
    const auto type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    const auto subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    const bool broadcastProbeReq = type == IEEE80211_FC0_TYPE_MGT &&
        subtype == IEEE80211_FC0_SUBTYPE_PROBE_REQ &&
        IEEE80211_IS_MULTICAST(wh->i_addr1) &&
        (IEEE80211_IS_MULTICAST(wh->i_addr3) ||
         IEEE80211_ADDR_EQ(wh->i_addr3, sc->sc_sap.config.address));
    const bool apDestination = IEEE80211_ADDR_EQ(wh->i_addr1,
        sc->sc_sap.config.address) || broadcastProbeReq;
    const bool apBssid = IEEE80211_ADDR_EQ(wh->i_addr3,
        sc->sc_sap.config.address);
    const bool clientSource = sapClient(sc, wh->i_addr2) != nullptr;
    const bool clientDestination = sapClient(sc, wh->i_addr1) != nullptr;
    if (apDestination || apBssid || clientSource || clientDestination)
        return sc->sc_sap.stack;
    return &sc->sc_ic;
}

void
ItlIwx::iwx_sap_start(struct _ifnet *ifp)
{
    struct iwx_softc *sc = (struct iwx_softc *)ifp->if_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    struct ieee80211com *ic = (struct ieee80211com *)ifp;
    mbuf_t m;
    while ((m = mq_dequeue(&ic->ic_mgtq)) != nullptr) {
        auto *ni = (struct ieee80211_node *)mbuf_pkthdr_rcvif(m);
        if (!ni)
            ni = ic->ic_bss ? ieee80211_ref_node(ic->ic_bss) : nullptr;
        that->iwx_sap_tx_mpdu(sc, ic, m, ni, EDCA_AC_BE);
    }
    while ((m = ifq_dequeue(&ifp->if_snd)) != nullptr) {
        struct ieee80211_node *ni = nullptr;
        m = ieee80211_encap(ifp, m, &ni);
        if (!m || !ni) {
            if (m)
                mbuf_freem(m);
            if (ni)
                ieee80211_release_node(ic, ni);
            continue;
        }
        that->iwx_sap_tx_mpdu(sc, ic, m, ni, EDCA_AC_BE);
    }
}

void
ItlIwx::iwx_sap_newassoc(struct ieee80211com *ic, struct ieee80211_node *ni,
                         int)
{
    auto *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    ni->ni_inact = 0;
    if (that->iwx_sap_add_client(sc, ni->ni_macaddr,
            ni->ni_associd & ~0xc000) != 0) {
        IEEE80211_SEND_MGMT(ic, ni, IEEE80211_FC0_SUBTYPE_DEAUTH,
            IEEE80211_REASON_UNSPECIFIED);
        return;
    }
    struct iwx_sap_client *client = sapClient(sc, ni->ni_macaddr);
    if (client)
        client->node = ni;
}

void
ItlIwx::iwx_sap_node_leave(struct ieee80211com *ic, struct ieee80211_node *ni)
{
    auto *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    that->iwx_sap_remove_client(sc, ni->ni_macaddr,
        IEEE80211_REASON_ASSOC_LEAVE);
}

int
ItlIwx::iwx_sap_set_key(struct ieee80211com *ic, struct ieee80211_node *ni,
                        struct ieee80211_key *key)
{
    auto *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    ItlSapKey converted = {};
    converted.cipher = key->k_cipher == IEEE80211_CIPHER_CCMP ?
        APPLE80211_CIPHER_AES_CCM : APPLE80211_CIPHER_TKIP;
    converted.flags = (key->k_flags & IEEE80211_KEY_GROUP) ?
        APPLE80211_KEY_FLAG_MULTICAST : APPLE80211_KEY_FLAG_UNICAST;
    if (key->k_flags & IEEE80211_KEY_TX)
        converted.flags |= APPLE80211_KEY_FLAG_TX;
    converted.flags |= APPLE80211_KEY_FLAG_RX;
    converted.index = key->k_id;
    converted.length = key->k_len;
    converted.txSequence = key->k_tsc;
    converted.rxSequence = key->k_rsc[0];
    memcpy(converted.key, key->k_key, MIN(key->k_len, (uint32_t)32));
    if (ni)
        memcpy(converted.address, ni->ni_macaddr, IEEE80211_ADDR_LEN);
    converted.valid = true;
    return that->iwx_sap_install_key(sc, converted, false);
}

void
ItlIwx::iwx_sap_delete_key(struct ieee80211com *ic,
                           struct ieee80211_node *ni,
                           struct ieee80211_key *key)
{
    auto *sc = (struct iwx_softc *)ic->ic_softc;
    ItlIwx *that = container_of(sc, ItlIwx, com);
    ItlSapKey converted = {};
    converted.flags = (key->k_flags & IEEE80211_KEY_GROUP) ?
        APPLE80211_KEY_FLAG_MULTICAST : APPLE80211_KEY_FLAG_UNICAST;
    converted.index = key->k_id;
    converted.cipher = key->k_cipher == IEEE80211_CIPHER_CCMP ?
        APPLE80211_CIPHER_AES_CCM : APPLE80211_CIPHER_TKIP;
    converted.valid = true;
    if (ni)
        memcpy(converted.address, ni->ni_macaddr, IEEE80211_ADDR_LEN);
    that->iwx_sap_install_key(sc, converted, true);
}
