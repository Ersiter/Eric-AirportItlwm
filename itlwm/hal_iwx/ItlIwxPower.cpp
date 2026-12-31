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

struct iwx_proto_offload_v4 {
    uint32_t sta_id;
    iwx_proto_common common;
    uint32_t valid_ipv6;
    iwx_proto_targ_addr targets[12];
    iwx_proto_ns_config ns[4];
} __packed;

static_assert(sizeof(iwx_d3_manager_config_cmd) == 12,
    "D3_CONFIG_CMD ABI");
static_assert(sizeof(iwx_wowlan_config_cmd_v6) == 28,
    "WOWLAN_CONFIGURATION v6 ABI");
static_assert(sizeof(iwx_wowlan_config_cmd) == 12,
    "WOWLAN_CONFIGURATION v7 ABI");
static_assert(sizeof(iwx_wowlan_all_rsc_tsc_v5) == 200,
    "WOWLAN_TSC_RSC_PARAM v5 ABI");
static_assert(sizeof(iwx_wowlan_kek_kck_v4) == 96,
    "WOWLAN_KEK_KCK_MATERIAL v4 ABI");
static_assert(sizeof(iwx_proto_offload_v4) == 428,
    "MLD protocol offload ABI");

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


struct iwx_wow_mlo_key {
    uint8_t key[32];
    uint16_t flags;
    uint8_t pn[6];
} __packed;

struct iwx_wow_resume {
    uint8_t info[sizeof(iwx_wowlan_info_notification_v6) + 24 * sizeof(iwx_wow_mlo_key)];
    size_t length;
    iwx_wowlan_all_rsc_tsc_v5 rsc;
    uint32_t rscQueues;
    uint32_t endFlags;
    bool expectPacket;
};

void ItlIwx::
iwx_handle_wowlan_info(struct iwx_rx_packet *packet, int event, unsigned rxq)
{
    auto *sc = &com;
    auto *state = sc->sc_wow_resume;
    if (!state)
        return;
    const auto len = iwx_rx_packet_payload_len(packet);
    if ((sc->sc_wow_events & event) && event != IwxWowRsc)
        return;
    if (event == IwxWowInfo && len <= sizeof(state->info)) {
        state->length = len;
        memcpy(state->info, packet->data, len);
    } else if (event == IwxWowRsc && len == sizeof(state->rsc) &&
        iwx_lookup_notif_ver(sc, IWX_DATA_PATH_GROUP, IWX_RSC_NOTIF) == 1) {
        // Each RSS queue can report a different high-water mark. Never let
        // a later notification lower a counter or change its key mapping.
        const auto &report = *reinterpret_cast<const iwx_wowlan_all_rsc_tsc_v5 *>(packet->data);
        auto &rsc = state->rsc;
        if (!state->rscQueues) {
            rsc = report;
        } else if (rsc.sta_id != report.sta_id ||
            memcmp(rsc.mcast_key_id_map, report.mcast_key_id_map, sizeof(rsc.mcast_key_id_map))) {
            sc->sc_wow_events |= IwxWowInvalid;
        } else {
            for (unsigned t = 0; t < IwxWowMaxTid; ++t) {
                rsc.unicast[t] = htole64(MAX(le64toh(rsc.unicast[t]), le64toh(report.unicast[t])));
                for (unsigned slot = 0; slot < nitems(rsc.multicast); ++slot)
                    rsc.multicast[slot][t] = htole64(MAX(le64toh(rsc.multicast[slot][t]),
                        le64toh(report.multicast[slot][t])));
            }
        }
        state->rscQueues |= 1U << rxq;
        if (state->rscQueues != (1U << sc->sc_rx_queues) - 1 &&
            !(sc->sc_wow_events & IwxWowInvalid))
            return;
    } else if (event == IwxWowPacket && len >= 8) {
        const uint32_t length = LE_READ_4(packet->data);
        const unsigned sta = sc->sc_use_mld_api && sc->sc_mld_active_sta_mask ?
            __builtin_ctz(sc->sc_mld_active_sta_mask) : IWX_STATION_ID;
        if (packet->data[4] != sta || length > len - 8)
            sc->sc_wow_events |= IwxWowInvalid;
        else
            sc->sc_pcitag->setProperty("ItlwmWowWakePacketLength", length, 32);
    } else if (event == IwxWowEnd && len == sizeof(uint32_t)) {
        state->endFlags = LE_READ_4(packet->data);
    } else {
        sc->sc_wow_events |= IwxWowInvalid;
    }
    sc->sc_wow_events |= event;
    getMainCommandGate()->commandWakeup(&sc->sc_wow_events);
}

