//
//  ItlDma.cpp
//  AirportItlwm
//
//  Created by laobamac on 2026/10/7.
//  Copyright © 2026 laobamac. All rights reserved.
//

#include "ItlDma.hpp"
#include <IOKit/IOLib.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <pexpert/pexpert.h>
#include <i386/cpuid.h>

static bool
itlDmaCpuIsAMD()
{
#if defined(__x86_64__) || defined(__i386__)
    uint32_t regs[4] = {};
    do_cpuid(0, regs);
    /* Vendor string is EBX, EDX, ECX: "Auth" "enti" "cAMD". */
    return regs[1] == 0x68747541 && regs[3] == 0x69746e65 && regs[2] == 0x444d4163;
#else
    return false;
#endif
}

static bool
itlDmaIommuParentPresent(OSObject *parent)
{
    if (!parent)
        return false;
    if (OSNumber *number = OSDynamicCast(OSNumber, parent))
        return number->unsigned64BitValue() != 0;
    if (OSData *data = OSDynamicCast(OSData, parent)) {
        const unsigned length = data->getLength();
        const uint8_t *bytes = (const uint8_t *)data->getBytesNoCopy();
        if (bytes && (length == 4 || length == 8)) {
            bool zero = true;
            for (unsigned i = 0; i < length; i++) {
                if (bytes[i]) {
                    zero = false;
                    break;
                }
            }
            return !zero;
        }
        /* Other OSData forms stay conservative. */
        return true;
    }
    return true;
}

static bool
itlDmaParseFlag(const char *name, const char *legacy, int *value)
{
    *value = 0;
    if (PE_parse_boot_argn(name, value, sizeof(*value)) != 0)
        return true;
    *value = 0;
    return PE_parse_boot_argn(legacy, value, sizeof(*value)) != 0;
}

static inline bool
itlDmaCandidateFits(uint64_t address, uint32_t size, bool noCross4GiB)
{
    if (!size || address > UINT64_MAX - size)
        return false;
    /*
     * A TB that ends on a 4 GiB boundary makes the device fetch the next TB with a wrong address, so the end
     * pointer is compared, not the last byte. Same rule as upstream iwl_txq_crosses_4g_boundary().
     */
    return !noCross4GiB || (address >> 32) == ((address + size) >> 32);
}

ItlDmaArena *ItlDmaArena::create(IOPCIDevice *device, IOService *owner, uint8_t bits,
                                 uint32_t blockCount, bool enforce4GiBBoundary)
{
    auto arena = new ItlDmaArena();
    if (!arena)
        return nullptr;
    if (!arena->initialize(device, owner, bits, blockCount, enforce4GiBBoundary)) {
        arena->destroy();
        return nullptr;
    }
    return arena;
}

