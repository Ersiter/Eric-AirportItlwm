#pragma once
#include "ItlFtm.hpp"

namespace ItlRangingApple {
constexpr uint32_t Version = 1;
constexpr size_t CapsSize = 24, EnableHeaderSize = 8, StartSize = 0x718;
constexpr size_t PeerSize = 448, StartHeaderSize = 24, AuthenticateSize = 456;
constexpr uint32_t AuthEvent = 0x54, ResultEvent = 0x55;
constexpr size_t AuthEventSize = 20;
constexpr unsigned MaxStartPeers = (StartSize - StartHeaderSize) / PeerSize;

inline uint16_t read16(const uint8_t *p)
{
    return uint16_t(p[0]) | uint16_t(p[1]) << 8;
}

inline bool validMac(const uint8_t *p)
{
    const uint8_t zero[6] = {};
    return !(p[0] & 1) && memcmp(p, zero, sizeof(zero));
}

inline bool capabilities(ItlFtm::Capabilities caps, uint8_t channel, uint32_t flags,
                         uint8_t (&out)[CapsSize])
{
    if (!ItlFtm::supported(caps))
        return false;
    memset(out, 0, sizeof(out));
    ItlFtm::write32(out, Version);
    // The 24-byte ABI has room for one apple80211_channel.
    if (channel) {
        ItlFtm::write16(out + 8, 1);
        ItlFtm::write32(out + 12, Version);
        ItlFtm::write32(out + 16, channel);
        ItlFtm::write32(out + 20, flags);
    }
    // The Apple feature word has no verified mapping for Intel Secure LTF or Toast.
    return true;
}

inline int decodeEnable(const uint8_t *bytes, size_t size, bool &enabled)
{
    if (!bytes || size < EnableHeaderSize || ItlFtm::read32(bytes) != Version ||
        ItlFtm::read32(bytes + 4) > 1)
        return EINVAL;
    enabled = ItlFtm::read32(bytes + 4) != 0;
    return 0;
}

struct Peer {
    uint16_t token, width, intervalMs, keyLength;
    uint8_t mac[6], channel, samples;
};

struct Start {
    bool enabled;
    uint32_t timeoutMs, count;
    Peer peers[MaxStartPeers];
};

inline int decodeStart(const uint8_t *bytes, size_t size, Start &out)
{
    if (!bytes || size != StartSize || ItlFtm::read32(bytes) != Version ||
        ItlFtm::read32(bytes + 4) > 1)
        return EINVAL;
    out = {};
    out.enabled = ItlFtm::read32(bytes + 4) != 0;
    out.timeoutMs = ItlFtm::read32(bytes + 8);
    out.count = ItlFtm::read32(bytes + 20);
    if (out.count > MaxStartPeers || (out.enabled && !out.count))
        return EINVAL;
    for (unsigned i = 0; i < out.count; ++i) {
        const uint8_t *record = bytes + StartHeaderSize + i * PeerSize;
        auto &peer = out.peers[i];
        if (!validMac(record + 26))
            return EINVAL;
        peer.token = read16(record + 24);
        memcpy(peer.mac, record + 26, sizeof(peer.mac));
        peer.channel = record[32];
        peer.width = read16(record + 34);
        peer.keyLength = read16(record + 104);
        peer.samples = record[106];
        peer.intervalMs = read16(record + 112);
        if (out.enabled && (!peer.channel || (peer.width != 20 && peer.width != 40 &&
            peer.width != 80) || peer.keyLength > 64 || peer.samples > 31))
            return EINVAL;
        for (unsigned j = 0; j < i; ++j)
            if (!memcmp(peer.mac, out.peers[j].mac, sizeof(peer.mac)))
                return EINVAL;
    }
    return 0;
}

inline void encodeStart(const Start &start, uint8_t *bytes)
{
    memset(bytes, 0, StartSize);
    ItlFtm::write32(bytes, Version);
    ItlFtm::write32(bytes + 4, start.enabled);
    ItlFtm::write32(bytes + 8, start.timeoutMs);
    ItlFtm::write32(bytes + 20, start.count);
    for (unsigned i = 0; i < start.count; ++i) {
        const auto &peer = start.peers[i];
        uint8_t *record = bytes + StartHeaderSize + i * PeerSize;
        ItlFtm::write16(record + 24, peer.token);
        memcpy(record + 26, peer.mac, sizeof(peer.mac));
        record[32] = peer.channel;
        ItlFtm::write16(record + 34, peer.width);
        record[106] = peer.samples;
        ItlFtm::write16(record + 112, peer.intervalMs);
    }
}

inline int decodeAuthenticate(const uint8_t *bytes, size_t size, uint8_t (&mac)[6])
{
    if (!bytes || size != AuthenticateSize || ItlFtm::read32(bytes) > Version ||
        !validMac(bytes + 34))
        return EINVAL;
    const uint32_t role = ItlFtm::read32(bytes + 4);
    const uint16_t length = read16(bytes + 112);
    if (role < 1 || role > 4 || !length || length > 64)
        return EINVAL;
    if (role <= 2) {
        if (length != 64)
            return EINVAL;
        for (unsigned i = 0; i < length; ++i) {
            const uint8_t c = bytes[48 + i];
            if ((c < '0' || c > '9') && ((c | 0x20) < 'a' || (c | 0x20) > 'f'))
                return EINVAL;
        }
    }
    memcpy(mac, bytes + 34, sizeof(mac));
    return 0;
}

inline void authFailure(const uint8_t (&mac)[6], uint8_t (&out)[AuthEventSize])
{
    memset(out, 0, sizeof(out));
    ItlFtm::write32(out, Version);
    ItlFtm::write32(out + 4, 1);
    memcpy(out + 12, mac, sizeof(mac));
}

inline void resultFailure(const Peer &peer, uint8_t (&out)[PeerSize])
{
    memset(out, 0, sizeof(out));
    ItlFtm::write16(out + 24, peer.token);
    memcpy(out + 26, peer.mac, sizeof(peer.mac));
    ItlFtm::write16(out + 426, 1);
}

struct Session {
    uint64_t serial, cookie;
    Start start;
    bool enabled, stopping;

    uint64_t begin(const Start &request)
    {
        start = request;
        if (!++serial)
            ++serial;
        return cookie = serial;
    }

    bool complete(uint64_t id, Start &request)
    {
        if (!id || cookie != id)
            return false;
        request = start;
        start = {};
        cookie = 0;
        return true;
    }

    bool matchesStop(const Start &request) const
    {
        if (!cookie)
            return false;
        if (!request.count)
            return true;
        for (unsigned i = 0; i < request.count; ++i)
            for (unsigned j = 0; j < start.count; ++j)
                if (request.peers[i].token == start.peers[j].token &&
                    !memcmp(request.peers[i].mac, start.peers[j].mac, sizeof(Peer::mac)))
                    return true;
        return false;
    }
};
}
