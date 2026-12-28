#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace ItlAWDL {

// Local MI Type 2: the name ends with the compressed _udp.local suffix.
// Its length includes the one-byte record type. Only SRV carries the port.
inline bool advertisesAsquic(const uint8_t *tlvs, size_t length, uint16_t port)
{
    static const uint8_t suffix[] = {7, '_', 'a', 's', 'q', 'u', 'i', 'c', 0xc0, 0x0b};
    while (length >= 3) {
        const uint8_t type = tlvs[0];
        const size_t size = tlvs[1] | (tlvs[2] << 8);
        if (size > length - 3)
            return false;
        const uint8_t *record = tlvs + 3;
        tlvs += size + 3;
        length -= size + 3;
        if (type != 2 || size < 2)
            continue;
        const size_t name = record[0] | (record[1] << 8);
        // One instance label, then the service suffix, SRV header and target.
        if (size < name + 13 || !record[2] || record[2] > 63 ||
            name != 1 + record[2] + sizeof(suffix) + 1 || record[name + 1] != 33 ||
            memcmp(record + name + 1 - sizeof(suffix), suffix, sizeof(suffix)))
            continue;
        const uint8_t *srv = record + name + 2;
        const size_t dataLength = srv[0] | (srv[1] << 8);
        if (dataLength == size - name - 6 &&
            ((srv[8] << 8) | srv[9]) == port)
            return true;
    }
    return false;
}

// A receiver may publish an ASQUIC service without a directed AirDrop TLV.
// Use RTLAirLink's byte window, scoped to a single peer and a socket we
// have actually transmitted from. Discovery packets alone cannot qualify.
struct BulkRx {
    static constexpr size_t Header = 14 + 40 + 8;
    static constexpr uint32_t WindowMs = 1000, Threshold = 32768, HoldMs = 3000;
    uint16_t localPort, remotePort;
    uint32_t windowMs, bytes, firstBurstMs, confirmedMs;

    static bool active(uint32_t stamp, uint32_t now)
    {
        return stamp && now - stamp < HoldMs;
    }

    void note(const uint8_t *frame, size_t length, bool rx, uint32_t now,
              const uint8_t *tlvs, size_t tlvLength)
    {
        if (length < Header || frame[12] != 0x86 || frame[13] != 0xdd ||
            (frame[14] >> 4) != 6 || frame[20] != 17)
            return;
        const uint8_t *udp = frame + Header - 8;
        const size_t udpLen = (udp[4] << 8) | udp[5];
        if (udpLen <= 8 || udpLen != length - (Header - 8) ||
            udpLen != size_t((frame[18] << 8) | frame[19]))
            return;
        const uint16_t src = (udp[0] << 8) | udp[1];
        const uint16_t dst = (udp[2] << 8) | udp[3];
        if (!src || !dst)
            return;
        if (!rx) {
            if (active(confirmedMs, now))
                return;
            if (src == localPort && dst == remotePort &&
                (now - windowMs <= WindowMs || active(firstBurstMs, now)))
                return;
            if (advertisesAsquic(tlvs, tlvLength, src))
                *this = {src, dst, now, 0, 0, 0};
            return;
        }
        if (dst != localPort || src != remotePort)
            return;
        if (!active(confirmedMs, now)) {
            if (now - windowMs > WindowMs) {
                if (!active(firstBurstMs, now))
                    return;
                windowMs = now;
                bytes = 0;
            }
            bytes += udpLen - 8;
            if (bytes < Threshold)
                return;
            // The initial QUIC exchange alone exceeded 32 KiB before ASK
            // on 25G229. Require a second qualifying window on this flow.
            if (!firstBurstMs)
                firstBurstMs = windowMs;
            if (firstBurstMs == windowMs)
                return;
        }
        confirmedMs = now;
    }
};

// A directed registration precedes acceptance. The 25G229 pre-UPLOAD
// exchange exceeded 100 KiB inbound but stayed below 32 KiB outbound.
struct TransferProgress {
    uint64_t untilUs;
    struct Window { uint32_t startMs, bytes; } tx, rx;

    bool active(uint64_t nowUs) const { return nowUs < untilUs; }

    void note(uint64_t nowUs, uint64_t holdUs, size_t length, bool received,
              bool registered, bool confirmedRx)
    {
        if (!confirmedRx && !registered)
            return;
        if (!confirmedRx && !active(nowUs)) {
            const uint32_t nowMs = uint32_t(nowUs / 1000);
            // A slow receiver may need several peer visits to reach the
            // higher threshold. Replies must not reset its measurement.
            auto &window = received ? rx : tx;
            const auto span = received ? BulkRx::HoldMs : BulkRx::WindowMs;
            if (!window.bytes || nowMs - window.startMs >= span)
                window = {nowMs, 0};
            window.bytes += uint32_t(length);
            if (window.bytes < (received ? 4 : 1) * BulkRx::Threshold)
                return;
        }
        untilUs = nowUs + holdUs;
        tx.bytes = rx.bytes = 0;
    }
};

}
