#pragma once
#include "ItlBeaconHint.h"

namespace ItlChannelPolicy {
enum class Role { Station, AWDL_vSTA, AWDL_ConcurrentGO, AWDL_Legacy, SoftAP, WFD };
enum class Reason {
    Allowed, InvalidChannel, Radar, Domain, Unsynced, NoAdhoc, Indoor,
    MissingEvidence, ApOnly, NoPermission, NotHome, WidthRestricted
};

struct ChannelInput {
    unsigned number;
    bool valid = true, radar = false, domainAllowed = true;
    bool noAdhoc = false, passive = false, hint = false;
    bool indoor = false, indoorPermission = false, apOnly = false;
    bool active = false, concurrent = false, ibss = false;
    bool width40 = false, width80 = false;
    bool width160 = false;
};

struct RadioContext {
    Role role;
    bool synced = true;
    unsigned home = 0;
    bool shared = false;
    bool authorized = false;
    // Width candidates are supplied in ascending frequency order by the PHY.
    unsigned width = 20, first = 0;
    ChannelInput members[8] = {};
};

struct Decision {
    bool allowed;
    unsigned maxWidthMhz, centerFreq, centerChan;
    Reason reason;
};

inline bool social80(unsigned channel) { return channel == 44 || channel == 149; }

inline bool vstaCandidate(unsigned primary, unsigned width, unsigned limit,
                          bool punctured, bool ht40, bool vht80, bool hasVht160 = false)
{
    if (width == 160)
        return limit == 160 && !punctured && hasVht160 &&
            ((primary >= 36 && primary <= 64) || (primary >= 100 && primary <= 128));
    return social80(primary) && width <= limit && !punctured &&
        ((width == 40 && ht40) || (width == 80 && vht80));
}

inline bool goEvidence(bool concurrent, bool indoor, bool permission,
    bool passive, bool apOnly, bool hint)
{
    if (concurrent) return true;
    if (indoor && !(permission && hint)) return false;
    return apOnly || !passive || hint;
}

inline bool shared160(const RadioContext &r)
{
    return r.role == Role::AWDL_vSTA && r.shared && r.width == 160;
}

inline Reason eligibility(const ChannelInput &c, const RadioContext &r)
{
    if (!c.valid || !c.number || c.number > 196) return Reason::InvalidChannel;
    if (!c.domainAllowed) return Reason::Domain;
    if (r.role == Role::Station) return Reason::Allowed;
    if (c.radar && !shared160(r)) return Reason::Radar;
    const bool ap = r.role == Role::SoftAP || r.role == Role::WFD;
    if (!r.synced && (!ap || c.number > 14)) return Reason::Unsynced;
    if (ap) {
        if (c.noAdhoc || c.indoor || (c.passive && !c.apOnly)) return Reason::NoPermission;
        return Reason::Allowed;
    }
    if (r.role == Role::AWDL_ConcurrentGO) {
        if (!r.authorized || !c.concurrent || c.ibss) return Reason::NoPermission;
        const unsigned h = r.home, n = c.number;
        return h == n || (h >= 36 && h <= 48 && n >= 36 && n <= 48) ||
            (h >= 149 && h <= 165 && n >= 149 && n <= 161) ?
            Reason::Allowed : Reason::NotHome;
    }
    if (r.role == Role::AWDL_vSTA) {
        if (r.shared) return Reason::Allowed;
        if (c.apOnly) return Reason::ApOnly;
        if (c.indoor && !c.indoorPermission) return Reason::Indoor;
        if (!c.hint && (c.indoor || !c.active)) return Reason::MissingEvidence;
        return Reason::Allowed;
    }
    if (c.noAdhoc) return Reason::NoAdhoc;
    if (r.shared) return c.number == r.home ? Reason::Allowed : Reason::NotHome;
    const bool evidence = c.hint && !c.apOnly;
    if (c.indoor && c.number != r.home && !(c.indoorPermission && evidence))
        return Reason::Indoor;
    return c.passive && !evidence ? Reason::MissingEvidence : Reason::Allowed;
}

inline Decision evaluate(const ChannelInput &c, const RadioContext &r)
{
    Reason reason = eligibility(c, r);
    if (reason != Reason::Allowed) return {false, 0, 0, 0, reason};
    unsigned width = 20, center = c.number;
    const bool wide = shared160(r);
    if ((r.width == 40 || r.width == 80 || wide) && !c.apOnly) {
        const unsigned count = r.width / 20;
        bool ok = (!wide || r.first == 36 || r.first == 100) &&
            r.first > 14 && r.first <= c.number &&
            c.number - r.first < count * 4 && (c.number - r.first) % 4 == 0;
        for (unsigned i = 0; ok && i < count; ++i) {
            const auto &m = r.members[i];
            ok = m.number == r.first + 4 * i && eligibility(m, r) == Reason::Allowed &&
                !m.apOnly && (wide ? m.width160 :
                    ((count == 4 ? m.width80 : m.width40) && (!m.passive || m.hint)));
        }
        if (ok) {
            width = r.width;
            center = r.first + (count - 1) * 2;
        } else reason = Reason::WidthRestricted;
    }
    if (wide && width != 160 && c.radar)
        return {false, 0, 0, 0, Reason::Radar};
    return {true, width, center == 14 ? 2484u :
        (center < 14 ? 2407u : 5000u) + 5 * center, center, reason};
}

// The two social primaries are both the lower member of their HT40 pair.
inline Decision ownedVstaWidth(unsigned primary, RadioContext block,
                               unsigned limit, bool ht40, bool vht80)
{
    block.role = Role::AWDL_vSTA;
    block.shared = false;
    const auto &p = block.members[primary == 44 ? 2 : 0];
    if (vstaCandidate(primary, 80, limit, false, ht40, vht80)) {
        block.width = 80;
        const auto full = evaluate(p, block);
        if (full.maxWidthMhz == 80) return full;
    }
    if (vstaCandidate(primary, 40, limit, false, ht40, vht80)) {
        if (primary == 44) {
            block.members[0] = block.members[2];
            block.members[1] = block.members[3];
        }
        block.first = primary;
        block.width = 40;
    } else {
        block.width = 20;
    }
    return evaluate(p, block);
}

enum class Event { ColdBoot, SleepWake, MccChanged, MccSameSoftReinit, NvmFlagsChanged, RxBeaconHint };
inline Event domainEvent(bool known, bool same)
{
    return !known ? Event::ColdBoot : same ? Event::MccSameSoftReinit : Event::MccChanged;
}

struct HintEvent {
    Event kind;
    unsigned channel = 0, received = 0;
    bool probe = false, sixGHz = false, ess = false, dfs = false;
    unsigned width = 0, center = 0;
};
struct HintContext {
    bool mld = false, synced = false;
    unsigned oldFlags = 0, newFlags = 0;
};
struct HintAction {
    bool clearAll = false, clearChannel = false, learn = false;
    unsigned first = 0;
};

inline HintAction transition(const HintEvent &e, const HintContext &c)
{
    switch (e.kind) {
    case Event::ColdBoot:
    case Event::MccChanged: return {true};
    case Event::SleepWake: return {c.mld};
    case Event::MccSameSoftReinit: return {!c.mld && !c.synced};
    case Event::NvmFlagsChanged:
        return {false, (c.mld || social80(e.channel)) && c.oldFlags != c.newFlags};
    case Event::RxBeaconHint: {
        if (!ItlBeaconEligible(e.channel, e.received, e.probe, e.sixGHz, e.ess, e.dfs))
            return {};
        return {false, false, true, ItlBeaconGroup(e.channel, e.width, e.center)};
    }
    }
    return {};
}
}