bool ItlDmaArena::initialize(IOPCIDevice *pci, IOService *controller, uint8_t bits,
                             uint32_t requestedBlockCount, bool enforce4GiBBoundary)
{
    if (!pci || !controller || (bits != 36 && bits != 64) ||
        !requestedBlockCount || requestedBlockCount > MaxBlockCount)
        return false;
    blockCount = requestedBlockCount;
    this->enforce4GiBBoundary = enforce4GiBBoundary;
    device = pci;
    device->retain();
    owner = controller;
    /*
     * Drop observation properties from a previous arena on the same
     * device/controller before any failure path, so even an open failure
     * cannot be read as the last successful mode.
     */
    static const char *const staleProps[] = {
        "ItlwmDMAMapper", "ItlwmDMAMode", "ItlwmDMAReason", "ItlwmDMADirect",
        "ItlwmDMAAddressBits", "ItlwmDMAPoolBytes", "ItlwmDMARevision",
        "ItlwmDMA4GiBBoundary",
    };
    for (const char *prop : staleProps) {
        owner->removeProperty(prop);
        device->removeProperty(prop);
    }
    if (!device->open(owner)) {
        IOLog("AirportItlwm: DMA could not open PCI device\n");
        return false;
    }
    opened = true;
    int bootArg = 0;
    const bool forceDirect = itlDmaParseFlag("itlwmamd", "-itlwmamd", &bootArg);
    const bool forceVtd = itlDmaParseFlag("itlwmvtd", "-itlwmvtd", &bootArg);

    /*
     * "iommu-parent" is an OSNumber on the affected AMD hosts; only a
     * non-zero value means an IOMMU is reachable. Zero-valued OSData of
     * 4 or 8 bytes is the phandle-less form seen on AMD hosts. Any other
     * object stays conservative (treated as present) so Intel VT-d never
     * silently falls back to physical segments.
     */
    const bool hasIommu = itlDmaIommuParentPresent(device->getProperty("iommu-parent"));

    mapper = IOMapper::copyMapperForDevice(device);
    const char *mode = "device";
    const char *reason = "device-mapper";
    if (forceDirect && !forceVtd) {
        // -itlwmamd: physical segments, even if a mapper happens to exist.
        if (mapper) {
            mapper->release();
            mapper = nullptr;
        }
        mode = "direct";
        reason = "forced-direct";
    } else if (!mapper) {
        IOMapper::checkForSystemMapper();
        mapper = IOMapper::gSystem;
        if (mapper) {
            mapper->retain();
            mode = "system";
            reason = "system-mapper";
        } else if (!forceVtd && !hasIommu) {
            // No reachable IOMMU: IODMACommand with a null mapper returns physical segments.
            mode = "direct";
            reason = "no-iommu";
        } else if (!forceVtd && itlDmaCpuIsAMD()) {
            /*
             * AMD hosts may expose a non-zero or opaque iommu-parent while
             * no mapper is reachable. CPU vendor is the last resort and is
             * only consulted after both mapper lookups failed.
             */
            mode = "direct";
            reason = "amd-no-mapper";
        } else {
            IOLog("AirportItlwm: DMA mapper unavailable (stage=mapper iommu=%d forcedVtd=%d amd=%d)\n",
                hasIommu ? 1 : 0, forceVtd ? 1 : 0, itlDmaCpuIsAMD() ? 1 : 0);
            return false;
        }
    }
    const char *modeName = forceVtd && mapper ? "vtd-forced" : mode;
    if (forceVtd && mapper)
        reason = "forced-vtd";
    if (mapper) {
        // Only advertise the device mapper once one was actually found.
        owner->setProperty("IOPCIUseDeviceMapper", kOSBooleanTrue);
    } else {
        owner->removeProperty("IOPCIUseDeviceMapper");
        device->removeProperty("IOPCIUseDeviceMapper");
    }
    lock = IOSimpleLockAlloc();
    if (!lock)
        return false;

    /*
     * The 4 GiB rule is per allocation, not a ceiling on the pool. Clamping the mask to 32 bits would demand
     * the whole pool as low physically contiguous memory and fail on hosts that cannot provide it, so the pool
     * keeps its address width and allocate() skips the few candidates that straddle a boundary instead.
     */
    const uint64_t mask = (bits == 64 ? UINT64_MAX : ((1ULL << bits) - 1)) & ~(uint64_t(PageSize) - 1);
    for (uint32_t i = 0; i < blockCount; i++) {
        auto &block = blocks[i];
        block.memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            kIODirectionInOut | kIOMemoryHostPhysicallyContiguous | kIOMemoryMapperNone,
            BlockSize, mask);
        if (!block.memory) {
            IOLog("AirportItlwm: DMA arena allocation failed at block %u (stage=memory)\n", i);
            return false;
        }
        if (block.memory->prepare() != kIOReturnSuccess) {
            IOLog("AirportItlwm: DMA arena prepare failed at block %u (stage=memory)\n", i);
            return false;
        }
        block.prepared = true;
        block.command = IODMACommand::withSpecification(kIODMACommandOutputHost64,
            bits, BlockSize, IODMACommand::kMapped, BlockSize, PageSize, mapper);
        if (!block.command) {
            IOLog("AirportItlwm: DMA command creation failed at block %u (stage=command)\n", i);
            return false;
        }
        if (block.command->setMemoryDescriptor(block.memory) != kIOReturnSuccess) {
            IOLog("AirportItlwm: DMA command descriptor failed at block %u (stage=descriptor)\n", i);
            return false;
        }
        IODMACommand::Segment64 segment = {};
        uint64_t offset = 0;
        uint32_t count = 1;
        if (block.command->gen64IOVMSegments(&offset, &segment, &count) != kIOReturnSuccess ||
            count != 1 || segment.fLength != BlockSize || offset != BlockSize ||
            (segment.fIOVMAddr & (PageSize - 1)) ||
            segment.fIOVMAddr > UINT64_MAX - (BlockSize - 1) ||
            (bits < 64 && ((segment.fIOVMAddr + BlockSize - 1) >> bits))) {
            IOLog("AirportItlwm: DMA arena segment constraints failed at block %u\n", i);
            return false;
        }
        block.address = segment.fIOVMAddr;
        block.vaddr = block.memory->getBytesNoCopy();
        if (!block.vaddr) {
            IOLog("AirportItlwm: DMA block mapping failed at block %u (stage=vaddr)\n", i);
            return false;
        }
    }
#if __IO80211_TARGET == __MAC_15_2
    owner->setProperty("ItlwmDMARevision", "sequoia-vtd-1");
#else
    owner->setProperty("ItlwmDMARevision", "tahoe-vtd-1");
#endif
    owner->setProperty("ItlwmDMAMapper", mode);
    owner->setProperty("ItlwmDMAMode", modeName);
    owner->setProperty("ItlwmDMAReason", reason);
    owner->setProperty("ItlwmDMAAddressBits", bits, 32);
    owner->setProperty("ItlwmDMAPoolBytes", blockCount * BlockSize, 32);
    if (!mapper)
        owner->setProperty("ItlwmDMADirect", kOSBooleanTrue);
    device->setProperty("ItlwmDMAMapper", mode);
    device->setProperty("ItlwmDMAMode", modeName);
    device->setProperty("ItlwmDMAReason", reason);
    device->setProperty("ItlwmDMAAddressBits", bits, 32);
    device->setProperty("ItlwmDMAPoolBytes", blockCount * BlockSize, 32);
    if (!mapper)
        device->setProperty("ItlwmDMADirect", kOSBooleanTrue);
    const OSObject *boundary = enforce4GiBBoundary ? kOSBooleanTrue : kOSBooleanFalse;
    owner->setProperty("ItlwmDMA4GiBBoundary", boundary);
    device->setProperty("ItlwmDMA4GiBBoundary", boundary);
    IOLog("AirportItlwm: DMA mode=%s mapper=%s reason=%s bits=%u pool=%u MiB boundary4g=%d\n",
        modeName, mode, reason, bits, blockCount, enforce4GiBBoundary ? 1 : 0);
    return true;
}