static ieee80211_mld_link_info *
iwx_wow_active_link(iwx_softc *sc)
{
    auto &ic = sc->sc_ic;
    if (sc->sc_use_mld_api && sc->sc_mld_primary_link < ic.ic_mld_link_count) {
        auto &link = ic.ic_mld_links[sc->sc_mld_primary_link];
        if (link.assoc_accepted && link.ni)
            return &link;
    }
    return nullptr;
}

static bool
iwx_wow_key(ieee80211com *ic, ieee80211_mld_link_info *link,
    unsigned kid, bool current, const uint8_t *data, unsigned len,
    const uint8_t *mic, uint64_t pn)
{
    auto &key = link ? link->keys[kid] : ic->ic_nw_keys[kid];
    auto *node = link ? link->ni : ic->ic_bss;
    if (len) {
        const auto cipher = kid < 4 ? ic->ic_bss->ni_rsngroupcipher :
            ic->ic_bss->ni_rsngroupmgmtcipher;
        const bool tkip = cipher == IEEE80211_CIPHER_TKIP && len == 16 && mic;
        if (!cipher || len > sizeof(key.k_key) ||
            (int)(tkip ? 32 : len) != ieee80211_cipher_keylen(cipher))
            return false;
        if (key.k_cipher != cipher || key.k_len != (tkip ? 32 : len) ||
            memcmp(key.k_key, data, len) || (tkip && memcmp(key.k_key + 24, mic, 8))) {
            // The firmware installed the new key. Replace only the host mirror.
            const bool sw = (key.k_flags & IEEE80211_KEY_SWCRYPTO) ||
                (kid >= 4 && cipher == IEEE80211_CIPHER_BIP);
            if (key.k_priv)
                ieee80211_delete_key(ic, node, &key);
            key = {};
            key.k_id = kid;
            key.k_flags = (link ? IEEE80211_KEY_MLO : 0) |
                (kid < 4 ? IEEE80211_KEY_GROUP :
                 kid < 6 ? IEEE80211_KEY_IGTK : IEEE80211_KEY_BIGTK);
            key.k_cipher = cipher;
            key.k_len = tkip ? 32 : len;
            memcpy(key.k_key, data, len);
            if (tkip)
                memcpy(key.k_key + 24, mic, 8);
            if (sw && ieee80211_set_key(ic, node, &key))
                return false;
        }
    }
    if (!key.k_cipher)
        return false;
    if (kid >= 4)
        key.k_mgmt_rsc = MAX(key.k_mgmt_rsc, pn);
    else if (pn)
        for (auto &rsc : key.k_rsc)
            rsc = MAX(rsc, pn);
    if (current && kid < 4) {
        if (link)
            link->def_txkey = kid;
        else
            ic->ic_def_txkey = kid;
    } else if (current && kid < 6) {
        if (link)
            link->igtk_kid = kid;
        else
            ic->ic_igtk_kid = kid;
    }
    return true;
}

