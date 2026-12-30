#ifndef ITL_WIFI_DISPLAY_H
#define ITL_WIFI_DISPLAY_H
#include <stddef.h>
#include <stdint.h>

/* Public Wi-Fi Alliance attributes. P2P lengths are little-endian, WFD lengths big-endian. */
static inline int itlWFDDiscovery(const uint8_t *ssid, size_t length)
{
    return length == 7 && !__builtin_memcmp(ssid, "DIRECT-", 7);
}

#ifdef __cplusplus
template <class IC>
static inline bool itlWFDProbe(const IC *ic, bool active, const uint8_t *ssid, size_t length)
{
    return ic->ic_wfd_source && active && ic->ic_wcl_scan_requested &&
        !ic->ic_wcl_join_requested && !ic->ic_awdl_transfer_busy &&
        !ic->ic_awdl_airdrop_active && itlWFDDiscovery(ssid, length);
}
#endif

static inline int itlWFDSinkGroup(const uint8_t *ssid, size_t length,
                                  const uint8_t *ies, size_t bytes)
{
    if (!ies || length < 9 || length > 32 || __builtin_memcmp(ssid, "DIRECT-", 7))
        return 0;
    int group = 0, sink = 0;
    while (bytes) {
        if (bytes < 2 || ies[1] > bytes - 2)
            return 0;
        const uint8_t *ie = ies;
        const size_t total = ie[1] + 2;
        ies += total;
        bytes -= total;
        if (ie[0] != 221 || total < 6 || ie[2] != 0x50 || ie[3] != 0x6f || ie[4] != 0x9a ||
            (ie[5] != 9 && ie[5] != 10))
            continue;
        const int p2p = ie[5] == 9;
        for (size_t off = 6; off < total;) {
            if (total - off < 3)
                return 0;
            const uint8_t *a = ie + off;
            size_t n = p2p ? (a[1] | (a[2] << 8)) : ((a[1] << 8) | a[2]);
            if (n > total - off - 3)
                return 0;
            if (p2p && a[0] == 2 && n == 2)
                group = a[4] & 1;
            if (!p2p && a[0] == 0 && n == 6)
                sink = (a[4] & 1) && (a[4] & 0x30) == 0x10;
            off += 3 + n;
        }
    }
    return group && sink;
}

static const uint8_t itlWFDSourceIE[] = {
    221, 13, 0x50, 0x6f, 0x9a, 10, 0, 0, 6, 0, 0x10, 0x1c, 0x44, 0, 50
};
static const uint8_t itlWFDProbeIE[] = {
    221, 9, 0x50, 0x6f, 0x9a, 9, 2, 2, 0, 0, 0
};
static const uint8_t itlWFDClientIE[] = {
    221, 36, 0x50, 0x6f, 0x9a, 9, 2, 2, 0, 0, 0,
    13, 24, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 1, 0, 0x50, 0xf2, 4, 0, 1, 0,
    0x10, 0x11, 0, 3, 'M', 'a', 'c'
};
#define ITL_WFD_ASSOC_BYTES (sizeof(itlWFDClientIE) + sizeof(itlWFDSourceIE))

static inline size_t itlWFDWrite(uint8_t *out, size_t space, const uint8_t *client)
{
    const size_t size = client ? sizeof(itlWFDClientIE) : sizeof(itlWFDProbeIE);
    if (space < size + sizeof(itlWFDSourceIE))
        return 0;
    __builtin_memcpy(out, client ? itlWFDClientIE : itlWFDProbeIE, size);
    if (client)
        __builtin_memcpy(out + 14, client, 6);
    __builtin_memcpy(out + size, itlWFDSourceIE, sizeof(itlWFDSourceIE));
    return size + sizeof(itlWFDSourceIE);
}
#endif
