#pragma once
#include <stdint.h>

struct IwmAwdlAway {
    enum State : uint8_t { Home, Drain, PausePending, Paused, ResumePending, Grace };
    enum Action : uint8_t { None, Pause, Resume, Disable };
    struct Ticket {
        int generation;
        uint64_t peer;
        unsigned serial;
        Action action;
    };

    State state;
    Action submitted;
    unsigned serial;
    uint64_t graceEnd;
    bool applied, wantPause, draining, failed, rocAway;

    bool blocked() const { return draining || applied || submitted != None || failed; }
    bool ignoreBa(uint64_t now) const { return applied || submitted != None || now < graceEnd; }
    Action needed() const {
        if (failed) return Disable;
        if (submitted != None || applied == wantPause) return None;
        return wantPause ? Pause : Resume;
    }
    void refresh(uint64_t now) {
        if (submitted == Pause || needed() == Pause) state = PausePending;
        else if (submitted == Resume || needed() == Resume || failed) state = ResumePending;
        else if (applied) state = Paused;
        else if (draining) state = Drain;
        else state = now < graceEnd ? Grace : Home;
    }
    // Absolute monotonic microseconds. A missing slot cancels a prediction.
    void slot(uint64_t now, bool foreign, uint64_t start) {
        const uint64_t until = start > now ? start - now : 0;
        draining = foreign && until <= 10000;
        wantPause = foreign && until <= 5000;
        refresh(now);
    }
    uint64_t schedule(uint64_t now, unsigned home, unsigned current, unsigned next,
                      uint64_t boundary) {
        const bool away = rocAway || (current && current != home);
        const bool upcoming = next && next != home;
        slot(now, away || upcoming, away ? now : boundary);
        if (!away && upcoming && boundary > now + 10000) return boundary - 10000;
        if (!away && upcoming && boundary > now + 5000) return boundary - 5000;
        return boundary;
    }
    void roc(uint64_t now, bool foreign) {
        if (foreign || rocAway) {
            rocAway = foreign;
            slot(now, foreign, now);
        }
    }
    Ticket begin(int generation, uint64_t peer) {
        if (needed() != Pause && needed() != Resume)
            return {generation, peer, serial, None};
        submitted = needed();
        return {generation, peer, ++serial, submitted};
    }
    bool complete(Ticket t, int generation, uint64_t peer, bool ok, uint64_t now) {
        if (generation != t.generation || peer != t.peer || serial != t.serial ||
            submitted != t.action || (submitted != Pause && submitted != Resume))
            return false;
        submitted = None;
        // Even a pause timeout can mean firmware applied the flag.
        if (!ok) failed = true;
        else {
            applied = t.action == Pause;
            if (!applied) graceEnd = now + 15000;
        }
        refresh(now);
        return true;
    }
    void reset() {
        unsigned next = serial + 1;
        *this = {};
        serial = next;
    }
};
