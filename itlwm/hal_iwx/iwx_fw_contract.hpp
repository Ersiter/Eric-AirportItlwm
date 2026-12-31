#pragma once

#include <stdint.h>
#include <stddef.h>

namespace iwx_fw {

constexpr uint8_t unknown = 99;
enum class Role { Station, AWDL, SoftAP, WFD };
enum class Policy { REQUIRED, OPTIONAL, SKIP };
enum class Backend { Legacy, Mld };

struct Resources {
    unsigned stations, links, beacons;
};

struct Command {
    Backend backend;
    unsigned group, opcode;
    Policy roles[4];
    uint8_t versions[6];
};

#define FW_ROLE(backend, name, group, opcode, station, awdl, sap, wfd, ...) \
    { Backend::backend, group, opcode, { Policy::station, Policy::awdl, \
      Policy::sap, Policy::wfd }, { __VA_ARGS__ } },
#define FW_LIMIT(...)
constexpr Command commands[] = {
#include "iwx_role_fw.def"
};
#undef FW_LIMIT
#undef FW_ROLE

constexpr int profile(unsigned api)
{
    return api == 77 ? 0 : api == 89 ? 1 : api == 100 ? 2 :
           api == 107 ? 3 : api == 110 ? 4 : -1;
}

constexpr bool resourcesFit(unsigned api, Role role, Resources r)
{
    if (profile(api) < 0 || r.stations > 16 || r.links > 4)
        return false;
    const auto backend = api == 77 ? Backend::Legacy : Backend::Mld;
#define FW_ROLE(...)
#define FW_LIMIT(b, name, s, l, t) \
    if (backend == Backend::b && role == Role::name) \
        return r.stations >= s && r.links >= l && r.beacons >= t;
#include "iwx_role_fw.def"
#undef FW_LIMIT
#undef FW_ROLE
    return false;
}

constexpr bool matches(const Command &cmd, unsigned api, unsigned version)
{
    const int index = profile(api);
    if (index < 0 || (cmd.backend == Backend::Legacy) != (api == 77))
        return false;
    const auto expected = cmd.versions[index];
    if (version == expected)
        return true;
    const auto first = cmd.versions[cmd.backend == Backend::Legacy ? 0 : 1];
    return expected == first && cmd.versions[5] && version == cmd.versions[5];
}

enum class Admission { Available, Unavailable, Unsupported };

template<class Lookup>
Admission admit(unsigned api, Role role, Resources resources, Lookup lookup)
{
    if (profile(api) < 0 || !resources.stations || resources.stations > 16 ||
        resources.links > 4)
        return Admission::Unsupported;
    bool available = resourcesFit(api, role, resources);
    const auto backend = api == 77 ? Backend::Legacy : Backend::Mld;
    for (const auto &cmd : commands) {
        const auto policy = cmd.roles[static_cast<unsigned>(role)];
        if (cmd.backend != backend || policy == Policy::SKIP)
            continue;
        const unsigned version = lookup(cmd.group, cmd.opcode);
        if (matches(cmd, api, version))
            continue;
        if (version != unknown)
            return Admission::Unsupported;
        if (policy == Policy::REQUIRED)
            available = false;
    }
    return available ? Admission::Available : Admission::Unavailable;
}

constexpr bool staRemoveSupported(unsigned version)
{
    return version == unknown || version == 1;
}

inline void putLE(unsigned char *out, uint64_t value, unsigned width)
{
    for (unsigned i = 0; i < width; ++i)
        out[i] = static_cast<unsigned char>(value >> (8 * i));
}

template<class T>
bool staRemove(T &cmd, unsigned version, uint32_t station)
{
    static_assert(sizeof(T) == 4, "STA_REMOVE size");
    if (!staRemoveSupported(version))
        return false;
    putLE(reinterpret_cast<unsigned char *>(&cmd), station, 4);
    return true;
}

// Linux fw/api/datapath.h uses the same packed union for SEC_KEY v1 and v2.
// The unused part of the union, including TKIP MIC slots, must stay zero.
template<class T>
bool secKey(T &cmd, unsigned version, bool remove, uint32_t mask,
            uint32_t id, uint32_t flags, const void *key, size_t length,
            uint64_t rx, uint64_t tx)
{
    static_assert(sizeof(T) == 80, "SEC_KEY size");
    if ((version != 1 && version != 2) || (!remove && (!key || !length || length > 32)))
        return false;
    auto out = reinterpret_cast<unsigned char *>(&cmd);
    __builtin_memset(out, 0, sizeof(cmd));
    putLE(out, remove ? 3 : 1, 4);
    putLE(out + 4, mask, 4);
    putLE(out + 8, id, 4);
    putLE(out + 12, flags, 4);
    if (!remove) {
        __builtin_memcpy(out + 16, key, length);
        putLE(out + 64, rx, 8);
        putLE(out + 72, tx, 8);
    }
    return true;
}

template<class T>
size_t beacon(T &cmd, unsigned version, size_t length, bool cck,
              uint32_t link, uint32_t timOffset, uint32_t timLength)
{
    constexpr size_t header = offsetof(T, frame);
    static_assert(header == 32, "BEACON_TEMPLATE header");
    if (version < 13 || version > 15 || length > sizeof(cmd.frame) || length > 65535 - header)
        return 0;
    auto out = reinterpret_cast<unsigned char *>(&cmd);
    __builtin_memset(out, 0, header);
    putLE(out, length, 2);
    putLE(out + 2, cck ? 1U << 5 : 0, 2);
    putLE(out + 12, link, 4);
    putLE(out + 16, timOffset, 4);
    if (version == 13)
        putLE(out + 20, timLength, 4);
    return header + length;
}

} // namespace iwx_fw
