#pragma once
#include <stdint.h>
#include <stddef.h>

namespace IwxMld {
enum class Role : uint8_t { Station, AwdlListener, AwdlGo, AwdlVsta, AwdlRoc, SoftAp, Wfd };
enum class ResourceState : uint8_t { Free, Reserved, Present, Retiring, Uncertain };
enum class Result : uint8_t { Ok, InvalidId, NoSpace, Conflict, Busy, Stale, WrongOwner, HasDependents, Uncertain };
enum class Kind : uint8_t { Mac, Link, Phy, Sta, Txq, Ba, Lease };
enum class Direction : uint8_t { Rx, Tx };
enum class Op : uint8_t { Reserve, Lookup, Bind, Borrow, Release, Mask, Validate, Observe };

template<Kind K> struct Handle {
    uint32_t epoch, serial;
    uint16_t id;
};
using MacHandle = Handle<Kind::Mac>;
using LinkHandle = Handle<Kind::Link>;
using PhyHandle = Handle<Kind::Phy>;
using StaHandle = Handle<Kind::Sta>;
using TxqHandle = Handle<Kind::Txq>;
using BaHandle = Handle<Kind::Ba>;
using Lease = Handle<Kind::Lease>;
struct PhyReleaseSet {
    PhyHandle phy;
    LinkHandle links[32];
    uint32_t mask;
};

struct Claim {
    Role owner;
    MacHandle mac;
    LinkHandle link;
    PhyHandle phy;
    Lease lease;
    StaHandle sta[2];
    bool own;
};

struct Entry {
    uint32_t serial;
    Role owner;
    ResourceState state;
};
struct MacEntry : Entry {};
struct LinkEntry : Entry {
    MacHandle mac;
    PhyHandle phy;
    bool active;
};
struct PhyEntry : Entry {
    uint32_t bindings;
    bool exclusive;
};
struct LeaseEntry : Entry { PhyHandle phy; };
struct StaEntry : Entry {
    LinkHandle link;
    uint32_t keys;
};
struct TxqEntry : Entry {
    uint32_t staMask, pendingStaMask;
    uint8_t tid;
};
struct BaEntry : TxqEntry { Direction direction; };

// The caller supplies compensations for successfully completed operations only.
// Keep a failed undo on top so its parents remain pinned.
template<class Step, size_t Capacity> struct Transaction {
    Step steps[Capacity];
    size_t count;
    bool full() const { return count == Capacity; }
    Result push(Step step) {
        if (full()) return Result::NoSpace;
        steps[count++] = step;
        return Result::Ok;
    }
    template<class Undo> Result rollback(Undo undo) {
        while (count) {
            Result r = undo(steps[count - 1]);
            if (r != Result::Ok) return r;
            --count;
        }
        return Result::Ok;
    }
};

struct Resources {
    using State = ResourceState;
    uint32_t epoch, sequence, conflictCount, uncertainMask;
    Op lastConflictOp;
    Result lastConflictResult;
    unsigned maxMacs, maxLinks, maxPhys, maxStas;
    bool running;
    MacEntry macs[8];
    LinkEntry links[32];
    PhyEntry phys[8];
    StaEntry stas[32];
    TxqEntry txqs[512];
    BaEntry bas[64];
    LeaseEntry leases[16];
    Role conflictOwner;
    ResourceState conflictState;
    Lease roc;
    PhyReleaseSet refit;
    Result beginRoc(Lease &out) {
        if (!running) return fail(Op::Borrow, Result::Stale);
        if (roc.serial) return fail(Op::Borrow, Result::Busy);
        if (sequence == UINT32_MAX) return fail(Op::Borrow, Result::NoSpace);
        // AUX ROC selects its own channel in the command. It has no PHY context ID.
        out = roc = Lease{epoch, ++sequence, UINT16_MAX};
        return Result::Ok;
    }
    Result endRoc(Lease h) {
        if (!running || !h.serial || h.serial != roc.serial || h.epoch != epoch || h.id != roc.id)
            return fail(Op::Borrow, Result::Stale);
        roc = {};
        return Result::Ok;
    }
    template<class Remove> int drainStation(Remove remove) {
        for (unsigned i = 0; i < maxPhys; ++i) {
            auto h = current<PhyHandle>(i);
            if (!ready(h, Role::Station)) continue;
            int err = remove(i);
            if (err) markUncertain(h, Role::Station);
            else confirmRelease(h, Role::Station);
            if (err) return err;
        }
        return 0;
    }
    Claim sap;
    Result takeOver(Claim &c) {
        if (!matches(c) || c.own || check(c.phy, Role::Station) != Result::Ok)
            return fail(Op::Bind, Result::Conflict);
        auto &p = *slot(c.phy);
        if (p.bindings != bit(c.link.id)) return fail(Op::Bind, Result::Busy);
        for (auto &l : leases)
            if (l.phy.serial == c.phy.serial && l.serial != c.lease.serial)
                return fail(Op::Bind, Result::Busy);
        Result r = returnPhy(c.lease, c.owner);
        if (r != Result::Ok) return r;
        p.owner = c.owner;
        p.exclusive = true;
        c.lease = {};
        c.own = true;
        return Result::Ok;
    }
    Result moveToDedicated(Claim &c, PhyHandle next) {
        if (!matches(c) || c.own || check(next, c.owner) != Result::Ok)
            return fail(Op::Bind, Result::Conflict);
        bool active = slot(c.link)->active;
        activate(c.link, c.owner, false);
        Result r = unbindLink(c.link, c.owner);
        if (r != Result::Ok) return r;
        r = bindLink(c.link, c.owner, next);
        if (r != Result::Ok) return r;
        returnPhy(c.lease, c.owner);
        c.lease = {};
        c.phy = next;
        c.own = true;
        return activate(c.link, c.owner, active);
    }

