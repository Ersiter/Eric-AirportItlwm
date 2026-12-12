//
//  ItlAWDLRegdom.hpp
//  AirportItlwm
//
//  Which channels AWDL may name in a given regulatory domain.
//
//  This is the AWDL-only half of the regulatory handling in RTLAirLink's compat_rtw89
//  (rtw89_cfg80211.c). That driver does two separate things:
//
//    * rtw89_cfg80211_apply_5ghz_regdom_locked() sets IEEE80211_CHAN_DISABLED on the wiphy,
//      which takes the channels away from scanning and association as well;
//    * rtw89_cfg80211_awdl_5g_ok() is a gate consulted only on the AWDL paths
//      (owly_awdl_idle.inc and the awdl entries of rtw89_glue.c). It never touches the wiphy.
//
//  Only the second one is ported here. The channel list this gate filters is the one
//  IO80211AWDLPeerManager::configureValidAWDLChannels() asks the driver for, and the one
//  IO80211AWDLPeerManager::isValidChannel(apple80211_channels_info*, ...) scans to decide
//  whether AWDL may use a social channel. The STA list (APPLE80211_IOC_SUPPORTED_CHANNELS)
//  is built elsewhere and is not affected, so scanning and association keep seeing every
//  channel the firmware offers.
//

#ifndef ItlAWDLRegdom_hpp
#define ItlAWDLRegdom_hpp

#include <stddef.h>
#include <stdint.h>

namespace ItlAWDLRegdom {

inline bool alpha2In(const char *cc, const char *const *list, size_t count)
{
    if (!cc || !cc[0] || !cc[1])
        return false;
    for (size_t i = 0; i < count; i++)
        if (cc[0] == list[i][0] && cc[1] == list[i][1])
            return true;
    return false;
}

// Countries where 5 GHz U-NII-3 (5745-5825 MHz, channels 149-165) is prohibited for Wi-Fi in
// wireless-regdb: BTK/TR, TELEC/JP, MOC/IL. Same list as rtw89_cfg80211_unii3_prohibited().
inline bool unii3Prohibited(const char *cc)
{
    static const char *const list[] = { "IL", "JP", "TR" };
    return alpha2In(cc, list, sizeof(list) / sizeof(list[0]));
}

// ETSI countries with no 5720 MHz (channel 144). Same list as rtw89_cfg80211_etsi_no_ch144().
inline bool etsiNoCh144(const char *cc)
{
    static const char *const list[] = {
        "AL", "AT", "BA", "BE", "BG", "BY", "CH", "CY", "CZ", "DE", "DK", "EE", "ES", "FI",
        "FR", "GB", "GR", "HR", "HU", "IE", "IL", "IS", "IT", "LI", "LT", "LU", "LV", "ME",
        "MK", "MT", "NL", "NO", "PL", "PT", "RO", "RS", "RU", "SE", "SI", "SK", "TR", "UA",
    };
    return alpha2In(cc, list, sizeof(list) / sizeof(list[0]));
}

// The AWDL gate, as rtw89_cfg80211_awdl_5g_ok() applies it: only 5745 MHz is refused, and only
// where the domain prohibits it. Every other channel passes.
//
// CN was in this gate until 2026-12-13. It is not in either upstream list, and it was added here
// on the assumption that telling macOS 149 is unavailable would move AWDL onto 44, where the
// Intel NVM table does carry the IBSS bit. Measured on this machine, that is wrong:
//
//   * Without the CN entry macOS programs a social channel set of {6, 149} and 57.4% of the AW
//     slots we report are on 149. The radio never goes there - AWDLListenByChan stays
//     "149:0/0" and the standing interface stays "mode=ibss chan=44" - so naming 149 in the
//     schedule costs nothing. The HAL already refuses to stand on it under CN.
//   * With the CN entry the set becomes {6, 44}, and the phone stops converging. On 2026-12-12
//     it followed our sequence ("149 149 149 149 149 149 36 36 6 44 149 ..."), on 2026-12-13 it
//     sat on "149 149 149 149 149 149 149 149 6 44 149" with a single 44 slot. Common slots
//     dropped from three to two, the state machine fell back to Idle after the first transfer,
//     and awdl0 carried no IPv6 frame at all for the 44 s that the next three HELLO requests
//     were waiting in (AWDLDataTx fell from +100469 frames to +1969).
//
// So the gate keeps upstream's two tables and leaves CN alone.
inline bool awdlChannelAllowed(const char *cc, unsigned channel)
{
    if (channel != 149)
        return true;
    return !(unii3Prohibited(cc) || etsiNoCh144(cc));
}

} // namespace ItlAWDLRegdom

#endif /* ItlAWDLRegdom_hpp */
