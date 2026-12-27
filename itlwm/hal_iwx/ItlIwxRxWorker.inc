// Each RSS vector owns one bounded batch. Only the main workloop touches
// device registers, command gates, BA/key state and STA/AWDL consumers.
struct iwx_rx_worker {
    IOWorkLoop *loop;
    IOInterruptEventSource *kick;
    enum Phase : unsigned { Idle, Collecting, Ready, Delivering } phase;
    struct {
        mbuf_t packet;
        unsigned page;
    } entries[IWX_RX_POLL_BUDGET];
    unsigned count, slots, fragments, first_fragment, dropped;
    unsigned hw, cursor, write, last_id;
    bool discard;
    int error, bad_slot, bad_id;
};

static unsigned
iwx_rx_closed(const iwx_rx_ring &ring, bool legacy)
{
    const uint16_t closed = legacy ?
        le16toh(static_cast<volatile iwx_rb_status *>(ring.stat)->closed_rb_num) :
        le16toh(*static_cast<volatile uint16_t *>(ring.stat));
    __sync_synchronize();
    return closed & (ring.count - 1);
}

void ItlIwx::
iwx_stop_rx_workers()
{
    // Remove in reverse order. An action can search up to its own index
    // without racing removal of an earlier entry. Removal takes its gate.
    for (unsigned n = com.sc_rx_queues; n > 1; --n) {
        auto &ring = iwx_rxq(&com, n - 1);
        auto *worker = ring.worker;
        if (!worker)
            continue;
        worker->loop->removeEventSource(worker->kick);
        worker->kick->release();
        worker->loop->release();
        for (auto &entry : worker->entries)
            if (entry.packet)
                mbuf_freem(entry.packet);
        ::free(worker);
        ring.worker = nullptr;
        ring.poll_pending = false;
        ++ring.service_cookie;
    }
    iwx_stop_refill(&com);
}

int ItlIwx::
iwx_start_rx_workers()
{
    for (unsigned q = 1; q < com.sc_rx_queues; ++q) {
        auto *worker = static_cast<iwx_rx_worker *>(
            malloc(sizeof(iwx_rx_worker), 0, M_WAITOK | M_ZERO));
        if (!worker) {
            iwx_stop_rx_workers();
            return ENOMEM;
        }
        worker->loop = IOWorkLoop::workLoop();
        worker->kick = IOInterruptEventSource::interruptEventSource(this,
            [](OSObject *owner, IOInterruptEventSource *sender, int) {
                auto *that = static_cast<ItlIwx *>(owner);
                for (unsigned i = 1; i < that->com.sc_rx_queues; ++i) {
                    auto *w = iwx_rxq(&that->com, i).worker;
                    if (w && w->kick == sender) {
                        that->iwx_collect_rx(i);
                        return;
                    }
                }
            });
        if (!worker->loop || !worker->kick ||
            worker->loop->addEventSource(worker->kick) != kIOReturnSuccess) {
            OSSafeReleaseNULL(worker->kick);
            OSSafeReleaseNULL(worker->loop);
            ::free(worker);
            iwx_stop_rx_workers();
            return ENOMEM;
        }
        iwx_rxq(&com, q).worker = worker;
        worker->kick->enable();
    }
#ifdef AIRPORT_VTD
    iwx_start_refill();
#endif
    return 0;
}

