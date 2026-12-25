// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"
#include <net/kpi_interface.h>
#include <netinet/in.h>

namespace {

enum : uint32_t {
    IwxWowMaxTid = 8,
    IwxWowWakeMagic = 1U << 0,
    IwxWowWakePattern = 1U << 1,
    IwxWowWakeBeaconMiss = 1U << 2,
    IwxWowWakeLinkChange = 1U << 3,
    IwxWowWakeGtkRekeyFail = 1U << 4,
    IwxWowWakeEapIdentity = 1U << 5,
    IwxWowWakeFourWay = 1U << 6,
};

enum : uint32_t {
    IwxWowFlag11wAssoc = 1U << 0,
    IwxWowEnableL3Filtering = 1U << 1,
    IwxWowEnableNbnsFiltering = 1U << 2,
    IwxWowEnableDhcpFiltering = 1U << 3,
    IwxWowHasBeaconProtection = 1U << 5,
};

enum : uint32_t {
    IwxProtoOffloadArp = 1U << 0,
    IwxProtoOffloadNs = 1U << 1,
    IwxProtoOffloadIpv4Valid = 1U << 2,
    IwxProtoOffloadIpv6Valid = 1U << 3,
    IwxProtoOffloadBtm = 1U << 4,
};

struct iwx_d3_manager_config_cmd {
    uint32_t min_sleep_time;
    uint32_t wakeup_flags;
    uint32_t wakeup_host_timer;
} __packed;

struct iwx_wowlan_config_cmd_v6 {
    uint32_t wakeup_filter;
    uint16_t non_qos_seq;
    uint16_t qos_seq[8];
    uint8_t wowlan_ba_teardown_tids;
    uint8_t is_11n_connection;
    uint8_t offloading_tid;
    uint8_t flags;
    uint8_t sta_id;
    uint8_t reserved;
} __packed;

struct iwx_wowlan_config_cmd {
    uint32_t wakeup_filter;
    uint8_t wowlan_ba_teardown_tids;
    uint8_t is_11n_connection;
    uint8_t offloading_tid;
    uint8_t flags;
    uint8_t sta_id;
    uint8_t reserved[3];
} __packed;

struct iwx_wowlan_pattern_v1 {
    uint8_t mask[16];
    uint8_t pattern[128];
    uint8_t mask_size;
    uint8_t pattern_size;
    uint16_t reserved;
} __packed;

struct iwx_wowlan_pattern_v2 {
    uint8_t pattern_type;
    uint8_t reserved[3];
    union {
        iwx_wowlan_pattern_v1 bitmask;
        uint8_t raw[148];
    } data;
} __packed;

struct iwx_wowlan_patterns_cmd_v1 {
    uint32_t count;
    iwx_wowlan_pattern_v1 patterns[];
} __packed;

struct iwx_wowlan_patterns_cmd_v3 {
    uint8_t count;
    uint8_t sta_id;
    uint16_t reserved;
    iwx_wowlan_pattern_v2 patterns[];
} __packed;

struct iwx_wowlan_all_rsc_tsc_v5 {
    uint64_t unicast[8];
    uint64_t multicast[2][8];
    uint32_t sta_id;
    uint8_t mcast_key_id_map[4];
} __packed;

struct iwx_wowlan_kek_kck_v2 {
    uint8_t kck[32];
    uint8_t kek[32];
    uint16_t kck_length;
    uint16_t kek_length;
    uint64_t replayCounter;
} __packed;

struct iwx_wowlan_kek_kck_v3 {
    uint8_t kck[32];
    uint8_t kek[32];
    uint16_t kck_length;
    uint16_t kek_length;
    uint64_t replayCounter;
    uint32_t akm;
    uint32_t gtk_cipher;
    uint32_t igtk_cipher;
    uint32_t bigtk_cipher;
} __packed;

struct iwx_wowlan_kek_kck_v4 {
    uint32_t sta_id;
    uint8_t kck[32];
    uint8_t kek[32];
    uint16_t kck_length;
    uint16_t kek_length;
    uint64_t replayCounter;
    uint32_t akm;
    uint32_t gtk_cipher;
    uint32_t igtk_cipher;
    uint32_t bigtk_cipher;
} __packed;

struct iwx_proto_common {
    uint32_t enabled;
    uint32_t remote_ipv4;
    uint32_t host_ipv4;
    uint8_t mac[6];
    uint16_t reserved;
} __packed;

struct iwx_proto_targ_addr {
    uint8_t address[16];
    uint32_t config_number;
} __packed;

struct iwx_proto_ns_config {
    uint8_t source[16];
    uint8_t destination[16];
    uint8_t mac[6];
    uint16_t reserved;
} __packed;

struct iwx_proto_offload_v3_large {
    iwx_proto_common common;
    uint32_t valid_ipv6;
    iwx_proto_targ_addr targets[12];
    iwx_proto_ns_config ns[4];
} __packed;

struct iwx_proto_offload_v4 {
    uint32_t sta_id;
    iwx_proto_common common;
    uint32_t valid_ipv6;
    iwx_proto_targ_addr targets[12];
    iwx_proto_ns_config ns[4];
} __packed;

struct iwx_wowlan_get_status_cmd {
    uint32_t sta_id;
} __packed;

static_assert(sizeof(iwx_d3_manager_config_cmd) == 12,
    "D3_CONFIG_CMD ABI");
static_assert(sizeof(iwx_wowlan_config_cmd_v6) == 28,
    "WOWLAN_CONFIGURATION v6 ABI");
static_assert(sizeof(iwx_wowlan_config_cmd) == 12,
    "WOWLAN_CONFIGURATION v7 ABI");
static_assert(sizeof(iwx_wowlan_all_rsc_tsc_v5) == 200,
    "WOWLAN_TSC_RSC_PARAM v5 ABI");
static_assert(sizeof(iwx_wowlan_kek_kck_v2) == 76,
    "WOWLAN_KEK_KCK_MATERIAL v2 ABI");
static_assert(sizeof(iwx_wowlan_kek_kck_v3) == 92,
    "WOWLAN_KEK_KCK_MATERIAL v3 ABI");
static_assert(sizeof(iwx_wowlan_kek_kck_v4) == 96,
    "WOWLAN_KEK_KCK_MATERIAL v4 ABI");
static_assert(sizeof(iwx_proto_offload_v3_large) == 424,
    "legacy protocol offload ABI");
static_assert(sizeof(iwx_proto_offload_v4) == 428,
    "MLD protocol offload ABI");

struct iwx_wowlan_aes_tsc {
    uint64_t pn;
} __packed;

struct iwx_wowlan_rsc_v2 {
    iwx_wowlan_aes_tsc unicast[16];
    iwx_wowlan_aes_tsc multicast[16];
    iwx_wowlan_aes_tsc tsc;
} __packed;

struct iwx_wowlan_gtk_status_v1 {
    uint8_t key_index;
    uint8_t reserved[3];
    uint8_t decrypt_key[16];
    uint8_t tkip_mic[8];
    iwx_wowlan_rsc_v2 rsc;
} __packed;

struct iwx_wowlan_gtk_status_v2 {
    uint8_t key[32];
    uint8_t key_len;
    uint8_t key_flags;
    uint8_t reserved[2];
    uint8_t tkip_mic[8];
    iwx_wowlan_rsc_v2 rsc;
} __packed;

struct iwx_wowlan_igtk_status_v1 {
    uint8_t key[32];
    uint8_t ipn[6];
    uint8_t key_len;
    uint8_t key_flags;
} __packed;

struct iwx_wowlan_gtk_status_v3 {
    uint8_t key[32];
    uint8_t key_len;
    uint8_t key_flags;
    uint8_t reserved[2];
    uint8_t tkip_mic[8];
    iwx_wowlan_all_rsc_tsc_v5 sc;
} __packed;

struct iwx_wowlan_igtk_status_v2 {
    uint8_t key[32];
    uint8_t ipn[6];
    uint8_t key_len;
    uint8_t key_flags;
    uint8_t key_status;
    uint8_t reserved[3];
} __packed;

struct iwx_wowlan_gtk_status_v4 {
    uint8_t key[32];
    uint8_t key_len;
    uint8_t key_flags;
    uint8_t key_status;
    uint8_t reserved;
    uint8_t tkip_mic[8];
    iwx_wowlan_all_rsc_tsc_v5 sc;
} __packed;

struct iwx_wowlan_info_notification_v1 {
    iwx_wowlan_gtk_status_v3 gtk[2];
    iwx_wowlan_igtk_status_v1 igtk[2];
    uint64_t replay;
    uint16_t pattern;
    uint16_t reserved1;
    uint16_t qos[8];
    uint32_t reasons;
    uint32_t rekeys;
    uint32_t transmittedNdps;
    uint32_t receivedBeacons;
    uint32_t wakePacketLength;
    uint32_t wakePacketBufferSize;
    uint8_t tidTeardown;
    uint8_t stationId;
    uint8_t reserved2[2];
} __packed;

struct iwx_wowlan_info_notification_v3 {
    iwx_wowlan_gtk_status_v3 gtk[2];
    iwx_wowlan_igtk_status_v1 igtk[2];
    iwx_wowlan_igtk_status_v1 bigtk[2];
    uint64_t replay;
    uint16_t pattern;
    uint16_t reserved1;
    uint16_t qos[8];
    uint32_t reasons;
    uint32_t rekeys;
    uint32_t transmittedNdps;
    uint32_t receivedBeacons;
    uint8_t tidTeardown;
    uint8_t stationId;
    uint8_t reserved2[2];
} __packed;

struct iwx_wowlan_info_notification_v5 {
    iwx_wowlan_gtk_status_v3 gtk[2];
    iwx_wowlan_igtk_status_v1 igtk[2];
    iwx_wowlan_igtk_status_v1 bigtk[2];
    uint64_t replay;
    uint16_t pattern;
    uint16_t qos;
    uint32_t reasons;
    uint32_t rekeys;
    uint32_t transmittedNdps;
    uint32_t receivedBeacons;
    uint8_t tidTeardown;
    uint8_t stationId;
    uint8_t mloKeyCount;
    uint8_t offloadedTid;
} __packed;

struct iwx_wowlan_info_notification_v6 {
    iwx_wowlan_gtk_status_v4 gtk[2];
    iwx_wowlan_igtk_status_v2 igtk[2];
    iwx_wowlan_igtk_status_v2 bigtk[2];
    uint64_t replay;
    uint16_t pattern;
    uint16_t qos;
    uint32_t reasons;
    uint32_t rekeys;
    uint32_t transmittedNdps;
    uint32_t receivedBeacons;
    uint8_t tidTeardown;
    uint8_t stationId;
    uint8_t mloKeyCount;
    uint8_t offloadedTid;
} __packed;

static_assert(sizeof(iwx_wowlan_info_notification_v1) == 624,
    "WOWLAN_INFO_NOTIFICATION v1 ABI");
static_assert(sizeof(iwx_wowlan_info_notification_v3) == 696,
    "WOWLAN_INFO_NOTIFICATION v3 ABI");
static_assert(sizeof(iwx_wowlan_info_notification_v5) == 680,
    "WOWLAN_INFO_NOTIFICATION v5 ABI");
static_assert(sizeof(iwx_wowlan_info_notification_v6) == 696,
    "WOWLAN_INFO_NOTIFICATION v6 ABI");

struct iwx_wowlan_status_v6 {
    iwx_wowlan_gtk_status_v1 gtk;
    uint64_t replay;
    uint16_t pattern;
    uint16_t non_qos;
    uint16_t qos[8];
    uint32_t reasons;
    uint32_t rekeys;
    uint32_t transmitted_ndps;
    uint32_t received_beacons;
    uint32_t packet_length;
    uint32_t packet_buffer_size;
    uint8_t packet[];
} __packed;

struct iwx_wowlan_status_v7 {
    iwx_wowlan_gtk_status_v2 gtk[2];
    iwx_wowlan_igtk_status_v1 igtk[2];
    uint64_t replay;
    uint16_t pattern;
    uint16_t non_qos;
    uint16_t qos[8];
    uint32_t reasons;
    uint32_t rekeys;
    uint32_t transmitted_ndps;
    uint32_t received_beacons;
    uint32_t packet_length;
    uint32_t packet_buffer_size;
    uint8_t packet[];
} __packed;

static void
iwx_apply_wowlan_state(struct iwx_softc *sc, struct iwx_node *node,
    const uint64_t *unicastPn, const uint64_t *multicastPn,
    uint64_t tscPn, uint8_t groupKeyId, const uint8_t *groupKey,
    unsigned groupKeyLen, const uint16_t *qosSeq, uint8_t qosSeqMask,
    bool hasNonQosSeq, uint16_t nonQosSeq,
    uint32_t wakeReasons, uint32_t rekeys)
{
    auto *ic = &sc->sc_ic;
    for (unsigned tid = 0; tid < IwxWowMaxTid; tid++) {
        node->in_ni.ni_pairwise_key.k_rsc[tid] = MAX(
            node->in_ni.ni_pairwise_key.k_rsc[tid], unicastPn[tid]);
        if (groupKeyId < nitems(ic->ic_nw_keys))
            ic->ic_nw_keys[groupKeyId].k_rsc[tid] = MAX(
                ic->ic_nw_keys[groupKeyId].k_rsc[tid],
                multicastPn[tid]);
    }
    if (groupKeyId < nitems(ic->ic_nw_keys) && groupKeyLen) {
        auto &key = ic->ic_nw_keys[groupKeyId];
        const unsigned length = MIN(groupKeyLen, sizeof(key.k_key));
        memcpy(key.k_key, groupKey, length);
        key.k_len = length;
        key.k_tsc = MAX(key.k_tsc, tscPn);
    }
    if (hasNonQosSeq)
        node->in_ni.ni_txseq =
            (uint16_t)((nonQosSeq + 0x10) & 0x0fff);
    for (unsigned tid = 0; tid < IwxWowMaxTid; tid++)
        if (qosSeqMask & (1U << tid))
            node->in_ni.ni_qos_txseqs[tid] =
                (uint16_t)((qosSeq[tid] + 0x10) & 0x0fff);
    sc->sc_pcitag->setProperty("ItlwmWowWakeReason", wakeReasons, 32);
    sc->sc_pcitag->setProperty("ItlwmWowRekeys", rekeys, 32);
}


static void
iwx_solicited_node_address(const struct sockaddr_in6 *address, uint8_t *out)
{
    memset(out, 0, 16);
    out[0] = 0xff;
    out[1] = 0x02;
    out[11] = 0x01;
    out[12] = 0xff;
    memcpy(out + 13, address->sin6_addr.s6_addr + 13, 3);
}

}


