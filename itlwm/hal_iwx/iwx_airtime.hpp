#pragma once
#include "iwx_airtime_arbiter.hpp"

#ifdef AIRPORT_WCL
#include "ItlIwxAWDLInternal.hpp"

namespace iwx_airtime {
inline ScanPhase phase(const iwx_softc *sc)
{
    return scanPhase(sc->sc_ic.ic_wcl_scan_requested,
        sc->sc_scan_active || (sc->sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN)),
        sc->sc_flags & IWX_FLAG_SCAN_ABORTING);
}

inline void clearRequest(iwx_softc *sc)
{
    sc->sc_airtime_request_us = 0;
    sc->sc_airtime_discovery_us = 0;
    __atomic_store_n(&sc->sc_awdl_scan_resume_us, 0, __ATOMIC_RELAXED);
}

inline void track(iwx_softc *sc, uint64_t now)
{
    if (sc->sc_airtime_generation != sc->sc_generation) {
        clearRequest(sc);
        sc->sc_airtime_generation = sc->sc_generation;
    }
    sc->sc_airtime_request_us = firstRequest(sc->sc_airtime_request_us, phase(sc), now);
}

inline AirtimeDecision radio(iwx_softc *sc, Work work, uint64_t now)
{
    if (work == Work::Cleanup) {
        AirtimeSnapshot state{};
        state.phase = phase(sc);
        return decide(state, {work, false}, now);
    }
    auto &ic = sc->sc_ic;
    const bool wildcard = !ic.ic_wcl_scan_requested || iwx_awdl_wildcard_scan(&ic);
    const bool join = ic.ic_wcl_join_requested &&
        (ic.ic_wcl_scan_ssid_length || sc->ns_nstate != IEEE80211_S_RUN ||
         !iwx_awdl_sta_authorized(ic));
    const bool offline = ic.ic_state == IEEE80211_S_SCAN && iwx_awdl_standalone_roc(sc);
    const bool discovery = offline && ic.ic_awdl_want_data &&
        (!ic.ic_wcl_scan_requested || (wildcard && (ic.ic_awdl_peer_cycle_tu || sc->sc_use_mld_api)));
    const bool current = sc->sc_airtime_generation == sc->sc_generation;
    const bool beaconActive = sc->sc_sap.active;
    bool beaconExclusive = sc->sc_sap.stack && !beaconActive;
#ifdef ITL_WFD_IWX
    beaconExclusive = beaconExclusive || static_cast<ItlIwx *>(sc->sc_dev.hal)->wfdReserved(&ic);
#endif
    AirtimeSnapshot snapshot = {
        phase(sc),
        !!(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR | IWX_FLAG_RFKILL)),
        join || ic.ic_state == IEEE80211_S_AUTH || ic.ic_state == IEEE80211_S_ASSOC,
        beaconExclusive, beaconActive,
        iwx_awdl_transfer_active(sc, now), discovery,
        current ? sc->sc_airtime_discovery_us : 0,
        current && sc->sc_airtime_request_us ? sc->sc_airtime_request_us : now
    };
    if (work == Work::Listen && snapshot.transfer)
        work = Work::Transfer;
    return decide(snapshot, {work, wildcard}, now);
}

inline void wake(iwx_softc *sc, uint64_t deadline)
{
    __atomic_store_n(&sc->sc_awdl_scan_resume_us, deadline, __ATOMIC_RELAXED);
    IC2IFP(&sc->sc_ic)->if_timer = 1;
}

inline void reevaluate(iwx_softc *sc)
{
    if (sc->sc_airtime_generation != sc->sc_generation || !sc->sc_airtime_request_us ||
        phase(sc) != ScanPhase::WclPendingDeferred ||
        sc->sc_ic.ic_state != IEEE80211_S_SCAN || sc->ns_nstate != IEEE80211_S_SCAN)
        return;
    const auto now = iwx_uptime_us();
    const auto choice = radio(sc, Work::UserScan, now);
    if (choice.action != Action::RejectBusy)
        wake(sc, choice.action == Action::DeferUntil ? choice.deadlineUs : now);
}
} // namespace iwx_airtime
#endif
