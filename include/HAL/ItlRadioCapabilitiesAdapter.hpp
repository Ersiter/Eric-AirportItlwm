#pragma once
#include "ItlRadioCapabilities.hpp"

namespace ItlRadio {
inline bool hasListener(const ieee80211com *ic)
{
    return ic->ic_awdl_listen != nullptr;
}

#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0 && defined(ITL_AWDL_TARGET)
inline Capabilities snapshot(ItlHalService *hal, bool awdlEnabled,
                             bool magicSupported, bool magicEnabled)
{
    auto *ic = hal->get80211Controller();
    Inputs i{};
    i.scan = ic->ic_bgscan_start;
    i.abortScan = ic->ic_scan_abort;
    i.restart = ic->ic_wcl_scan_restart_supported;
    i.listen = hasListener(ic);
    i.transmit = ic->ic_awdl_tx;
    i.standing = ic->ic_awdl_listen_home || ic->ic_awdl_home_chan;
    i.softAP = hal->supportsSoftAP();
    i.ftm = hal->ftmCapabilities().initiator;
    i.wow = hal->supportsWowlan();
    i.wakeEnabled = magicSupported && (magicEnabled || hal->getWowEnabled()) &&
        ic->ic_state == IEEE80211_S_RUN && ic->ic_bss && ic->ic_bss->ni_port_valid;
    i.running = ic->ic_ac.ac_if.if_flags & IFF_RUNNING;
    i.station = ic->ic_opmode == IEEE80211_M_STA;
    i.associated = ic->ic_state == IEEE80211_S_RUN;
    i.awdlEnabled = awdlEnabled;
    bool scanning = false, listening = false, standing = false, display = false;
    bool regulatoryReady = true;
    if (auto *x = OSDynamicCast(ItlIwx, hal)) {
        const auto &sc = x->com;
        i.profile = sc.sc_use_mld_api ? Profile::IwxMld : Profile::IwxLegacy;
        i.bands.band6GHz = sc.sc_uhb_supported;
        if (sc.sc_uhb_supported && sc.sc_uhb_320_supported)
            i.bands.maxWidthMhz = 320;
        i.running &= !(sc.sc_flags & IWX_FLAG_RFKILL) && sc.sc_driver_ready;
        regulatoryReady = !sc.sc_nvm.lar_enabled || sc.sc_mcc_profile_synced;
        scanning = sc.sc_flags & (IWX_FLAG_SCANNING | IWX_FLAG_BGSCAN);
        if (sc.sc_flags & IWX_FLAG_SCAN_ABORTING) i.runningFeatures |= ScanAbort;
        standing = iwx_awdl_listener_is_up(&sc);
        listening = iwx_awdl_window_active(&sc);
        if (sc.sc_sap.active) i.runningFeatures |= SoftAP;
        if (sc.sc_ftm.active) i.runningFeatures |= FTM;
        i.wfd = (sc.sc_capaflags & IWX_UCODE_TLV_FLAGS_P2P) &&
            (sc.sc_use_mld_api || sc.sc_device_family == IWX_DEVICE_FAMILY_22000 ||
             sc.sc_device_family == IWX_DEVICE_FAMILY_AX210);
        i.displayAttached = x->displayRadio;
        display = x->wfdReserved();
    } else if (auto *m = OSDynamicCast(ItlIwm, hal)) {
        const auto &sc = m->com;
        i.profile = Profile::Iwm;
        i.running &= !(sc.sc_flags & IWM_FLAG_RFKILL);
        scanning = sc.sc_flags & (IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN);
        standing = sc.sc_awdl_listener_up;
        listening = sc.sc_awdl_listener_active || sc.sc_awdl_roc.busy();
        if (sc.sc_sap.active) i.runningFeatures |= SoftAP;
        if (sc.sc_ftm.active) i.runningFeatures |= FTM;
        i.wfd = (sc.sc_capaflags & IWM_UCODE_TLV_FLAGS_P2P) &&
            isset(sc.sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT);
        i.displayAttached = m->displayRadio;
        display = m->wfdReserved();
    } else if (auto *n = OSDynamicCast(ItlIwn, hal)) {
        const auto &sc = n->com;
        i.profile = Profile::Iwn;
        scanning = sc.sc_flags & (IWN_FLAG_SCANNING | IWN_FLAG_BGSCAN);
        i.wfd = sc.cmdqid == IWN_PAN_CMD_QUEUE && sc.pan_sku;
        i.displayAttached = n->displayRadio;
        display = n->wfdReserved();
        standing = sc.pan_configured && !n->displayPAN;
        i.awdlEnabled &= !sc.pan_cleanup_failed && i.associated && ic->ic_bss &&
            ic->ic_bss->ni_chan == &ic->ic_channels[6];
    } else {
        return {};
    }
    i.displayAttached &= ic->ic_wfd_source;
    if (display) i.runningFeatures |= WFD;
    if (hal->wowlanEntered()) i.runningFeatures |= WoWLAN;
    if (scanning) i.runningFeatures |= Scan;
    if (ic->ic_wcl_scan_restart) i.runningFeatures |= ScanRestart;
    if (standing) i.runningFeatures |= AwdlStanding;
    if (standing || listening) i.runningFeatures |= AwdlListen;
    if (ic->ic_awdl_transfer_busy) i.runningFeatures |= AwdlData;

    for (unsigned ch = 1; ch < sizeof(ic->ic_channels) / sizeof(ic->ic_channels[0]); ++ch) {
        const auto *c = &ic->ic_channels[ch];
        if (!c->ic_freq) continue;
        i.bands.band2GHz |= IEEE80211_IS_CHAN_2GHZ(c);
        i.bands.band5GHz |= IEEE80211_IS_CHAN_5GHZ(c);
        i.bands.band6GHz |= IEEE80211_IS_CHAN_6GHZ(c);
        const unsigned width = IEEE80211_IS_CHAN_VHT160(c) ? 160 :
            IEEE80211_IS_CHAN_VHT80(c) ? 80 :
            IEEE80211_IS_CHAN_HT40(c) || IEEE80211_IS_CHAN_VHT40(c) ? 40 : 20;
        if (width > i.bands.maxWidthMhz) i.bands.maxWidthMhz = width;
        if (!isset(ic->ic_chan_active, ch)) continue;
        i.scanChannel = true;
        if (!regulatoryReady) continue;
        if (((ch == 6 && IEEE80211_IS_CHAN_2GHZ(c)) ||
             ((ch == 44 || ch == 149) && IEEE80211_IS_CHAN_5GHZ(c))) &&
            !(c->ic_flags & (IEEE80211_CHAN_PASSIVE | IEEE80211_CHAN_NOADHOC)) &&
            (i.profile != Profile::Iwn || ch == 6))
            i.socialChannel = true;
        if (i.softAP && !i.apChannel && ieee80211_channel_allows_ap(c))
            i.apChannel = hal->supportsSoftAPChannel(static_cast<uint8_t>(ch));
    }
    return derive(i);
}
#endif
} // namespace ItlRadio