void
iwx_handle_wowlan_info(ItlIwx *that, struct iwx_rx_packet *packet)
{
    auto *node = reinterpret_cast<struct iwx_node *>(that->com.sc_ic.ic_bss);
    if (!node || !packet)
        return;
    const size_t payloadLen = iwx_rx_packet_payload_len(packet);
    const uint8_t *payload = packet->data;
    uint8_t version = that->iwx_lookup_notif_ver(&that->com,
        IWX_PROT_OFFLOAD_GROUP,
        IWX_WOWLAN_INFO_NOTIFICATION);
    if (version == IWX_FW_CMD_VER_UNKNOWN) {
        if (that->com.sc_use_mld_api && payloadLen >=
            sizeof(iwx_wowlan_info_notification_v6))
            version = 6;
        else if (payloadLen >= sizeof(iwx_wowlan_info_notification_v3))
            version = 3;
        else if (payloadLen >= sizeof(iwx_wowlan_info_notification_v5))
            version = 5;
        else if (payloadLen >= sizeof(iwx_wowlan_info_notification_v1))
            version = 1;
    }

    uint64_t unicastPn[IwxWowMaxTid] = {};
    uint64_t multicastPn[IwxWowMaxTid] = {};
    uint64_t tscPn = 0;
    uint16_t qosSeq[IwxWowMaxTid] = {};
    uint8_t qosSeqMask = 0;
    uint16_t nonQosSeq = 0;
    uint8_t groupKeyId = UINT8_MAX;
    uint8_t groupKey[32] = {};
    uint8_t groupKeyLen = 0;
    uint32_t wakeReasons = 0;
    uint32_t rekeys = 0;
    uint32_t wakePacketLength = 0;

    const auto consumeGtk = [&](const auto &gtk) {
        if (!gtk.key_len)
            return;
        if (gtk.key_flags & 0x80) {
            groupKeyId = gtk.key_flags & 0x3;
            groupKeyLen = MIN(gtk.key_len, sizeof(groupKey));
            memcpy(groupKey, gtk.key, groupKeyLen);
        }
        for (unsigned tid = 0; tid < IwxWowMaxTid; tid++) {
            unicastPn[tid] = MAX(unicastPn[tid],
                le64toh(gtk.sc.unicast[tid]));
            multicastPn[tid] = MAX(multicastPn[tid],
                le64toh(gtk.sc.multicast[tid]));
        }
    };

    const auto consumeMgmtKey = [&](const auto &material,
                                    unsigned baseIndex) {
        if (!material.key_len || !(material.key_flags & 0x40))
            return;
        const unsigned index = baseIndex + (material.key_flags & 1);
        if (index >= nitems(that->com.sc_ic.ic_nw_keys))
            return;
        auto &key = that->com.sc_ic.ic_nw_keys[index];
        const unsigned length = MIN(material.key_len,
            sizeof(key.k_key));
        memcpy(key.k_key, material.key, length);
        key.k_len = length;
        key.k_mgmt_rsc = MAX(key.k_mgmt_rsc, LE_READ_6(material.ipn));
    };

    bool parsed = false;
    if (version == 1 && payloadLen >=
        sizeof(iwx_wowlan_info_notification_v1)) {
        auto *notif = reinterpret_cast<
            const iwx_wowlan_info_notification_v1 *>(payload);
        for (const auto &gtk : notif->gtk)
            consumeGtk(gtk);
        for (const auto &igtk : notif->igtk)
            consumeMgmtKey(igtk, 4);
        for (unsigned tid = 0; tid < IwxWowMaxTid; tid++)
            qosSeq[tid] = le16toh(notif->qos[tid]);
        qosSeqMask = 0xff;
        wakeReasons = le32toh(notif->reasons);
        rekeys = le32toh(notif->rekeys);
        wakePacketLength = le32toh(notif->wakePacketLength);
        parsed = true;
    } else if (version == 3 && payloadLen >=
        sizeof(iwx_wowlan_info_notification_v3)) {
        auto *notif = reinterpret_cast<
            const iwx_wowlan_info_notification_v3 *>(payload);
        for (const auto &gtk : notif->gtk)
            consumeGtk(gtk);
        for (const auto &igtk : notif->igtk)
            consumeMgmtKey(igtk, 4);
        for (const auto &bigtk : notif->bigtk)
            consumeMgmtKey(bigtk, 6);
        for (unsigned tid = 0; tid < IwxWowMaxTid; tid++)
            qosSeq[tid] = le16toh(notif->qos[tid]);
        qosSeqMask = 0xff;
        wakeReasons = le32toh(notif->reasons);
        rekeys = le32toh(notif->rekeys);
        parsed = true;
    } else if (version == 5 && payloadLen >=
        sizeof(iwx_wowlan_info_notification_v5)) {
        auto *notif = reinterpret_cast<
            const iwx_wowlan_info_notification_v5 *>(payload);
        for (const auto &gtk : notif->gtk)
            consumeGtk(gtk);
        for (const auto &igtk : notif->igtk)
            consumeMgmtKey(igtk, 4);
        for (const auto &bigtk : notif->bigtk)
            consumeMgmtKey(bigtk, 6);
        if (notif->offloadedTid < IwxWowMaxTid) {
            qosSeq[notif->offloadedTid] = le16toh(notif->qos);
            qosSeqMask |= (uint8_t)(1U << notif->offloadedTid);
        }
        wakeReasons = le32toh(notif->reasons);
        rekeys = le32toh(notif->rekeys);
        parsed = true;
    } else if ((version == 6 || that->com.sc_use_mld_api) && payloadLen >=
        sizeof(iwx_wowlan_info_notification_v6)) {
        auto *notif = reinterpret_cast<
            const iwx_wowlan_info_notification_v6 *>(payload);
        for (const auto &gtk : notif->gtk)
            consumeGtk(gtk);
        for (const auto &igtk : notif->igtk)
            consumeMgmtKey(igtk, 4);
        for (const auto &bigtk : notif->bigtk)
            consumeMgmtKey(bigtk, 6);
        if (notif->offloadedTid < IwxWowMaxTid) {
            qosSeq[notif->offloadedTid] = le16toh(notif->qos);
            qosSeqMask |= (uint8_t)(1U << notif->offloadedTid);
        }
        wakeReasons = le32toh(notif->reasons);
        rekeys = le32toh(notif->rekeys);
        parsed = true;
    }

    if (!parsed)
        return;
    iwx_apply_wowlan_state(&that->com, node, unicastPn, multicastPn,
        tscPn, groupKeyId, groupKey, groupKeyLen, qosSeq, qosSeqMask,
        false, nonQosSeq, wakeReasons, rekeys);
    that->wowInfoProcessed = true;
    that->com.sc_pcitag->setProperty("ItlwmWowInfoVersion", version, 32);
    if (wakePacketLength)
        that->com.sc_pcitag->setProperty("ItlwmWowWakePacketLength",
            wakePacketLength, 32);
}

