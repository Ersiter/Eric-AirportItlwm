/*
* Copyright (C) 2020  钟先耀
*
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation; either version 2 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*/

#include "ItlHalService.hpp"
#include "ItlAWDLRx.hpp"

#define super OSObject
OSDefineMetaClassAndAbstractStructors(ItlHalService, OSObject)

bool ItlHalService::
initWithController(IOEthernetController *controller, IOWorkLoop *workloop, IOCommandGate *commandGate)
{
#ifdef AIRPORT_WCL
    auto ic = get80211Controller();
    ic->ic_wcl_scan_away_time_ms = 0;
    bzero(ic->ic_wcl_tx_packets, sizeof(ic->ic_wcl_tx_packets));
    bzero(ic->ic_wcl_rx_packets, sizeof(ic->ic_wcl_rx_packets));
#endif
    this->controller = controller;
    this->controller->retain();
    this->mainWorkLoop = workloop;
    this->mainWorkLoop->retain();
    this->mainCommandGate = commandGate;
    this->mainCommandGate->retain();
    this->inner_attr = lck_attr_alloc_init();
    this->inner_gp_attr = lck_grp_attr_alloc_init();
    this->inner_gp = lck_grp_alloc_init("itlwm_tsleep", this->inner_gp_attr);
    this->inner_lock = lck_mtx_alloc_init(this->inner_gp, this->inner_attr);
    return true;
}

void ItlHalService::
recordRxTiming(IOPCIDevice *device, const ieee80211com *ic, mbuf_t m, uint8_t channel,
               ItlRxTiming::Clock clock, uint64_t timestamp)
{
    const size_t len = mbuf_len(m);
    if (ic->ic_opmode != IEEE80211_M_STA || len < sizeof(ieee80211_frame))
        return;
    const auto *wh = mtod(m, const ieee80211_frame *);
    if (wh->i_fc[1] & IEEE80211_FC1_PROTECTED)
        return;
    if (IEEE80211_IS_MULTICAST(wh->i_addr1)) {
        if (ic->ic_awdl_action_handler && IEEE80211_ADDR_EQ(wh->i_addr3, itlAWDLBssid(ic)) &&
            itlAWDLClassifyGroupRx(ic, wh, len, 0) == ItlAWDLGroupRx::Sync)
            lastSyncClock = {timestamp, ic->ic_awdl_addr_gen, channel, clock};
        return;
    }
    const auto kind = ItlRxTiming::response(mtod(m, const uint8_t *), len);
    if (kind == ItlRxTiming::Kind::None || IEEE80211_IS_MULTICAST(wh->i_addr2))
        return;
    const bool awdl = ic->ic_awdl_addr_gen && IEEE80211_ADDR_EQ(wh->i_addr1, ic->ic_awdl_addr);
    if (!awdl && !IEEE80211_ADDR_EQ(wh->i_addr1, ic->ic_myaddr))
        return;

    // Single local RX clock, separate from paired TX/ACK or calibrated range reports.
    char sample[96];
    snprintf(sample, sizeof(sample), "%s %s channel=%u %s=%llu",
             awdl ? "AWDL" : "STA", kind == ItlRxTiming::Kind::Ftm ? "FTM" : "TM",
             channel, ItlRxTiming::name(clock), timestamp);
    device->setProperty("AirportItlwm-RxTiming", sample);
}

struct ItlHalService::EapolWork {
    struct task task;
    ItlHalService *owner;
    struct ieee80211com *ic;
    struct ieee80211_node *ni;
    mbuf_t m;
    uint32_t assoc_gen;
};

void ItlHalService::
enableEapolWorker(struct taskq *queue)
{
    enableEapolWorker(get80211Controller(), queue);
}

