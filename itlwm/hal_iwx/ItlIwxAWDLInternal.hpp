#ifndef ItlIwxAWDLInternal_hpp
#define ItlIwxAWDLInternal_hpp

#include "ItlIwx.hpp"

constexpr unsigned kAwdlAmsduMaxMpdu = IEEE80211_AWDL_MPDU_BASE;
unsigned iwx_awdl_peer_mpdu(const struct iwx_softc *);
constexpr uint8_t kIWXStationDisableTxCmd = 0x0d;

#define DEVNAME(_s)    ((_s)->sc_dev.dv_xname)
#define IC2IFP(_ic_) (&(_ic_)->ic_if)
#define IWX_MAX_RX_BA_SESSIONS 16
#define IWX_AWDL_LISTEN_UID 1

#define IWX_DEBUG
#ifdef IWX_DEBUG
extern int iwx_debug;
#define DPRINTFN(n, x)    do { if (iwx_debug >= (n)) XYLog x; } while (0)
#else
#define DPRINTFN(n, x)    do { ; } while (0)

#endif

inline uint8_t iwx_num_of_ant(uint8_t mask)
{
    return  !!((mask) & IWX_ANT_A) +
        !!((mask) & IWX_ANT_B) +
        !!((mask) & IWX_ANT_C);
}

inline bool iwx_awdl_listener_tx_window(const struct iwx_softc *sc, uint8_t chan)
{
    // The legacy listener can also open a window on its secondary TX context.
    return iwx_awdl_listener_active(sc) &&
        (chan == sc->sc_listener_chan ||
         (!sc->sc_use_mld_api && chan == sc->sc_ic.ic_awdl_listener_tx_chan));
}

uint64_t iwx_uptime_us();
uint8_t iwx_awdl_legacy_protection_context(struct iwx_softc *, uint8_t);
#ifdef AIRPORT_WCL
void iwx_record_diagnostic(struct iwx_softc *sc, const char *event,
    const char *function, int line, int error, uint32_t command,
    int old_state = -1, int next_state = -1,
    const struct iwx_rx_packet *response = nullptr, uint32_t raw_status = 0);
#endif
bool iwx_tx_status_is_acked(uint16_t);
bool iwx_legacy_any(const struct iwx_softc *, bool queue = false);
iwx_legacy_peer *iwx_legacy_peer_find(struct iwx_softc *, const uint8_t *address = nullptr,
    int qid = -1, int station = -1);
uint8_t iwx_awdl_peer_station(const struct iwx_softc *, const uint8_t *);
void iwx_awdl_note_dropped(struct iwx_softc *, int onlySta = -1);
void iwx_awdl_missing_ba(struct iwx_softc *, const uint8_t *, uint8_t);
bool iwx_awdl_tid_matches(bool, uint8_t, uint8_t);
inline uint8_t iwx_awdl_aux_tid(const struct iwx_softc *sc)
{
    // MVM translates the internal management slot to firmware TID 15.
    return sc->sc_use_mld_api && sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ?
        IWX_MAX_TID_COUNT : IWX_MGMT_TID;
}
void iwx_awdl_queue_identity(const struct iwx_softc *, int, uint8_t *, uint8_t *);
uint8_t iwx_phy_context_width(struct ieee80211com *, struct iwx_phy_ctxt *);
uint8_t iwx_mvm_mac80211_ac_to_ucode_ac(enum ieee80211_edca_ac);

bool iwx_awdl_legacy_ba_enabled();
bool iwx_awdl_tx_amsdu_enabled();
bool iwx_awdl_standalone_roc(const struct iwx_softc *);
#ifdef AIRPORT_WCL
bool iwx_awdl_wildcard_scan(const struct ieee80211com *);
#endif
void iwx_awdl_record_completion(struct iwx_softc *, int, int, int, int,
    const struct iwx_tx_resp *, uint16_t);
uint8_t iwx_awdl_station_channel(const struct iwx_softc *);
bool iwx_awdl_he_eligible(const struct iwx_softc *);
bool iwx_awdl_he_window_open(const struct iwx_softc *);
bool iwx_awdl_he_stuck_legacy(const struct iwx_softc *);
uint8_t iwx_awdl_share_target(struct iwx_softc *);
uint8_t iwx_awdl_go_home_channel(struct iwx_softc *);
int iwx_awdl_dump(struct ieee80211com *, char *, size_t);
int iwx_awdl_tx_ready(struct ieee80211com *, uint8_t);
bool iwx_awdl_transfer_active(const struct iwx_softc *, uint64_t);
bool iwx_awdl_can_suspend_sta(const struct iwx_softc *);
void iwx_awdl_sync_sta_data_pause(struct iwx_softc *, uint64_t);

// Shared constants across ItlIwxAWDL.cpp / ItlIwxAWDLLegacy.cpp / ItlIwxAWDLMld.cpp
static constexpr uint8_t kAwdlBssid[IEEE80211_ADDR_LEN] = { 0x00, 0x25, 0x00, 0xff, 0x94, 0x73 };
static constexpr uint16_t kAwdlGoBeaconInterval = 100;
static constexpr uint64_t kAwdlSchedSettleUS = 3000000ULL;
static constexpr unsigned kLegacyTxBaWindow = 64;
static constexpr unsigned kAwdlCoexBaTxQueuedMax = 128;
static constexpr unsigned kP2pRocWaitLimit = 64;