bool ItlIwx::
supportsWowlan() const
{
    return wowSupported;
}

IOReturn ItlIwx::
configureWow(const ItlWowConfig &config)
{
    const ItlWowRekeyMaterial rekey = wowConfig.rekey;
    wowConfig = config;
    if (!wowConfig.rekey.valid)
        wowConfig.rekey = rekey;
    if (com.sc_pcitag) {
        com.sc_pcitag->setProperty("ItlwmWowPatternCount",
            wowConfig.patternCount, 32);
        com.sc_pcitag->setProperty("ItlwmWowWakeConditions",
            wowConfig.wakeConditions, 32);
    }
    return kIOReturnSuccess;
}

IOReturn ItlIwx::
setWowEnabled(bool enabled)
{
    wowEnabled = enabled;
    wowConfig.enabled = enabled;
    return kIOReturnSuccess;
}

bool ItlIwx::
getWowEnabled() const
{
    return wowEnabled;
}

IOReturn ItlIwx::
setMagicPacketEnabled(bool enabled)
{
    wowConfig.magicPacket = enabled;
    return kIOReturnSuccess;
}

IOReturn ItlIwx::
setWowRekeyMaterial(const ItlWowRekeyMaterial &material)
{
    if (material.kckLength > sizeof(wowConfig.rekey.kck) ||
        material.kekLength > sizeof(wowConfig.rekey.kek))
        return kIOReturnBadArgument;
    wowConfig.rekey = material;
    if (com.sc_pcitag) {
        com.sc_pcitag->setProperty("ItlwmWowRekey", material.valid);
        com.sc_pcitag->setProperty("ItlwmWowKckLength",
            material.kckLength, 32);
        com.sc_pcitag->setProperty("ItlwmWowKekLength",
            material.kekLength, 32);
    }
    return kIOReturnSuccess;
}

