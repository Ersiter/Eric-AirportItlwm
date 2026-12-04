//
//  ItlSap.hpp
//  AirportItlwm
//
//  Shared SoftAP contract between AirportItlwm and the Intel HALs.
//

#ifndef ItlSap_hpp
#define ItlSap_hpp

#include <IOKit/IOLib.h>
#include <sys/mbuf.h>
#include <net80211/ieee80211_var.h>

struct ieee80211com;

struct ItlSapKey {
    uint32_t cipher;
    uint16_t flags;
    uint16_t index;
    uint32_t length;
    uint64_t txSequence;
    uint64_t rxSequence;
    uint8_t address[6];
    uint8_t key[32];
    bool valid;
};

struct ItlSapConfig {
    ieee80211com *stack;
    OSObject *receiveTarget;
    bool (*receiveFrame)(OSObject *, mbuf_t);
    void (*linkChanged)(OSObject *, bool);
    void (*stationChanged)(OSObject *, const uint8_t *, bool);
    uint8_t address[6];
    uint8_t channel;
    uint32_t flags;
    uint32_t bandwidth;
    uint32_t ssidLength;
    uint32_t ieLength;
    uint32_t rsnIeLength;
    bool hidden;
    bool wpa2;
    uint16_t beaconInterval;
    uint16_t maxStations;
    uint8_t ssid[32];
    uint8_t ie[1024];
    uint8_t rsnIe[128];
    uint8_t credential[64];
    uint32_t credentialLength;
    ItlSapKey key;
};

enum ItlSapAction : uint32_t {
    ItlSapSetSsid = 1,
    ItlSapSetChannel = 2,
    ItlSapSetHidden = 3,
    ItlSapSetBeaconIe = 4,
    ItlSapSetRsnIe = 5,
    ItlSapSetBeaconInterval = 6,
    ItlSapSetMaxStations = 7,
    ItlSapSetCsa = 8,
};

struct ItlSapIeUpdate {
    uint32_t length;
    uint8_t bytes[1024];
};

struct ItlSapRsnUpdate {
    uint32_t length;
    uint8_t bytes[257];
};

struct ItlSapCsaUpdate {
    uint8_t channel;
    uint8_t count;
};

static inline bool
ItlSapChannelUsable(const struct ieee80211_channel *channel, bool larUsable)
{
    if (!channel || !channel->ic_flags)
        return false;
    if (channel->ic_flags &
        (IEEE80211_CHAN_PASSIVE | IEEE80211_CHAN_DFS | IEEE80211_CHAN_NOADHOC))
        return false;
    return larUsable;
}

static inline uint8_t
ItlSapPreferredChannel(struct ieee80211com *ic, uint8_t requested,
    bool (*channelUsable)(void *, uint8_t), void *context)
{
    if (requested &&
        ItlSapChannelUsable(&ic->ic_channels[requested],
            !channelUsable || channelUsable(context, requested)))
        return requested;
    static const uint8_t preferred[] = {1, 6, 11};
    for (uint8_t channel : preferred)
        if (ItlSapChannelUsable(&ic->ic_channels[channel],
                !channelUsable || channelUsable(context, channel)))
            return channel;
    for (unsigned channel = 1; channel <= 14; channel++)
        if (ItlSapChannelUsable(&ic->ic_channels[channel],
                !channelUsable || channelUsable(context, channel)))
            return (uint8_t)channel;
    return 0;
}

static inline uint8_t
ItlSapAllocTsf(uint32_t &bitmap, uint8_t first, uint8_t limit)
{
    for (uint8_t id = first; id < limit; id++) {
        const uint32_t bit = 1U << id;
        if (!(bitmap & bit)) {
            bitmap |= bit;
            return id;
        }
    }
    return UINT8_MAX;
}

static inline void
ItlSapFreeTsf(uint32_t &bitmap, uint8_t id, uint8_t limit)
{
    if (id < limit)
        bitmap &= ~(1U << id);
}

static inline bool
ItlSapFindTim(const uint8_t *frame, size_t length, uint32_t &offset, uint32_t &size)
{
    if (!frame || length < 36)
        return false;
    size_t cursor = 36;
    while (cursor + 2 <= length) {
        const uint8_t id = frame[cursor];
        const size_t elementLength = frame[cursor + 1];
        if (cursor + 2 + elementLength > length)
            return false;
        if (id == IEEE80211_ELEMID_TIM) {
            offset = (uint32_t)cursor;
            size = (uint32_t)(2 + elementLength);
            return true;
        }
        cursor += 2 + elementLength;
    }
    return false;
}

#ifdef AIRPORT_WCL
static inline bool
ItlSapDeliverUserEapol(struct ieee80211com *, mbuf_t packet, void *arg)
{
    auto *config = static_cast<ItlSapConfig *>(arg);
    if (config && config->receiveFrame && config->receiveTarget &&
        config->receiveFrame(config->receiveTarget, packet))
        return true;
    mbuf_freem(packet);
    return true;
}
#endif

#endif /* ItlSap_hpp */
