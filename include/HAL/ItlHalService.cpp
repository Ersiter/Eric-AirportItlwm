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
#include "ItlLari.hpp"
#include <IOKit/acpi/IOACPIPlatformDevice.h>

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

namespace ItlLari {
static bool wifiPackage(IOACPIPlatformDevice *device, const char *method, uint32_t &value)
{
    if (!device || device->validateObject(method) != kIOReturnSuccess)
        return false;
    OSObject *result = nullptr;
    if (device->evaluateObject(method, &result) != kIOReturnSuccess || !result)
        return false;
    auto *table = OSDynamicCast(OSArray, result);
    auto *rev = table ? OSDynamicCast(OSNumber, table->getObject(0)) : nullptr;
    bool found = false;
    if (rev && !rev->unsigned64BitValue()) {
        for (unsigned i = 1; i < table->getCount(); ++i) {
            auto *pair = OSDynamicCast(OSArray, table->getObject(i));
            if (!pair || pair->getCount() != 2)
                continue;
            auto *domain = OSDynamicCast(OSNumber, pair->getObject(0));
            auto *data = OSDynamicCast(OSNumber, pair->getObject(1));
            if (domain && domain->unsigned64BitValue() == 7 && data && data->unsigned64BitValue() <= UINT32_MAX) {
                value = data->unsigned32BitValue();
                found = true;
                break;
            }
        }
    }
    result->release();
    return found;
}

static void acpiDsm(IOACPIPlatformDevice *device, Tables &out, IOPCIDevice *pci)
{
    pci->removeProperty("AirportItlwm-DsmRaw");
    if (!device) {
        pci->setProperty("AirportItlwm-DsmNode", "none");
        pci->setProperty("AirportItlwm-DsmQuery", "no ACPI device");
        return;
    }
    char path[256];
    int pathLength = sizeof(path);
    const auto *plane = IORegistryEntry::getPlane("IOACPIPlane");
    pci->setProperty("AirportItlwm-DsmNode",
        plane && device->getPath(path, &pathLength, plane) ? path : device->getName());
    const uint8_t guid[] = {0xbf, 0x02, 0x12, 0xf2, 0x78, 0x8f, 0xc6, 0x4d,
                            0xa5, 0xb3, 0x1f, 0x73, 0x8e, 0x28, 0x5a, 0xde};
    OSObject *args[] = {OSData::withBytes(guid, sizeof(guid)), OSNumber::withNumber(0ULL, 32),
                        nullptr, OSArray::withCapacity(1)};
    if (args[0] && args[1] && args[3]) {
        for (unsigned i = 0; i < Count; ++i) {
            if (i == 5 || i == 11 || (i && !(out.dsm[Query] & (1U << i))))
                continue;
            args[2] = OSNumber::withNumber(i, 32);
            if (!args[2])
                break;
            OSObject *result = nullptr;
            auto err = device->evaluateObject("_DSM", &result, args, 4);
            // Try the buffer convention only when the package query failed.
            // A returned zero mask is an explicit answer.
            if (i == Query && (err != kIOReturnSuccess || !result)) {
                if (result)
                    result->release();
                result = nullptr;
                args[3]->release();
                const uint8_t empty = 0;
                args[3] = OSData::withBytes(&empty, sizeof(empty));
                if (args[3])
                    err = device->evaluateObject("_DSM", &result, args, 4);
            }
            args[2]->release();
            args[2] = nullptr;
            if (err != kIOReturnSuccess || !result) {
                if (result)
                    result->release();
                if (i == Query) {
                    if (err != kIOReturnSuccess)
                        pci->setProperty("AirportItlwm-DsmQuery", uint32_t(err), 32);
                    else
                        pci->setProperty("AirportItlwm-DsmQuery", "no result");
                    break;
                }
                continue;
            }
            uint32_t value = 0;
            const unsigned width = i == DisableSrd || i == Indonesia5G2 ? 1 : 4;
            bool valid = false;
            if (auto *number = OSDynamicCast(OSNumber, result)) {
                valid = number->unsigned64BitValue() <= (width == 1 ? UINT8_MAX : UINT32_MAX);
                value = number->unsigned32BitValue();
            } else if (auto *data = OSDynamicCast(OSData, result)) {
                const unsigned len = data->getLength();
                valid = len != 0;
                if (valid)
                    memcpy(&value, data->getBytesNoCopy(), len < width ? len : width);
            }
            if (i == Query) {
                char raw[96];
                if (auto *data = OSDynamicCast(OSData, result)) {
                    snprintf(raw, sizeof(raw), "Buffer bytes=%u first=0x%02x value=0x%x",
                        data->getLength(), unsigned(value & 0xff), value);
                } else if (auto *number = OSDynamicCast(OSNumber, result)) {
                    snprintf(raw, sizeof(raw), "Integer bits=%u value=0x%llx",
                        unsigned(number->numberOfBits()), number->unsigned64BitValue());
                } else {
                    snprintf(raw, sizeof(raw), "unexpected type");
                }
                pci->setProperty("AirportItlwm-DsmRaw", raw);
                pci->setProperty("AirportItlwm-DsmQuery", !valid ? "invalid" : !value ? "unsupported" :
                    OSDynamicCast(OSData, args[3]) ? "buffer" : "package");
            }
            result->release();
            if (valid) {
                out.dsm[i] = value;
                out.valid |= 1U << i;
            }
        }
    }
    for (auto *arg : args) {
        if (arg)
            arg->release();
    }
    if (out.dsm[Query])
        out.source = Acpi;
}

static bool readVariable(IORegistryEntry *options, const char *key, uint8_t rev,
                         void *dst, unsigned size)
{
    OSObject *object = options ? options->copyProperty(key) : nullptr;
    if (!object)
        return false;
    auto *data = OSDynamicCast(OSData, object);
    const bool valid = data && data->getLength() >= size + 1 &&
        *static_cast<const uint8_t *>(data->getBytesNoCopy()) == rev;
    if (valid)
        memcpy(dst, data->getBytesNoCopy(1, size), size);
    object->release();
    return valid;
}

static bool wifiFields(IOACPIPlatformDevice *device, const char *name,
                       uint32_t *fields, unsigned capacity, unsigned &count, unsigned &rev)
{
    if (!device || device->validateObject(name) != kIOReturnSuccess)
        return false;
    OSObject *result = nullptr;
    if (device->evaluateObject(name, &result) != kIOReturnSuccess || !result)
        return false;
    auto *table = OSDynamicCast(OSArray, result);
    auto *revision = table ? OSDynamicCast(OSNumber, table->getObject(0)) : nullptr;
    bool valid = false;
    if (revision && revision->unsigned64BitValue() <= 5) {
        rev = revision->unsigned32BitValue();
        for (unsigned i = 1; i < table->getCount(); i++) {
            auto *pkg = OSDynamicCast(OSArray, table->getObject(i));
            if (!pkg || pkg->getCount() < 2)
                continue;
            auto *domain = OSDynamicCast(OSNumber, pkg->getObject(0));
            if (!domain || domain->unsigned64BitValue() != 7)
                continue;
            count = pkg->getCount() - 1;
            if (count > capacity)
                break;
            unsigned n = 0;
            for (; n < count; n++) {
                auto *entry = OSDynamicCast(OSNumber, pkg->getObject(n + 1));
                if (!entry || entry->unsigned64BitValue() > UINT32_MAX)
                    break;
                fields[n] = entry->unsigned32BitValue();
            }
            valid = n == count;
            break;
        }
    }
    result->release();
    return valid;
}

// ACPI returns a revision followed by domain packages. UEFI stores the
// revision and mode before the same chain data. Validate before copying.
static bool powerTable(IOACPIPlatformDevice *device, IORegistryEntry *options,
                       const char *name, Power &power, ChainLimits *profile)
{
    const auto parse = [&](Source source, unsigned rev, uint32_t mode,
                           const uint8_t *data, unsigned count) {
        if (profile) {
            if (rev > 3 || (source == Uefi && rev < 2) ||
                (profile == &power.standalone && (rev < 2 || rev != power.normal.revision)))
                return false;
            const unsigned bands = rev == 0 ? 5 : rev == 3 ? 12 : 11;
            if (count != bands * (rev >= 2 ? 4 : 2))
                return false;
            for (unsigned i = 0; i < 2; i++)
                memcpy(profile->values[i], data + i * bands, bands);
            profile->source = source;
            profile->revision = rev;
            profile->enabled = mode & 1;
            if (profile == &power.normal && source == Acpi)
                power.flags = mode >> 1;
        } else {
            if (rev > 4 || (source == Uefi && rev < 3))
                return false;
            const unsigned bands = rev == 4 ? 4 : rev >= 2 ? 3 : 2;
            const unsigned profiles = rev < 3 ? 3 : mode;
            if (profiles < 3 || profiles > 8 || count != 3 * bands * (rev < 3 ? 3 : 8))
                return false;
            for (unsigned i = 0; i < profiles; i++) {
                memcpy(power.geo[i], data + 3 * i * bands, 3 * bands);
                if (source == Acpi)
                    for (unsigned j = bands; j < 4; j++)
                        memcpy(power.geo[i][j], power.geo[i][1], 3);
            }
            power.geoSource = source;
            power.geoRevision = rev;
            power.geoProfiles = profiles;
        }
        return true;
    };

    if (options) {
        char key[90];
        snprintf(key, sizeof(key), "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlan%s", name);
        OSObject *object = options->copyProperty(key);
        auto *value = OSDynamicCast(OSData, object);
        const unsigned header = profile ? 5 : 2;
        bool valid = false;
        if (value && value->getLength() >= header) {
            const auto *raw = static_cast<const uint8_t *>(value->getBytesNoCopy());
            uint32_t mode = raw[1];
            if (profile)
                memcpy(&mode, raw + 1, sizeof(mode));
            valid = parse(Uefi, raw[0], le32toh(mode), raw + header, value->getLength() - header);
        }
        if (object)
            object->release();
        if (valid)
            return true;
    }

    uint32_t fields[97];
    unsigned count, rev;
    if (!wifiFields(device, name, fields, 97, count, rev))
        return false;
    const unsigned header = profile || rev >= 3 ? 1 : 0;
    uint8_t data[96];
    if (count - header > sizeof(data))
        return false;
    for (unsigned i = header; i < count; i++) {
        if (fields[i] > 255)
            return false;
        data[i - header] = fields[i];
    }
    return parse(Acpi, rev, fields[0], data, count - header);
}

static void approvedSystems(bool &gain, bool &tas)
{
    // Intel fw/regulatory.c. Use exact vendor names only. OpenCore placeholders
    // and systems requiring a second board-vendor match do not qualify.
    auto *root = IORegistryEntry::fromPath("IODeviceTree:/");
    if (!root)
        return;
    auto *object = root->copyProperty("manufacturer");
    auto *data = OSDynamicCast(OSData, object);
    char vendor[64] = {};
    if (data && data->getLength() && data->getLength() < sizeof(vendor))
        memcpy(vendor, data->getBytesNoCopy(), data->getLength());
    if (object)
        object->release();
    root->release();
    const auto match = [&](const char *name) { return strcmp(vendor, name) == 0; };
    const bool both = match("HP") || match("SAMSUNG ELECTRONICS CO., LTD") ||
        match("Samsung") || match("Dell Inc.") || match("Alienware") ||
        match("Microsoft Corporation") || match("HONOR") ||
        match("ASUSTeK COMPUTER INC.") || match("ASUS");
    gain = both || match("Razer") || match("WIKO") || match("XIAOMI");
    tas = both || match("LENOVO") || match("Acer") || match("Micro-Star International Co., Ltd.");
}

static void antennaTables(IOACPIPlatformDevice *device, IORegistryEntry *trusted, Tables &out)
{
    bool gainApproved = false, tasApproved = false;
    approvedSystems(gainApproved, tasApproved);
    uint32_t fields[25];
    unsigned count, rev;
    if (gainApproved) {
        auto &a = out.antenna;
        struct RawGain { uint32_t flags; int8_t values[24]; } __packed raw = {};
        const char *key = "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlanPPAG";
        for (unsigned revision = 5; trusted && revision > 0; revision--) {
            const unsigned bands = revision == 5 ? 12 : 11;
            if (!readVariable(trusted, key, revision, &raw, 4 + 2 * bands))
                continue;
            a.source = Uefi;
            a.revision = revision;
            a.flags = le32toh(raw.flags);
            for (unsigned chain = 0; chain < 2; chain++)
                memcpy(a.gain[chain], raw.values + chain * bands, bands);
            break;
        }
        if (a.source == None && wifiFields(device, "PPAG", fields, 25, count, rev)) {
            const unsigned bands = rev == 5 ? 12 : rev == 0 ? 5 : 11;
            if (count == 1 + 2 * bands) {
                a.source = Acpi;
                a.revision = rev;
                a.flags = fields[0];
                for (unsigned i = 0; i < 2 * bands; i++) {
                    if (fields[i + 1] > 255) {
                        a = {};
                        break;
                    }
                    a.gain[i / bands][i % bands] = static_cast<int8_t>(fields[i + 1]);
                }
            }
        }
        if (a.revision < 4)
            a.flags &= a.revision < 3 ? 0x3 : 0x7ff;
    }

    Tas t = {};
    struct RawTas { uint32_t flags; uint8_t count; uint16_t list[16]; } __packed raw = {};
    const char *key = "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlanWTAS";
    for (unsigned revision = 2; trusted && revision > 0; revision--) {
        if (!readVariable(trusted, key, revision, &raw, sizeof(raw)) || raw.count > 16)
            continue;
        t.source = Uefi;
        t.revision = revision;
        t.selection = le32toh(raw.flags);
        t.count = raw.count;
        for (unsigned i = 0; i < t.count; ++i)
            t.blocked[i] = le16toh(raw.list[i]);
        break;
    }
    if (t.source == None) {
        if (!wifiFields(device, "WTAS", fields, 18, count, rev) ||
            rev > 2 || count != 18 || fields[1] > 16)
            return;
        t.source = Acpi;
        t.revision = rev;
        t.selection = fields[0];
        t.count = fields[1];
        for (unsigned i = 0; i < t.count; i++) {
            if (fields[i + 2] > 0xffff)
                return;
            t.blocked[i] = fields[i + 2];
        }
    }
    if (!tasApproved && (!t.block(0x5553) || !t.block(0x4341)))
        return;
    out.tas = t;
}

void readMaps(Maps &maps, unsigned geoProfiles, unsigned apVersion)
{
    auto *options = IORegistryEntry::fromPath("IODeviceTree:/options");
    if (!options)
        return;
    if (geoProfiles && readVariable(options,
        "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlanSarGeoOffsetMapping",
        1, maps.sar.entries, sizeof(maps.sar.entries))) {
        for (auto &entry : maps.sar.entries) {
            if ((entry >> 4) > geoProfiles)
                entry &= 0x0f;
            if ((entry & 15) > geoProfiles)
                entry &= 0xf0;
        }
        maps.hasSar = true;
    }
    if (apVersion == 1 || apVersion == 2)
        maps.hasAp = readVariable(options,
            "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:CnvUefiWlanUATS",
            1, maps.ap.uats, sizeof(maps.ap.uats));
    if (apVersion == 2 && readVariable(options,
        "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:CnvUefiWlanUNEB",
        1, maps.ap.uneb, sizeof(maps.ap.uneb)))
        maps.hasAp = true;
    options->release();
}

Tables read(IOPCIDevice *device, bool antennas)
{
    Tables out = {};
    auto *entry = device->copyProperty("acpi-device");
    auto *acpi = entry ? static_cast<IOACPIPlatformDevice *>(entry->metaCast("IOACPIPlatformDevice")) : nullptr;
    if (!acpi) {
        if (entry)
            entry->release();
        auto *property = device->copyProperty("acpi-path");
        auto *path = OSDynamicCast(OSString, property);
        entry = path ? IORegistryEntry::fromPath(path->getCStringNoCopy()) : nullptr;
        if (property)
            property->release();
        acpi = entry ? static_cast<IOACPIPlatformDevice *>(entry->metaCast("IOACPIPlatformDevice")) : nullptr;
    }
    auto *options = IORegistryEntry::fromPath("IODeviceTree:/options");
    // GLUI takes precedence over GLAI. On x86 unknown or unlocked tables
    // cannot provide GeneralCfg/WBEM. Do not probe writability by writing EFI.
    uint8_t glui = 0;
    uint32_t glai = 0;
    const bool locked = (readVariable(options, "6C5BED75-0EE8-4D45-980B-4D8131BA84B5:UefiCnvCommonGLUI",
                          0, &glui, sizeof(glui)) && (glui == 1 || glui == 2)) ||
        (wifiPackage(acpi, "GLAI", glai) && (glai == 1 || glai == 2));
    const auto wifiTable = [options](const char *name, uint8_t rev, void *dst, unsigned size) {
        char key[90];
        snprintf(key, sizeof(key), "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlan%s", name);
        return readVariable(options, key, rev, dst, size);
    };
    uint32_t functions[32] = {};
    if (locked && wifiTable("GeneralCfg", 4, functions, sizeof(functions)) && functions[Query]) {
        out.source = Uefi;
        device->setProperty("AirportItlwm-DsmQuery", "UEFI");
        out.valid = functions[Query] | 1U;
        for (unsigned i = 0; i < Count; ++i)
            if (out.valid & (1U << i))
                out.dsm[i] = functions[i];
    } else {
        acpiDsm(acpi, out, device);
    }
    if (locked && wifiTable("WBEM", 0, &out.wbem, sizeof(out.wbem)))
        out.wbemSource = Uefi;
    else if (wifiPackage(acpi, "WBEM", out.wbem))
        out.wbemSource = Acpi;
    // WBEM revision 0 defines only Japan and South Korea.
    out.wbem &= 0x3U;
    auto *trusted = locked ? options : nullptr;
    if (antennas)
        antennaTables(acpi, trusted, out);
    auto &power = out.power;
    if (powerTable(acpi, trusted, "WRDS", power, &power.normal) && power.normal.enabled) {
        if (power.normal.revision >= 2)
            powerTable(acpi, trusted, "WSSS", power, &power.standalone);
        powerTable(acpi, trusted, "WGDS", power, nullptr);
    }
    if (wifiTable("Puncturing", 0, &out.puncturing, sizeof(out.puncturing)))
        out.puncturingSource = Uefi;
    if (entry)
        entry->release();
    if (options)
        options->release();
    device->setProperty("AirportItlwm-SarSource", !power.normal.enabled ? "none" :
        power.normal.source == Uefi ? "UEFI" : "ACPI");
    device->setProperty("AirportItlwm-DsmSource", out.source == Uefi ? "UEFI" :
        out.source == Acpi ? "ACPI" : "none");
    device->setProperty("AirportItlwm-WbemSource", out.wbemSource == Uefi ? "UEFI" :
        out.wbemSource == Acpi ? "ACPI" : "none");
    return out;
}
}