    template<class T, size_t N> static unsigned limit(T (&)[N], unsigned n) {
        return n < N ? n : N;
    }
    void beginEpoch(uint32_t gen, unsigned m, unsigned l, unsigned p, unsigned s) {
        const uint32_t previous = sequence;
        __builtin_memset(this, 0, sizeof(*this));
        sequence = previous;
        epoch = gen;
        running = true;
        maxMacs = limit(macs, m);
        maxLinks = limit(links, l);
        maxPhys = limit(phys, p);
        maxStas = limit(stas, s);
    }
    void endEpoch() { running = false; }
    Result fail(Op op, Result r) {
        ++conflictCount;
        lastConflictOp = op;
        lastConflictResult = r;
        return r;
    }
    static uint32_t bit(unsigned id) { return id < 32 ? uint32_t(1) << id : 0; }
    MacEntry *slot(MacHandle h) { return h.id < maxMacs ? &macs[h.id] : nullptr; }
    LinkEntry *slot(LinkHandle h) { return h.id < maxLinks ? &links[h.id] : nullptr; }
    PhyEntry *slot(PhyHandle h) { return h.id < maxPhys ? &phys[h.id] : nullptr; }
    StaEntry *slot(StaHandle h) { return h.id < maxStas ? &stas[h.id] : nullptr; }
    TxqEntry *slot(TxqHandle h) { return h.id < limit(txqs, ~0u) ? &txqs[h.id] : nullptr; }
    BaEntry *slot(BaHandle h) { return h.id < limit(bas, ~0u) ? &bas[h.id] : nullptr; }
    LeaseEntry *slot(Lease h) { return h.id < limit(leases, ~0u) ? &leases[h.id] : nullptr; }

    template<class H> bool valid(H h) {
        auto e = slot(h);
        return running && e && h.epoch == epoch && h.serial && e->serial == h.serial && e->state != State::Free;
    }
    template<class H> Result check(H h, Role owner, State state = State::Present) {
        if (!valid(h)) return fail(Op::Lookup, Result::Stale);
        auto e = slot(h);
        if (e->owner != owner) return fail(Op::Lookup, Result::WrongOwner);
        if (e->state == State::Uncertain) return fail(Op::Lookup, Result::Uncertain);
        return e->state == state ? Result::Ok : fail(Op::Lookup, Result::Busy);
    }
private:
    template<class H> Result reserve(Role owner, unsigned id, H &out) {
        if (!running) return fail(Op::Reserve, Result::Stale);
        H h{epoch, sequence + 1, uint16_t(id)};
        auto e = slot(h);
        if (id != h.id || !e) return fail(Op::Reserve, Result::InvalidId);
        if (!h.serial) return fail(Op::Reserve, Result::NoSpace);
        if (e->state != State::Free) {
            conflictOwner = e->owner;
            conflictState = e->state;
            return fail(Op::Reserve, e->state == State::Uncertain ? Result::Uncertain : Result::Conflict);
        }
        *e = {};
        e->serial = ++sequence;
        e->owner = owner;
        e->state = State::Reserved;
        out = h;
        return Result::Ok;
    }
    bool dependent(MacHandle h) {
        for (auto &l : links) if (l.state != State::Free && l.mac.id == h.id) return true;
        return false;
    }
    bool dependent(LinkHandle h) {
        if (links[h.id].active || links[h.id].phy.serial) return true;
        for (auto &s : stas) if (s.state != State::Free && s.link.id == h.id) return true;
        return false;
    }
    bool dependent(PhyHandle h) {
        for (auto &l : leases) if (l.state != State::Free && l.phy.id == h.id) return true;
        return phys[h.id].bindings != 0;
    }
    bool dependent(StaHandle h) {
        if (maskHold & bit(h.id)) return true;
        for (auto &q : txqs) if ((q.staMask | q.pendingStaMask) & bit(h.id)) return true;
        for (auto &b : bas) if ((b.staMask | b.pendingStaMask) & bit(h.id)) return true;
        return stas[h.id].keys != 0;
    }
    bool dependent(TxqHandle h) { return txqs[h.id].pendingStaMask != 0; }
    bool dependent(BaHandle h) { return bas[h.id].pendingStaMask != 0; }
    bool dependent(Lease) { return false; }

