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

inline uint32_t integerSqrt64(uint64_t x)
{
    uint64_t res = 0;
    uint64_t bit = 1ULL << 62;
    while (bit > x)
        bit >>= 2;
    while (bit != 0) {
        if (x >= res + bit) {
            x -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return uint32_t(res);
}

inline bool capabilities(ItlFtm::Capabilities caps, uint8_t channel, uint32_t flags,
                         uint8_t (&out)[CapsSize])
{
    if (!ItlFtm::supported(caps))
        return false;
    memset(out, 0, sizeof(out));
    ItlFtm::write32(out, Version);
    ItlFtm::write32(out + 4, 1);
    // The 24-byte ABI has room for one apple80211_channel.
    if (channel) {
        ItlFtm::write16(out + 8, 1);
        ItlFtm::write32(out + 12, Version);
        ItlFtm::write32(out + 16, channel);
        ItlFtm::write32(out + 20, flags);
    }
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

inline void authSuccess(const uint8_t (&mac)[6], uint8_t (&out)[AuthEventSize])
{
    memset(out, 0, sizeof(out));
    ItlFtm::write32(out, Version);
    memcpy(out + 12, mac, sizeof(mac));
}

inline void authFailure(const uint8_t (&mac)[6], uint8_t (&out)[AuthEventSize])
{
    memset(out, 0, sizeof(out));
    ItlFtm::write32(out, Version);
    ItlFtm::write32(out + 4, 1);
    memcpy(out + 12, mac, sizeof(mac));
}

struct Observation {
    int64_t rttPs;
    int16_t rssi;
};

struct PeerAccum {
    int64_t distanceMmSum;
    uint64_t varianceSum;
    uint32_t validCount;
    uint8_t detailCount;
    Observation details[8];
};

inline void resultSuccess(const Peer &peer, const PeerAccum &accum, uint8_t (&out)[PeerSize])
{
    memset(out, 0, sizeof(out));
    ItlFtm::write16(out + 24, peer.token);
    memcpy(out + 26, peer.mac, sizeof(peer.mac));
    for (unsigned k = 0; k < accum.detailCount && k < 8; ++k) {
        uint8_t *sample = out + 40 + k * 48;
        ItlFtm::write16(sample + 6, uint16_t(accum.details[k].rssi));
        ItlFtm::write16(sample + 20, 0x40);
        ItlFtm::write16(sample + 22, 0);
        ItlFtm::write32(sample + 24, uint32_t(accum.details[k].rttPs / 100));
        ItlFtm::write16(sample + 28, peer.channel);
    }
    ItlFtm::write16(out + 424, 0x40);
    ItlFtm::write16(out + 426, 0);
    const float avgMmFloat = float(accum.distanceMmSum / accum.validCount);
    memcpy(out + 428, &avgMmFloat, sizeof(avgMmFloat));
    const uint64_t varianceAvg = accum.varianceSum / accum.validCount;
    const uint64_t sdTenthsNs = integerSqrt64(varianceAvg) / 100;
    ItlFtm::write16(out + 432, uint16_t(sdTenthsNs > 65535 ? 65535 : sdTenthsNs));
    out[434] = uint8_t(accum.validCount > 255 ? 255 : accum.validCount);
    out[435] = accum.detailCount > 8 ? 8 : accum.detailCount;
}

inline void resultFailure(const Peer &peer, bool aborted, int8_t dbm, uint8_t (&out)[PeerSize])
{
    memset(out, 0, sizeof(out));
    ItlFtm::write16(out + 24, peer.token);
    memcpy(out + 26, peer.mac, sizeof(peer.mac));
    ItlFtm::write16(out + 426, aborted ? 4 : 1);
    if (dbm) {
        // A signal observation has no valid RTT. Keep the failure status and valid count zero.
        uint8_t *sample = out + 40;
        ItlFtm::write16(sample + 6, uint16_t(dbm));
        ItlFtm::write16(sample + 22, 1);
        ItlFtm::write16(sample + 28, peer.channel);
        out[435] = 1;
    }
}

struct Session {
    uint64_t serial, cookie;
    Start start;
    PeerAccum accums[MaxStartPeers];
    bool enabled, stopping;

    uint64_t begin(const Start &request)
    {
        start = request;
        memset(accums, 0, sizeof(accums));
        if (!++serial)
            ++serial;
        return cookie = serial;
    }

    void recordEvent(const ItlFtm::Event &event)
    {
        if (!cookie || event.cookie != cookie)
            return;
        for (unsigned i = 0; i < event.count && i < ItlFtm::MaxPeers; ++i) {
            const auto &m = event.peers[i];
            if (!m.newObservation || m.rttPs <= 0)
                continue;
            for (unsigned j = 0; j < start.count && j < MaxStartPeers; ++j) {
                if (!memcmp(m.peer, start.peers[j].mac, sizeof(Peer::mac))) {
                    auto &acc = accums[j];
                    acc.distanceMmSum += m.distanceMm;
                    acc.varianceSum += m.variance;
                    ++acc.validCount;
                    if (acc.detailCount < 8) {
                        acc.details[acc.detailCount++] = {m.rttPs, m.rssi};
                    }
                    break;
                }
            }
        }
    }

    bool complete(uint64_t id, Start &request, PeerAccum (&outAccums)[MaxStartPeers])
    {
        if (!id || cookie != id)
            return false;
        request = start;
        memcpy(outAccums, accums, sizeof(accums));
        start = {};
        memset(accums, 0, sizeof(accums));
        cookie = 0;
        return true;
    }

    bool complete(uint64_t id, Start &request)
    {
        PeerAccum discarded[MaxStartPeers];
        return complete(id, request, discarded);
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