IOReturn ItlIwx::
enterD3Wowlan()
{
    struct ieee80211com *ic = &com.sc_ic;
    wowD3EndNotified = false;
    wowInfoProcessed = false;
    if (!wowEnabled && !wowConfig.magicPacket)
        return kIOReturnNotReady;
    if (ic->ic_state != IEEE80211_S_RUN || !ic->ic_bss ||
        !ic->ic_bss->ni_port_valid ||
        !(ic->ic_if.if_flags & IFF_RUNNING) ||
        (com.sc_flags & (IWX_FLAG_HW_ERR | IWX_FLAG_SHUTDOWN)))
        return kIOReturnNotReady;
    if (com.sc_sap.active || iwx_awdl_listener_is_up(&com) ||
        iwx_awdl_listener_setting_up(&com) || com.sc_listener_stop_pending ||
        iwx_awdl_roc_busy(&com)) {
        com.sc_pcitag->setProperty("ItlwmWowEnterError",
            "virtual-interface-busy");
        return kIOReturnBusy;
    }
    if (ic->ic_bss->ni_rsnprotos != 0) {
        bool hasGroupKey = false;
        for (unsigned kid = 0; kid < MIN(nitems(ic->ic_nw_keys), 4U); kid++) {
            if (ic->ic_nw_keys[kid].k_cipher != 0) {
                hasGroupKey = true;
                break;
            }
        }
        if (ic->ic_bss->ni_pairwise_key.k_cipher == 0 || !hasGroupKey) {
            com.sc_pcitag->setProperty("ItlwmWowEnterError",
                "keys-not-ready");
            return kIOReturnNotReady;
        }
    }

    auto *node = reinterpret_cast<struct iwx_node *>(ic->ic_bss);
    if (!node)
        return kIOReturnNotReady;
    const uint32_t staId = node->in_id;

    int error = 0;
    ifaddr_t *addresses4 = nullptr;
    ifaddr_t *addresses6 = nullptr;
    uint32_t ipv4 = 0;
    ifnet_t ifp = IC2IFP(ic)->iface ? IC2IFP(ic)->iface->getIfnet() : nullptr;
    if (ifp && ifnet_get_address_list_family(ifp, &addresses4, AF_INET) == 0) {
        for (ifaddr_t *cur = addresses4; cur && *cur; cur++) {
            struct sockaddr_in address = {};
            if (ifaddr_address(*cur, reinterpret_cast<sockaddr *>(&address),
                    sizeof(address)) == 0 && address.sin_family == AF_INET) {
                ipv4 = address.sin_addr.s_addr;
                break;
            }
        }
    }

    if (com.sc_use_mld_api) {
        auto *offload = static_cast<iwx_proto_offload_v4 *>(IOMalloc(
            sizeof(iwx_proto_offload_v4)));
        if (!offload) {
            error = ENOMEM;
            goto done;
        }
        memset(offload, 0, sizeof(*offload));
        offload->sta_id = htole32(staId);
        offload->common.enabled = htole32(IwxProtoOffloadBtm);
        offload->common.host_ipv4 = ipv4;
        memcpy(offload->common.mac, ic->ic_myaddr, IEEE80211_ADDR_LEN);
        if (ipv4)
            offload->common.enabled = htole32(
                le32toh(offload->common.enabled) | IwxProtoOffloadArp |
                IwxProtoOffloadIpv4Valid);
        if (ifp && ifnet_get_address_list_family(ifp, &addresses6,
                AF_INET6) == 0) {
            uint32_t count = 0;
            for (ifaddr_t *cur = addresses6; cur && *cur && count < 4; cur++) {
                struct sockaddr_in6 address = {};
                if (ifaddr_address(*cur,
                        reinterpret_cast<sockaddr *>(&address),
                        sizeof(address)) != 0 ||
                    address.sin6_family != AF_INET6)
                    continue;
                memcpy(offload->targets[count].address,
                    &address.sin6_addr, sizeof(address.sin6_addr));
                offload->targets[count].config_number = htole32(count);
                memcpy(offload->ns[count].source,
                    &address.sin6_addr, sizeof(address.sin6_addr));
                iwx_solicited_node_address(&address,
                    offload->ns[count].destination);
                memcpy(offload->ns[count].mac, ic->ic_myaddr,
                    IEEE80211_ADDR_LEN);
                count++;
            }
            offload->valid_ipv6 = htole32(count);
            if (count)
                offload->common.enabled = htole32(
                    le32toh(offload->common.enabled) | IwxProtoOffloadNs |
                    IwxProtoOffloadIpv6Valid);
        }
        error = iwx_send_cmd_pdu(&com, IWX_PROT_OFFLOAD_CONFIG_CMD, 0,
            sizeof(*offload), offload);
        IOFree(offload, sizeof(*offload));
    } else {
        auto *offload = static_cast<iwx_proto_offload_v3_large *>(IOMalloc(
            sizeof(iwx_proto_offload_v3_large)));
        if (!offload) {
            error = ENOMEM;
            goto done;
        }
        memset(offload, 0, sizeof(*offload));
        offload->common.enabled = htole32(IwxProtoOffloadBtm);
        offload->common.host_ipv4 = ipv4;
        memcpy(offload->common.mac, ic->ic_myaddr, IEEE80211_ADDR_LEN);
        if (ipv4)
            offload->common.enabled = htole32(
                le32toh(offload->common.enabled) | IwxProtoOffloadArp |
                IwxProtoOffloadIpv4Valid);
        if (ifp && ifnet_get_address_list_family(ifp, &addresses6,
                AF_INET6) == 0) {
            uint32_t count = 0;
            for (ifaddr_t *cur = addresses6; cur && *cur && count < 4; cur++) {
                struct sockaddr_in6 address = {};
                if (ifaddr_address(*cur,
                        reinterpret_cast<sockaddr *>(&address),
                        sizeof(address)) != 0 ||
                    address.sin6_family != AF_INET6)
                    continue;
                memcpy(offload->targets[count].address,
                    &address.sin6_addr, sizeof(address.sin6_addr));
                offload->targets[count].config_number = htole32(count);
                memcpy(offload->ns[count].source,
                    &address.sin6_addr, sizeof(address.sin6_addr));
                iwx_solicited_node_address(&address,
                    offload->ns[count].destination);
                memcpy(offload->ns[count].mac, ic->ic_myaddr,
                    IEEE80211_ADDR_LEN);
                count++;
            }
            offload->valid_ipv6 = htole32(count);
            if (count)
                offload->common.enabled = htole32(
                    le32toh(offload->common.enabled) | IwxProtoOffloadNs |
                    IwxProtoOffloadIpv6Valid);
        }
        error = iwx_send_cmd_pdu(&com, IWX_PROT_OFFLOAD_CONFIG_CMD, 0,
            sizeof(*offload), offload);
        IOFree(offload, sizeof(*offload));
    }
    if (error)
        goto done;

    {
        bool haveRsc = ic->ic_bss->ni_pairwise_key.k_cipher != 0;
        for (unsigned kid = 0; kid < MIN(nitems(ic->ic_nw_keys), 4U);
                kid++)
            if (ic->ic_nw_keys[kid].k_cipher != 0)
                haveRsc = true;
        if (!haveRsc)
            goto rsc_done;
        iwx_wowlan_all_rsc_tsc_v5 rsc = {};
        memset(rsc.mcast_key_id_map, 0xff, sizeof(rsc.mcast_key_id_map));
        rsc.sta_id = htole32(staId);
        for (unsigned tid = 0; tid < 8; tid++)
            rsc.unicast[tid] = htole64(
                ic->ic_bss->ni_pairwise_key.k_rsc[tid]);
        unsigned mcastSlot = 0;
        for (unsigned kid = 0;
                kid < MIN(nitems(ic->ic_nw_keys), 4U) && mcastSlot < 2;
                kid++) {
            const struct ieee80211_key *key = &ic->ic_nw_keys[kid];
            if (key->k_cipher == 0 ||
                (kid != (unsigned)ic->ic_def_txkey &&
                    !(key->k_flags & IEEE80211_KEY_GROUP)))
                continue;
            for (unsigned tid = 0; tid < 8; tid++)
                rsc.multicast[mcastSlot][tid] =
                    htole64(key->k_rsc[tid]);
            rsc.mcast_key_id_map[kid] = (uint8_t)mcastSlot++;
        }
        error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_TSC_RSC_PARAM,
            com.sc_use_mld_api ? 0 : IWX_CMD_ASYNC,
            sizeof(rsc), &rsc);
    }
