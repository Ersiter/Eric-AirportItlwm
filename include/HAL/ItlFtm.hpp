/* SPDX-License-Identifier: BSD-3-Clause
 * Intel FTM wire semantics: Linux iwlwifi 19cc08c1, fw/api/location.h and mvm/ftm-initiator.c.
 * This is an internal ordinary FTM API, not an Apple ranging ABI or an authentication API.
 */
#ifndef ITL_FTM_HPP
#define ITL_FTM_HPP
#include "ItlFtmWire.hpp"
#include <stddef.h>
#include <string.h>
#include <sys/errno.h>

namespace ItlFtm {
constexpr unsigned MaxPeers = ItlFtmWire::IWL_TOF_MAX_APS;
constexpr uint8_t LocationGroup = 8, RangeRequest = 0, RangeAbort = 2, RangeResponse = 0xff;
struct Capabilities {
    bool initiator;
    uint8_t requestVersion, responseVersion;
    bool rttAccuracy;
};
struct Peer {
    uint8_t address[6], channel, band, widthMHz, controlPosition;
    uint8_t samples, burstsExponent;
    uint16_t period100ms;
};
struct Request {
    uint64_t cookie;
    uint8_t source[6], bssid[6], count;
    uint32_t timeoutMs;
    Peer peers[MaxPeers];
};
enum class End : uint8_t { None, Complete, Cancelled, Timeout, Restart, Failed };
struct Measurement {
    uint8_t peer[6], firmwareStatus, width, confidence, refusalSeconds;
    int8_t rssi;
    int64_t rttPs, distanceMm;
    uint32_t variance, spreadPs, deviceTimeUs;
    // Counts distinct successful firmware observations, not the FTM frames averaged by firmware.
    uint32_t observationCount;
    bool final, rttValid, confidenceValid, newObservation;
};
struct Event {
    uint64_t cookie;
    End end;
    uint8_t count;
    Measurement peers[MaxPeers];
};
using Completion = void (*)(void *, const Event &);
inline uint32_t read32(const void *p) {
    const auto *b = static_cast<const uint8_t *>(p);
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}
inline void write32(void *p, uint32_t n) {
    auto *b = static_cast<uint8_t *>(p);
    for (unsigned i = 0; i < 4; ++i) b[i] = n >> (i * 8);
}
inline void write16(void *p, uint16_t n) {
    auto *b = static_cast<uint8_t *>(p); b[0] = n; b[1] = n >> 8;
}
inline bool supported(Capabilities c) {
    return c.initiator && (c.requestVersion == 5 || c.requestVersion == 7 ||
        c.requestVersion == 13 || c.requestVersion == 14 || c.requestVersion == 15) &&
        c.responseVersion >= 5 && c.responseVersion <= 10;
}
union Command {
    ItlFtmWire::iwl_tof_range_req_cmd_v5 v5;
    ItlFtmWire::iwl_tof_range_req_cmd_v7 v7;
    ItlFtmWire::iwl_tof_range_req_cmd_v13 v13;
    ItlFtmWire::iwl_tof_range_req_cmd v14;
};
template<class C> inline void header(C &c, const Request &r, uint8_t token) {
    write32(&c.initiator_flags, (1U << 7) | (1U << 20));
    c.request_id = token; c.num_of_ap = r.count;
    memcpy(c.range_req_bssid, r.bssid, 6);
    memcpy(c.macaddr_template, r.source, 6);
    write32(&c.req_timeout_ms, r.timeoutMs);
    write32(&c.tsf_mac_id, 0xff);
}
inline int encode(Capabilities c, const Request &r, uint8_t token, Command &out, size_t &length) {
    if (!supported(c)) return ENOTSUP;
    if (!r.count || r.count > MaxPeers || !r.timeoutMs || r.timeoutMs > 0xfffff ||
        (r.source[0] & 1)) return EINVAL;
    static const uint8_t zero[6] = {};
    if (!memcmp(r.source, zero, 6)) return EINVAL;
    for (unsigned i = 0; i < r.count; ++i) {
        const auto &p = r.peers[i];
        if (!memcmp(p.address, zero, 6)) return EINVAL;
        if ((p.address[0] & 1) || !p.channel || p.band > 2 || !p.samples || p.samples > 31 ||
            p.burstsExponent > 14 || (p.widthMHz != 20 && p.widthMHz != 40 &&
            p.widthMHz != 80 && p.widthMHz != 160) || p.controlPosition > 7) return EINVAL;
        if ((p.band == 1 && (p.channel > 14 || p.widthMHz > 40)) || (p.band == 0 && p.channel <= 14)) return EINVAL;
        if (c.requestVersion < 13 && (p.band == 2 || p.widthMHz > 80)) return ENOTSUP;
        for (unsigned j = 0; j < i; ++j)
            if (!memcmp(p.address, r.peers[j].address, 6)) return EINVAL;
    }
    memset(&out, 0, sizeof(out));
    if (c.requestVersion == 5) {
        auto &v = out.v5;
        if (r.timeoutMs > 25500) return EINVAL;
        v.request_id = token; v.num_of_ap = r.count; v.req_timeout = (r.timeoutMs + 99) / 100;
        v.macaddr_random = 1;
        memcpy(v.range_req_bssid, r.bssid, 6); memcpy(v.macaddr_template, r.source, 6);
        length = sizeof(v);
    } else if (c.requestVersion == 7) { header(out.v7, r, token); length = sizeof(out.v7); }
    else if (c.requestVersion == 13) { header(out.v13, r, token); length = sizeof(out.v13); }
    else { header(out.v14, r, token); length = sizeof(out.v14); }
    for (unsigned i = 0; i < r.count; ++i) {
        const auto &p = r.peers[i];
        const uint8_t bw = p.widthMHz == 20 ? 1 : p.widthMHz == 40 ? 2 : 3;
        if (c.requestVersion == 5) {
            auto &v = out.v5.ap[i]; v.channel_num = p.channel; v.bandwidth = bw;
            v.ctrl_ch_position = p.controlPosition; memcpy(v.bssid, p.address, 6);
            v.samples_per_burst = p.samples; v.num_of_bursts = p.burstsExponent;
            write16(&v.burst_period, p.period100ms); v.asap_mode = 1;
        } else if (c.requestVersion == 7) {
            auto &v = out.v7.ap[i]; write32(&v.initiator_ap_flags, 1U << 1);
            v.channel_num = p.channel; v.bandwidth = bw; v.ctrl_ch_position = p.controlPosition;
            memcpy(v.bssid, p.address, 6); v.samples_per_burst = p.samples;
            v.num_of_bursts = p.burstsExponent; write16(&v.burst_period, p.period100ms);
        } else {
            const uint8_t format = p.widthMHz <= 40 ? 1 : p.widthMHz == 80 ? 2 : 3;
            const uint8_t width = p.widthMHz == 20 ? 0 : p.widthMHz == 40 ? 1 : p.widthMHz == 80 ? 2 : 3;
            if (c.requestVersion == 13) {
                auto &v = out.v13.ap[i]; write32(&v.initiator_ap_flags, 1U << 1);
                v.channel_num = p.channel; v.band = p.band; v.format_bw = format | (width << 4);
                v.ctrl_ch_position = p.controlPosition; memcpy(v.bssid, p.address, 6);
                v.samples_per_burst = p.samples; v.num_of_bursts = p.burstsExponent;
                v.sta_id = 0xff; v.cipher = 3; write16(&v.burst_period, p.period100ms);
            } else {
                auto &v = out.v14.ap[i]; write32(&v.initiator_ap_flags, 1U << 1);
                v.channel_num = p.channel; v.band = p.band; v.format_bw = format | (width << 4);
                v.ctrl_ch_position = p.controlPosition; memcpy(v.bssid, p.address, 6);
                v.samples_per_burst = p.samples; v.num_of_bursts = p.burstsExponent;
                v.sta_id = 0xff; v.cipher = 3; write16(&v.burst_period, p.period100ms);
            }
        }
    }
    return 0;
}
inline size_t responseEntrySize(uint8_t version) {
    using namespace ItlFtmWire;
    switch (version) {
        case 5: return sizeof(iwl_tof_range_rsp_ap_entry_ntfy_v3);
        case 6: return sizeof(iwl_tof_range_rsp_ap_entry_ntfy_v4);
        case 7: return sizeof(iwl_tof_range_rsp_ap_entry_ntfy_v5);
        case 8: case 9: return sizeof(iwl_tof_range_rsp_ap_entry_ntfy_v7);
        case 10: return sizeof(iwl_tof_range_rsp_ap_entry_ntfy);
        default: return 0;
    }
}
struct Session {
    bool active, poisoned, radioBusy;
    End ending;
    bool validResults;
    uint16_t nextToken;
    uint8_t token;
    int generation;
    uint64_t deadlineUs;
    uint32_t observations[MaxPeers], lastObservationUs[MaxPeers];
    uint8_t observedPeers;
    Request request;
    Capabilities caps;
    Completion completion;
    void *context;
    int begin(const Request &r, Capabilities c, int gen, uint64_t nowUs,
              Completion cb, void *ctx, Command &out, size_t &length) {
        if (active || poisoned || radioBusy) return EBUSY;
        if (!cb) return EINVAL;
        const int error = encode(c, r, uint8_t(nextToken), out, length);
        if (error) return error;
        // last_report or the synchronous abort fence closes the previous use of the 8-bit token.
        token = uint8_t(nextToken++); request = r; caps = c; generation = gen;
        completion = cb; context = ctx; deadlineUs = nowUs + uint64_t(r.timeoutMs) * 1000;
        memset(observations, 0, sizeof(observations));
        memset(lastObservationUs, 0, sizeof(lastObservationUs));
        observedPeers = 0;
        validResults = false; ending = End::None; active = true; return 0;
    }
    void finish(End end) {
        if (!active) return;
        const auto cb = completion; auto *ctx = context;
        Event event = {}; event.cookie = request.cookie; event.end = end;
        active = false; completion = nullptr; context = nullptr;
        cb(ctx, event);
    }
    int receive(const void *data, size_t size, int gen, Event &event) {
        if (!active || ending != End::None || generation != gen) return ENOENT;
        const auto *b = static_cast<const uint8_t *>(data);
        if (size < 4 || b[0] != token) return EINVAL;
        const unsigned count = caps.responseVersion == 5 ? b[3] : b[1];
        const size_t stride = responseEntrySize(caps.responseVersion);
        if (!stride || count > request.count || count > MaxPeers || size < 4 + count * stride) return EINVAL;
        Event parsed = {}; parsed.cookie = request.cookie; parsed.count = count;
        bool seen[MaxPeers] = {};
        uint32_t nextObservations[MaxPeers], nextTimes[MaxPeers];
        memcpy(nextObservations, observations, sizeof(observations));
        memcpy(nextTimes, lastObservationUs, sizeof(lastObservationUs));
        uint8_t nextObservedPeers = observedPeers;
        bool anyValid = false;
        for (unsigned i = 0; i < count; ++i) {
            const auto *p = b + 4 + i * stride;
            unsigned peer = 0;
            while (peer < request.count && memcmp(p, request.peers[peer].address, 6)) ++peer;
            if (peer == request.count || seen[peer]) return EINVAL;
            seen[peer] = true;
            auto &m = parsed.peers[i]; memcpy(m.peer, p, 6);
            m.firmwareStatus = p[6]; m.rttValid = p[6] == 0; anyValid |= m.rttValid; m.width = p[7]; m.rssi = int8_t(p[20]);
            m.refusalSeconds = p[23]; m.rttPs = int32_t(read32(p + 8));
            m.distanceMm = m.rttPs * 299792458LL / 2000000000LL;
            m.variance = read32(p + 12); m.spreadPs = read32(p + 16);
            m.deviceTimeUs = read32(p + (caps.responseVersion == 5 ? 32 : 24));
            const uint32_t elapsed = m.deviceTimeUs - lastObservationUs[peer];
            // Each request is shorter than half a GP2 wrap, so modular ordering rejects repeats and late reports.
            m.newObservation = m.rttValid && (!(observedPeers & (1U << peer)) ||
                (elapsed && elapsed < 0x80000000U));
            if (m.newObservation) {
                ++nextObservations[peer]; nextTimes[peer] = m.deviceTimeUs;
                nextObservedPeers |= 1U << peer;
            }
            m.observationCount = nextObservations[peer];
            // API 54 makes the accuracy byte meaningful; it is not a sample count or a PHY error.
            m.confidenceValid = m.rttValid && caps.rttAccuracy && caps.responseVersion >= 7 && p[56] <= 31;
            if (m.confidenceValid) m.confidence = p[56];
            m.final = caps.responseVersion == 5 ? b[2] != 0 : p[22] != 0;
        }
        if (b[2]) {
            parsed.end = validResults || anyValid ? End::Complete : End::Failed;
            if (caps.responseVersion == 5 && b[1])
                parsed.end = b[1] == 1 ? End::Timeout : b[1] == 4 ? End::Cancelled : End::Failed;
        }
        validResults |= anyValid;
        memcpy(observations, nextObservations, sizeof(observations));
        memcpy(lastObservationUs, nextTimes, sizeof(lastObservationUs));
        observedPeers = nextObservedPeers;
        event = parsed;
        return 0;
    }
};
struct RadioScope {
    Session &session;
    bool previous;
    explicit RadioScope(Session &s) : session(s), previous(s.radioBusy) { s.radioBusy = true; }
    ~RadioScope() { session.radioBusy = previous; }
};
}
#endif
