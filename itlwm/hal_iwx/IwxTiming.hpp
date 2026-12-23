/* SPDX-License-Identifier: BSD-3-Clause
 * Intel WNM measurement v1, iwlwifi fw/api/datapath.h and mld/time_sync.c.
 */
#pragma once
#include <HAL/ItlFtm.hpp>

namespace IwxTiming {
constexpr uint8_t Config = 0x04, Receive = 0x67, Confirm = 0x68;
constexpr unsigned WindowMs = 15000; // nearbyd's single-peer observation window
struct Command {
    uint8_t protocols[4], peer[6], reserved[2];
};
static_assert(sizeof(Command) == 12, "WNM time sync config v1");

inline uint64_t readTicks(const uint8_t *p)
{
    return uint64_t(ItlFtm::read32(p)) << 32 | ItlFtm::read32(p + 4);
}

struct Sample {
    uint64_t first, second; // 10 ns ticks, RX T2/T3 or TX T1/T4
    uint32_t firstError, secondError;
    bool tx, ftm;
};

struct Session {
    struct Pending {
        uint64_t at;
        uint8_t token, follow;
        bool tx, ftm;
    } pending[8];
    uint64_t deadline;
    int generation;
    uint8_t peer[6], next;
    bool active, configuring, cancel;
    uint32_t frames, matched;

    void record(const uint8_t *frame, size_t len, bool tx, const uint8_t *local,
                int gen, uint64_t now)
    {
        if (!active || gen != generation || now >= deadline || len < 38 ||
            frame[0] != 0xd0 || (frame[1] & 0xc7) || (frame[22] & 15))
            return;
        // Only unfragmented Action responses, never a request or vendor AWDL beacon.
        const bool ftm = frame[24] == 4 && frame[25] == 33;
        if (ftm ? len < 44 : (frame[24] != 11 || frame[25] != 1))
            return;
        if (memcmp(frame + (tx ? 4 : 10), peer, 6) ||
            memcmp(frame + (tx ? 10 : 4), local, 6))
            return;
        const uint8_t token = frame[26];
        for (auto &p : pending) {
            if (p.at && p.token == token && p.tx == tx) {
                p = {now, token, frame[27], tx, ftm};
                return;
            }
        }
        pending[next] = {now, token, frame[27], tx, ftm};
        next = (next + 1) % 8;
        ++frames;
    }

    bool consume(const uint8_t *p, size_t len, bool tx, int gen, uint64_t now, Sample &out)
    {
        if (!active || gen != generation || now >= deadline ||
            len < (tx ? 36u : 64u) || memcmp(peer, p, 6))
            return false;
        const uint32_t token = ItlFtm::read32(p + 8);
        for (auto &frame : pending) {
            if (!frame.at || now < frame.at || frame.tx != tx || frame.token != token ||
                (!tx && frame.follow != ItlFtm::read32(p + 12)))
                continue;
            const auto *pair = p + (tx ? 12 : 40);
            const auto first = readTicks(pair), second = readTicks(pair + 12);
            frame.at = 0;
            if (!first || second <= first)
                return false;
            out = {first, second, ItlFtm::read32(pair + 8), ItlFtm::read32(pair + 20), tx, frame.ftm};
            ++matched;
            return true;
        }
        return false;
    }
};
}