rsc_done:
    if (error)
        goto done;

    if (wowConfig.rekey.valid) {
        const uint8_t firmwareVersion = iwx_lookup_cmd_ver(&com,
            iwx_cmd_groupid(IWX_WOWLAN_KEK_KCK_MATERIAL),
            iwx_cmd_opcode(IWX_WOWLAN_KEK_KCK_MATERIAL));
        const bool unknownVersion =
            firmwareVersion == IWX_FW_CMD_VER_UNKNOWN;
        const bool useV4 = (!unknownVersion && firmwareVersion >= 4) ||
            (unknownVersion && com.sc_use_mld_api);
        const bool useV3 = !useV4 &&
            ((!unknownVersion && firmwareVersion >= 3) || unknownVersion);
        if (useV4) {
            iwx_wowlan_kek_kck_v4 cmd = {};
            cmd.sta_id = htole32(staId);
            cmd.kck_length = htole16(wowConfig.rekey.kckLength);
            cmd.kek_length = htole16(wowConfig.rekey.kekLength);
            cmd.replayCounter = htole64(wowConfig.rekey.replayCounter);
            cmd.akm = htole32(wowConfig.rekey.akm);
            cmd.gtk_cipher = htole32(wowConfig.rekey.gtkCipher);
            cmd.igtk_cipher = htole32(wowConfig.rekey.igtkCipher);
            cmd.bigtk_cipher = htole32(wowConfig.rekey.bigtkCipher);
            memcpy(cmd.kck, wowConfig.rekey.kck, wowConfig.rekey.kckLength);
            memcpy(cmd.kek, wowConfig.rekey.kek, wowConfig.rekey.kekLength);
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_KEK_KCK_MATERIAL,
                0, sizeof(cmd), &cmd);
        } else if (useV3) {
            iwx_wowlan_kek_kck_v3 cmd = {};
            cmd.kck_length = htole16(wowConfig.rekey.kckLength);
            cmd.kek_length = htole16(wowConfig.rekey.kekLength);
            cmd.replayCounter = htole64(wowConfig.rekey.replayCounter);
            cmd.akm = htole32(wowConfig.rekey.akm);
            cmd.gtk_cipher = htole32(wowConfig.rekey.gtkCipher);
            cmd.igtk_cipher = htole32(wowConfig.rekey.igtkCipher);
            cmd.bigtk_cipher = htole32(wowConfig.rekey.bigtkCipher);
            memcpy(cmd.kck, wowConfig.rekey.kck, wowConfig.rekey.kckLength);
            memcpy(cmd.kek, wowConfig.rekey.kek, wowConfig.rekey.kekLength);
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_KEK_KCK_MATERIAL,
                0, sizeof(cmd), &cmd);
        } else {
            iwx_wowlan_kek_kck_v2 cmd = {};
            cmd.kck_length = htole16(wowConfig.rekey.kckLength);
            cmd.kek_length = htole16(wowConfig.rekey.kekLength);
            cmd.replayCounter = htole64(wowConfig.rekey.replayCounter);
            memcpy(cmd.kck, wowConfig.rekey.kck, wowConfig.rekey.kckLength);
            memcpy(cmd.kek, wowConfig.rekey.kek, wowConfig.rekey.kekLength);
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_KEK_KCK_MATERIAL,
                0, sizeof(cmd), &cmd);
        }
    }
    if (error)
        goto done;

    if (wowConfig.patternCount) {
        const uint32_t count = MIN(wowConfig.patternCount,
            (uint32_t)ItlWowMaxPatterns);
        const uint8_t patternVersion = iwx_lookup_cmd_ver(&com,
            iwx_cmd_groupid(IWX_WOWLAN_PATTERNS),
            iwx_cmd_opcode(IWX_WOWLAN_PATTERNS));
        const bool usePatternV3 = com.sc_use_mld_api ||
            (patternVersion != IWX_FW_CMD_VER_UNKNOWN && patternVersion >= 3) ||
            isset(com.sc_ucode_api,
                IWX_UCODE_TLV_API_WOWLAN_TCP_SYN_WAKE);
        if (usePatternV3) {
            const size_t size = sizeof(iwx_wowlan_patterns_cmd_v3) +
                count * sizeof(iwx_wowlan_pattern_v2);
            auto *cmd = static_cast<iwx_wowlan_patterns_cmd_v3 *>(IOMalloc(size));
            if (!cmd) {
                error = ENOMEM;
                goto done;
            }
            memset(cmd, 0, size);
            cmd->count = count;
            cmd->sta_id = (uint8_t)staId;
            for (uint32_t i = 0; i < count; i++) {
                auto &pattern = cmd->patterns[i].data.bitmask;
                const uint8_t length = wowConfig.patternLengths[i];
                memset(pattern.mask, 0xff, (length + 7) / 8);
                memcpy(pattern.pattern, wowConfig.patterns[i], length);
                pattern.mask_size = (length + 7) / 8;
                pattern.pattern_size = length;
            }
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_PATTERNS, 0,
                (uint16_t)size, cmd);
            IOFree(cmd, size);
        } else {
            const size_t size = sizeof(iwx_wowlan_patterns_cmd_v1) +
                count * sizeof(iwx_wowlan_pattern_v1);
            auto *cmd = static_cast<iwx_wowlan_patterns_cmd_v1 *>(IOMalloc(size));
            if (!cmd) {
                error = ENOMEM;
                goto done;
            }
            memset(cmd, 0, size);
            cmd->count = htole32(count);
            for (uint32_t i = 0; i < count; i++) {
                auto &pattern = cmd->patterns[i];
                const uint8_t length = wowConfig.patternLengths[i];
                memset(pattern.mask, 0xff, (length + 7) / 8);
                memcpy(pattern.pattern, wowConfig.patterns[i], length);
                pattern.mask_size = (length + 7) / 8;
                pattern.pattern_size = length;
            }
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_PATTERNS, 0,
                (uint16_t)size, cmd);
            IOFree(cmd, size);
        }
        if (error)
            goto done;
    }

    {
        uint32_t wakeupFilter = IwxWowWakeGtkRekeyFail |
            IwxWowWakeEapIdentity | IwxWowWakeFourWay;
        if (wowConfig.magicPacket)
            wakeupFilter |= IwxWowWakeMagic;
        if (wowConfig.patternCount)
            wakeupFilter |= IwxWowWakePattern;
        if (wowConfig.wakeConditions &
            (1U << ItlWowWakeConditionDisassociated))
            wakeupFilter |= IwxWowWakeBeaconMiss;
        if (wowConfig.wakeConditions &
            (1U << ItlWowWakeConditionDeauthenticated))
            wakeupFilter |= IwxWowWakeLinkChange;
        if (wowConfig.beaconLossTime ||
            (wowConfig.wakeConditions &
                (1U << ItlWowWakeConditionBeaconLoss)))
            wakeupFilter |= IwxWowWakeBeaconMiss;
        uint8_t flags = IwxWowEnableL3Filtering |
            IwxWowEnableNbnsFiltering | IwxWowEnableDhcpFiltering;
        if (ic->ic_bss->ni_flags & IEEE80211_NODE_MFP)
            flags |= IwxWowFlag11wAssoc;
        if (ic->ic_igtk_kid >= 0 &&
            ic->ic_igtk_kid < nitems(ic->ic_nw_keys) &&
            ieee80211_is_bip_cipher(
                ic->ic_nw_keys[ic->ic_igtk_kid].k_cipher))
            flags |= IwxWowHasBeaconProtection;
        const uint8_t firmwareVersion = iwx_lookup_cmd_ver(&com,
            iwx_cmd_groupid(IWX_WOWLAN_CONFIGURATION),
            iwx_cmd_opcode(IWX_WOWLAN_CONFIGURATION));
        if ((firmwareVersion != IWX_FW_CMD_VER_UNKNOWN && firmwareVersion > 6) ||
            (firmwareVersion == IWX_FW_CMD_VER_UNKNOWN &&
                com.sc_use_mld_api)) {
            iwx_wowlan_config_cmd cmd = {};
            cmd.wakeup_filter = htole32(wakeupFilter);
            cmd.flags = flags;
            cmd.is_11n_connection =
                (ic->ic_bss->ni_flags & IEEE80211_NODE_HT) != 0;
            cmd.offloading_tid = 0;
            cmd.sta_id = staId;
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_CONFIGURATION, 0,
                sizeof(cmd), &cmd);
        } else {
            iwx_wowlan_config_cmd_v6 cmd = {};
            cmd.wakeup_filter = htole32(wakeupFilter);
            if (firmwareVersion < 6)
                cmd.non_qos_seq = htole16(
                    ic->ic_bss->ni_txseq & 0x0fff);
            for (unsigned tid = 0; tid < nitems(cmd.qos_seq); tid++)
                cmd.qos_seq[tid] = htole16(
                    ic->ic_bss->ni_qos_txseqs[tid] & 0x0fff);
            cmd.flags = flags;
            cmd.is_11n_connection =
                (ic->ic_bss->ni_flags & IEEE80211_NODE_HT) != 0;
            cmd.offloading_tid = 0;
            cmd.sta_id = staId;
            error = iwx_send_cmd_pdu(&com, IWX_WOWLAN_CONFIGURATION, 0,
                sizeof(cmd), &cmd);
        }
    }
    if (error)
        goto done;

    {
        iwx_d3_manager_config_cmd cmd = {};
        cmd.min_sleep_time = htole32(10 * 1000 * 1000);
        error = iwx_send_cmd_pdu(&com, IWX_D3_CONFIG_CMD, 0,
            sizeof(cmd), &cmd);
    }
    if (!error) {
        wowInD3 = true;
        com.sc_pcitag->setProperty("ItlwmWowD3State", "ENTERED");
        com.sc_pcitag->setProperty("ItlwmWowIPv4",
            ipv4 != 0);
    }

