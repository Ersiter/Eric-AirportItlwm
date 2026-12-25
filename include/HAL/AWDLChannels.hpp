// The channels a fixed local AWDL schedule may name, and how our frames encode them. Only channels with no
// radar duty in common regulatory tables are listed; whether the firmware lets us send on one at all is
// still decided at send time from its own channel flags.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ItlAWDL {

// Data Path State (TLV 12), in the order used by the native common-channel calculation.
constexpr uint8_t kDataPathTLV = 12;
constexpr uint8_t kSocialChannels[] = {149, 44, 6};
enum : uint8_t {
    kSocial6 = 1U << 0,
    kSocial44 = 1U << 1,
    kSocial149 = 1U << 2,
    kSocialMask = kSocial6 | kSocial44 | kSocial149,
};

inline uint8_t socialBit(unsigned channel)
{
    return channel == 149 ? kSocial149 : channel == 44 ? kSocial44 :
        channel == 6 ? kSocial6 : 0;
}

inline uint16_t readChannelWord(const uint8_t *p)
{
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}

inline size_t socialMapOffset(const uint8_t *value, size_t size)
{
    constexpr uint16_t hasCountry = 1U << 8, hasMap = 1U << 9;
    if (size < sizeof(uint16_t))
        return 0;
    const uint16_t flags = readChannelWord(value);
    const size_t offset = sizeof(flags) + ((flags & hasCountry) ? 3 : 0);
    return (flags & hasMap) && size >= offset + sizeof(uint16_t) ? offset : 0;
}

inline size_t socialExtensionOffset(const uint8_t *value, size_t size, size_t map)
{
    // IO80211AWDLPeer checks the extension bit before using the map.
    constexpr uint16_t infraInfo = 1U << 0, infraAddress = 1U << 1,
        awdlAddress = 1U << 2, umi = 1U << 4, unicastOptions = 1U << 12,
        extensions = 1U << 15;
    const uint16_t flags = readChannelWord(value);
    if (!(flags & extensions))
        return 0;
    size_t offset = map + sizeof(uint16_t);
    if (flags & infraInfo)
        offset += 6 + sizeof(uint16_t);
    if (flags & infraAddress)
        offset += 6;
    if (flags & awdlAddress)
        offset += 6;
    if (flags & umi)
        offset += sizeof(uint16_t);
    if (flags & unicastOptions) {
        if (size < offset + sizeof(uint16_t))
            return 0;
        offset += sizeof(uint16_t) + readChannelWord(value + offset);
    }
    return size >= offset + sizeof(uint16_t) ? offset : 0;
}

constexpr uint16_t kSupportsSocialMap = 1U << 3;

inline uint8_t peerSocialMap(const uint8_t *value, size_t size)
{
    const size_t map = socialMapOffset(value, size);
    const size_t ext = map ? socialExtensionOffset(value, size, map) : 0;
    if (!ext || !(readChannelWord(value + ext) & kSupportsSocialMap))
        return 0;
    return readChannelWord(value + map) & kSocialMask;
}

inline uint8_t commonSocialMap(uint8_t local, uint8_t peer)
{
    return peer ? local & peer : local;
}

// ForbiddenItlwm #21/#35: distinguish the peer's infrastructure pairs
// from its AWDL channel. Keep the original sequence for timed rendezvous.
inline uint8_t peerSocialSlots(const uint8_t (&channels)[16], uint8_t (&slots)[3])
{
    uint8_t infrastructure = 0;
    slots[0] = slots[1] = slots[2] = 0;
    for (unsigned i = 0; i < 16; ++i) {
        const uint8_t channel = channels[i];
        if (channel == 6)
            ++slots[2];
        else if (i % 8 >= 6)
            infrastructure |= socialBit(channel);
        else if (channel == 149)
            ++slots[0];
        else if (channel == 44)
            ++slots[1];
    }
    const uint8_t visits = infrastructure | (slots[0] ? kSocial149 : 0) | (slots[1] ? kSocial44 : 0);
    if (infrastructure & kSocial149)
        slots[0] = 0;
    // A peer on a 44 WLAN can also run AWDL on 44 when it doesn't name 149.
    if (slots[0] && (infrastructure & kSocial44))
        slots[1] = 0;
    return visits;
}

inline uint8_t alternate5GHz(uint8_t listener, uint8_t station, uint8_t common)
{
    const uint8_t other = listener == 44 ? 149 : listener == 149 ? 44 : 0;
    return other && other != station && (socialBit(other) & common) ? other : 0;
}

