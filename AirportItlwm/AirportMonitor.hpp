#pragma once

// Both Apple controller ABIs carry the physical channel number, including
// overlapping numbers in 2.4 and 6 GHz. Keep this conversion outside the HAL.
static inline IOReturn
airportTuneMonitor(ItlHalService *hal, const struct apple80211_channel_data *data)
{
    if (!hal)
        return kIOReturnNotReady;
    if (!data || !data->channel.channel)
        return kIOReturnBadArgument;
    const uint32_t flags = data->channel.flags;
    const uint32_t bands = flags & (APPLE80211_C_FLAG_2GHZ | APPLE80211_C_FLAG_5GHZ |
        APPLE80211_C_FLAG_6GHZ);
    if (bands & (bands - 1))
        return kIOReturnBadArgument;
    const unsigned number = data->channel.channel;
    const uint32_t band = bands == APPLE80211_C_FLAG_6GHZ ? IEEE80211_CHAN_6GHZ :
        bands == APPLE80211_C_FLAG_5GHZ ? IEEE80211_CHAN_5GHZ :
        bands == APPLE80211_C_FLAG_2GHZ || number <= 14 ? IEEE80211_CHAN_2GHZ :
        IEEE80211_CHAN_5GHZ;
    unsigned width;
    switch (flags & (APPLE80211_C_FLAG_10MHZ | APPLE80211_C_FLAG_20MHZ |
        APPLE80211_C_FLAG_40MHZ | APPLE80211_C_FLAG_80MHZ | APPLE80211_C_FLAG_160MHZ |
        APPLE80211_C_FLAG_320MHZ)) {
    case 0: width = 0; break;
    case APPLE80211_C_FLAG_20MHZ: width = 20; break;
    case APPLE80211_C_FLAG_40MHZ: width = 40; break;
    case APPLE80211_C_FLAG_80MHZ: width = 80; break;
    case APPLE80211_C_FLAG_160MHZ: width = 160; break;
    case APPLE80211_C_FLAG_320MHZ: width = 320; break;
    default: return kIOReturnBadArgument;
    }
    return hal->tuneRadioMonitor(number, band, width, (flags & APPLE80211_C_FLAG_EXT_ABV) != 0);
}