void ItlIwx::
iwx_collect_rx(unsigned q)
{
    auto &ring = iwx_rxq(&com, q);
    auto &w = *ring.worker;
    if (__atomic_load_n(&w.phase, __ATOMIC_ACQUIRE) != iwx_rx_worker::Collecting)
        return;
    const bool legacy = com.sc_device_family < IWX_DEVICE_FAMILY_AX210;
    const bool bz = com.sc_device_family >= IWX_DEVICE_FAMILY_BZ;
    const unsigned mask = ring.count - 1;
    w.cursor = ring.cur;
    w.write = ring.write;
    w.discard = ring.discard_fragments;
    w.hw = iwx_rx_closed(ring, legacy);
    w.count = w.slots = w.fragments = w.dropped = 0;
    w.error = 0;
    while (w.cursor != w.hw && w.count < nitems(w.entries)) {
        iwx_rx_group group;
        const int error = iwx_rx_group_read(ring, w.cursor, w.discard,
            w.hw, bz, true, legacy, true, group);
        if (error == EAGAIN)
            break;
        if (error) {
            w.error = error;
            w.bad_slot = (w.cursor + group.count) & mask;
            w.bad_id = group.ids[group.count];
            break;
        }
        const unsigned fragments = group.count - 1 + group.more;
        if (fragments && !w.fragments)
            w.first_fragment = group.ids[0];
        w.fragments += fragments;
        auto &entry = w.entries[w.count++];
        if (w.discard || group.more) {
            w.dropped += !w.discard;
            w.discard = group.more;
        } else {
            entry.page = (group.ids[0] - 1) / (ring.rb_size == IWX_RBUF_HALF ? 2 : 1);
            entry.packet = iwx_join_rx_buffers(ring, group, true, legacy);
            if (!entry.packet)
                ++w.dropped;
        }
        // Rebuild only this ring's free descriptors. The main loop publishes
        // them after the detached packets and descriptor writes are visible.
        for (unsigned i = 0; i < group.count; ++i) {
            w.last_id = group.ids[i];
            iwx_update_rx_desc(&com, &ring, w.write, w.last_id - 1);
            w.write = (w.write + 1) & mask;
        }
        w.slots += group.count;
        w.cursor = (w.cursor + group.count) & mask;
    }
    __atomic_store_n(&w.phase, iwx_rx_worker::Ready, __ATOMIC_RELEASE);
    static_cast<IOFilterInterruptEventSource *>(com.sc_rx_irqs[q])->signalInterrupt();
}

void ItlIwx::
iwx_service_rss(unsigned q)
{
    auto *sc = &com;
    auto &ring = iwx_rxq(sc, q);
    auto *w = ring.worker;
    if (!w)
        return;
    const auto phase = __atomic_load_n(&w->phase, __ATOMIC_ACQUIRE);
    if (phase == iwx_rx_worker::Ready) {
        __atomic_store_n(&w->phase, iwx_rx_worker::Delivering, __ATOMIC_RELAXED);
        if (w->error) {
            iwx_rx_fault(q, w->bad_slot, w->bad_id, w->error);
            return;
        }
        const auto cookie = ++ring.service_cookie;
        const int generation = sc->sc_generation;
        const auto current = [&] {
            return generation == sc->sc_generation && cookie == ring.service_cookie &&
                !(sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR));
        };
        if (w->slots) {
            ring.cur = w->cursor;
            ring.write = w->write;
            ring.discard_fragments = w->discard;
            iwx_publish_rx_credits(sc, q);
            if (!current())
                return;
            ring.completed += w->slots;
            ++ring.batches;
            sc->sc_rx_last_completion = (ring.cur + ring.count - 1) & (ring.count - 1);
            sc->sc_rx_last_rbid = w->last_id;
            sc->sc_rx_refilled += w->slots;
            sc->sc_rx_completed += w->slots;
            if (w->fragments && !sc->sc_rx_frag_count)
                sc->sc_rx_frag_first_rbid = w->first_fragment;
            sc->sc_rx_frag_count += w->fragments;
            if (sc->sc_ic.ic_if.netStat)
                sc->sc_ic.ic_if.netStat->inputErrors += w->dropped;
#ifdef AIRPORT_WCL
            // Sample once per global power-of-two crossing, not per queue.
            const uint64_t total = sc->sc_rx_completed;
            if (total - w->slots < (1ULL << (63 - __builtin_clzll(total))))
                iwx_publish_rx_diagnostics(sc);
#endif
        }
        struct mbuf_list ml = MBUF_LIST_INITIALIZER();
        for (unsigned i = 0; i < w->count; ++i) {
            auto &entry = w->entries[i];
            if (!entry.packet)
                continue;
            mbuf_t packet = entry.packet;
            entry.packet = nullptr;
            iwx_rx_pkt(sc, &ring.data[entry.page], &ml, packet, q);
            if (!current()) {
                ml_purge(&ml);
                return;
            }
        }
        if_input(&sc->sc_ic.ic_if, &ml);
        if (!current())
            return;
        // W1C may have acknowledged more completions in this action. Check
        // the status again, but never spin on an incomplete split packet.
        if ((w->cursor == w->hw || w->count < nitems(w->entries)) &&
            iwx_rx_closed(ring, sc->sc_device_family < IWX_DEVICE_FAMILY_AX210) == w->hw) {
            ring.poll_pending = false;
            __atomic_store_n(&w->phase, iwx_rx_worker::Idle, __ATOMIC_RELEASE);
            return;
        }
    } else if (phase != iwx_rx_worker::Idle) {
        return;
    }
    ring.poll_pending = true;
    __atomic_store_n(&w->phase, iwx_rx_worker::Collecting, __ATOMIC_RELEASE);
    w->kick->interruptOccurred(nullptr, nullptr, 0);
}