done:
    if (addresses4)
        ifnet_free_address_list(addresses4);
    if (addresses6)
        ifnet_free_address_list(addresses6);
    if (error)
        com.sc_pcitag->setProperty("ItlwmWowEnterError", error, 32);
    return error ? kIOReturnError : kIOReturnSuccess;
}

IOReturn ItlIwx::
exitD3Wowlan()
{
    if (!wowInD3)
        return kIOReturnNotReady;
    auto *bss = reinterpret_cast<struct iwx_node *>(com.sc_ic.ic_bss);
    if (!bss)
        return kIOReturnNotReady;

    iwx_wowlan_get_status_cmd statusCmd = {};
    statusCmd.sta_id = htole32(bss->in_id);
    const uint8_t statusVersion = iwx_lookup_cmd_ver(&com,
        iwx_cmd_groupid(IWX_WOWLAN_GET_STATUSES),
        iwx_cmd_opcode(IWX_WOWLAN_GET_STATUSES));
    struct iwx_host_cmd cmd = {};
    cmd.id = IWX_WOWLAN_GET_STATUSES;
    if (statusVersion != IWX_FW_CMD_VER_UNKNOWN) {
        cmd.len[0] = (uint16_t)sizeof(statusCmd);
        cmd.data[0] = &statusCmd;
    }
    cmd.flags = IWX_CMD_WANT_RESP;
    cmd.resp_pkt_len = 4096;
    int error = iwx_send_cmd(&com, &cmd);
    bool parsed = false;
    if (!error && cmd.resp_pkt) {
        struct iwx_rx_packet *packet = cmd.resp_pkt;
        if ((packet->hdr.group_id & IWX_CMD_FAILED_MSK) == 0) {
            const size_t payloadLen = iwx_rx_packet_payload_len(packet);
            const uint8_t *payload = packet->data;
            uint64_t unicastPn[8] = {};
            uint64_t multicastPn[8] = {};
            uint64_t tscPn = 0;
            uint8_t groupKeyId = UINT8_MAX;
            uint8_t groupKey[32] = {};
            uint8_t groupKeyLen = 0;
            uint32_t wakeReasons = 0;
            uint32_t rekeys = 0;
            uint16_t nonQosSeq = 0;
            uint16_t qosSeq[8] = {};

            const bool parseV7 = statusVersion >= 7 ||
                (statusVersion == IWX_FW_CMD_VER_UNKNOWN &&
                    payloadLen >= sizeof(iwx_wowlan_status_v7));
            if (parseV7 && payloadLen >= sizeof(iwx_wowlan_status_v7)) {
                auto *status = reinterpret_cast<
                    const iwx_wowlan_status_v7 *>(payload);
                for (const auto &gtk : status->gtk) {
                    if (!gtk.key_len)
                        continue;
                    const uint8_t keyId = gtk.key_flags & 0x3;
                    if (gtk.key_flags & 0x80) {
                        groupKeyId = keyId;
                        groupKeyLen = MIN(gtk.key_len,
                            sizeof(groupKey));
                        memcpy(groupKey, gtk.key, groupKeyLen);
                    }
                    for (unsigned tid = 0; tid < nitems(unicastPn);
                            tid++) {
                        unicastPn[tid] = MAX(unicastPn[tid],
                            le64toh(gtk.rsc.unicast[tid].pn));
                        multicastPn[tid] = MAX(multicastPn[tid],
                            le64toh(gtk.rsc.multicast[tid].pn));
                    }
                    tscPn = MAX(tscPn, le64toh(gtk.rsc.tsc.pn));
                }
                for (const auto &igtk : status->igtk) {
                    if (!igtk.key_len || !(igtk.key_flags & 0x40))
                        continue;
                    const unsigned index = 4 + (igtk.key_flags & 1);
                    if (index >= nitems(com.sc_ic.ic_nw_keys))
                        continue;
                    auto &key = com.sc_ic.ic_nw_keys[index];
                    const unsigned length = MIN(igtk.key_len,
                        sizeof(key.k_key));
                    memcpy(key.k_key, igtk.key, length);
                    key.k_len = length;
                    key.k_mgmt_rsc = MAX(key.k_mgmt_rsc,
                        LE_READ_6(igtk.ipn));
                }
                wakeReasons = le32toh(status->reasons);
                rekeys = le32toh(status->rekeys);
                nonQosSeq = le16toh(status->non_qos);
                for (unsigned tid = 0;
                        tid < MIN(nitems(qosSeq), nitems(status->qos));
                        tid++)
                    qosSeq[tid] = le16toh(status->qos[tid]);
                parsed = true;
            } else if (payloadLen >= sizeof(iwx_wowlan_status_v6)) {
                auto *status = reinterpret_cast<
                    const iwx_wowlan_status_v6 *>(payload);
                groupKeyId = status->gtk.key_index & 0x3;
                groupKeyLen = sizeof(status->gtk.decrypt_key);
                memcpy(groupKey, status->gtk.decrypt_key, groupKeyLen);
                for (unsigned tid = 0; tid < nitems(unicastPn);
                        tid++) {
                    unicastPn[tid] = le64toh(
                        status->gtk.rsc.unicast[tid].pn);
                    multicastPn[tid] = le64toh(
                        status->gtk.rsc.multicast[tid].pn);
                }
                tscPn = le64toh(status->gtk.rsc.tsc.pn);
                wakeReasons = le32toh(status->reasons);
                rekeys = le32toh(status->rekeys);
                nonQosSeq = le16toh(status->non_qos);
                for (unsigned tid = 0;
                        tid < MIN(nitems(qosSeq), nitems(status->qos));
                        tid++)
                    qosSeq[tid] = le16toh(status->qos[tid]);
                parsed = true;
            }

            if (parsed)
                iwx_apply_wowlan_state(&com, bss, unicastPn,
                    multicastPn, tscPn, groupKeyId, groupKey,
                    groupKeyLen, qosSeq, 0xff, true, nonQosSeq,
                    wakeReasons, rekeys);
            com.sc_pcitag->setProperty("ItlwmWowStatusVersion",
                parseV7 ? 7 : 6, 32);
            if (!parsed)
                error = EPROTO;
        } else {
            error = EIO;
        }
    }
    if (cmd.resp_pkt)
        iwx_free_resp(&com, &cmd);

    const bool notificationState = wowInfoProcessed;
    wowInfoProcessed = false;
    if ((error || !parsed) && notificationState) {
        error = 0;
        parsed = true;
        com.sc_pcitag->setProperty("ItlwmWowExitSource", "notification");
    } else {
        com.sc_pcitag->setProperty("ItlwmWowExitSource", "status");
    }
    wowInD3 = false;
    com.sc_pcitag->setProperty("ItlwmWowD3EndNotificationSeen",
        wowD3EndNotified);
    com.sc_pcitag->setProperty("ItlwmWowD3State", "EXITED");
    if (error || !parsed) {
        if (!error)
            error = EPROTO;
        com.sc_pcitag->setProperty("ItlwmWowExitError", error, 32);
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

bool ItlIwx::
wowlanEntered() const
{
    return wowInD3;
}

#define IWX_POWER_KEEP_ALIVE_PERIOD_SEC    25

int ItlIwx::
iwx_beacon_filter_send_cmd(struct iwx_softc *sc,
                           struct iwx_beacon_filter_cmd *cmd)
{
    size_t len;

    if (isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_BEACON_FILTER_V4))
        len = sizeof(struct iwx_beacon_filter_cmd);
    else
        len = offsetof(struct iwx_beacon_filter_cmd,
                       bf_threshold_absolute_low);
    return iwx_send_cmd_pdu(sc, IWX_REPLY_BEACON_FILTERING_CMD,
                            0, len, cmd);
}

int ItlIwx::
iwx_update_beacon_abort(struct iwx_softc *sc, struct iwx_node *in, int enable)
{
    struct iwx_beacon_filter_cmd cmd = {
        IWX_BF_CMD_CONFIG_DEFAULTS,
        .bf_enable_beacon_filter = htole32(1),
        .ba_enable_beacon_abort = htole32(enable),
    };

    if (!sc->sc_bf.bf_enabled)
        return 0;

    sc->sc_bf.ba_enabled = enable;
    return iwx_beacon_filter_send_cmd(sc, &cmd);
}

void ItlIwx::
iwx_power_build_cmd(struct iwx_softc *sc, struct iwx_node *in,
                    struct iwx_mac_power_cmd *cmd)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    int dtim_period;
    uint64_t dtim_msec, keep_alive;

    cmd->id_and_color = htole32(IWX_FW_CMD_ID_AND_COLOR(in->in_id,
                                                        in->in_color));
    if (ni->ni_dtimperiod)
        dtim_period = ni->ni_dtimperiod;
    else
        dtim_period = 1;

    /*
     * Regardless of power management state the driver must set
     * keep alive period. FW will use it for sending keep alive NDPs
     * immediately after association. Check that keep alive period
     * is at least 3 * DTIM.
     */
    dtim_msec = ((uint64_t)dtim_period * ni->ni_intval * IEEE80211_DUR_TU + 999) / 1000;
    keep_alive = MAX(3 * dtim_msec, 1000ULL * IWX_POWER_KEEP_ALIVE_PERIOD_SEC);
    keep_alive = roundup(keep_alive, 1000) / 1000;
    cmd->keep_alive_seconds = htole16((uint16_t)MIN(keep_alive, (uint64_t)UINT16_MAX));

    /*
     * Power save stays off unless the interface asked for it. Dozing between
     * beacons shows up as latency and jitter; upstream sends level 0 here and
     * only raises it for IEEE80211_F_PMGTON.
     */
    if ((ic->ic_flags & IEEE80211_F_PMGTON) &&
        ic->ic_opmode != IEEE80211_M_MONITOR)
        cmd->flags = htole16(IWX_POWER_FLAGS_POWER_SAVE_ENA_MSK);
}

