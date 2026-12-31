#pragma once
#include <stdint.h>

namespace IwmAwdlTxRate {
struct Caps {
    uint16_t txMap, rxMap;
    uint8_t antennas;
    bool vht80, sgi, txLdpc, rxLdpc, txStbc, rxStbc;

    int maximum(unsigned streams) const {
        const unsigned shift = (streams - 1) * 2;
        const unsigned tx = (txMap >> shift) & 3, rx = (rxMap >> shift) & 3;
        return !vht80 || tx == 3 || rx == 3 ? -1 : int(7 + (tx < rx ? tx : rx));
    }
    bool dynamic() const {
        return (antennas & 3) == 3 && maximum(1) >= 0 && maximum(2) >= 0;
    }
};

struct Retry {
    uint8_t streams, mcs, antennas;
    bool sgi, ldpc, stbc;
};
struct Table {
    Retry retry[16];
    unsigned mimo;
};

inline Table build(Caps c, unsigned step) {
    Table t = {};
    if (!c.dynamic()) return t; // Keep the existing safe table.
    const bool ldpc = c.txLdpc && c.rxLdpc;
    unsigned i = 0;
    const int top = c.maximum(2) - int(step);
    if (top >= 5) {
        for (int m = top; m >= 5; --m) {
            for (int n = 0; n < (m >= 8 || m == top ? 2 : 1); ++n)
                t.retry[i++] = {2, uint8_t(m), 3, c.sgi, ldpc, false};
        }
        for (int m = top < 6 ? top : 6; m >= 4; --m)
            t.retry[i++] = {2, uint8_t(m), 3, false, ldpc, false};
    }
    t.mimo = i;
    const bool stbc = c.txStbc && c.rxStbc;
    for (int m = c.maximum(1); i < 14; ++i) {
        t.retry[i] = {1, uint8_t(m), uint8_t(stbc ? 3 : 1), c.sgi && m >= 5, ldpc, stbc};
        if ((i - t.mimo) % 2 && m > 0) --m;
    }
    t.retry[14] = {0, 24, 1, false, false, false};
    t.retry[15] = {0, 6, 1, false, false, false};
    return t;
}

struct TxBaRateStepper {
    unsigned step, selected, settle, bad, good, limit;
    bool pending() const { return selected != step; }
    void reset(Caps c) {
        *this = {};
        if (c.dynamic()) {
            limit = unsigned(c.maximum(2) - 4);
            settle = 2;
        }
    }
    void applied() {
        step = selected;
        settle = 2;
        bad = good = 0;
    }
    static unsigned weight(unsigned ack) {
        return ack <= 65 ? 75 : ack >= 80 ? 100 : 75 + (ack - 65) * 25 / 15;
    }
    bool sample(unsigned sent, unsigned done, bool suppress) {
        if (!limit || !sent || done > sent || pending() || suppress) return false;
        if (settle) { --settle; return false; }
        const unsigned ack = done * 100 / sent;
        const unsigned efficiency = ack * weight(ack) / 100;
        bad = efficiency < 65 ? bad + 1 : 0;
        good = efficiency >= 80 ? good + 1 : 0;
        if (bad >= 3 && step < limit) ++selected;
        if (good >= 8 && step) --selected;
        if (bad >= 3 || good >= 8) bad = good = 0;
        return pending();
    }
};
}