    bool maskValid(Role owner, uint32_t mask, bool adding) {
        if (!mask) return false;
        while (mask) {
            unsigned i = __builtin_ctz(mask);
            if (i >= maxStas || stas[i].owner != owner ||
                (stas[i].state != State::Present && (adding || stas[i].state != State::Uncertain))) return false;
            mask &= mask - 1;
        }
        return true;
    }
    bool duplicateBa(const BaEntry *except, uint32_t mask, unsigned tid, Direction dir) {
        for (auto &b : bas)
            if (&b != except && b.tid == tid && b.direction == dir &&
                ((b.staMask | b.pendingStaMask) & mask)) return true;
        return false;
    }
public:
    Result reserveMac(Role o, unsigned id, MacHandle &h) { return reserve(o, id, h); }
    Result reservePhy(Role o, unsigned id, PhyHandle &h, bool exclusive = false) {
        Result r = reserve(o, id, h);
        if (r == Result::Ok) phys[id].exclusive = exclusive;
        return r;
    }
    Result reserveLink(Role o, unsigned id, MacHandle m, LinkHandle &h) {
        Result r = check(m, o);
        if (r != Result::Ok) return r;
        r = reserve(o, id, h);
        if (r == Result::Ok) links[id].mac = m;
        return r;
    }
    Result reserveSta(Role o, unsigned id, LinkHandle l, StaHandle &h) {
        Result r = check(l, o);
        if (r != Result::Ok) return r;
        r = reserve(o, id, h);
        if (r == Result::Ok) stas[id].link = l;
        return r;
    }
    template<class H> Result confirm(H h, Role o) {
        Result r = check(h, o, State::Reserved);
        if (r == Result::Ok) slot(h)->state = State::Present;
        return r;
    }
    template<class H> Result cancel(H h, Role o) {
        Result r = check(h, o, State::Reserved);
        if (r == Result::Ok) *slot(h) = {};
        return r;
    }
    template<Kind K> Result markUncertain(Handle<K> h, Role o) {
        if (!valid(h)) return fail(Op::Lookup, Result::Stale);
        if (slot(h)->owner != o) return fail(Op::Lookup, Result::WrongOwner);
        slot(h)->state = State::Uncertain;
        uncertainMask |= bit(unsigned(K));
        return Result::Ok;
    }
    template<class H> Result beginRelease(H h, Role o) {
        Result r = check(h, o);
        if (r != Result::Ok) return r;
        if (dependent(h)) return fail(Op::Release, Result::HasDependents);
        slot(h)->state = State::Retiring;
        return Result::Ok;
    }
    template<class H> Result confirmRelease(H h, Role o) {
        Result r = check(h, o, State::Retiring);
        if (r == Result::Ok && dependent(h)) return fail(Op::Release, Result::HasDependents);
        if (r == Result::Ok) *slot(h) = {};
        return r;
    }
    template<class H> Result rejectRelease(H h, Role o) {
        Result r = check(h, o, State::Retiring);
        if (r == Result::Ok) slot(h)->state = State::Present;
        return r;
    }
    template<class H> Result release(H h, Role o) {
        Result r = beginRelease(h, o);
        return r == Result::Ok ? confirmRelease(h, o) : r;
    }
    Result releasePhy(PhyHandle h, Role o) { return release(h, o); }
    Result retirePhy(PhyHandle h, Role o) {
        Result r = check(h, o);
        if (r != Result::Ok) return r;
        slot(h)->state = State::Retiring;
        return dependent(h) ? Result::HasDependents : Result::Ok;
    }
    bool ready(PhyHandle h, Role o) {
        return valid(h) && slot(h)->owner == o && slot(h)->state == State::Retiring && !dependent(h);
    }
    Result modifyPhy(PhyHandle h, Role o) {
        Result r = check(h, o);
        if (r != Result::Ok) return r;
        for (auto &l : leases)
            if (l.state != State::Free && l.phy.id == h.id) return fail(Op::Bind, Result::Busy);
        for (auto &l : links)
            if (l.phy.serial == h.serial && (l.owner != o || l.state != State::Present))
                return fail(Op::Bind, Result::Busy);
        return Result::Ok;
    }
    template<class H> Result available(unsigned id) {
        auto h = current<H>(id);
        if (!running || id != h.id || !slot(h)) return fail(Op::Reserve, Result::InvalidId);
        if (!valid(h)) return Result::Ok;
        conflictOwner = slot(h)->owner;
        conflictState = slot(h)->state;
        return fail(Op::Reserve, conflictState == State::Uncertain ? Result::Uncertain : Result::Conflict);
    }
    Result detach(PhyReleaseSet &set, LinkHandle l, Role o) {
        Result r = check(l, o);
        if (r != Result::Ok) return r;
        auto p = slot(l)->phy;
        if (!valid(p) || !slot(l)->active || (set.mask && set.phy.serial != p.serial))
            return fail(Op::Bind, Result::Conflict);
        slot(l)->active = false;
        r = unbindLink(l, o);
        if (r != Result::Ok) return r;
        set.phy = p;
        set.links[l.id] = l;
        set.mask |= bit(l.id);
        return Result::Ok;
    }
    bool restorable(const PhyReleaseSet &set, unsigned id, Role o) {
        if (!(set.mask & bit(id)) || !valid(set.phy) || slot(set.phy)->state != State::Present)
            return false;
        auto l = set.links[id];
        return valid(l) && slot(l)->owner == o && slot(l)->state == State::Present &&
            !slot(l)->phy.serial && !slot(l)->active;
    }
    Result restore(PhyReleaseSet &set, unsigned id, Role o) {
        if (!restorable(set, id, o)) return fail(Op::Bind, Result::Stale);
        auto l = set.links[id];
        Result r = bindLink(l, o, set.phy);
        if (r != Result::Ok) return r;
        set.mask &= ~bit(id);
        return activate(l, o, true);
    }
    bool matches(const Claim &c) {
        return valid(c.mac) && slot(c.mac)->owner == c.owner &&
            slot(c.mac)->state == State::Present && valid(c.link) && slot(c.link)->owner == c.owner &&
            slot(c.link)->state == State::Present && valid(c.phy) &&
            slot(c.link)->phy.serial == c.phy.serial && slot(c.phy)->state != State::Uncertain &&
            valid(c.sta[0]) && slot(c.sta[0])->owner == c.owner &&
            (!c.sta[1].serial || (valid(c.sta[1]) && slot(c.sta[1])->owner == c.owner)) &&
            (c.own ? slot(c.phy)->owner == c.owner : valid(c.lease) && slot(c.lease)->owner == c.owner);
    }
    void unwind(Claim &c, bool uncertain) {
        if (!valid(c.mac)) return;
        retireObserved(c.sta[1], c.owner, uncertain);
        retireObserved(c.sta[0], c.owner, uncertain);
        if (valid(c.link)) {
            if (uncertain) markUncertain(c.link, c.owner);
            else forgetLink(c.owner, c.link.id);
        }
        retireObserved(c.mac, c.owner, uncertain);
        if (c.own) retireObserved(c.phy, c.owner, uncertain);
        else retireObserved(c.lease, c.owner, uncertain);
        if (!uncertain) c = {};
    }
    // Reserve the entire identity before the first command can sleep.
    Result claim(Claim &out, Role o, unsigned mac, unsigned link, unsigned phy,
                 bool own, unsigned sta, unsigned second = ~0u) {
        Claim c{};
        c.owner = o;
        c.own = own;
        Result r = reserveMac(o, mac, c.mac);
        if (r != Result::Ok) return r;
        confirm(c.mac, o);
        if (own) {
            r = reservePhy(o, phy, c.phy, true);
            if (r == Result::Ok) confirm(c.phy, o);
        } else {
            c.phy = current<PhyHandle>(phy);
            r = borrowPhy(c.phy, o, c.lease);
        }
        if (r == Result::Ok) r = reserveLink(o, link, c.mac, c.link);
        if (r == Result::Ok) {
            confirm(c.link, o);
            r = bindLink(c.link, o, c.phy);
        }
        if (r == Result::Ok) r = reserveSta(o, sta, c.link, c.sta[0]);
        if (r == Result::Ok) confirm(c.sta[0], o);
        if (r == Result::Ok && second != ~0u) {
            r = reserveSta(o, second, c.link, c.sta[1]);
            if (r == Result::Ok) confirm(c.sta[1], o);
        }
        if (r != Result::Ok) unwind(c, false);
        else out = c;
        return r;
    }
    Result borrowPhy(PhyHandle p, Role o, Lease &lease) {
        if (!valid(p)) return fail(Op::Borrow, Result::Stale);
        auto &phy = phys[p.id];
        Result r = check(p, phy.owner);
        if (r != Result::Ok) return r;
        if (phy.exclusive && o != phy.owner) {
            conflictOwner = phy.owner;
            conflictState = phy.state;
            return fail(Op::Borrow, Result::Conflict);
        }
        unsigned freeSlot = limit(leases, ~0u);
        for (unsigned i = 0; i < limit(leases, ~0u); ++i) {
            auto &l = leases[i];
            if (l.state == State::Free) freeSlot = i;
            else if (l.phy.id == p.id && l.owner == o) return fail(Op::Borrow, Result::Conflict);
        }
        if (freeSlot == limit(leases, ~0u)) return fail(Op::Borrow, Result::NoSpace);
        r = reserve(o, freeSlot, lease);
        if (r != Result::Ok) return r;
        leases[freeSlot].phy = p;
        return confirm(lease, o);
    }
    Result returnPhy(Lease h, Role o) { return release(h, o); }
    Result bindLink(LinkHandle l, Role o, PhyHandle p) {
        Result r = check(l, o);
        if (r != Result::Ok) return r;
        if (!valid(p)) return fail(Op::Bind, Result::Stale);
        auto &phy = phys[p.id];
        r = check(p, phy.owner);
        if (r != Result::Ok) return r;
        if (links[l.id].phy.serial || (phy.exclusive && phy.owner != o))
            return fail(Op::Bind, Result::Conflict);
        links[l.id].phy = p;
        phy.bindings |= bit(l.id);
        return Result::Ok;
    }
    Result activate(LinkHandle l, Role o, bool active) {
        Result r = check(l, o);
        if (r != Result::Ok) return r;
        auto &e = links[l.id];
        if (active && (!valid(e.phy) || slot(e.phy)->state != State::Present))
            return fail(Op::Bind, Result::Busy);
        e.active = active;
        return Result::Ok;
    }
    Result unbindLink(LinkHandle l, Role o) {
        Result r = check(l, o);
        if (r != Result::Ok) return r;
        auto &e = links[l.id];
        if (e.active || !valid(e.phy)) return fail(Op::Bind, Result::Busy);
        phys[e.phy.id].bindings &= ~bit(l.id);
        e.phy = {};
        return Result::Ok;
    }
    Result key(StaHandle h, Role o, unsigned id, bool add) {
        Result r = check(h, o);
        if (r != Result::Ok) return r;
        if (!bit(id)) return fail(Op::Mask, Result::InvalidId);
        auto &keys = stas[h.id].keys;
        if (bool(keys & bit(id)) == add) return fail(Op::Mask, Result::Conflict);
        keys ^= bit(id);
        return Result::Ok;
    }
    Result attachTxq(Role o, unsigned id, uint32_t mask, unsigned tid, TxqHandle &h) {
        if (maskHold && o == Role::Station) return fail(Op::Mask, Result::Busy);
        if (tid > 16 || !maskValid(o, mask, true)) return fail(Op::Mask, Result::InvalidId);
        Result r = reserve(o, id, h);
        if (r != Result::Ok) return r;
        txqs[id].staMask = mask;
        txqs[id].tid = uint8_t(tid);
        return confirm(h, o);
    }
    // Survives endEpoch until the device has actually stopped DMA.
    template<class Ring, unsigned Count> struct PendingAdds {
        Ring *rings[Count];
        bool retained[Count];

        unsigned reserve(Ring *ring) {
            for (unsigned i = 0; i < Count; ++i) {
                if (rings[i]) continue;
                rings[i] = ring;
                retained[i] = false;
                return i;
            }
            return Count;
        }
        bool finish(unsigned index, Ring *ring, bool keep) {
            if (index >= Count || rings[index] != ring || retained[index]) return false;
            if (keep) retained[index] = true;
            else rings[index] = nullptr;
            return true;
        }
        template<class Free> void stopped(Free release) {
            for (unsigned i = 0; i < Count; ++i) {
                Ring *ring = rings[i];
                rings[i] = nullptr;
                if (ring && retained[i]) release(ring);
                retained[i] = false;
            }
        }
    };
    uint32_t maskHold;
    uint32_t maskSerial, stationCommands;
    struct StationCommand {
        Resources &ledger;
        uint32_t epoch;
        bool counted;
        StationCommand(Resources &r, bool station) : ledger(r), epoch(r.epoch),
            counted(station && !r.maskHold) {
            if (counted) ++ledger.stationCommands;
        }
        ~StationCommand() {
            if (counted && ledger.epoch == epoch) --ledger.stationCommands;
        }
    };
    struct MaskTxn {
        enum class Action : uint8_t { Enable, Rx, Queue, Disable };
        struct Step { Action action; uint8_t tid; uint16_t id; };
        Step steps[32 + 16 + 17]; // One per link bit, RX TID and queue TID.
        uint32_t epoch, serial, oldMask, newMask;
        unsigned count, done;
        bool uncertain;
    };
    Result planMask(MaskTxn &tx, uint32_t oldMask, uint32_t newMask,
        uint32_t added, uint32_t removed, uint32_t queueTids) {
        if (!running || maskHold || stationCommands) return fail(Op::Mask, Result::Busy);
        if (!maskValid(Role::Station, oldMask | newMask, true) || !oldMask || !newMask ||
            (added & removed)) return fail(Op::Mask, Result::InvalidId);
        tx = {};
        tx.epoch = epoch;
        tx.serial = ++maskSerial;
        tx.oldMask = oldMask;
        tx.newMask = newMask;
        using A = MaskTxn::Action;
        for (unsigned i = 0; i < 32; ++i) {
            if (!((added | removed) & bit(i))) continue;
            if (i >= maxLinks || links[i].owner != Role::Station ||
                links[i].state != State::Present || links[i].active != bool(removed & bit(i)) ||
                !valid(links[i].phy) || slot(links[i].phy)->state != State::Present)
                return fail(Op::Mask, Result::Conflict);
            if (added & bit(i)) tx.steps[tx.count++] = {A::Enable, 0, uint16_t(i)};
        }
        if (oldMask != newMask) {
            uint32_t seen = 0;
            for (unsigned i = 0; i < sizeof(bas) / sizeof(bas[0]); ++i) {
                const auto &b = bas[i];
                if (b.state == State::Free || b.owner != Role::Station || b.direction != Direction::Rx) continue;
                if (b.state != State::Present || b.pendingStaMask || b.staMask != oldMask ||
                    b.tid >= 16 || (seen & bit(b.tid))) return fail(Op::Mask, Result::Conflict);
                seen |= bit(b.tid);
                tx.steps[tx.count++] = {A::Rx, b.tid, uint16_t(i)};
            }
            uint16_t ids[17] = {};
            seen = 0;
            for (unsigned i = 0; i < sizeof(txqs) / sizeof(txqs[0]); ++i) {
                const auto &q = txqs[i];
                if (q.state == State::Free || q.owner != Role::Station) continue;
                if (q.state != State::Present || q.pendingStaMask || q.staMask != oldMask ||
                    q.tid > 16 || (seen & bit(q.tid))) return fail(Op::Mask, Result::Conflict);
                seen |= bit(q.tid);
                ids[q.tid] = uint16_t(i);
            }
            if (seen != queueTids) return fail(Op::Mask, Result::Conflict);
            for (unsigned tid = 0; tid <= 16; ++tid)
                if (seen & bit(tid)) tx.steps[tx.count++] = {A::Queue, uint8_t(tid), ids[tid]};
        }
        for (unsigned i = 0; i < 32; ++i)
            if (removed & bit(i)) tx.steps[tx.count++] = {A::Disable, 0, uint16_t(i)};
        maskHold = oldMask | newMask;
        for (unsigned i = 0; i < tx.count; ++i) {
            const auto &s = tx.steps[i];
            if (s.action == A::Rx) bas[s.id].pendingStaMask = newMask;
            if (s.action == A::Queue) txqs[s.id].pendingStaMask = newMask;
        }
        return Result::Ok;
    }
    void isolateStep(MaskTxn &tx, const MaskTxn::Step &s) {
        using A = MaskTxn::Action;
        tx.uncertain = true;
        if (s.action == A::Rx) markUncertain(current<BaHandle>(s.id), Role::Station);
        else if (s.action == A::Queue) markUncertain(current<TxqHandle>(s.id), Role::Station);
        else markUncertain(current<LinkHandle>(s.id), Role::Station);
    }
    template<class Send, class Live, class Unknown>
    Result executeMask(MaskTxn &tx, Send send, Live live, Unknown unknown, int &error) {
        using A = MaskTxn::Action;
        auto currentEpoch = [&] { return running && epoch == tx.epoch && maskSerial == tx.serial && maskHold &&
            maskHold == (tx.oldMask | tx.newMask); };
        auto stale = [&] {
            tx.uncertain = true;
            if (currentEpoch()) {
                for (unsigned i = 0; i < tx.count; ++i) isolateStep(tx, tx.steps[i]);
                isolateStations(maskHold);
                maskHold = 0;
            }
            return Result::Stale;
        };
        if (!currentEpoch() || !live()) return stale();
        error = 0;
        while (tx.done < tx.count) {
            const auto &s = tx.steps[tx.done];
            error = send(s, false);
            if (!currentEpoch() || !live()) return stale();
            if (error) {
                if (unknown(error)) isolateStep(tx, s);
                break;
            }
            ++tx.done;
        }
        if (error) {
            for (unsigned undoIndex = tx.done; undoIndex; --undoIndex) {
                const auto &s = tx.steps[undoIndex - 1];
                int undo = send(s, true);
                if (!currentEpoch() || !live()) return stale();
                if (undo) isolateStep(tx, s);
            }
        }
        for (unsigned i = 0; i < tx.count; ++i) {
            const auto &s = tx.steps[i];
            if (s.action == A::Enable || s.action == A::Disable) {
                if (!error) links[s.id].active = s.action == A::Enable;
                continue;
            }
            TxqEntry &entry = s.action == A::Rx ? static_cast<TxqEntry &>(bas[s.id]) : txqs[s.id];
            if (entry.state == State::Uncertain) continue;
            if (!error) entry.staMask = tx.newMask;
            entry.pendingStaMask = 0;
        }
        if (tx.uncertain) isolateStations(maskHold);
        maskHold = 0;
        return tx.uncertain ? Result::Uncertain : error ? Result::Busy : Result::Ok;
    }
    Result canRemoveStation(StaHandle sta, Role owner) {
        Result result = check(sta, owner);
        if (result != Result::Ok) return result;
        return dependent(sta) ? fail(Op::Release, Result::HasDependents) : Result::Ok;
    }
    Result stationQueue(uint32_t mask, unsigned tid, TxqHandle &queue) {
        if (maskHold) return fail(Op::Mask, Result::Busy);
        for (unsigned i = 0; i < sizeof(txqs) / sizeof(txqs[0]); ++i) {
            const auto &q = txqs[i];
            if (q.staMask != mask || q.tid != tid || q.owner != Role::Station) continue;
            queue = current<TxqHandle>(i);
            return beginRelease(queue, Role::Station);
        }
        return fail(Op::Release, Result::Stale);
    }
    Result stationBa(uint32_t mask, unsigned tid, BaHandle &ba) {
        for (unsigned i = 0; i < sizeof(bas) / sizeof(bas[0]); ++i) {
            const auto &b = bas[i];
            if (b.staMask != mask || b.tid != tid || b.direction != Direction::Rx ||
                b.owner != Role::Station) continue;
            ba = current<BaHandle>(i);
            return beginRelease(ba, Role::Station);
        }
        return fail(Op::Release, Result::Stale);
    }
    void isolateStations(uint32_t mask) {
        for (unsigned i = 0; i < maxStas; ++i)
            if ((mask & bit(i)) && stas[i].owner == Role::Station)
                markUncertain(current<StaHandle>(i), Role::Station);
    }
    Result stationKey(uint32_t mask, unsigned index, bool group, bool add) {
        if (index >= 16 || !maskValid(Role::Station, mask, add))
            return fail(Op::Mask, Result::InvalidId);
        const uint32_t flag = bit(index + (group ? 16 : 0));
        for (unsigned i = 0; i < maxStas; ++i) {
            if (!(mask & bit(i))) continue;
            if (add) stas[i].keys |= flag;
            else stas[i].keys &= ~flag;
        }
        return Result::Ok;
    }
    Result observeListenerQueue(Role owner, unsigned sta, int qid, unsigned tid) {
        if (qid < 0) return Result::Ok;
        TxqHandle queue = {};
        const Result result = attachTxq(owner, unsigned(qid), bit(sta), tid, queue);
        if (result != Result::Ok)
            quarantinePeerQueues(current<StaHandle>(sta), owner);
        return result;
    }
    Result checkPeerQueue(StaHandle sta, Role owner, TxqHandle q, unsigned tid) {
        Result r = check(sta, owner);
        if (r != Result::Ok) return r;
        r = check(q, owner);
        if (r != Result::Ok) return r;
        const auto &entry = txqs[q.id];
        if (entry.staMask != bit(sta.id) || entry.tid != tid)
            return fail(Op::Release, Result::Conflict);
        if (entry.pendingStaMask) return fail(Op::Release, Result::Busy);
        return Result::Ok;
    }
    void quarantinePeerQueues(StaHandle sta, Role owner) {
        if (markUncertain(sta, owner) != Result::Ok) return;
        for (unsigned i = 0; i < sizeof(txqs) / sizeof(txqs[0]); ++i) {
            const auto &entry = txqs[i];
            if (entry.owner == owner && ((entry.staMask | entry.pendingStaMask) & bit(sta.id)))
                markUncertain(current<TxqHandle>(i), owner);
        }
    }
    bool peerDispatchValid(StaHandle captured, Role owner, unsigned station) {
        return captured.id == station && valid(captured) && check(captured, owner) == Result::Ok;
    }
    Result checkPeerBa(StaHandle sta, Role owner, BaHandle ba, unsigned tid) {
        Result r = check(sta, owner);
        if (r != Result::Ok) return r;
        r = check(ba, owner);
        if (r != Result::Ok) return r;
        const auto &entry = bas[ba.id];
        if (entry.staMask != bit(sta.id) || entry.tid != tid || entry.direction != Direction::Rx)
            return fail(Op::Release, Result::Conflict);
        return entry.pendingStaMask ? fail(Op::Release, Result::Busy) : Result::Ok;
    }
    Result attachBa(Role o, unsigned id, uint32_t mask, unsigned tid, Direction dir, BaHandle &h) {
        if (maskHold && o == Role::Station) return fail(Op::Mask, Result::Busy);
        if (tid >= 16 || !maskValid(o, mask, true)) return fail(Op::Mask, Result::InvalidId);
        if (duplicateBa(nullptr, mask, tid, dir)) return fail(Op::Mask, Result::Conflict);
        Result r = reserve(o, id, h);
        if (r != Result::Ok) return r;
        bas[id].staMask = mask;
        bas[id].tid = uint8_t(tid);
        bas[id].direction = dir;
        return confirm(h, o);
    }
    template<class H> Result stageMask(H h, Role o, uint32_t mask) {
        Result r = check(h, o);
        if (r != Result::Ok) return r;
        if (!maskValid(o, mask, true)) return fail(Op::Mask, Result::InvalidId);
        auto &e = *slot(h);
        if (e.pendingStaMask) return fail(Op::Mask, Result::Busy);
        if (overlap(e, mask)) return fail(Op::Mask, Result::Conflict);
        e.pendingStaMask = mask;
        return Result::Ok;
    }
    bool overlap(TxqEntry &, uint32_t) { return false; }
    bool overlap(BaEntry &b, uint32_t mask) { return duplicateBa(&b, mask, b.tid, b.direction); }
    template<class H> Result finishMask(H h, Role o, bool success) {
        Result r = check(h, o);
        if (r != Result::Ok) return r;
        auto &e = *slot(h);
        if (!e.pendingStaMask) return fail(Op::Mask, Result::Busy);
        if (success) e.staMask = e.pendingStaMask;
        e.pendingStaMask = 0;
        return Result::Ok;
    }

