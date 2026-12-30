#pragma once
#include <HAL/ItlWiFiDisplay.h>
#include <net80211/ieee80211_var.h>

#ifndef AIRPORT_WCL
// Sonoma's cache scan has no WCL request object. Preserve a directed request
// through completion, including the second (5 GHz) IWN firmware command.
static inline int itlWFDCacheScan(ieee80211com *ic, const uint8_t *ssid, size_t length)
{
    if (!ic->ic_wfd_source || !itlWFDDiscovery(ssid, length))
        return ieee80211_begin_cache_bgscan(&ic->ic_ac.ac_if);
    if (ic->ic_wcl_scan_requested || (ic->ic_flags & IEEE80211_F_BGSCAN))
        return EBUSY;
    memcpy(ic->ic_wcl_scan_ssid, ssid, length);
    ic->ic_wcl_scan_ssid_length = length;
    ic->ic_wcl_scan_requested = true;
    int err = ieee80211_begin_cache_bgscan(&ic->ic_ac.ac_if);
    if (err) {
        ic->ic_wcl_scan_requested = false;
        ic->ic_wcl_scan_ssid_length = 0;
    }
    return err;
}
#endif