bool ItlDmaArena::allocate(uint32_t size, uint32_t alignment, ItlDmaBuffer &buffer)
{
    if (buffer.arena || !size || size > BlockSize)
        return false;
    if (!alignment)
        alignment = 1;
    if ((alignment & (alignment - 1)) || alignment > BlockSize)
        return false;
    const uint32_t pages = (size + PageSize - 1) / PageSize;
    IOSimpleLockLock(lock);
    for (uint32_t b = 0; b < blockCount; b++) {
        auto &block = blocks[b];
        for (uint32_t p = 0; p + pages <= PagesPerBlock; p++) {
            const uint64_t candidate = block.address + uint64_t(p) * PageSize;
            if (block.runs[p] || (candidate & (alignment - 1)) ||
                !itlDmaCandidateFits(candidate, size, enforce4GiBBoundary))
                continue;
            uint32_t n = 1;
            while (n < pages && !block.runs[p + n])
                n++;
            if (n != pages) {
                p += n;
                continue;
            }
            block.runs[p] = pages;
            for (n = 1; n < pages; n++)
                block.runs[p + n] = Occupied;
            usedPages += pages;
            if (usedPages > highWaterPages)
                highWaterPages = usedPages;
            buffer.arena = this;
            buffer.vaddr = static_cast<uint8_t *>(block.vaddr) + p * PageSize;
            buffer.address = block.address + uint64_t(p) * PageSize;
            buffer.size = size;
            buffer.block = b;
            buffer.page = p;
            buffer.pages = pages;
            IOSimpleLockUnlock(lock);
            bzero(buffer.vaddr, pages * PageSize);
            return true;
        }
    }
    uint32_t failure = ++failures;
    uint32_t used = usedPages;
    IOSimpleLockUnlock(lock);
    if (failure == 1 || !(failure & (failure - 1)))
        IOLog("AirportItlwm: DMA pool exhausted size=%u used=%u failures=%u\n", size, used * PageSize, failure);
    return false;
}

void ItlDmaArena::deallocate(ItlDmaBuffer &buffer)
{
    if (!buffer.arena)
        return;
    IOSimpleLockLock(lock);
    if (buffer.arena != this || buffer.block >= blockCount || !buffer.pages ||
        buffer.page + buffer.pages > PagesPerBlock ||
        blocks[buffer.block].runs[buffer.page] != buffer.pages) {
        IOSimpleLockUnlock(lock);
        panic("AirportItlwm: invalid DMA pool release");
    }
    auto &block = blocks[buffer.block];
    if (recyclingDeferred) {
        block.runs[buffer.page] |= Retired;
    } else {
        for (uint32_t n = 0; n < buffer.pages; n++)
            block.runs[buffer.page + n] = 0;
        usedPages -= buffer.pages;
    }
    IOSimpleLockUnlock(lock);
    bzero(&buffer, sizeof(buffer));
}

void ItlDmaArena::deferRecycling()
{
    IOSimpleLockLock(lock);
    recyclingDeferred = true;
    IOSimpleLockUnlock(lock);
}

void ItlDmaArena::reclaim()
{
    if (device->configRead16(kIOPCIConfigCommand) & kIOPCICommandBusMaster)
        return;
    IOSimpleLockLock(lock);
    for (uint32_t b = 0; b < blockCount; b++) {
        auto &block = blocks[b];
        for (uint32_t p = 0; p < PagesPerBlock; p++) {
            uint16_t run = block.runs[p];
            if (!(run & Retired) || run == Occupied)
                continue;
            uint32_t count = run & ~Retired;
            for (uint32_t n = 0; n < count; n++)
                block.runs[p + n] = 0;
            usedPages -= count;
            p += count - 1;
        }
    }
    recyclingDeferred = false;
    IOSimpleLockUnlock(lock);
}

void ItlDmaArena::destroy()
{
    IOLog("AirportItlwm: DMA teardown used=%u high-water=%u failures=%u\n",
        usedPages * PageSize, highWaterPages * PageSize, failures);
    if (opened)
        device->setBusMasterEnable(false);
    for (uint32_t i = 0; i < blockCount; i++) {
        auto &block = blocks[i];
        if (block.command) {
            block.command->clearMemoryDescriptor();
            block.command->release();
        }
        if (block.memory) {
            if (block.prepared)
                block.memory->complete();
            block.memory->release();
        }
    }
    if (mapper)
        mapper->release();
    if (opened)
        device->close(owner);
    if (device)
        device->release();
    if (lock)
        IOSimpleLockFree(lock);
    delete this;
}
