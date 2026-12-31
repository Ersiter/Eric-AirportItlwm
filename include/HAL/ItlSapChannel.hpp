#pragma once

#include <Airport/apple80211_var.h>
#include "ItlChannelPolicy.hpp"
#include <net80211/ieee80211_var.h>

static inline uint32_t ItlSapBandwidth(uint32_t flags)
{
    if (flags & APPLE80211_C_FLAG_160MHZ)
        return 160;
    if (flags & APPLE80211_C_FLAG_80MHZ)
        return 80;
    return flags & APPLE80211_C_FLAG_40MHZ ? 40 : 20;
}

static inline bool ItlSapValidRequest(const apple80211_channel &channel)
{
    if (channel.channel > IEEE80211_CHAN_MAX || (channel.flags & APPLE80211_C_FLAG_6GHZ))
        return false;
    if (!channel.channel)
        return true;
    const auto band = channel.flags & (APPLE80211_C_FLAG_2GHZ | APPLE80211_C_FLAG_5GHZ);
    return !band || (band & (channel.channel <= 14 ? APPLE80211_C_FLAG_2GHZ : APPLE80211_C_FLAG_5GHZ));
}

static inline uint8_t ItlSapPreferredChannel(ieee80211com *ic, uint8_t requested,
    bool allow5GHz, uint32_t flags,
    ItlChannelPolicy::Role role = ItlChannelPolicy::Role::SoftAP)
{
    const auto band = flags & (APPLE80211_C_FLAG_2GHZ | APPLE80211_C_FLAG_5GHZ);
    const auto usable = [&](unsigned index) {
        const auto &channel = ic->ic_channels[index];
        ItlChannelPolicy::ChannelInput input{index};
        input.valid = ieee80211_channel_allows_ap(&channel);
        input.passive = channel.ic_flags & IEEE80211_CHAN_PASSIVE;
        input.apOnly = channel.ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY;
        const bool five = IEEE80211_IS_CHAN_5GHZ(&channel);
        if (!ItlChannelPolicy::evaluate(input, {role, !five || allow5GHz}).allowed)
            return false;
        if (five)
            return requested || band != APPLE80211_C_FLAG_2GHZ;
        return IEEE80211_IS_CHAN_2GHZ(&channel) && (requested || band != APPLE80211_C_FLAG_5GHZ);
    };
    if (requested)
        return usable(requested) ? requested : 0;
    // Sharing an allowed primary avoids a second PHY when Wi-Fi is the uplink.
    if (ic->ic_state == IEEE80211_S_RUN && ic->ic_bss && ic->ic_bss->ni_chan &&
        ic->ic_bss->ni_chan != IEEE80211_CHAN_ANYC) {
        const auto home = ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan);
        if (usable(home))
            return home;
    }
    static constexpr uint8_t preferred[] = {1, 6, 11};
    for (auto channel : preferred)
        if (usable(channel))
            return channel;
    for (unsigned index = 1; index <= IEEE80211_CHAN_MAX; ++index)
        if (usable(index))
            return index;
    return 0;
}