    template<class H> bool parent(H h, Role o) {
        return valid(h) && slot(h)->owner == o &&
            (slot(h)->state == State::Present || slot(h)->state == State::Uncertain);
    }
    template<class Q, size_t N> bool dependencies(Q (&table)[N]) {
        for (auto &q : table) {
            if (q.state == State::Free) continue;
            if (!maskValid(q.owner, q.staMask, false) ||
                (q.pendingStaMask && !maskValid(q.owner, q.pendingStaMask, false)) ||
                overlap(q, q.staMask | q.pendingStaMask)) return false;
        }
        return true;
    }
    Result validate() {
        if (!running) return fail(Op::Validate, Result::Stale);
        uint32_t bound[8] = {};
        for (unsigned i = 0; i < maxLinks; ++i) {
            auto &l = links[i];
            if (l.state == State::Free) continue;
            if (!parent(l.mac, l.owner) || (l.active && !l.phy.serial))
                return fail(Op::Validate, Result::Conflict);
            if (l.phy.serial) {
                if (!valid(l.phy)) return fail(Op::Validate, Result::Stale);
                auto &p = phys[l.phy.id];
                if ((!parent(l.phy, p.owner) && p.state != State::Retiring) || (p.exclusive && p.owner != l.owner))
                    return fail(Op::Validate, Result::Conflict);
                bound[l.phy.id] |= bit(i);
            }
        }
        for (unsigned i = 0; i < maxPhys; ++i)
            if (phys[i].bindings != bound[i]) return fail(Op::Validate, Result::Conflict);
        for (auto &l : leases)
            if (l.state != State::Free && (!valid(l.phy) ||
                (!parent(l.phy, phys[l.phy.id].owner) && slot(l.phy)->state != State::Retiring)))
                return fail(Op::Validate, Result::Stale);
        for (auto &s : stas)
            if (s.state != State::Free && !parent(s.link, s.owner))
                return fail(Op::Validate, Result::Conflict);
        if (!dependencies(txqs) || !dependencies(bas)) return fail(Op::Validate, Result::Conflict);
        return Result::Ok;
    }