// Indexed like ic_awdl_peer_channel_slots. Keep a working channel when counts tie.
inline uint8_t preferred5GHz(uint8_t common, const uint8_t *slots,
    uint8_t current, uint8_t home)
{
    uint8_t best = 0, count = 0;
    for (unsigned i = 0; i < sizeof(kSocialChannels) / sizeof(kSocialChannels[0]); ++i) {
        const uint8_t channel = kSocialChannels[i];
        if (channel == 6 || !(common & socialBit(channel)))
            continue;
        if (!best || slots[i] > count || (slots[i] == count &&
            (channel == current || (best != current && channel == home)))) {
            best = channel;
            count = slots[i];
        }
    }
    return best;
}

// A station slot can sustain an established exchange without being a
// preference. For a new exchange, follow macOS only among peer choices.
inline uint8_t peer5GHz(uint8_t common, const uint8_t *slots, uint8_t current,
    uint8_t home, uint8_t visits, uint8_t macChannel, uint8_t liveChannel)
{
    if (current == liveChannel && (common & visits & socialBit(current)))
        return current;
    // A peer's infrastructure entries count for a shared 44 rendezvous.
    // Keep a live exchange and the native channel choice ahead of this preference.
    if (home == 44 && (common & visits & kSocial44) &&
        !(macChannel == 149 && slots[0] && (common & kSocial149)))
        return 44;
    const uint8_t named = (slots[0] ? kSocial149 : 0) | (slots[1] ? kSocial44 : 0);
    uint8_t choices = common & named;
    if (!choices)
        choices = common & visits;
    if (!choices)
        choices = common;
    if (choices & socialBit(macChannel))
        return macChannel;
    return preferred5GHz(choices, slots, current, home);
}

// AC and pre-MLD AX must hear a peer's discovery window before committing
// their only data context to a 5 GHz channel the peer has not visited yet.
inline uint8_t legacyListener(uint8_t common, const uint8_t *slots, uint8_t current,
    uint8_t data, bool auxiliary, bool discovery, uint8_t visits)
{
    if (!common)
        return 0;
    if (!data)
        return 6;
    if (!(common & kSocial6) || (visits & socialBit(data)) || (data == 149 ? slots[0] : slots[1]))
        return data;
    if (slots[2])
        return 6;
    if (auxiliary)
        return data;
    if (common & socialBit(current))
        return current;
    return discovery || !(common & kSocial149) ? 6 : data;
}

inline bool isFiveGHz(unsigned ch) { return ch >= 36 && ch <= 177; }

inline bool fixedScheduleChannel(uint8_t channel) {
    if (channel >= 1 && channel <= 13) return true;
    if (channel >= 36 && channel <= 48) return channel % 4 == 0;
    if (channel >= 149 && channel <= 165) return (channel - 149) % 4 == 0;
    return false;
}

// The 20 MHz global operating class for such a channel (IEEE 802.11 Annex E, table E-4); 0 if not listed.
// A captured peer encodes channel 6 as 81, and 149 as 124.
inline uint8_t globalOperatingClass20(uint8_t channel) {
    if (!fixedScheduleChannel(channel)) return 0;
    if (channel <= 13) return 81;
    if (channel <= 48) return 115;
    if (channel <= 161) return 124;
    return 125;
}

// Flags byte of a legacy channel-sequence slot: 0x2b carries the 2.4 GHz band bit, 0x1b the 5 GHz one. An
// unavailable slot (channel 0) is 00 00, as an iPhone's own frames carry it in both its sync TLV and TLV 18 (raw
// frames, 2026-11-27 frame dump).
inline uint8_t legacySlotFlags(uint8_t channel) { return !channel ? 0 : channel <= 14 ? 0x2b : 0x1b; }

// A 16-entry schedule our TLVs can carry: entry 0 must name a fixed-schedule channel (Apple's IO80211
// updateAwdlChanSeq rejects channel 0 in entry 0 and drops the whole action frame), and every other entry
// is a fixed-schedule channel or 0 (not available).
inline bool encodableSchedule(const uint8_t *slots) {
    if (!slots || !slots[0]) return false;
    for (unsigned i = 0; i < 16; ++i)
        if (slots[i] && !fixedScheduleChannel(slots[i])) return false;
    return true;
}

}