static bool
iwx_apply_wowlan_state(ItlIwx *that, iwx_wow_resume &state)
{
    auto *sc = &that->com;
    auto *ic = &sc->sc_ic;
    auto *bss = ic->ic_bss;
    auto *link = iwx_wow_active_link(sc);
    auto *keys = link ? link->keys : ic->ic_nw_keys;
    const auto qid = sc->sc_tid_data[0].qid;
    if (!bss || !bss->ni_port_valid || bss->ni_assoc_gen != sc->sc_wow_assoc_gen ||
        ic->ic_state != IEEE80211_S_RUN ||
        qid >= nitems(sc->txq) || sc->txq[qid].queued || !sc->txq[qid].ring_count)
        return false;
    const unsigned sta = sc->sc_use_mld_api && sc->sc_mld_active_sta_mask ?
        __builtin_ctz(sc->sc_mld_active_sta_mask) : IWX_STATION_ID;
    const auto version = that->iwx_lookup_notif_ver(sc,
        IWX_PROT_OFFLOAD_GROUP, IWX_WOWLAN_INFO_NOTIFICATION);
    sc->sc_pcitag->setProperty("ItlwmWowInfoVersion", version, 32);
    sc->sc_pcitag->setProperty("ItlwmWowInfoLength", state.length, 32);

    const auto restore = [&](const auto &info, unsigned count,
                             const iwx_wowlan_all_rsc_tsc_v5 &rsc) {
        if (count > 24 || state.length != sizeof(info) + count * sizeof(iwx_wow_mlo_key) ||
            info.stationId != sta || (bss->ni_pairwise_key.k_cipher && le32toh(rsc.sta_id) != sta))
            return false;
        const uint32_t reasons = le32toh(info.reasons);
        const uint32_t rekeys = le32toh(info.rekeys);
        // Magic packet, bitmask or one of the four TCP SYN pattern reasons.
        state.expectPacket = reasons & (IwxWowWakeMagic | IwxWowWakePattern | (15U << 18));
        sc->sc_pcitag->setProperty("ItlwmWowWakeReason", reasons, 32);
        sc->sc_pcitag->setProperty("ItlwmWowRekeys", rekeys, 32);
        if (reasons & (IwxWowWakeBeaconMiss | IwxWowWakeLinkChange |
            IwxWowWakeGtkRekeyFail | (1U << 6))) // uCode error, not the filter bitmap
            return false;

        const auto *extra = reinterpret_cast<const iwx_wow_mlo_key *>(state.info + sizeof(info));
        for (unsigned i = 0; i < count; i++) {
            const unsigned flags = le16toh(extra[i].flags);
            const unsigned kid = (flags >> 1) & 7;
            const unsigned type = (flags >> 8) & 3;
            if (type != (kid < 4 ? 0 : kid < 6 ? 1 : 2))
                return false;
            ieee80211_mld_link_info *other = nullptr;
            for (unsigned j = 0; j < ic->ic_mld_link_count; j++) {
                auto &candidate = ic->ic_mld_links[j];
                if (candidate.assoc_accepted && candidate.ni &&
                    candidate.ap_link_id == ((flags >> 4) & 15))
                    other = &candidate;
            }
            if (!other || other == link || !iwx_wow_key(ic, other, kid, flags & 0x400,
                extra[i].key, (flags & 1) ? 32 : 16, nullptr, LE_READ_6(extra[i].pn)))
                return false;
        }
        if (rekeys) {
            const uint64_t replay = le64toh(info.replay);
            if (bss->ni_replaycnt_ok && replay < bss->ni_replaycnt)
                return false;
            bss->ni_replaycnt = replay;
            bss->ni_replaycnt_ok = 1;
            that->wowConfig.rekey.replayCounter = replay;
        }
        return true;
    };

    const auto update = [&](const auto &material, unsigned base, unsigned status,
                            const uint8_t *mic, uint64_t ipn) {
        if (!status)
            return true;
        const unsigned kid = base + (material.key_flags & (base ? 1 : 3));
        if (status > 2 || (status == 2 && !material.key_len))
            return false;
        return iwx_wow_key(ic, link, kid, material.key_flags & (base ? 0x40 : 0x80),
            material.key, status == 2 ? material.key_len : 0, mic, ipn);
    };
    const auto legacy = [&](const auto &info) {
        for (const auto &k : info.gtk)
            if (!update(k, 0, k.key_len ? 2 : 0, k.tkip_mic, 0))
                return false;
        for (const auto &k : info.igtk)
            if (!update(k, 4, k.key_len ? 2 : 0, nullptr, LE_READ_6(k.ipn)))
                return false;
        return true;
    };
    const auto beacon = [&](const auto &info) {
        for (const auto &k : info.bigtk)
            if (!update(k, 6, k.key_len ? 2 : 0, nullptr, LE_READ_6(k.ipn)))
                return false;
        return true;
    };
    const auto &seq = bss->ni_qos_txseqs;
    const auto next = [](uint16_t last) { return ((le16toh(last) >> 4) + 1) & 0xfff; };
    const iwx_wowlan_all_rsc_tsc_v5 *rsc = nullptr;
    if (version == 1 && state.length == sizeof(iwx_wowlan_info_notification_v1)) {
        const auto &info = *reinterpret_cast<const iwx_wowlan_info_notification_v1 *>(state.info);
        rsc = &info.gtk[0].sc;
        if (!restore(info, 0, *rsc) || !legacy(info))
            return false;
        for (unsigned t = 0; t < IwxWowMaxTid; t++)
            bss->ni_qos_txseqs[t] = next(info.qos[t]);
    } else if (version == 3 && state.length == sizeof(iwx_wowlan_info_notification_v3)) {
        const auto &info = *reinterpret_cast<const iwx_wowlan_info_notification_v3 *>(state.info);
        rsc = &info.gtk[0].sc;
        if (!restore(info, 0, *rsc) || !legacy(info) || !beacon(info))
            return false;
        for (unsigned t = 0; t < IwxWowMaxTid; t++)
            bss->ni_qos_txseqs[t] = next(info.qos[t]);
    } else if (version == 5 && state.length >= sizeof(iwx_wowlan_info_notification_v5)) {
        const auto &info = *reinterpret_cast<const iwx_wowlan_info_notification_v5 *>(state.info);
        rsc = &info.gtk[0].sc;
        if (info.offloadedTid || !restore(info, info.mloKeyCount, *rsc) ||
            !legacy(info) || !beacon(info))
            return false;
        bss->ni_qos_txseqs[0] = next(info.qos);
    } else if (version == 6 && state.length >= sizeof(iwx_wowlan_info_notification_v6)) {
        const auto &info = *reinterpret_cast<const iwx_wowlan_info_notification_v6 *>(state.info);
        rsc = &state.rsc;
        if (info.offloadedTid || !restore(info, info.mloKeyCount, *rsc))
            return false;
        for (const auto &k : info.gtk)
            if (!update(k, 0, k.key_status, k.tkip_mic, 0))
                return false;
        for (const auto &k : info.igtk)
            if (!update(k, 4, k.key_status, nullptr, LE_READ_6(k.ipn)))
                return false;
        for (const auto &k : info.bigtk)
            if (!update(k, 6, k.key_status, nullptr, LE_READ_6(k.ipn)))
                return false;
        bss->ni_qos_txseqs[0] = next(info.qos);
    } else {
        return false;
    }
    auto &pair = bss->ni_pairwise_key;
    if (pair.k_cipher) {
        for (unsigned tid = 0; tid < IwxWowMaxTid; tid++)
            pair.k_rsc[tid] = MAX(iwx_rx_max_rsc(bss, tid), le64toh(rsc->unicast[tid]));
        iwx_rx_seed_rsc(bss);
        for (unsigned kid = 0; kid < 4; kid++) {
            const auto slot = rsc->mcast_key_id_map[kid];
            if (!keys[kid].k_cipher || slot == 0xff)
                continue;
            if (slot >= nitems(rsc->multicast))
                return false;
            for (unsigned tid = 0; tid < IwxWowMaxTid; tid++)
                keys[kid].k_rsc[tid] = MAX(keys[kid].k_rsc[tid],
                    le64toh(rsc->multicast[slot][tid]));
        }
    }
    auto &queue = sc->txq[qid];
    queue.cur = queue.tail = seq[0] % queue.ring_count;
    return true;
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
    if (wowInD3 || com.sc_sx_target || com.sc_wow_resume)
        return kIOReturnBusy;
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
    const auto cmdVersion = [&](uint8_t cmd) {
        return iwx_lookup_cmd_ver(&com, 0, cmd);
    };
    const auto configVersion = cmdVersion(IWX_WOWLAN_CONFIGURATION);
    const auto infoVersion = iwx_lookup_notif_ver(&com,
        IWX_PROT_OFFLOAD_GROUP, IWX_WOWLAN_INFO_NOTIFICATION);
    if ((configVersion != 6 && configVersion != 7) ||
        (infoVersion != 1 && infoVersion != 3 && infoVersion != 5 && infoVersion != 6) ||
        cmdVersion(IWX_D3_CONFIG_CMD) != 4 || cmdVersion(IWX_PROT_OFFLOAD_CONFIG_CMD) != 4 ||
        cmdVersion(IWX_WOWLAN_TSC_RSC_PARAM) != 5 ||
        cmdVersion(IWX_WOWLAN_KEK_KCK_MATERIAL) != 4 ||
        cmdVersion(IWX_WOWLAN_PATTERNS) != 3 ||
        iwx_lookup_notif_ver(&com, IWX_PROT_OFFLOAD_GROUP, IWX_D3_END_NOTIFICATION) != 1 ||
        (infoVersion == 6 && iwx_lookup_notif_ver(&com, IWX_DATA_PATH_GROUP, IWX_RSC_NOTIF) != 1))
        return kIOReturnUnsupported;

    const uint32_t staMask = com.sc_use_mld_api ?
        com.sc_mld_active_sta_mask : 1U << IWX_STATION_ID;
    if (!staMask || (staMask & (staMask - 1)))
        return kIOReturnBusy;
    const uint32_t staId = __builtin_ctz(staMask);
    auto *link = iwx_wow_active_link(&com);
    auto *keys = link ? link->keys : ic->ic_nw_keys;
    if (ic->ic_bss->ni_rsnprotos != 0) {
        bool hasGroupKey = false;
        for (unsigned kid = 0; kid < 4; kid++) {
            if (keys[kid].k_cipher != 0) {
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

    const int generation = com.sc_generation;
    auto *bss = ic->ic_bss;
    const uint32_t association = bss->ni_assoc_gen;
    const auto current = [&] {
        return generation == com.sc_generation && ic->ic_state == IEEE80211_S_RUN &&
            ic->ic_bss == bss && bss->ni_assoc_gen == association && bss->ni_port_valid &&
            (!com.sc_use_mld_api || com.sc_mld_active_sta_mask == staMask);
    };
    if (iwx_sync_rx_queues(&com, nullptr) || !current())
        return kIOReturnError;
    const int qid = iwx_tvqm_alloc_txq(&com, 0, bss->ni_qos_txseqs[0]);
    if (qid < 0 || !current())
        return kIOReturnError;
    if (com.txq[qid].queued)
        return kIOReturnBusy;
    com.sc_wow_events = 0;
    const auto send = [&](uint32_t cmd, uint16_t len, const void *data) {
        const int result = iwx_send_cmd_pdu(&com, cmd, 0, len, data);
        return result ? result : current() ? 0 : ENXIO;
    };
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
        if (ic->ic_beacon_prot && (keys[6].k_cipher || keys[7].k_cipher))
            flags |= IwxWowHasBeaconProtection;
        if (configVersion == 7) {
            iwx_wowlan_config_cmd cmd = {};
            cmd.wakeup_filter = htole32(wakeupFilter);
            cmd.flags = flags;
            cmd.is_11n_connection =
                (ic->ic_bss->ni_flags & IEEE80211_NODE_HT) != 0;
            cmd.offloading_tid = 0;
            cmd.sta_id = staId;
            error = send(IWX_WOWLAN_CONFIGURATION, sizeof(cmd), &cmd);
        } else {
            iwx_wowlan_config_cmd_v6 cmd = {};
            cmd.wakeup_filter = htole32(wakeupFilter);
            // Firmware increments before use. net80211 stores the next 12-bit SSN.
            for (unsigned tid = 0; tid < nitems(cmd.qos_seq); tid++)
                cmd.qos_seq[tid] = htole16(((bss->ni_qos_txseqs[tid] - 1U) & 0xfff) << 4);
            cmd.flags = flags;
            cmd.is_11n_connection =
                (ic->ic_bss->ni_flags & IEEE80211_NODE_HT) != 0;
            cmd.offloading_tid = 0;
            cmd.sta_id = staId;
            error = send(IWX_WOWLAN_CONFIGURATION, sizeof(cmd), &cmd);
        }
    }
    if (error)
        goto done;

    if (bss->ni_pairwise_key.k_cipher) {
        iwx_wowlan_all_rsc_tsc_v5 rsc = {};
        memset(rsc.mcast_key_id_map, 0xff, sizeof(rsc.mcast_key_id_map));
        rsc.sta_id = htole32(staId);
        for (unsigned tid = 0; tid < 8; tid++)
            rsc.unicast[tid] = htole64(iwx_rx_max_rsc(bss, tid));
        unsigned mcastSlot = 0;
        for (unsigned kid = 0; kid < 4; kid++) {
            const auto *key = &keys[kid];
            if (!key->k_cipher || !(key->k_flags & IEEE80211_KEY_GROUP))
                continue;
            if (mcastSlot == nitems(rsc.multicast)) {
                error = EOVERFLOW;
                goto done;
            }
            for (unsigned tid = 0; tid < 8; tid++)
                rsc.multicast[mcastSlot][tid] =
                    htole64(key->k_rsc[tid]);
            rsc.mcast_key_id_map[kid] = (uint8_t)mcastSlot++;
        }
        error = send(IWX_WOWLAN_TSC_RSC_PARAM, sizeof(rsc), &rsc);
    }
    if (error)
        goto done;

    if (wowConfig.rekey.valid) {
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
        error = send(IWX_WOWLAN_KEK_KCK_MATERIAL, sizeof(cmd), &cmd);
        explicit_bzero(&cmd, sizeof(cmd));
    }
    if (error)
        goto done;

    if (wowConfig.patternCount) {
        const uint32_t count = MIN(wowConfig.patternCount,
            (uint32_t)ItlWowMaxPatterns);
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
            if (!length || length > sizeof(pattern.pattern)) {
                IOFree(cmd, size);
                error = EINVAL;
                goto done;
            }
            memset(pattern.mask, 0xff, (length + 7) / 8);
            memcpy(pattern.pattern, wowConfig.patterns[i], length);
            pattern.mask_size = (length + 7) / 8;
            pattern.pattern_size = length;
        }
        error = send(IWX_WOWLAN_PATTERNS, (uint16_t)size, cmd);
        IOFree(cmd, size);
        if (error)
            goto done;
    }

    {
        auto *offload = static_cast<iwx_proto_offload_v4 *>(IOMalloc(
            sizeof(iwx_proto_offload_v4)));
        if (!offload) {
            error = ENOMEM;
            goto done;
        }
        memset(offload, 0, sizeof(*offload));
        offload->sta_id = htole32(staId);
        if (iwx_fw_has_capa(&com, IWX_UCODE_TLV_CAPA_OFFLOAD_BTM_SUPPORT))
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
            unsigned configs = 0;
            for (ifaddr_t *cur = addresses6; cur && *cur && count < nitems(offload->targets); cur++) {
                struct sockaddr_in6 address = {};
                if (ifaddr_address(*cur,
                        reinterpret_cast<sockaddr *>(&address),
                        sizeof(address)) != 0 ||
                    address.sin6_family != AF_INET6)
                    continue;
                uint8_t dest[16];
                iwx_solicited_node_address(&address, dest);
                unsigned index = 0;
                while (index < configs && memcmp(dest, offload->ns[index].destination, sizeof(dest)))
                    index++;
                if (index == configs) {
                    if (configs == nitems(offload->ns))
                        continue;
                    memcpy(offload->ns[index].destination, dest, sizeof(dest));
                    memcpy(offload->ns[index].mac, ic->ic_myaddr, IEEE80211_ADDR_LEN);
                    configs++;
                }
                memcpy(offload->targets[count].address, &address.sin6_addr, sizeof(address.sin6_addr));
                offload->targets[count].config_number = htole32(index);
                count++;
            }
            offload->valid_ipv6 = htole32(count);
            if (count)
                offload->common.enabled = htole32(
                    le32toh(offload->common.enabled) | IwxProtoOffloadNs |
                    IwxProtoOffloadIpv6Valid);
        }
        error = send(IWX_PROT_OFFLOAD_CONFIG_CMD, sizeof(*offload), offload);
        IOFree(offload, sizeof(*offload));
    }
    if (error)
        goto done;

    if (com.txq[qid].queued || com.sc_tid_data[0].qid != qid) {
        error = EBUSY;
        goto done;
    }
    {
        iwx_d3_manager_config_cmd cmd = {};
        cmd.min_sleep_time = htole32(10 * 1000 * 1000);
        error = send(IWX_D3_CONFIG_CMD, sizeof(cmd), &cmd);
    }
    if (!error && current()) {
        IWX_SETBITS(&com, IWX_CSR_HW_IF_CONFIG_REG, IWX_CSR_HW_IF_CONFIG_REG_PERSIST_MODE);
        error = iwx_d3_handshake(true);
    }
    if (!error && !current())
        error = ENXIO;
    // Keep the retained rings only if every RSS handoff has finished.
    for (unsigned q = 1; !error && q < com.sc_rx_queues; ++q)
        if (iwx_rxq(&com, q).poll_pending)
            error = EBUSY;
    if (!error) {
        iwx_disable_interrupts(&com);
        com.sc_flags &= ~IWX_FLAG_USE_ICT;
        const uint32_t release = com.sc_device_family >= IWX_DEVICE_FAMILY_BZ ?
            IWX_CSR_GP_CNTRL_REG_FLAG_BZ_MAC_ACCESS_REQ | IWX_CSR_GP_CNTRL_REG_FLAG_MAC_INIT :
            IWX_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ | IWX_CSR_GP_CNTRL_REG_FLAG_INIT_DONE;
        IWX_CLRBITS(&com, IWX_CSR_GP_CNTRL, release);
        com.sc_wow_assoc_gen = association;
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

int ItlIwx::
iwx_d3_handshake(bool suspend)
{
    auto *sc = &com;
    if (sc->sc_device_family < IWX_DEVICE_FAMILY_AX210)
        return 0;
    if (!sc->prph_info_dma.vaddr)
        return ENXIO;

    sc->sc_wow_events &= ~IwxSxComplete;
    sc->sc_sx_target = suspend ? IwxSxD3 : IwxSxD0;
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_WRITE(sc, IWX_CSR_IPC_SLEEP_CONTROL, suspend ?
            IWX_CSR_IPC_SLEEP_CONTROL_SUSPEND : IWX_CSR_IPC_SLEEP_CONTROL_RESUME);
    } else {
        if (!iwx_nic_lock(sc)) {
            sc->sc_sx_target = 0;
            return EBUSY;
        }
        iwx_write_umac_prph(sc, IWX_UREG_DOORBELL_TO_ISR6, suspend ?
            IWX_UREG_DOORBELL_TO_ISR6_SUSPEND : IWX_UREG_DOORBELL_TO_ISR6_RESUME);
        iwx_nic_unlock(sc);
    }
    const int error = iwx_wait_notification(sc, &sc->sc_wow_events,
        IwxSxComplete, 2000);
    sc->sc_sx_target = 0;
    return error;
}

IOReturn ItlIwx::
exitD3Wowlan()
{
    if (!wowInD3)
        return kIOReturnNotReady;

    auto *sc = &com;
    const int generation = sc->sc_generation;
    auto *state = static_cast<iwx_wow_resume *>(IOMalloc(sizeof(iwx_wow_resume)));
    if (!state) {
        wowInD3 = false;
        return kIOReturnNoMemory;
    }
    memset(state, 0, sizeof(*state));
    sc->sc_wow_events = 0;
    sc->sc_wow_resume = state;
    const bool bz = sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ;
    const uint32_t request = bz ? IWX_CSR_GP_CNTRL_REG_FLAG_BZ_MAC_ACCESS_REQ :
        IWX_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ;
    const uint32_t ready = bz ? IWX_CSR_GP_CNTRL_REG_FLAG_MAC_STATUS :
        IWX_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY;
    IWX_SETBITS(sc, IWX_CSR_GP_CNTRL, request | (bz ?
        IWX_CSR_GP_CNTRL_REG_FLAG_MAC_INIT : IWX_CSR_GP_CNTRL_REG_FLAG_INIT_DONE));
    int error = 0;
    if (!iwx_poll_bit(sc, IWX_CSR_GP_CNTRL, ready, ready, 25000)) {
        error = ETIMEDOUT;
    } else {
        iwx_conf_msix_hw(sc, 0);
        if (sc->sc_msix)
            iwx_enable_interrupts(sc);
        else
            iwx_ict_reset(sc);
        IWX_CLRBITS(sc, IWX_CSR_GP_CNTRL, request);
        if (IWX_READ(sc, IWX_CSR_RESET) & IWX_CSR_RESET_REG_FLAG_NEVO_RESET)
            error = EIO;
        else
            error = iwx_d3_handshake(false);
    }
    if (!error) {
        int required = IwxWowInfo | IwxWowEnd;
        const auto *bss = sc->sc_ic.ic_bss;
        if (bss && bss->ni_pairwise_key.k_cipher &&
            iwx_lookup_notif_ver(sc, IWX_DATA_PATH_GROUP, IWX_RSC_NOTIF) == 1)
            required |= IwxWowRsc;
        error = iwx_wait_notification(sc, &sc->sc_wow_events, required, 334);
    }
    if (!error && (generation != sc->sc_generation ||
        (sc->sc_wow_events & IwxWowInvalid) || (state->endFlags & 1) ||
        !iwx_apply_wowlan_state(this, *state)))
        error = EPROTO;
    if (!error && state->expectPacket)
        error = iwx_wait_notification(sc, &sc->sc_wow_events, IwxWowPacket, 334);
    if (sc->sc_wow_resume == state) {
        sc->sc_wow_resume = nullptr;
        wowInD3 = false;
    }
    if (generation != sc->sc_generation) {
        error = ENXIO;
    } else {
        if (!error && (sc->sc_wow_events & IwxWowInvalid))
            error = EPROTO;
        sc->sc_pcitag->setProperty("ItlwmWowD3EndFlags", state->endFlags, 32);
        sc->sc_pcitag->setProperty("ItlwmWowD3EndNotificationSeen",
            (sc->sc_wow_events & IwxWowEnd) != 0);
        sc->sc_pcitag->setProperty("ItlwmWowD3State", error ? "RESTART" : "EXITED");
        sc->sc_pcitag->setProperty("ItlwmWowExitError", error, 32);
    }
    explicit_bzero(state, sizeof(*state));
    IOFree(state, sizeof(*state));
    return error ? kIOReturnError : kIOReturnSuccess;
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
iwx_send_mac_power(struct iwx_softc *sc, struct iwx_mac_power_cmd &cmd)
{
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
        return iwx_send_cmd_pdu(sc, IWX_MAC_PM_POWER_TABLE, 0,
                                sizeof(cmd_v3), &cmd_v3);
    }
    return iwx_send_cmd_pdu(sc, IWX_MAC_PM_POWER_TABLE, 0, sizeof(cmd), &cmd);
}

int ItlIwx::
iwx_power_mac_update_mode(struct iwx_softc *sc, struct iwx_node *in)
{
    int ba_enable;
    struct iwx_mac_power_cmd cmd = {};
    iwx_power_build_cmd(sc, in, &cmd);
    const int err = iwx_send_mac_power(sc, cmd);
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
