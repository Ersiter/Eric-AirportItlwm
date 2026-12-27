// A single producer supplies all queues. The active RB class has room for
// two polls per queue. Larger contiguous clusters are requested on demand.
struct iwx_rx_refill {
    struct Buffer {
        mbuf_t m;
        uint64_t address;
    };
    struct Bin {
        Buffer *slots;
        unsigned size, count, limit;
        bool active;
    } bins[3];
    IOSimpleLock *lock;
    IOWorkLoop *loop;
    IOInterruptEventSource *kick;
    IOMbufNaturalMemoryCursor *cursor;
    bool scheduled;
};

static constexpr unsigned iwx_refill_batch = 8;

static void
iwx_refill_packets(iwx_softc *sc)
{
    auto &pool = *sc->rxq.refill;
    bool blocked[nitems(pool.bins)] = {};
    for (unsigned b = 0; b < nitems(pool.bins); ++b) {
        auto &bin = pool.bins[b];
        IOSimpleLockLock(pool.lock);
        unsigned needed = bin.active ? bin.limit - bin.count : 0;
        IOSimpleLockUnlock(pool.lock);
        // Bound each action even if a busy RX queue keeps consuming stock.
        while (needed >= iwx_refill_batch) {
            mbuf_t list = nullptr;
            unsigned chunks = 1;
            if (mbuf_allocpacket_list(iwx_refill_batch, MBUF_DONTWAIT, bin.size, &chunks, &list)) {
                __atomic_fetch_add(&sc->rxq.refill_failures, 1, __ATOMIC_RELAXED);
                break;
            }
            iwx_rx_refill::Buffer ready[iwx_refill_batch];
            unsigned count = 0;
            while (list) {
                mbuf_t m = list;
                list = mbuf_nextpkt(m);
                mbuf_setnextpkt(m, nullptr);
                if (mbuf_next(m) || mbuf_trailingspace(m) + mbuf_len(m) < bin.size) {
                    mbuf_freem(m);
                    continue;
                }
                mbuf_setlen(m, bin.size);
                mbuf_pkthdr_setlen(m, bin.size);
                uint64_t address = 0;
#ifdef AIRPORT_VTD
                if (pool.cursor && bin.size == IWX_RBUF_HALF) {
                    IOPhysicalSegment segment;
                    if (pool.cursor->getPhysicalSegments(m, &segment, 1) == 1 &&
                        segment.length == bin.size && !(segment.location & (bin.size - 1)) &&
                        sc->sc_dmat->fitsDirectRx(segment.location, bin.size))
                        address = segment.location;
                }
#endif
                ready[count++] = {m, address};
            }
            IOSimpleLockLock(pool.lock);
            for (unsigned i = 0; i < count; ++i)
                bin.slots[bin.count++] = ready[i];
            IOSimpleLockUnlock(pool.lock);
            if (count != iwx_refill_batch)
                break;
            needed -= count;
        }
        // Don't retry failed allocations until another consumer asks.
        blocked[b] = needed >= iwx_refill_batch;
    }
    IOSimpleLockLock(pool.lock);
    bool retry = false;
    for (unsigned i = 0; i < nitems(pool.bins); ++i) {
        const auto &bin = pool.bins[i];
        retry |= !blocked[i] && bin.active && bin.limit - bin.count >= iwx_refill_batch;
    }
    pool.scheduled = retry;
    IOSimpleLockUnlock(pool.lock);
    if (retry)
        pool.kick->interruptOccurred(nullptr, nullptr, 0);
}

mbuf_t
iwx_take_rx_buffer(iwx_rx_ring &ring, size_t length, uint64_t *dma)
{
    auto *pool = ring.refill;
    if (!pool || (dma && !pool->cursor))
        return nullptr;
    const unsigned index = length > IWX_RBUF_SIZE ? 2 :
        (ring.rb_size == IWX_RBUF_HALF && length <= IWX_RBUF_HALF ? 0 : 1);
    auto &bin = pool->bins[index];
    mbuf_t m = nullptr;
    IOSimpleLockLock(pool->lock);
    bin.active = true;
    if (bin.count && (!dma || bin.slots[bin.count - 1].address)) {
        const auto &item = bin.slots[--bin.count];
        m = item.m;
        if (dma)
            *dma = item.address;
    }
    const bool kick = !pool->scheduled && bin.limit - bin.count >= iwx_refill_batch;
    if (kick)
        pool->scheduled = true;
    IOSimpleLockUnlock(pool->lock);
    __atomic_fetch_add(m ? &ring.refill_hits : &ring.refill_misses, 1, __ATOMIC_RELAXED);
    if (kick)
        pool->kick->interruptOccurred(nullptr, nullptr, 0);
    return m;
}

static void
iwx_release_refill(iwx_rx_refill *pool)
{
    OSSafeReleaseNULL(pool->cursor);
    OSSafeReleaseNULL(pool->kick);
    OSSafeReleaseNULL(pool->loop);
    if (pool->lock)
        IOSimpleLockFree(pool->lock);
    for (auto &bin : pool->bins) {
        while (bin.count)
            mbuf_freem(bin.slots[--bin.count].m);
        if (bin.slots)
            ::free(bin.slots);
    }
    ::free(pool);
}

static void
iwx_stop_refill(iwx_softc *sc)
{
    auto *pool = sc->rxq.refill;
    if (!pool)
        return;
    pool->loop->removeEventSource(pool->kick);
    for (unsigned q = 0; q < sc->sc_rx_queues; ++q)
        iwx_rxq(sc, q).refill = nullptr;
    iwx_release_refill(pool);
}

void ItlIwx::
iwx_start_refill()
{
    auto *pool = static_cast<iwx_rx_refill *>(
        malloc(sizeof(iwx_rx_refill), 0, M_WAITOK | M_ZERO));
    if (!pool)
        return;
    const unsigned sizes[] = {IWX_RBUF_HALF, IWX_RBUF_SIZE, 4 * IWX_RBUF_SIZE};
    for (unsigned i = 0; i < nitems(sizes); ++i) {
        auto &bin = pool->bins[i];
        bin.size = sizes[i];
        bin.active = bin.size == com.rxq.rb_size;
        bin.limit = com.sc_rx_queues * (bin.active ? 2 * IWX_RX_POLL_BUDGET : iwx_refill_batch);
        bin.slots = static_cast<iwx_rx_refill::Buffer *>(
            malloc(bin.limit * sizeof(*bin.slots), 0, M_WAITOK));
        if (!bin.slots) {
            iwx_release_refill(pool);
            return;
        }
    }
    pool->lock = IOSimpleLockAlloc();
    pool->loop = IOWorkLoop::workLoop();
    pool->kick = IOInterruptEventSource::interruptEventSource(this,
        [](OSObject *owner, IOInterruptEventSource *, int) {
            iwx_refill_packets(&static_cast<ItlIwx *>(owner)->com);
        });
    if (!pool->lock || !pool->loop || !pool->kick ||
        pool->loop->addEventSource(pool->kick) != kIOReturnSuccess) {
        iwx_release_refill(pool);
        return;
    }
#ifdef AIRPORT_VTD
    if (com.rxq.rb_size == IWX_RBUF_HALF && com.sc_dmat->supportsDirectRx())
        pool->cursor = IOMbufNaturalMemoryCursor::withSpecification(IWX_RBUF_HALF, 1);
#endif
    for (unsigned q = 0; q < com.sc_rx_queues; ++q)
        iwx_rxq(&com, q).refill = pool;
    pool->scheduled = true;
    pool->kick->enable();
    pool->kick->interruptOccurred(nullptr, nullptr, 0);
}
