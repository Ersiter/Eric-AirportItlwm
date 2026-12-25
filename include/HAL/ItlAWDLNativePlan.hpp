// IWX plan and traffic registration, following ForbiddenItlwm 3caa21bcb
// (awdlCoexPickOwn and AWDLRealTime.hpp, GPL-2.0).
#pragma once

#include <string.h>
#include <HAL/ItlAWDLHome.hpp>

namespace ItlAWDL {

inline uint8_t nativeFiveGHz(const uint8_t (&plan)[16], unsigned secondary)
{
    if (isFiveGHz(secondary))
        return (uint8_t)secondary;
    uint8_t best = 0;
    unsigned most = 0;
    for (unsigned i = 0; i < 16; ++i) {
        if ((i & 7) >= 6 || !isFiveGHz(plan[i]))
            continue;
        const unsigned count = dataEntries(plan, plan[i]);
        if (count > most) {
            best = plan[i];
            most = count;
        }
    }
    return best;
}

inline bool nonSocialFiveGHz(uint8_t channel)
{
    return data5GHz(channel) && !socialBit(channel);
}

// IO80211 ends the group as "ensemble" even if registered by its camera service.
enum class RealTimeService : uint8_t { None, Sidecar, Mode, AirPlay, Group };

inline RealTimeService realTimeService(const char *name, unsigned length)
{
    using Service = RealTimeService;
    static constexpr struct {
        char name[24];
        Service service;
    } names[] = {
        {"sidecar", Service::Sidecar}, {"rtmode", Service::Mode}, {"airplay", Service::AirPlay},
        {"ensemble", Service::Group}, {"MPRemoteCamera", Service::Group}, {"RemoteCamera", Service::Group},
        {"TVRemoteCamera", Service::Group}, {"RemoteScreen", Service::Group},
        {"ContinuityRealTimeGroup", Service::Group}
    };
    while (length && !name[length - 1])
        --length;
    for (const auto &entry : names)
        if (length == strlen(entry.name) && !memcmp(name, entry.name, length))
            return entry.service;
    return Service::None;
}

// One entry per peer and service. Access is serialized by the interface command gate.
struct RealTimePeers {
    struct Entry {
        uint8_t address[6];
        RealTimeService service;
    } entries[8];

    bool apply(const uint8_t *peer, RealTimeService service, bool active)
    {
        static constexpr uint8_t zero[6] = {};
        const bool all = !memcmp(peer, zero, 6);
        if (service == RealTimeService::None || (peer[0] & 1) || (active && all))
            return false;
        Entry *free = nullptr;
        for (auto &entry : entries) {
            if (entry.service == RealTimeService::None)
                free = &entry;
            if (entry.service != service || (!all && memcmp(entry.address, peer, 6)))
                continue;
            if (active)
                return true;
            entry = {};
        }
        if (!active)
            return true;
        if (!free)
            return false;
        memcpy(free->address, peer, 6);
        free->service = service;
        return true;
    }

    bool contains(const uint8_t *peer) const
    {
        for (const auto &entry : entries)
            if (entry.service != RealTimeService::None && !memcmp(entry.address, peer, 6))
                return true;
        return false;
    }

    unsigned count(bool sidecar) const
    {
        unsigned n = 0;
        for (const auto &entry : entries)
            n += entry.service != RealTimeService::None && (entry.service == RealTimeService::Sidecar) == sidecar;
        return n;
    }
};

}
