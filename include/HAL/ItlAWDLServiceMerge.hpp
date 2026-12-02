#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace ItlAWDL {
struct ServiceMerge {
    static constexpr size_t FrameMax = 1500;
    static constexpr unsigned RecordMax = 96;
    struct Peer {
        uint64_t usedAt;
        uint8_t mac[6];
        uint16_t sui, size;
        unsigned count;
        uint16_t offsets[RecordMax + 1];
        uint8_t bytes[FrameMax];
    };
    Peer peers[4];
    uint64_t clock, frames, added, resets, overflow;

    // The native RX buffer starts at the action body, after the 802.11 header.
    size_t merge(const uint8_t *mac, const uint8_t *body, size_t length,
                 size_t header, uint8_t *out, size_t capacity)
    {
        if (length < 16 || body[6] != 3)
            return 0;
        if (header > FrameMax || length > FrameMax - header) {
            ++overflow;
            return 0;
        }

        uint16_t offsets[RecordMax], sizes[RecordMax];
        uint16_t sui = 0;
        unsigned count = 0;
        bool hasSui = false;
        for (size_t offset = 16; offset < length;) {
            if (length - offset < 3)
                return 0;
            const size_t size = 3 + (body[offset + 1] | (body[offset + 2] << 8));
            if (size > length - offset)
                return 0;
            if (body[offset] == 6) {
                if (size < 8 || hasSui)
                    return 0;
                sui = body[offset + 6] | (body[offset + 7] << 8);
                hasSui = true;
            } else if (body[offset] == 2) {
                if (count == RecordMax) {
                    ++overflow;
                    return 0;
                }
                offsets[count] = offset;
                sizes[count++] = size;
            }
            offset += size;
        }
        if (!hasSui)
            return 0;

        Peer *peer = nullptr, *oldest = &peers[0];
        for (auto &entry : peers) {
            if (entry.usedAt && !memcmp(entry.mac, mac, 6)) {
                peer = &entry;
                break;
            }
            if (entry.usedAt < oldest->usedAt)
                oldest = &entry;
        }
        if (!peer)
            peer = oldest;
        if (!peer->usedAt || peer->sui != sui || memcmp(peer->mac, mac, 6)) {
            if (peer->usedAt)
                ++resets;
            peer->count = peer->size = peer->offsets[0] = 0;
            peer->sui = sui;
            memcpy(peer->mac, mac, 6);
        }
        peer->usedAt = ++clock;
        const unsigned cached = peer->count;
        const uint16_t cachedSize = peer->size;
        bool present[RecordMax] = {};
        for (unsigned i = 0; i < count; ++i) {
            unsigned j = 0;
            for (; j < peer->count; ++j) {
                if (peer->offsets[j + 1] - peer->offsets[j] == sizes[i] &&
                    !memcmp(peer->bytes + peer->offsets[j], body + offsets[i], sizes[i]))
                    break;
            }
            if (j == peer->count) {
                if (j == RecordMax || sizes[i] > FrameMax - peer->size) {
                    peer->count = cached;
                    peer->size = cachedSize;
                    ++overflow;
                    return 0;
                }
                memcpy(peer->bytes + peer->size, body + offsets[i], sizes[i]);
                peer->size += sizes[i];
                peer->offsets[++peer->count] = peer->size;
            }
            present[j] = true;
        }

        unsigned missing = 0;
        size_t merged = length;
        for (unsigned i = 0; i < cached; ++i) {
            if (!present[i]) {
                merged += peer->offsets[i + 1] - peer->offsets[i];
                ++missing;
            }
        }
        if (!missing)
            return 0;
        if (count + missing > RecordMax || merged > FrameMax - header || merged > capacity) {
            ++overflow;
            return 0;
        }
        memcpy(out, body, length);
        for (unsigned i = 0; i < cached; ++i) {
            if (present[i])
                continue;
            const size_t size = peer->offsets[i + 1] - peer->offsets[i];
            memcpy(out + length, peer->bytes + peer->offsets[i], size);
            length += size;
        }
        ++frames;
        added += missing;
        return merged;
    }
};
}
