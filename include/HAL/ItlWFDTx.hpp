#pragma once
#include <stdint.h>
#include <stddef.h>

namespace wfd {
// Host and firmware are little-endian on the supported Intel targets.
struct PeerTx {
    struct Access {
        uint16_t minimum, maximum, txop;
        uint8_t aifs;
    } ac[4];
    uint16_t aid;
    uint8_t offered, supported, mcs, successes, failures;
    bool pending, shortSlot, probing;

    static uint16_t word(const uint8_t *p) {
        return p[0] | (uint16_t(p[1]) << 8);
    }

    static bool wmm(const uint8_t *p, unsigned n) {
        return n >= 6 && p[0] == 0 && p[1] == 0x50 && p[2] == 0xf2 &&
            p[3] == 2 && p[5] == 1;
    }

    // Raw association frames from the helper may already carry supplicant IEs.
    bool offer(uint8_t *b, uint16_t &length, size_t capacity) {
        *this = {};
        if (length < 28 || length > capacity || b[0] != 0)
            return false;
        bool ht = false, qos = false;
        uint8_t rates = 0xff;
        for (size_t i = 28; i < length; ) {
            if (length - i < 2 || b[i+1] > length - i - 2)
                return false;
            unsigned n = b[i+1];
            auto p = b + i + 2;
            if (b[i] == 45) {
                if (ht || n != 26) return false;
                ht = true;
                rates = p[3];
            } else if (b[i] == 221 && wmm(p, n)) {
                if (qos || n != 7 || p[4] != 0) return false;
                qos = true;
            }
            i += n + 2;
        }
        // One stream, HT20, long GI, MCS 0..7. No power-save delivery request.
        static const uint8_t caps[28] = {45, 26, 0x0c, 0, 0x1c, 0xff};
        static const uint8_t info[] = {221, 7, 0, 0x50, 0xf2, 2, 0, 1, 0};
        if ((ht ? 0 : sizeof(caps)) + (qos ? 0 : sizeof(info)) > capacity - length)
            return false;
        if (!ht) {
            __builtin_memcpy(b + length, caps, sizeof(caps));
            length += sizeof(caps);
        }
        if (!qos) {
            __builtin_memcpy(b + length, info, sizeof(info));
            length += sizeof(info);
        }
        offered = rates;
        pending = true;
        return true;
    }

    void response(const uint8_t *b, size_t length) {
        if (!pending || length < 30 || b[0] != 0x10 || word(b+26))
            return;
        uint16_t id = word(b+28) & 0x3fff;
        if (!id || id > 2007) return;
        const uint8_t *params = nullptr, *ht = nullptr;
        for (size_t i = 30; i < length; ) {
            if (length - i < 2 || b[i+1] > length - i - 2) return;
            unsigned n = b[i+1];
            auto p = b + i + 2;
            if (b[i] == 45) {
                if (ht || n != 26) return;
                ht = p;
            } else if (b[i] == 221 && wmm(p, n) && p[4] == 1) {
                if (params || n != 24) return;
                params = p + 8;
            }
            i += n + 2;
        }
        if (!params) return;
        unsigned seen = 0;
        for (unsigned i = 0; i < 4; ++i) {
            auto p = params + i * 4;
            unsigned index = (p[0] >> 5) & 3;
            unsigned lo = p[1] & 15, hi = p[1] >> 4;
            unsigned units = word(p+2);
            if ((seen & (1u << index)) || (p[0] & 0x80) || !(p[0] & 15) ||
                lo > hi || units > 0xffff / 32)
                return;
            seen |= 1u << index;
            ac[index] = {uint16_t((1u << lo) - 1), uint16_t((1u << hi) - 1),
                         uint16_t(units * 32), uint8_t(p[0] & 15)};
        }
        shortSlot = word(b+24) & (1u << 10);
        supported = ht ? ht[3] & offered : 0;
        // Start at MCS 3 when possible, keeping lower rates for poor links.
        for (int i = 3; i >= 0; --i)
            if (supported & (1u << i)) { mcs = i; break; }
        if (!(supported & (1u << mcs))) supported = 0;
        aid = id;
        pending = false;
    }

    bool negotiated(uint16_t id) const { return aid && aid == id; }

    template<class Command>
    void configure(Command &cmd, const uint8_t *fifo, uint32_t flags, uint32_t slot) const {
        static const uint8_t order[] = {1, 0, 2, 3};
        cmd.qos_flags = flags;
        cmd.short_slot = shortSlot ? slot : 0;
        for (unsigned i = 0; i < 4; ++i) {
            auto &q = cmd.ac[order[i]];
            q.cw_min = ac[i].minimum;
            q.cw_max = ac[i].maximum;
            q.aifsn = ac[i].aifs;
            q.edca_txop = ac[i].txop;
            q.fifos_mask = 1u << fifo[i];
        }
    }

    // Packet-count ARF. Roll back a failed probe immediately.
    void completed(bool ack) {
        if (!supported) return;
        if (ack) {
            failures = 0;
            probing = false;
            if (++successes < 10) return;
            successes = 0;
            for (int i = mcs+1; i < 8; ++i)
                if (supported & (1u << i)) { mcs = i; probing = true; break; }
        } else {
            successes = 0;
            if (!probing && ++failures < 2) return;
            failures = 0;
            probing = false;
            for (int i = mcs-1; i >= 0; --i)
                if (supported & (1u << i)) { mcs = i; break; }
        }
    }
};
}