    // Passive observers. No command submission, scheduling or recovery here.
    template<class H> H current(unsigned id) {
        H h{epoch, 0, uint16_t(id)};
        if (h.id == id && slot(h)) h.serial = slot(h)->serial;
        return h;
    }
    void observePhy(Role o, unsigned id) {
        PhyHandle p{};
        if (reservePhy(o, id, p, o != Role::Station) == Result::Ok) confirm(p, o);
    }
    void observeMac(Role o, unsigned id) {
        MacHandle m{};
        if (reserveMac(o, id, m) == Result::Ok) confirm(m, o);
    }
    void observeLink(Role o, unsigned id, unsigned mac, unsigned phy, bool active, bool shared) {
        LinkHandle l{};
        if (reserveLink(o, id, current<MacHandle>(mac), l) != Result::Ok) return;
        confirm(l, o);
        if (!active && phy >= maxPhys) return;
        auto p = current<PhyHandle>(phy);
        if (shared) {
            Lease lease{};
            borrowPhy(p, o, lease);
        }
        if (bindLink(l, o, p) == Result::Ok) activate(l, o, active);
        validate();
    }
    void observeSta(Role o, unsigned id, unsigned link) {
        auto s = current<StaHandle>(id);
        auto l = current<LinkHandle>(link);
        if (valid(s)) {
            if (check(s, o) == Result::Ok && slot(s)->link.serial != l.serial)
                fail(Op::Observe, Result::Conflict);
        } else if (reserveSta(o, id, l, s) == Result::Ok) confirm(s, o);
        validate();
    }
    void forgetLink(Role o, unsigned id) {
        auto l = current<LinkHandle>(id);
        if (check(l, o) != Result::Ok) return;
        for (auto &s : stas) {
            if (s.state != State::Free && s.link.id == id) {
                fail(Op::Release, Result::HasDependents);
                return;
            }
        }
        activate(l, o, false);
        if (links[id].phy.serial) unbindLink(l, o);
        release(l, o);
    }
    void stopRole(Role o, bool uncertain) {
        for (unsigned i = 0; i < maxStas; ++i)
            retireObserved(current<StaHandle>(i), o, uncertain);
        for (unsigned i = 0; i < maxLinks; ++i) {
            auto l = current<LinkHandle>(i);
            if (!valid(l) || links[i].owner != o) continue;
            if (uncertain) markUncertain(l, o);
            else forgetLink(o, i);
        }
        for (unsigned i = 0; i < maxMacs; ++i)
            retireObserved(current<MacHandle>(i), o, uncertain);
        for (unsigned i = 0; i < limit(leases, ~0u); ++i)
            retireObserved(current<Lease>(i), o, uncertain);
        for (unsigned i = 0; i < maxPhys; ++i)
            retireObserved(current<PhyHandle>(i), o, uncertain);
        validate();
    }
    template<class H> void retireObserved(H h, Role o, bool uncertain) {
        if (!valid(h) || slot(h)->owner != o) return;
        if (uncertain) markUncertain(h, o);
        else release(h, o);
    }
    Role listenerRole(unsigned mac) {
        auto h = current<MacHandle>(mac);
        if (valid(h) && (macs[mac].owner == Role::AwdlVsta || macs[mac].owner == Role::AwdlGo))
            return macs[mac].owner;
        return Role::AwdlListener;
    }
};
// Hold the allocation across sleeping firmware commands. A reset invalidates
// these exact handles, so unwinding an old setup cannot free the new slots.
struct PendingPhy {
    Resources &r;
    Role owner;
    PhyHandle phy;
    Lease lease;
    bool acquire(unsigned id, bool own) {
        if (own) return r.reservePhy(owner, id, phy, true) == Result::Ok;
        phy = r.current<PhyHandle>(id);
        return r.check(phy, Role::Station) == Result::Ok &&
            r.borrowPhy(phy, owner, lease) == Result::Ok;
    }
    void finish() {
        if (lease.serial) {
            if (r.valid(lease)) r.returnPhy(lease, owner);
        } else if (r.valid(phy) && r.slot(phy)->state == ResourceState::Reserved) {
            r.cancel(phy, owner);
        }
        phy = {};
        lease = {};
    }
    ~PendingPhy() { finish(); }
};
} // namespace IwxMld
