#ifndef ItlIwxAWDLInternal_hpp
#define ItlIwxAWDLInternal_hpp

#include "ItlIwx.hpp"

// ForbiddenItlwm uses a single unfragmented session on the legacy P2P device.
inline uint32_t iwx_awdl_discovery_config(const struct iwx_softc *sc)
{
    return sc->sc_use_mld_api ? IWX_SESSION_PROTECT_CONF_P2P_DEVICE_DISCOV :
        IWX_SESSION_PROTECT_CONF_P2P_GO_NEGOTIATION;
}

constexpr unsigned kAwdlAmsduMaxMpdu = 3839;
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
void iwx_schedule_recovery(struct iwx_softc *, const char *, int);
bool iwx_tx_status_is_acked(uint16_t);
bool iwx_legacy_any(const struct iwx_softc *, bool queue = false);
iwx_legacy_peer *iwx_legacy_peer_find(struct iwx_softc *, const uint8_t *address = nullptr,
    int qid = -1, int station = -1);
uint8_t iwx_awdl_peer_station(const struct iwx_softc *, const uint8_t *);
void iwx_awdl_delba_complete(struct iwx_softc *, uint32_t, bool);
void iwx_awdl_missing_ba(struct iwx_softc *, const uint8_t *, uint8_t);
bool iwx_awdl_tid_matches(bool, uint8_t, uint8_t);
void iwx_awdl_queue_identity(const struct iwx_softc *, int, uint8_t *, uint8_t *);
uint8_t iwx_phy_context_width(struct ieee80211com *, struct iwx_phy_ctxt *);
uint8_t iwx_mvm_mac80211_ac_to_ucode_ac(enum ieee80211_edca_ac);

bool iwx_awdl_legacy_ba_enabled();
bool iwx_awdl_tx_amsdu_enabled();
bool iwx_awdl_standalone_roc(const struct iwx_softc *);
void iwx_awdl_record_completion(struct iwx_softc *, int, int, int, int,
    const struct iwx_tx_resp *, uint16_t);
uint8_t iwx_awdl_go_home_channel(struct iwx_softc *);
int iwx_awdl_dump(struct ieee80211com *, char *, size_t);
int iwx_awdl_tx_ready(struct ieee80211com *, uint8_t);
bool iwx_awdl_transfer_active(const struct iwx_softc *, uint64_t);
void iwx_awdl_sync_sta_data_pause(struct iwx_softc *, uint64_t);

#endif