void ItlHalService::
enableEapolWorker(struct ieee80211com *ic, struct taskq *queue)
{
    if (!ic || !queue)
        return;
    eapolQueue = queue;
    static const char taskName[sizeof(authorizationTask.name)] = "itl_m4_authorize";
    if (ic == get80211Controller()) {
        task_set(&authorizationTask, [](void *arg) {
            auto *owner = static_cast<ItlHalService *>(arg);
            auto *ic = owner->get80211Controller();
            owner->getMainCommandGate()->runAction(
                [](OSObject *, void *ic, void *, void *, void *) -> IOReturn {
                    ieee80211_m4_authorize(ic);
                    return kIOReturnSuccess;
                }, ic);
            owner->release();
        }, this, taskName);
    } else {
        task_set(&sapAuthorizationTask, [](void *arg) {
            auto *ic = static_cast<struct ieee80211com *>(arg);
            auto *owner = static_cast<ItlHalService *>(ic->ic_eapol_worker);
            owner->getMainCommandGate()->runAction(
                [](OSObject *, void *ic, void *, void *, void *) -> IOReturn {
                    ieee80211_m4_authorize(ic);
                    return kIOReturnSuccess;
                }, ic);
            owner->release();
        }, ic, taskName);
    }
    ic->ic_eapol_worker = this;
    ic->ic_defer_eapol_key_input = deferEapol;
    ic->ic_schedule_m4_authorize = scheduleAuthorization;
    ic->ic_wait_rekey_m4 = [](struct ieee80211com *ic, struct ieee80211_node *ni,
        uint64_t cookie) -> int {
        auto *owner = static_cast<ItlHalService *>(ic->ic_eapol_worker);
        uint64_t deadline;
        clock_interval_to_deadline(1, kSecondScale, &deadline);
        while (cookie == ni->ni_m4.cookie && !ni->ni_m4.m4_tx_acked) {
            int result = owner->getMainCommandGate()->commandSleep(&ni->ni_m4,
                deadline, THREAD_UNINT);
            if (result != THREAD_AWAKENED)
                break;
        }
        return cookie == ni->ni_m4.cookie && ni->ni_m4.m4_tx_acked ? 0 : EAGAIN;
    };
    ic->ic_wake_rekey_m4 = [](struct ieee80211com *ic, struct ieee80211_node *ni) {
        auto *owner = static_cast<ItlHalService *>(ic->ic_eapol_worker);
        owner->getMainCommandGate()->commandWakeup(&ni->ni_m4);
    };
}

void ItlHalService::
scheduleAuthorization(struct ieee80211com *ic)
{
    auto *owner = static_cast<ItlHalService *>(ic->ic_eapol_worker);
    owner->retain();
    struct task *task = ic == owner->get80211Controller() ?
        &owner->authorizationTask : &owner->sapAuthorizationTask;
    if (!task_add(owner->eapolQueue, task))
        owner->release();
}

void ItlHalService::
deferEapol(struct ieee80211com *ic, mbuf_t m, struct ieee80211_node *ni)
{
    static_cast<ItlHalService *>(ic->ic_eapol_worker)->queueEapolWork(ic, m, ni);
}

void ItlHalService::
queueEapolWork(struct ieee80211com *ic, mbuf_t m, struct ieee80211_node *ni)
{
    auto *work = static_cast<EapolWork *>(IOMalloc(sizeof(EapolWork)));
    if (!work) {
        mbuf_freem(m);
        return;
    }
    work->owner = this;
    work->ic = ic;
    work->ni = ieee80211_ref_node(ni);
    work->m = m;
    work->assoc_gen = ni->ni_assoc_gen;
    static const char taskName[sizeof(work->task.name)] = "itl_eapol";
    task_set(&work->task, runEapolWork, work, taskName);
    retain();
    if (!task_add(eapolQueue, &work->task)) {
        ieee80211_release_node(ic, work->ni);
        mbuf_freem(m);
        IOFree(work, sizeof(*work));
        release();
    }
}

void ItlHalService::
runEapolWork(void *arg)
{
    auto *work = static_cast<EapolWork *>(arg);
    auto *owner = work->owner;
    const auto result = owner->getMainCommandGate()->runAction(
        [](OSObject *, void *arg, void *, void *, void *) -> IOReturn {
            auto *work = static_cast<EapolWork *>(arg);
            auto *ic = work->ic;
            if (work->ni->ni_assoc_gen == work->assoc_gen &&
                ((ic->ic_opmode == IEEE80211_M_HOSTAP &&
                    ic->ic_state == IEEE80211_S_RUN) ||
                 ic->ic_opmode != IEEE80211_M_STA ||
                 (ic->ic_state == IEEE80211_S_RUN && ic->ic_bss == work->ni)))
                ieee80211_eapol_key_input(ic, work->m, work->ni);
            else
                mbuf_freem(work->m);
            ieee80211_release_node(ic, work->ni);
            return kIOReturnSuccess;
        }, work);
    if (result != kIOReturnSuccess) {
        mbuf_freem(work->m);
        ieee80211_release_node(work->ic, work->ni);
    }
    IOFree(work, sizeof(*work));
    owner->release();
}

