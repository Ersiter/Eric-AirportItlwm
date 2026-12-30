#pragma once
#include <stdint.h>

#define WFD_ABI 0x00050001u
#define WFD_SERVICE "ItlDisplayRadio"

enum wfd_op {
    WFD_OPEN = 1,
    WFD_TUNE,
    WFD_SELECT,
    WFD_JOIN,
    WFD_ASSOCIATED,
    WFD_SEND,
    WFD_KEY,
    WFD_RECV,
    WFD_RELEASE,
    WFD_FRAME,
    WFD_ACK
};

struct wfd_packet {
    uint32_t version;
    uint32_t op;
    uint32_t token;
    uint16_t size;
    uint8_t channel;
    uint8_t flags;
    uint8_t addr[6];
    uint16_t aid;
    uint8_t bytes[1920];
};

#ifdef __cplusplus
static_assert(sizeof(wfd_packet) == 1944, "WFD ABI");
namespace wfd {
struct Inventory {
    uint8_t occupied;
    uint8_t shared;
    uint8_t channels;
    bool conflict;
};

// The third PHY is shared with the standing listener and the soft AP.
// A borrowed PHY never changes frequency or width.
inline int allocate(const Inventory &v) {
    if (v.conflict)
        return -1;
    for (int i = 0; i < 3; ++i)
        if (v.occupied & v.shared & (1u << i))
            return i;
    if (v.channels >= 2)
        return -1;
    for (int i = 2; i >= 1; --i)
        if (!(v.occupied & (1u << i)))
            return i;
    return -1;
}
} // namespace wfd
#endif
