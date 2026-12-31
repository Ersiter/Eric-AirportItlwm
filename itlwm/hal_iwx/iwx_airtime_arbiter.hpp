#pragma once
#include <stdint.h>

namespace iwx_airtime {
// Low latency and first attempts protect scans, but alone must not block discovery.
inline bool deferAuxRoc(bool vsta, bool setupPending, bool queued,
                        bool transferActive, bool recentData)
{
    return vsta && (setupPending || queued || (transferActive && recentData));
}

inline bool yieldHomeTx(bool vsta, bool rocBusy, uint8_t rocChannel, uint8_t target)
{
    return vsta && rocBusy && rocChannel != target;
}

enum class ScanPhase { Idle, WclPendingDeferred, FwActive, Aborting };
enum class Work { Cleanup, Join, Beacon, Transfer, UserScan, Listen, Background, Survey };
enum class Action { Allow, DeferUntil, AbortExisting, Resume, RejectBusy };
enum class Reason { Free, Unavailable, Joining, Beacon, Firmware, AbortPending,
                    Transfer, UserDeadline, UserPending, Discovery };

struct AirtimeSnapshot {
    ScanPhase phase;
    bool unavailable;
    bool joining;
    bool beaconExclusive;
    bool beaconActive;
    bool transfer;
    bool discovery;
    uint64_t discoveryEndUs;
    uint64_t requestedUs;
};
struct AirtimeRequest {
    Work work;
    bool wildcard;
};
struct AirtimeDecision {
    Action action;
    Reason reason;
    uint64_t deadlineUs;
};

constexpr uint64_t retryUs = 1000000;
constexpr uint64_t unicastAttemptUs = 3000000;
constexpr uint64_t maxWaitUs = 3000000;

inline uint64_t after(uint64_t now, uint64_t interval)
{
    return UINT64_MAX - now < interval ? UINT64_MAX : now + interval;
}

inline bool ownsScan(int generation, int owner, uint32_t scan, uint32_t token)
{
    return generation == owner && scan == token;
}

inline ScanPhase scanPhase(bool wcl, bool firmware, bool aborting)
{
    return aborting ? ScanPhase::Aborting : firmware ? ScanPhase::FwActive :
        wcl ? ScanPhase::WclPendingDeferred : ScanPhase::Idle;
}

inline uint64_t firstRequest(uint64_t previous, ScanPhase phase, uint64_t now)
{
    return phase == ScanPhase::WclPendingDeferred ? (previous ? previous : now) : 0;
}

inline bool protectsTransfer(bool listener, bool negotiating, bool peer, bool recent,
                             uint64_t attempt, uint64_t now)
{
    return listener && (negotiating || (peer && (recent ||
        (attempt && now >= attempt && now - attempt < unicastAttemptUs))));
}

inline uint64_t discoveryEnd(uint64_t now, uint64_t settle, uint64_t cycle)
{
    return cycle ? after(after(now, settle), cycle) : 0;
}

inline AirtimeDecision decide(const AirtimeSnapshot &s, const AirtimeRequest &r, uint64_t nowUs)
{
    const bool active = s.phase == ScanPhase::FwActive;
    const bool pending = s.phase == ScanPhase::WclPendingDeferred;
    const bool user = r.work == Work::UserScan;
    const bool join = r.work == Work::Join;
    const bool listen = r.work == Work::Listen || r.work == Work::Transfer;
    if (r.work == Work::Cleanup)
        return {active ? Action::AbortExisting : Action::Allow, Reason::Unavailable, 0};
    if (s.unavailable)
        return {Action::RejectBusy, Reason::Unavailable, 0};
    if (!join && s.joining)
        return {Action::RejectBusy, Reason::Joining, 0};
    if (s.phase == ScanPhase::Aborting)
        return {Action::RejectBusy, Reason::AbortPending, 0};
    if (active)
        return {join ? Action::AbortExisting : Action::RejectBusy, Reason::Firmware, 0};
    if (join || r.work == Work::Beacon)
        return {Action::Allow, Reason::Free, 0};
    if (s.beaconExclusive ||
        (s.beaconActive && (r.work == Work::Background || r.work == Work::Survey)))
        return {Action::RejectBusy, Reason::Beacon, 0};

    const uint64_t limit = after(pending ? s.requestedUs : nowUs, maxWaitUs);
    const bool expired = pending && nowUs >= limit;
    const bool window = s.discovery && nowUs < s.discoveryEndUs;
    if (listen) {
        if (pending && (expired || !r.wildcard || (!s.transfer && !window)))
            return {Action::RejectBusy, Reason::UserPending, limit};
        return {Action::Allow, s.transfer ? Reason::Transfer : Reason::Discovery, 0};
    }
    if (user) {
        if (expired)
            return {Action::Resume, Reason::UserDeadline, limit};
        if (r.wildcard && (s.transfer || window)) {
            const auto elapsed = pending && nowUs >= s.requestedUs ? nowUs - s.requestedUs : 0;
            const uint64_t next = window ? s.discoveryEndUs :
                after(nowUs, retryUs - elapsed % retryUs);
            return {Action::DeferUntil, s.transfer ? Reason::Transfer : Reason::Discovery,
                    next < limit ? next : limit};
        }
        return {pending ? Action::Resume : Action::Allow, Reason::Free, 0};
    }
    if (s.transfer || pending || s.discovery)
        return {Action::RejectBusy, s.transfer ? Reason::Transfer :
                pending ? Reason::UserPending : Reason::Discovery, 0};
    return {Action::Allow, Reason::Free, 0};
}
} // namespace iwx_airtime