IOEthernetController *ItlHalService::
getController()
{
    return this->controller;
}

IOCommandGate *ItlHalService::
getMainCommandGate()
{
    return this->mainCommandGate;
}

IOWorkLoop *ItlHalService::
getMainWorkLoop()
{
    return this->mainWorkLoop;
}

void ItlHalService::
wakeupOn(void *ident)
{
    lck_mtx_lock(this->inner_lock);
    wakeup(ident);
    lck_mtx_unlock(this->inner_lock);
    if (this->mainCommandGate && this->mainWorkLoop) {
        if (this->mainWorkLoop->inGate()) {
            this->mainCommandGate->commandWakeup(ident);
        } else {
            this->mainCommandGate->runAction(
                [](OSObject *, void *gate, void *id, void *, void *) -> IOReturn {
                    static_cast<IOCommandGate *>(gate)->commandWakeup(id);
                    return kIOReturnSuccess;
                }, this->mainCommandGate, ident);
        }
    }
}

int ItlHalService::
tsleep_nsec(void *ident, int priority, const char *wmesg, uint64_t nsecs)
{
    if (this->mainWorkLoop && this->mainWorkLoop->inGate() && this->mainCommandGate) {
        const uint32_t inter = (priority & PCATCH) ? THREAD_INTERRUPTIBLE : THREAD_UNINT;
        int res;
        if (nsecs == UINT64_MAX) {
            res = this->mainCommandGate->commandSleep(ident, inter);
        } else {
            AbsoluteTime deadline = 0;
            uint64_t absDelta = 0;
            nanoseconds_to_absolutetime(nsecs, &absDelta);
            clock_absolutetime_interval_to_deadline(absDelta,
                reinterpret_cast<uint64_t *>(&deadline));
            res = this->mainCommandGate->commandSleep(ident, deadline, inter);
        }
        return res == THREAD_AWAKENED ? 0 :
            (res == THREAD_TIMED_OUT ? EWOULDBLOCK : EINTR);
    }
    struct timespec ts;
    int err;
    lck_mtx_lock(this->inner_lock);
    if (nsecs == UINT64_MAX) {
        err = msleep(ident, this->inner_lock, priority, wmesg, NULL);
    } else {
        ts.tv_sec = nsecs / 1000000000ULL;
        ts.tv_nsec = nsecs % 1000000000ULL;
        err = msleep(ident, this->inner_lock, priority, wmesg, &ts);
    }
    lck_mtx_unlock(this->inner_lock);
    return err;
}

void ItlHalService::
free()
{
    XYLog("%s\n", __PRETTY_FUNCTION__);
#ifdef AIRPORT_VTD
    if (dmaArena) {
        dmaArena->destroy();
        dmaArena = nullptr;
    }
#endif
    if (this->mainWorkLoop) {
        this->mainWorkLoop->release();
    }
    this->mainWorkLoop = NULL;
    if (this->mainCommandGate) {
        this->mainCommandGate->release();
    }
    this->mainCommandGate = NULL;
    if (this->controller) {
        this->controller->release();
    }
    if (this->inner_lock) {
        lck_attr_free(this->inner_attr);
        lck_mtx_free(this->inner_lock, this->inner_gp);
        lck_grp_free(this->inner_gp);
        lck_grp_attr_free(this->inner_gp_attr);
        this->inner_lock = NULL;
    }
    this->controller = NULL;
    super::free();
}

#ifdef AIRPORT_VTD
bool ItlHalService::prepareDma(IOPCIDevice *device, uint8_t addressBits, uint32_t blockCount,
                               bool enforce4GiBBoundary)
{
    if (dmaArena || !mainWorkLoop || mainWorkLoop->inGate()) {
        IOLog("AirportItlwm: DMA prepare refused (stage=%s)\n",
            dmaArena ? "already-created" : !mainWorkLoop ? "no-workloop" : "in-gate");
        return false;
    }
    dmaArena = ItlDmaArena::create(device, controller, addressBits, blockCount,
        enforce4GiBBoundary);
    if (!dmaArena)
        IOLog("AirportItlwm: DMA arena create failed (stage=arena bits=%u blocks=%u boundary4g=%d)\n",
            addressBits, blockCount, enforce4GiBBoundary ? 1 : 0);
    return dmaArena != nullptr;
}
#endif