int ItlIwx::
iwx_power_mac_update_mode(struct iwx_softc *sc, struct iwx_node *in)
{
    int err;
    int ba_enable;
    struct iwx_mac_power_cmd cmd;

    memset(&cmd, 0, sizeof(cmd));

    iwx_power_build_cmd(sc, in, &cmd);

    const uint8_t pm_ver = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP,
        IWX_MAC_PM_POWER_TABLE);
    if (pm_ver != IWX_FW_CMD_VER_UNKNOWN && pm_ver >= 3) {
        struct iwx_mac_power_cmd_v3 cmd_v3 = {};
        cmd_v3.id_and_color = cmd.id_and_color;
        cmd_v3.flags = cmd.flags;
        cmd_v3.keep_alive_seconds = cmd.keep_alive_seconds;
        cmd_v3.rx_data_timeout = cmd.rx_data_timeout;
        cmd_v3.tx_data_timeout = cmd.tx_data_timeout;
        cmd_v3.lprx_rssi_threshold = cmd.lprx_rssi_threshold;
        cmd_v3.skip_dtim_periods = cmd.skip_dtim_periods;
        cmd_v3.qndp_tid = cmd.qndp_tid;
        cmd_v3.uapsd_ac_flags = cmd.uapsd_ac_flags;
        err = iwx_send_cmd_pdu(sc, IWX_MAC_PM_POWER_TABLE, 0,
                               sizeof(cmd_v3), &cmd_v3);
    } else {
        err = iwx_send_cmd_pdu(sc, IWX_MAC_PM_POWER_TABLE, 0,
                               sizeof(cmd), &cmd);
    }
    if (err != 0)
        return err;

    ba_enable = !!(cmd.flags &
                   htole16(IWX_POWER_FLAGS_POWER_MANAGEMENT_ENA_MSK));
    return iwx_update_beacon_abort(sc, in, ba_enable);
}