// Cross-TU helpers shared across ItlIwxAWDL.cpp / ItlIwxAWDLLegacy.cpp / ItlIwxAWDLMld.cpp
void iwx_awdl_cancel_sta_drain(struct iwx_softc *sc);
bool iwx_awdl_channel_allows_ibss(const struct iwx_softc *sc, uint8_t chan);
bool iwx_awdl_can_vsta(const struct iwx_softc *sc, uint8_t chan);
bool iwx_awdl_role_matches(const struct iwx_softc *sc, uint8_t chan);
bool iwx_awdl_coex_rewidth_pending(struct iwx_softc *sc);
bool iwx_awdl_ctrl_chan(const struct iwx_softc *sc, uint8_t chan);
uint32_t iwx_awdl_data_rate(struct iwx_softc *sc, uint32_t antenna, uint32_t legacy, bool twoAntennas);
bool iwx_awdl_dedicated_transfer(const ieee80211com &ic, uint64_t nowUs);
bool iwx_awdl_go_channel_usable(const struct iwx_softc *sc, uint8_t chan);
uint32_t iwx_rate_kbps(uint32_t);
uint16_t iwx_awdl_pair_center(const struct iwx_softc *, uint8_t);
bool iwx_awdl_mld_queues_busy(const struct iwx_softc *);
bool iwx_awdl_go_matches_channel(struct iwx_softc *sc, uint8_t chan);
void iwx_awdl_go_standalone_width(struct iwx_softc *sc, uint8_t chan, uint8_t &width, uint16_t &center, bool vsta = false);
void iwx_awdl_go_width(struct iwx_softc *sc, uint8_t &width, uint16_t &center, bool vsta = false);
bool iwx_awdl_has_discovered_peer(const struct ieee80211com *ic);
uint8_t iwx_awdl_listener_pick(struct iwx_softc *sc, uint8_t only = 0);
void iwx_awdl_listener_rates(struct iwx_softc *sc, uint8_t chan);
bool iwx_awdl_mld_has_peer(const struct iwx_softc *sc);
int iwx_awdl_mld_sync_promisc(struct iwx_softc *sc);
void iwx_awdl_p2p_address(const struct ieee80211com *ic, bool handle, uint8_t *address);
bool iwx_awdl_peer_addr_invalid(const struct iwx_softc *sc, const uint8_t *addr);
bool iwx_awdl_peer_idle(const struct iwx_softc *, unsigned slot, uint64_t now, bool neighbor = false);

// Ordinary AWDL data carries Apple SNAP and an eight-byte AWDL header.
// Treat encrypted, truncated or unrecognised payloads as foreground traffic.
inline bool iwx_awdl_neighbor(const ieee80211_frame *wh, size_t len)
{
    if (len < sizeof(*wh) + 16 + 40 + 24)
        return false;
    const size_t header = ieee80211_get_hdrlen(wh);
    if (len < header + 16 + 40 + 24)
        return false;
    static const uint8_t snap[] = {0xaa, 0xaa, 3, 0, 0x17, 0xf2, 8, 0, 3, 4};
    const auto *p = reinterpret_cast<const uint8_t *>(wh) + header;
    return !memcmp(p, snap, sizeof(snap)) && p[14] == 0x86 && p[15] == 0xdd &&
        (p[16] >> 4) == 6 && p[22] == 58 && (p[56] == 135 || p[56] == 136);
}

inline void iwx_awdl_peer_activity(iwx_softc *sc, uint8_t sta, uint64_t now, bool neighbor)
{
    if (sta == IWX_AWDL_PEER_STA_ID) {
        sc->sc_awdl_primary_use_us = now;
        if (!neighbor)
            sc->sc_awdl_primary_real_us = now;
    } else if (sta >= IWX_AWDL_SECONDARY_STA_ID &&
               sta < IWX_AWDL_SECONDARY_STA_ID + nitems(sc->sc_awdl_secondary)) {
        auto &peer = sc->sc_awdl_secondary[sta - IWX_AWDL_SECONDARY_STA_ID];
        peer.last_use_us = now;
        if (!neighbor)
            peer.real_us = now;
    }
}
bool iwx_awdl_reclaim_secondary(struct iwx_softc *, const struct iwx_awdl_secondary_peer *exclude);
bool iwx_awdl_peer_retry_pending(struct iwx_softc *sc);
void iwx_awdl_peer_retry_schedule(struct iwx_softc *sc, uint64_t &retryUs, int error);
void iwx_awdl_record_peer(struct ieee80211com *ic, uint8_t event, const uint8_t *addr, int err);
bool iwx_awdl_separate_lmac(struct iwx_softc *sc, uint8_t chan);
bool iwx_awdl_sta_authorized(const struct ieee80211com &ic);
bool iwx_awdl_standing_ready(const struct iwx_softc *sc);
bool iwx_awdl_want_ibss(const struct iwx_softc *sc);
bool iwx_legacy_station_matches(struct iwx_softc *sc, uint8_t chan, bool shared);
bool iwx_legacy_wide_allowed(struct iwx_softc *sc, uint8_t chan);
bool iwx_legacy_overlap_allowed(struct iwx_softc *sc, uint8_t chan);
bool iwx_legacy_needs_refit(struct iwx_softc *sc, uint8_t want);
bool iwx_legacy_handle_ready(const struct iwx_softc *sc, uint64_t now);
iwx_phy_ctxt iwx_legacy_listener_phy(struct iwx_softc *sc, uint8_t chan);
bool iwx_legacy_peers_idle(struct iwx_softc *sc);

#endif