int ItlIwx::
iwx_power_update_device(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_device_power_cmd cmd = { };
    struct ieee80211com *ic = &sc->sc_ic;

    if ((ic->ic_flags & IEEE80211_F_PMGTON) &&
        ic->ic_opmode != IEEE80211_M_MONITOR)
        cmd.flags = htole16(IWX_DEVICE_POWER_FLAGS_POWER_SAVE_ENA_MSK);

    return iwx_send_cmd_pdu(sc,
                            IWX_POWER_TABLE_CMD, 0, sizeof(cmd), &cmd);
}

#ifdef ITL_MACOS27
IOReturn ItlIwx::
setStationPowerSave(bool enabled)
{
    auto &ic = com.sc_ic;
    if (ic.ic_opmode != IEEE80211_M_STA)
        return kIOReturnUnsupported;
    if (updatingStationPower)
        return kIOReturnBusy;
    const uint32_t prior = ic.ic_flags & IEEE80211_F_PMGTON;
    if (bool(prior) == enabled)
        return kIOReturnSuccess;

    // Both RUN paths consume the requested policy during association.
    const bool connected = ic.ic_state == IEEE80211_S_RUN;
    if (ic.ic_state > IEEE80211_S_SCAN && (!connected || !ic.ic_bss->ni_port_valid))
        return kIOReturnBusy;
    if (connected && (com.sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR)))
        return kIOReturnNotReady;
    ic.ic_flags = (ic.ic_flags & ~IEEE80211_F_PMGTON) | (enabled ? IEEE80211_F_PMGTON : 0);
    if (!connected)
        return kIOReturnSuccess;

    // Firmware waits release the controller gate. Never program a replacement link.
    const int generation = com.sc_generation;
    auto *bss = ic.ic_bss;
    uint8_t address[IEEE80211_ADDR_LEN];
    IEEE80211_ADDR_COPY(address, bss->ni_bssid);
    const auto current = [&] {
        return generation == com.sc_generation && ic.ic_state == IEEE80211_S_RUN &&
            ic.ic_bss == bss && IEEE80211_ADDR_EQ(address, bss->ni_bssid) &&
            !(com.sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR));
    };
    const auto apply = [&] {
        int error = iwx_power_update_device(&com);
        if (!error && current())
            error = iwx_power_mac_update_mode(&com, reinterpret_cast<iwx_node *>(bss));
        return error;
    };
    updatingStationPower = true;
    const int error = apply();
    const bool active = current();
    if (error || !active) {
        ic.ic_flags = (ic.ic_flags & ~IEEE80211_F_PMGTON) | prior;
        if (active && apply())
            XYLogE("Could not restore station power policy after error %d\n", error);
    }
    updatingStationPower = false;
    if (!active)
        return kIOReturnNotReady;
    return error ? kIOReturnIOError : kIOReturnSuccess;
}
#endif

int ItlIwx::
iwx_enable_beacon_filter(struct iwx_softc *sc, struct iwx_node *in)
{
    struct iwx_beacon_filter_cmd cmd = {
        IWX_BF_CMD_CONFIG_DEFAULTS,
        .bf_enable_beacon_filter = htole32(1),
        .ba_enable_beacon_abort = htole32(sc->sc_bf.ba_enabled),
    };
    int err;

    err = iwx_beacon_filter_send_cmd(sc, &cmd);
    if (err == 0)
        sc->sc_bf.bf_enabled = 1;

    return err;
}

int ItlIwx::
iwx_disable_beacon_filter(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_beacon_filter_cmd cmd;
    int err;

    memset(&cmd, 0, sizeof(cmd));

    err = iwx_beacon_filter_send_cmd(sc, &cmd);
    if (err == 0)
        sc->sc_bf.bf_enabled = 0;

    return err;
}
