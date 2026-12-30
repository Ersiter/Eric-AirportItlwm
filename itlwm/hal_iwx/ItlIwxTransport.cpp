// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"

static uint32_t iwx_prph_msk(struct iwx_softc *sc)
{
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        return 0x00FFFFFF;
    else
        return 0x000FFFFF;
}

uint32_t ItlIwx::
iwx_read_prph_unlocked(struct iwx_softc *sc, uint32_t addr)
{
    IWX_WRITE(sc,
              IWX_HBUS_TARG_PRPH_RADDR, ((addr & iwx_prph_msk(sc)) | (3 << 24)));
    IWX_BARRIER_READ_WRITE(sc);
    return IWX_READ(sc, IWX_HBUS_TARG_PRPH_RDAT);
}

uint32_t ItlIwx::
iwx_read_prph(struct iwx_softc *sc, uint32_t addr)
{
    iwx_nic_assert_locked(sc);
    return iwx_read_prph_unlocked(sc, addr);
}

uint32_t ItlIwx::
iwx_read_umac_prph(struct iwx_softc *sc, uint32_t addr)
{
    int off = 0;
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        off = GEN3_UMAC_PRPH_OFFSET;
    return iwx_read_prph(sc, off + addr);
}

void ItlIwx::
iwx_write_prph_unlocked(struct iwx_softc *sc, uint32_t addr, uint32_t val)
{
    IWX_WRITE(sc,
              IWX_HBUS_TARG_PRPH_WADDR, ((addr & iwx_prph_msk(sc)) | (3 << 24)));
    IWX_BARRIER_WRITE(sc);
    IWX_WRITE(sc, IWX_HBUS_TARG_PRPH_WDAT, val);
}

void ItlIwx::
iwx_write_umac_prph(struct iwx_softc *sc, uint32_t addr, uint32_t val)
{
    int off = 0;
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        off = GEN3_UMAC_PRPH_OFFSET;
    iwx_write_prph(sc, off + addr, val);
}

void ItlIwx::
iwx_write_prph(struct iwx_softc *sc, uint32_t addr, uint32_t val)
{
    iwx_nic_assert_locked(sc);
    iwx_write_prph_unlocked(sc, addr, val);
}

void ItlIwx::
iwx_write_prph64(struct iwx_softc *sc, uint64_t addr, uint64_t val)
{
    iwx_write_prph(sc, (uint32_t)addr, val & 0xffffffff);
    iwx_write_prph(sc, (uint32_t)addr + 4, val >> 32);
}

int ItlIwx::
iwx_read_mem(struct iwx_softc *sc, uint32_t addr, void *buf, int dwords)
{
    int offs, err = 0;
    uint32_t *vals = (uint32_t *)buf;

    if (iwx_nic_lock(sc)) {
        IWX_WRITE(sc, IWX_HBUS_TARG_MEM_RADDR, addr);
        for (offs = 0; offs < dwords; offs++)
            vals[offs] = le32toh(IWX_READ(sc, IWX_HBUS_TARG_MEM_RDAT));
        iwx_nic_unlock(sc);
    } else {
        err = EBUSY;
    }
    return err;
}

int ItlIwx::
iwx_write_mem(struct iwx_softc *sc, uint32_t addr, const void *buf, int dwords)
{
    int offs;
    const uint32_t *vals = (const uint32_t *)buf;

    if (iwx_nic_lock(sc)) {
        IWX_WRITE(sc, IWX_HBUS_TARG_MEM_WADDR, addr);
        /* WADDR auto-increments */
        for (offs = 0; offs < dwords; offs++) {
            uint32_t val = vals ? vals[offs] : 0;
            IWX_WRITE(sc, IWX_HBUS_TARG_MEM_WDAT, val);
        }
        iwx_nic_unlock(sc);
    } else {
        return EBUSY;
    }
    return 0;
}

int ItlIwx::
iwx_write_mem32(struct iwx_softc *sc, uint32_t addr, uint32_t val)
{
    return iwx_write_mem(sc, addr, &val, 1);
}

/*
 * A register that reads as all ones means the device is not answering on
 * the bus. That can happen briefly while the PCIe link comes back after
 * resume, so an all-ones read never counts as success but polling goes on
 * until the caller's timeout.
 */
int ItlIwx::
iwx_poll_bit(struct iwx_softc *sc, int reg, uint32_t bits, uint32_t mask,
             int timo)
{
    uint32_t val;

    for (;;) {
        val = IWX_READ(sc, reg);
        if (val != 0xffffffff && (val & mask) == (bits & mask))
            return 1;
        if (timo < 10) {
            if (val == 0xffffffff)
                XYLog("%s: device not responding (reg 0x%x reads 0xffffffff)\n",
                      DEVNAME(sc), reg);
            return 0;
        }
        timo -= 10;
        DELAY(10);
    }
}

int ItlIwx::
iwx_nic_lock(struct iwx_softc *sc)
{
    uint32_t access_req, ready, mask;
    if (sc->sc_nic_locks > 0) {
        iwx_nic_assert_locked(sc);
        sc->sc_nic_locks++;
        return 1; /* already locked */
    }

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        access_req = IWX_CSR_GP_CNTRL_REG_FLAG_BZ_MAC_ACCESS_REQ;
        ready = mask = IWX_CSR_GP_CNTRL_REG_FLAG_MAC_STATUS;
    } else {
        access_req = IWX_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ;
        ready = IWX_CSR_GP_CNTRL_REG_VAL_MAC_ACCESS_EN;
        mask = IWX_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY |
               IWX_CSR_GP_CNTRL_REG_FLAG_GOING_TO_SLEEP;
    }
    IWX_SETBITS(sc, IWX_CSR_GP_CNTRL, access_req);

    DELAY(2);

    if (iwx_poll_bit(sc, IWX_CSR_GP_CNTRL, ready, mask, 150000)) {
        sc->sc_nic_locks++;
        return 1;
    }

    XYLogE("%s: acquiring device failed\n", DEVNAME(sc));
    return 0;
}

void ItlIwx::
iwx_nic_assert_locked(struct iwx_softc *sc)
{
    if (sc->sc_nic_locks <= 0)
        panic("%s: nic locks counter %d", DEVNAME(sc), sc->sc_nic_locks);
}

void ItlIwx::
iwx_nic_unlock(struct iwx_softc *sc)
{
    uint32_t access_req = sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ?
        IWX_CSR_GP_CNTRL_REG_FLAG_BZ_MAC_ACCESS_REQ :
        IWX_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ;
    if (sc->sc_nic_locks > 0) {
        if (--sc->sc_nic_locks == 0)
            IWX_CLRBITS(sc, IWX_CSR_GP_CNTRL, access_req);
    } else
        XYLog("%s: NIC already unlocked\n", DEVNAME(sc));
}

void ItlIwx::
iwx_set_bits_mask_prph(struct iwx_softc *sc, uint32_t reg, uint32_t bits,
                       uint32_t mask)
{
    uint32_t val;

    /* XXX: no error path? */
    if (iwx_nic_lock(sc)) {
        val = iwx_read_prph(sc, reg) & mask;
        val |= bits;
        iwx_write_prph(sc, reg, val);
        iwx_nic_unlock(sc);
    } else {
        XYLogE("%s: iwx_nic_lock failed reg=0x%x\n", __FUNCTION__, reg);
    }
}

void ItlIwx::
iwx_set_bits_prph(struct iwx_softc *sc, uint32_t reg, uint32_t bits)
{
    iwx_set_bits_mask_prph(sc, reg, bits, ~0);
}

void ItlIwx::
iwx_clear_bits_prph(struct iwx_softc *sc, uint32_t reg, uint32_t bits)
{
    iwx_set_bits_mask_prph(sc, reg, 0, ~bits);
}

static bool allocDmaMemory2(bus_dma_tag_t tag, struct iwx_dma_info *dma, bus_size_t size, bus_size_t alignment)
{
#ifdef AIRPORT_VTD
    if (!tag || !dma || !tag->allocate(size, alignment, dma->mapping))
        return false;
    dma->vaddr = dma->mapping.vaddr;
    dma->paddr = dma->mapping.address;
    dma->size = size;
    return true;
#else
    IOBufferMemoryDescriptor *bmd;
    IODMACommand::Segment64 seg;
    UInt64 ofs = 0;
    UInt32 numSegs = 1;

    bmd = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous | kIOMapInhibitCache, size, DMA_BIT_MASK(64));

    if (bmd == NULL) {
        XYLogE("%s alloc DMA memory failed.\n", __FUNCTION__);
        return false;
    }

    if (bmd->prepare() != kIOReturnSuccess) {
        XYLogE("%s prepare DMA memory failed.\n", __FUNCTION__);
        bmd->release();
        bmd = NULL;
        return false;
    }
    IODMACommand *cmd = IODMACommand::withSpecification(kIODMACommandOutputHost64, 64, 0, IODMACommand::kMapped, 0, alignment);

    if (cmd == NULL) {
        XYLogE("%s alloc IODMACommand memory failed.\n", __FUNCTION__);
        bmd->complete();
        bmd->release();
        return false;
    }

    if (cmd->setMemoryDescriptor(bmd) != kIOReturnSuccess
        || cmd->gen64IOVMSegments(&ofs, &seg, &numSegs) != kIOReturnSuccess
        || numSegs != 1 || seg.fLength != size) {
        cmd->clearMemoryDescriptor();
        cmd->release();
        cmd = NULL;
        bmd->complete();
        bmd->release();
        bmd = NULL;
        return false;
    }
    dma->paddr = seg.fIOVMAddr;
    dma->vaddr = bmd->getBytesNoCopy();
    dma->size = size;
    dma->buffer = bmd;
    dma->cmd = cmd;
    memset(dma->vaddr, 0, dma->size);
    return true;
#endif
}

int ItlIwx::
iwx_dma_contig_alloc(bus_dma_tag_t tag, struct iwx_dma_info *dma,
                     bus_size_t size, bus_size_t alignment)
{
    if (!allocDmaMemory2(tag, dma, size, alignment)) {
        return 1;
    }

    return 0;
}

void ItlIwx::
iwx_dma_contig_free(struct iwx_dma_info *dma)
{
#ifdef AIRPORT_VTD
    if (!dma)
        return;
    if (dma->mapping.arena)
        dma->mapping.arena->deallocate(dma->mapping);
    dma->vaddr = nullptr;
    dma->paddr = 0;
    dma->size = 0;
#else
    if (dma == NULL || dma->cmd == NULL)
        return;
    if (dma->vaddr == NULL)
        return;
    dma->cmd->clearMemoryDescriptor();
    dma->cmd->release();
    dma->cmd = NULL;
    dma->buffer->complete();
    dma->buffer->release();
    dma->buffer = NULL;
    dma->vaddr = NULL;
#endif
}

int ItlIwx::
iwx_alloc_rx_rings(iwx_softc *sc)
{
    // Boot with Q0. Firmware capabilities are available only after preinit.
    sc->sc_rx_queues = 1;
    sc->sc_rx_shared_mask = 0;
    sc->sc_rx_split = false;
    sc->sc_rx_rss_failed = false;
    memset(sc->sc_rx_sync, 0, sizeof(sc->sc_rx_sync));
    arc4random_buf(sc->sc_rss_key, sizeof(sc->sc_rss_key));
    const unsigned count = sc->sc_cfg->num_rbds;
    const bool native = sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ||
        (sc->sc_rx_vectors > 1 && count);
    sc->rxq.count = native ? count : IWX_RX_MQ_RING_COUNT;
    int err = iwx_alloc_rx_ring(sc, 0);
    if (err && err != EINVAL && native && sc->sc_device_family < IWX_DEVICE_FAMILY_BZ &&
        count > IWX_RX_MQ_RING_COUNT) {
        sc->rxq.count = IWX_RX_MQ_RING_COUNT;
        err = iwx_alloc_rx_ring(sc, 0);
    }
    return err;
}

int ItlIwx::
iwx_fill_rx_pool(iwx_softc *sc)
{
    for (int i = 0; i < sc->rxq.count; ++i) {
        auto &data = sc->rxq.data[i];
        if (!data.map) {
            const int err = bus_dmamap_create(sc->sc_dmat, IWX_RBUF_SIZE, 1,
                IWX_RBUF_SIZE, 0, BUS_DMA_NOWAIT, &data.map);
            if (err)
                return err;
        }
        if (!data.m) {
            const int err = iwx_rx_addbuf(sc, IWX_RBUF_SIZE, i);
            if (err)
                return err;
        }
    }
    return 0;
}

int ItlIwx::
iwx_prepare_rss(iwx_softc *sc)
{
    // Only called with DMA stopped. Every queue has its own descriptor
    // rings, but an RB posted on Q0 may complete on any RSS queue.
    if (sc->sc_rx_rss_failed) {
        sc->sc_rx_shared_mask = 0;
        while (sc->sc_rx_queues > 1)
            iwx_free_rx_ring(sc, &iwx_rxq(sc, --sc->sc_rx_queues));
        // DMA has stopped. Never reuse a 2 KiB posted mbuf as a full page.
        if (sc->rxq.rb_size == IWX_RBUF_HALF) {
            for (int i = 0; i < sc->rxq.count; ++i) {
                auto &data = sc->rxq.data[i];
                if (data.m)
                    mbuf_freem(data.m);
                data.m = nullptr;
                data.native_address = 0;
            }
        }
        sc->sc_rx_split = false;
        sc->rxq.rb_size = IWX_RBUF_SIZE;
        return iwx_fill_rx_pool(sc);
    }
    if (!sc->sc_msix || sc->sc_rx_queues > 1 ||
        !iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_MULTI_QUEUE_RX_SUPPORT))
        return 0;
    while (sc->sc_rx_queues < sc->sc_rx_vectors) {
        auto &ring = sc->sc_rx_extra[sc->sc_rx_queues - 1];
        ring.count = sc->rxq.count;
        if (iwx_alloc_rx_ring(sc, sc->sc_rx_queues)) {
            XYLogE("%s: RX DMA exhausted after %u queues\n", DEVNAME(sc), sc->sc_rx_queues);
            break;
        }
        ++sc->sc_rx_queues;
    }
    sc->sc_rx_split = sc->sc_rx_queues > 1 && sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 &&
        iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_RFH_QUEUE_CONFIG_CMD) == 3;
#ifdef AIRPORT_VTD
    if (sc->sc_rx_split) {
        // Keep one arena mapping per pair. RBIDs are independent even when
        // their halves complete on different queues. Only Q0 frees the maps.
        for (int i = 0; i < sc->rxq.count; ++i) {
            auto &data = sc->rxq.data[i];
            mbuf_freem(data.m);
            data.m = nullptr;
            if (i >= sc->rxq.count / 2) {
                bus_dmamap_destroy(sc->sc_dmat, data.map);
                data.map = nullptr;
            }
        }
        for (unsigned q = 0; q < sc->sc_rx_queues; ++q)
            iwx_rxq(sc, q).rb_size = IWX_RBUF_HALF;
    }
#endif
    return 0;
}

int ItlIwx::
iwx_alloc_rx_ring(struct iwx_softc *sc, unsigned qid)
{
    auto *ring = &iwx_rxq(sc, qid);
    auto &status = sc->sc_rx_status_dma;
    const bus_size_t stride = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
        sizeof(uint16_t) : sizeof(iwx_rb_status);
    bus_size_t size;
    int err;
    ring->rb_size = IWX_RBUF_SIZE;

    if (ring->count < 16 || ring->count > 8192 ||
        (ring->count & (ring->count - 1)) != 0 ||
        (sc->sc_device_family < IWX_DEVICE_FAMILY_BZ && ring->count > 4096))
        return EINVAL;

    /* Allocate RX descriptors (256-byte aligned). */
    size = ring->count * (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ? sizeof(struct iwx_rx_transfer_desc) : sizeof(uint64_t));
    err = iwx_dma_contig_alloc(sc->sc_dmat, &ring->free_desc_dma, size, 256);
    if (err) {
        XYLog("%s: could not allocate RX ring DMA memory\n",
              DEVNAME(sc));
        goto fail;
    }
    ring->desc = ring->free_desc_dma.vaddr;

    // Hardware indexes one contiguous array from the boot context. Reserve
    // the bound vectors now, before firmware capabilities enable extra rings.
    if (!qid) {
        err = iwx_dma_contig_alloc(sc->sc_dmat, &status, sc->sc_rx_vectors * stride, 16);
        if (err) {
            XYLog("%s: could not allocate RX status DMA memory\n", DEVNAME(sc));
            goto fail;
        }
    }
    ring->stat = static_cast<uint8_t *>(status.vaddr) + qid * stride;
    ring->stat_addr = status.paddr + qid * stride;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        size = ring->count * sizeof(struct iwx_rx_completion_desc_bz);
    else
        size = ring->count * (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ? sizeof(struct iwx_rx_completion_desc) : sizeof(uint32_t));
    err = iwx_dma_contig_alloc(sc->sc_dmat, &ring->used_desc_dma,
                               size, 256);
    if (err) {
        XYLog("%s: could not allocate RX ring DMA memory\n",
              DEVNAME(sc));
        goto fail;
    }

    if (ring != &sc->rxq) {
        ring->data = sc->rxq.data;
        return 0;
    }
    ring->data = (struct iwx_rx_data *)malloc(
        ring->count * sizeof(*ring->data), 0, M_WAITOK | M_ZERO);
    if (!ring->data) {
        err = ENOMEM;
        goto fail;
    }

    err = iwx_fill_rx_pool(sc);
    if (!err)
        return 0;

fail:
    iwx_free_rx_ring(sc, ring);
    return err;
}

void ItlIwx::
iwx_disable_rx_dma(struct iwx_softc *sc)
{
    int ntries;

    if (iwx_nic_lock(sc)) {
        if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
            iwx_write_umac_prph(sc, IWX_RFH_RXF_DMA_CFG_GEN3, 0);
            for (ntries = 0; ntries < 1000; ntries++) {
                if (iwx_read_umac_prph(sc, IWX_RFH_GEN_STATUS_GEN3) &
                    IWX_RXF_DMA_IDLE)
                    break;
                DELAY(10);
            }
        } else {
            iwx_write_prph(sc, IWX_RFH_RXF_DMA_CFG, 0);
            for (ntries = 0; ntries < 1000; ntries++) {
                if (iwx_read_prph(sc, IWX_RFH_GEN_STATUS) &
                    IWX_RXF_DMA_IDLE)
                    break;
                DELAY(10);
            }
        }
        iwx_nic_unlock(sc);
    } else {
        XYLogE("%s: iwx_nic_lock failed\n", __FUNCTION__);
    }
}

void ItlIwx::
iwx_reset_rx_ring(struct iwx_softc *sc, struct iwx_rx_ring *ring)
{
    ++ring->service_cookie;
    ring->cur = ring->write = ring->published = 0;
    ring->discard_fragments = false;
    ring->poll_pending = false;
    memset(ring->used_desc_dma.vaddr, 0, ring->used_desc_dma.size);
    memset(ring->desc, 0, ring->free_desc_dma.size);
}

void ItlIwx::
iwx_reset_rx_rings(iwx_softc *sc)
{
    memset(sc->sc_rx_status_dma.vaddr, 0, sc->sc_rx_status_dma.size);
    for (unsigned q = 0; q < sc->sc_rx_queues; ++q)
        iwx_reset_rx_ring(sc, &iwx_rxq(sc, q));
}

void ItlIwx::
iwx_free_rx_rings(iwx_softc *sc)
{
    while (sc->sc_rx_queues)
        iwx_free_rx_ring(sc, &iwx_rxq(sc, --sc->sc_rx_queues));
}

void ItlIwx::
iwx_free_rx_ring(struct iwx_softc *sc, struct iwx_rx_ring *ring)
{
    int i;

    iwx_dma_contig_free(&ring->free_desc_dma);
    iwx_dma_contig_free(&ring->used_desc_dma);

    if (ring != &sc->rxq)
        ring->data = nullptr;
    else
        iwx_dma_contig_free(&sc->sc_rx_status_dma);
    for (i = 0; ring->data && i < ring->count; i++) {
        struct iwx_rx_data *data = &ring->data[i];

        if (data->m != NULL) {
            mbuf_freem(data->m);
            data->m = NULL;
        }
        if (data->map != NULL) {
            bus_dmamap_destroy(sc->sc_dmat, data->map);
            data->map = NULL;
        }
    }
    if (ring->data) {
        ::free(ring->data);
        ring->data = NULL;
    }
    ring->desc = NULL;
    ring->stat = NULL;
    ring->stat_addr = 0;
    ring->count = 0;
    ring->cur = 0;
    ring->write = 0;
    ring->discard_fragments = false;
    ring->poll_pending = false;
}

void ItlIwx::
iwx_tx_ring_init(struct iwx_softc *sc, struct iwx_tx_ring *ring, int size)
{
    int low_mark, high_mark;

    ring->ring_count = size;
    low_mark = ring->ring_count / 4;
    if (low_mark < 4)
        low_mark = 4;
    ring->low_mark = ring->ring_count - low_mark;

    high_mark = ring->ring_count / 8;
    if (high_mark < 2)
        high_mark = 2;
    ring->hi_mark = ring->ring_count - high_mark;
    ring->queued = 0;
    ring->awdl_tx_backpressure = false;
    ring->cur = 0;
    ring->tail = 0;
}

int ItlIwx::
iwx_alloc_tx_ring(struct iwx_softc *sc, struct iwx_tx_ring *ring,
                  uint32_t size, bus_size_t mapSize)
{
    static_assert(sizeof(struct iwx_device_cmd) <= IWX_TX_CMD_SLOT_STRIDE,
                  "command exceeds paged slot stride");
    static_assert(IWX_TX_CMD_SLOTS_PER_PAGE * IWX_TX_CMD_SLOT_STRIDE == PAGE_SIZE,
                  "command slots must fill one page");

    iwx_tx_ring_init(sc, ring, size);
    if (iwx_dma_contig_alloc(sc->sc_dmat, &ring->desc_dma,
                             size * sizeof(struct iwx_tfh_tfd), 256))
        return ENOMEM;
    ring->desc = static_cast<iwx_tfh_tfd *>(ring->desc_dma.vaddr);
    const bus_size_t bcSize = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
        sizeof(struct iwx_gen3_bc_tbl) : sizeof(struct iwx_agn_scd_bc_tbl);
    if (iwx_dma_contig_alloc(sc->sc_dmat, &ring->bc_tbl, bcSize, 0))
        return ENOMEM;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 &&
        ring != &sc->txq[IWX_DQA_CMD_QUEUE]) {
        // Keep Gen3 TVQM commands page-backed even when a smaller ring is selected.
        const unsigned pages = size / IWX_TX_CMD_SLOTS_PER_PAGE;
        ring->cmd_pages = new iwx_dma_info[pages]();
        if (!ring->cmd_pages)
            return ENOMEM;
        for (unsigned p = 0; p < pages; p++) {
            if (iwx_dma_contig_alloc(sc->sc_dmat, &ring->cmd_pages[p],
                                     PAGE_SIZE, IWX_FIRST_TB_SIZE_ALIGN))
                return ENOMEM;
            ring->cmd_page_count++;
        }
    } else {
        if (iwx_dma_contig_alloc(sc->sc_dmat, &ring->cmd_dma,
                                 size * sizeof(struct iwx_device_cmd), IWX_FIRST_TB_SIZE_ALIGN))
            return ENOMEM;
        ring->cmd = static_cast<iwx_device_cmd *>(ring->cmd_dma.vaddr);
    }

    for (unsigned i = 0; i < size; i++) {
        auto &data = ring->data[i];
        data.cmd_paddr = ring->cmd_pages ?
            ring->cmd_pages[i / IWX_TX_CMD_SLOTS_PER_PAGE].paddr +
                (i % IWX_TX_CMD_SLOTS_PER_PAGE) * IWX_TX_CMD_SLOT_STRIDE :
            ring->cmd_dma.paddr + i * sizeof(struct iwx_device_cmd);
        int err = bus_dmamap_create(sc->sc_dmat, mapSize, IWX_TFH_NUM_TBS - 2,
                                    mapSize, 0, BUS_DMA_NOWAIT, &data.map);
        if (err)
            return err;
    }
    return 0;
}

void ItlIwx::
iwx_discard_tx_slot(struct iwx_softc *sc, struct iwx_tx_data *data)
{
    // Data frames own a node reference. Command buffers own only the mbuf.
    if (data->m && data->in) {
        iwx_txd_done(sc, data);
        return;
    }
    if (data->m) {
        mbuf_freem(data->m);
        data->m = NULL;
    }
#ifndef AIRPORT_VTD
    iwx_tx_bounce_free(data);
#endif
}

void ItlIwx::
iwx_reset_tx_ring(struct iwx_softc *sc, struct iwx_tx_ring *ring)
{
    int i;

    for (i = 0; i < ring->ring_count; i++) {
        struct iwx_tx_data *data = &ring->data[i];
        if (ring->qid == IWX_DQA_CMD_QUEUE) {
            data->flags = 0;
            ::free(sc->sc_cmd_resp_pkt[i]);
            sc->sc_cmd_resp_pkt[i] = NULL;
            sc->sc_cmd_resp_len[i] = 0;
            if (ring->desc)
                getMainCommandGate()->commandWakeup(&ring->desc[i]);
        }

        iwx_discard_tx_slot(sc, data);
    }

    if (ring->qid == IWX_INVALID_QUEUE || !ring->desc) {
        return;
    }

    /* Clear byte count table. */
    memset(ring->bc_tbl.vaddr, 0, ring->bc_tbl.size);

    /* Clear TX descriptors. */
    memset(ring->desc, 0, ring->desc_dma.size);
    //    bus_dmamap_sync(sc->sc_dmat, ring->desc_dma.map, 0,
    //        ring->desc_dma.size, BUS_DMASYNC_PREWRITE);
    sc->qfullmsk.clear(ring->qid);
    sc->sc_tx_timer[ring->qid] = 0;
    ring->queued = 0;
    ring->awdl_tx_backpressure = false;
    ring->cur = 0;
    ring->tail = 0;
    if (!(sc->sc_flags & IWX_FLAG_SHUTDOWN) &&
        (sc->sc_ic.ic_if.if_flags & IFF_RUNNING) &&
        sc->qfullmsk.empty() && ifq_is_oactive(&sc->sc_ic.ic_if.if_snd)) {
        ifq_clr_oactive(&sc->sc_ic.ic_if.if_snd);
        (*sc->sc_ic.ic_if.if_start)(&sc->sc_ic.ic_if);
#ifdef __PRIVATE_SPI__
        if (sc->sc_ic.ic_if.iface)
            sc->sc_ic.ic_if.iface->signalOutputThread();
#endif
    }
}

void ItlIwx::
iwx_free_tx_ring(struct iwx_softc *sc, struct iwx_tx_ring *ring)
{
    int i;

    for (i = 0; i < ring->ring_count; i++) {
        struct iwx_tx_data *data = &ring->data[i];

        iwx_discard_tx_slot(sc, data);
        if (data->map != NULL) {
            bus_dmamap_destroy(sc->sc_dmat, data->map);
            data->map = NULL;
        }
    }

    for (unsigned page = 0; page < ring->cmd_page_count; page++)
        iwx_dma_contig_free(&ring->cmd_pages[page]);
    delete[] ring->cmd_pages;
    ring->cmd_pages = NULL;
    ring->cmd_page_count = 0;
    iwx_dma_contig_free(&ring->desc_dma);
    iwx_dma_contig_free(&ring->cmd_dma);
    iwx_dma_contig_free(&ring->bc_tbl);
    ring->desc = NULL;
    ring->cmd = NULL;

    const int qid = ring->qid;
    ring->qid = IWX_INVALID_QUEUE;
    ring->hi_mark = 0;
    ring->low_mark = 0;
    ring->ring_count = 0;
    ring->queued = 0;
    if (qid != IWX_INVALID_QUEUE) {
        sc->qfullmsk.clear(qid);
        sc->sc_tx_timer[qid] = 0;
        if (!(sc->sc_flags & IWX_FLAG_SHUTDOWN) &&
            (sc->sc_ic.ic_if.if_flags & IFF_RUNNING) &&
            sc->qfullmsk.empty() && ifq_is_oactive(&sc->sc_ic.ic_if.if_snd)) {
            ifq_clr_oactive(&sc->sc_ic.ic_if.if_snd);
            (*sc->sc_ic.ic_if.if_start)(&sc->sc_ic.ic_if);
#ifdef __PRIVATE_SPI__
            if (sc->sc_ic.ic_if.iface)
                sc->sc_ic.ic_if.iface->signalOutputThread();
#endif
        } else if (sc->qfullmsk.empty()) {
            ifq_clr_oactive(&sc->sc_ic.ic_if.if_snd);
        }
    }
}

void ItlIwx::
iwx_enable_rfkill_int(struct iwx_softc *sc)
{
    if (!sc->sc_msix) {
        sc->sc_intmask = IWX_CSR_INT_BIT_RF_KILL;
        IWX_WRITE(sc, IWX_CSR_INT_MASK, sc->sc_intmask);
    } else {
        IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD, ~0U);
        IWX_WRITE(sc, IWX_CSR_MSIX_HW_INT_MASK_AD,
                  ~IWX_MSIX_HW_INT_CAUSES_REG_RF_KILL);
        sc->sc_fh_mask = 0;
        sc->sc_hw_mask = IWX_MSIX_HW_INT_CAUSES_REG_RF_KILL;
    }

    IWX_SETBITS(sc, IWX_CSR_GP_CNTRL,
                IWX_CSR_GP_CNTRL_REG_FLAG_RFKILL_WAKE_L1A_EN);
}

int ItlIwx::
iwx_check_rfkill(struct iwx_softc *sc)
{
    uint32_t v;
    int s;
    int rv;

    s = splnet();

    /*
     * "documentation" is not really helpful here:
     *  27:    HW_RF_KILL_SW
     *    Indicates state of (platform's) hardware RF-Kill switch
     *
     * But apparently when it's off, it's on ...
     */
    v = IWX_READ(sc, IWX_CSR_GP_CNTRL);
    rv = (v & IWX_CSR_GP_CNTRL_REG_FLAG_HW_RF_KILL_SW) == 0;
    if (rv) {
        sc->sc_flags |= IWX_FLAG_RFKILL;
    } else {
        sc->sc_flags &= ~IWX_FLAG_RFKILL;
    }

    XYLog("%s RF_KILL hw: %d\n", __FUNCTION__, rv);

    splx(s);
    return rv;
}

void ItlIwx::
iwx_enable_interrupts(struct iwx_softc *sc)
{
    if (!sc->sc_msix) {
        sc->sc_intmask = IWX_CSR_INI_SET_MASK;
        IWX_WRITE(sc, IWX_CSR_INT_MASK, sc->sc_intmask);
    } else {
        /*
         * fh/hw_mask keeps all the unmasked causes.
         * Unlike msi, in msix cause is enabled when it is unset.
         */
        sc->sc_hw_mask = sc->sc_hw_init_mask;
        sc->sc_fh_mask = sc->sc_fh_init_mask;
        IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD,
                  ~sc->sc_fh_mask);
        IWX_WRITE(sc, IWX_CSR_MSIX_HW_INT_MASK_AD,
                  ~sc->sc_hw_mask);
    }
}

void ItlIwx::
iwx_enable_fwload_interrupt(struct iwx_softc *sc)
{

    XYLog("%s\n", __FUNCTION__);
    if (!sc->sc_msix) {
        sc->sc_intmask = IWX_CSR_INT_BIT_ALIVE | IWX_CSR_INT_BIT_FH_RX;
        IWX_WRITE(sc, IWX_CSR_INT_MASK, sc->sc_intmask);
    } else {
        IWX_WRITE(sc, IWX_CSR_MSIX_HW_INT_MASK_AD,
                  ~IWX_MSIX_HW_INT_CAUSES_REG_ALIVE);
        sc->sc_hw_mask = IWX_MSIX_HW_INT_CAUSES_REG_ALIVE;
        /*
         * Leave all the FH causes enabled to get the ALIVE
         * notification.
         */
        IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD,
                  ~sc->sc_fh_init_mask);
        sc->sc_fh_mask = sc->sc_fh_init_mask;
    }
}

void ItlIwx::
iwx_restore_interrupts(struct iwx_softc *sc)
{
    IWX_WRITE(sc, IWX_CSR_INT_MASK, sc->sc_intmask);
}

void ItlIwx::
iwx_disable_interrupts(struct iwx_softc *sc)
{
    int s = splnet();

    if (!sc->sc_msix) {
        IWX_WRITE(sc, IWX_CSR_INT_MASK, 0);

        /* acknowledge all interrupts */
        IWX_WRITE(sc, IWX_CSR_INT, ~0);
        IWX_WRITE(sc, IWX_CSR_FH_INT_STATUS, ~0);
    } else {
        sc->sc_fh_mask = 0;
        sc->sc_hw_mask = 0;
        IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD, ~0U);
        IWX_WRITE(sc, IWX_CSR_MSIX_HW_INT_MASK_AD, ~0U);
    }

    splx(s);
}

void ItlIwx::
iwx_ict_reset(struct iwx_softc *sc)
{
    if (sc->sc_msix)
        return;
    iwx_disable_interrupts(sc);

    memset(sc->ict_dma.vaddr, 0, IWX_ICT_SIZE);
    sc->ict_cur = 0;

    /* Set physical address of ICT (4KB aligned). */
    IWX_WRITE(sc, IWX_CSR_DRAM_INT_TBL_REG,
              IWX_CSR_DRAM_INT_TBL_ENABLE
              | IWX_CSR_DRAM_INIT_TBL_WRAP_CHECK
              | IWX_CSR_DRAM_INIT_TBL_WRITE_POINTER
              | uint32_t(sc->ict_dma.paddr >> IWX_ICT_PADDR_SHIFT));

    /* Switch to ICT interrupt mode in driver. */
    sc->sc_flags |= IWX_FLAG_USE_ICT;

    IWX_WRITE(sc, IWX_CSR_INT, sc->sc_intmask);
    iwx_enable_interrupts(sc);
}

#define IWX_HW_READY_TIMEOUT 50
int ItlIwx::
iwx_set_hw_ready(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    int ready;

    IWX_SETBITS(sc, IWX_CSR_HW_IF_CONFIG_REG,
                IWX_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY);

    ready = iwx_poll_bit(sc, IWX_CSR_HW_IF_CONFIG_REG,
                         IWX_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY,
                         IWX_CSR_HW_IF_CONFIG_REG_BIT_NIC_READY,
                         IWX_HW_READY_TIMEOUT);
    if (ready)
        IWX_SETBITS(sc, IWX_CSR_MBOX_SET_REG,
                    IWX_CSR_MBOX_SET_REG_OS_ALIVE);

    return ready;
}
#undef IWX_HW_READY_TIMEOUT

int ItlIwx::
iwx_prepare_card_hw(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    int ntries;

    if (iwx_set_hw_ready(sc))
        return 0;

    IWX_SETBITS(sc, IWX_CSR_DBG_LINK_PWR_MGMT_REG,
                IWX_CSR_RESET_LINK_PWR_MGMT_DISABLED);
    DELAY(1000);


    for (ntries = 0; ntries < 10; ntries++) {
        int t = 0;
        /* If HW is not ready, prepare the conditions to check again */
        IWX_SETBITS(sc, IWX_CSR_HW_IF_CONFIG_REG,
                    IWX_CSR_HW_IF_CONFIG_REG_PREPARE);

        do {
            if (iwx_set_hw_ready(sc))
                return 0;
            DELAY(200);
            t += 200;
        } while (t < 150000);
        DELAY(25000);
    }

    return ETIMEDOUT;
}

void ItlIwx::
iwx_apm_config(struct iwx_softc *sc)
{
    pcireg_t lctl, cap;

    /*
     * L0S states have been found to be unstable with our devices
     * and in newer hardware they are not officially supported at
     * all, so we must always set the L0S_DISABLED bit.
     */
    IWX_SETBITS(sc, IWX_CSR_GIO_REG, IWX_CSR_GIO_REG_VAL_L0S_DISABLED);
    lctl = pci_conf_read(sc->sc_pct, sc->sc_pcitag,
                         sc->sc_cap_off + PCI_PCIE_LCSR);
    /*
     * Disable L0s and L1s in PCIE register because we don't support ASPM now.
     */
    lctl &= ~(PCI_PCIE_LCSR_ASPM_L0S | PCI_PCIE_LCSR_ASPM_L1);
    pci_conf_write(sc->sc_pct, sc->sc_pcitag, sc->sc_cap_off + PCI_PCIE_LCSR, lctl);
    lctl = pci_conf_read(sc->sc_pct, sc->sc_pcitag, sc->sc_cap_off + PCI_PCIE_LCSR);

    cap = pci_conf_read(sc->sc_pct, sc->sc_pcitag,
                        sc->sc_cap_off + PCI_PCIE_DCSR2);
    sc->sc_ltr_enabled = (cap & PCI_PCIE_DCSR2_LTREN) ? 1 : 0;
    DPRINTFN(1, ("%s: L1 %sabled - LTR %sabled\n",
             DEVNAME(sc),
             (lctl & PCI_PCIE_LCSR_ASPM_L1) ? "En" : "Dis",
             sc->sc_ltr_enabled ? "En" : "Dis"));
}

/*
 * Start up NIC's basic functionality after it has been reset
 * e.g. after platform boot or shutdown.
 * NOTE:  This does not load uCode nor start the embedded processor
 */
int ItlIwx::
iwx_apm_init(struct iwx_softc *sc)
{
    int err = 0;
    uint32_t ready;

    /*
     * Disable L0s without affecting L1;
     *  don't wait for ICH L0s (ICH bug W/A)
     */
    IWX_SETBITS(sc, IWX_CSR_GIO_CHICKEN_BITS,
                IWX_CSR_GIO_CHICKEN_BITS_REG_BIT_L1A_NO_L0S_RX);

    /* Set FH wait threshold to maximum (HW error during stress W/A) */
    IWX_SETBITS(sc, IWX_CSR_DBG_HPET_MEM_REG, IWX_CSR_DBG_HPET_MEM_REG_VAL);

    /*
     * Enable HAP INTA (interrupt from management bus) to
     * wake device's PCI Express link L1a -> L0s
     */
    IWX_SETBITS(sc, IWX_CSR_HW_IF_CONFIG_REG,
                IWX_CSR_HW_IF_CONFIG_REG_BIT_HAP_WAKE_L1A);

    iwx_apm_config(sc);

    /*
     * Set "initialization complete" bit to move adapter from
     * D0U* --> D0A* (powered-up active) state.
     */
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_SETBITS(sc, IWX_CSR_GP_CNTRL,
                    IWX_CSR_GP_CNTRL_REG_FLAG_BZ_MAC_ACCESS_REQ |
                    IWX_CSR_GP_CNTRL_REG_FLAG_MAC_INIT);
        ready = IWX_CSR_GP_CNTRL_REG_FLAG_MAC_STATUS;
    } else {
        IWX_SETBITS(sc, IWX_CSR_GP_CNTRL, IWX_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
        ready = IWX_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY;
    }

    /*
     * Wait for clock stabilization; once stabilized, access to
     * device-internal resources is supported, e.g. iwx_write_prph()
     * and accesses to uCode SRAM.
     */
    if (!iwx_poll_bit(sc, IWX_CSR_GP_CNTRL, ready, ready, 25000)) {
        XYLogE("%s: timeout waiting for clock stabilization\n",
              DEVNAME(sc));
        err = ETIMEDOUT;
        goto out;
    }
out:
    if (err)
        XYLogE("%s: apm init error %d\n", DEVNAME(sc), err);
    return err;
}

void ItlIwx::
iwx_apm_stop(struct iwx_softc *sc)
{
    sc->sc_uc.uc_ok = 0;
    if (sc->sc_device_family < IWX_DEVICE_FAMILY_BZ) {
        IWX_SETBITS(sc, IWX_CSR_DBG_LINK_PWR_MGMT_REG,
                    IWX_CSR_RESET_LINK_PWR_MGMT_DISABLED);
        IWX_SETBITS(sc, IWX_CSR_HW_IF_CONFIG_REG,
                    IWX_CSR_HW_IF_CONFIG_REG_PREPARE |
                    IWX_CSR_HW_IF_CONFIG_REG_ENABLE_PME);
        DELAY(1000);
        IWX_CLRBITS(sc, IWX_CSR_DBG_LINK_PWR_MGMT_REG,
                    IWX_CSR_RESET_LINK_PWR_MGMT_DISABLED);
        DELAY(5000);
    }

    /* stop device's busmaster DMA activity */
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_SETBITS(sc, IWX_CSR_GP_CNTRL,
                    IWX_CSR_GP_CNTRL_REG_FLAG_BUS_MASTER_DISABLE_REQ);
        if (!iwx_poll_bit(sc, IWX_CSR_GP_CNTRL,
                         IWX_CSR_GP_CNTRL_REG_FLAG_BUS_MASTER_DISABLE_STATUS,
                         IWX_CSR_GP_CNTRL_REG_FLAG_BUS_MASTER_DISABLE_STATUS, 5000))
            XYLogE("%s: timeout waiting for master\n", DEVNAME(sc));
        DELAY(20000);
    } else {
        IWX_SETBITS(sc, IWX_CSR_RESET, IWX_CSR_RESET_REG_FLAG_STOP_MASTER);
        if (!iwx_poll_bit(sc, IWX_CSR_RESET,
                         IWX_CSR_RESET_REG_FLAG_MASTER_DISABLED,
                         IWX_CSR_RESET_REG_FLAG_MASTER_DISABLED, 100))
            XYLogE("%s: timeout waiting for master\n", DEVNAME(sc));
        /*
         * Clear "initialization complete" bit to move adapter from
         * D0A* (powered-up Active) --> D0U* (Uninitialized) state.
         * On BZ/SC, linux-iwlwifi clears MAC_INIT after sw_reset().
         */
        IWX_CLRBITS(sc, IWX_CSR_GP_CNTRL, IWX_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
    }
}

void ItlIwx::
iwx_sw_reset(struct iwx_softc *sc)
{
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_SETBITS(sc, IWX_CSR_GP_CNTRL, IWX_CSR_GP_CNTRL_REG_FLAG_SW_RESET);
        DELAY(20000);
    } else {
        IWX_SETBITS(sc, IWX_CSR_RESET, IWX_CSR_RESET_REG_FLAG_SW_RESET);
        DELAY(5000);
    }
}

bool ItlIwx::
iwx_pcie_flr(struct iwx_softc *sc)
{
    if (sc->sc_device_family < IWX_DEVICE_FAMILY_BZ || !sc->sc_pcitag || sc->sc_cap_off <= 0)
        return false;

    uint32_t dcap = pci_conf_read(sc->sc_pct, sc->sc_pcitag, sc->sc_cap_off + PCI_PCIE_DCAP);
    if (!(dcap & PCI_PCIE_DCAP_FLR)) {
        XYLogE("%s: PCIe FLR not supported (dcap=0x%08x)\n", DEVNAME(sc), dcap);
        return false;
    }

    IOReturn saveRet = sc->sc_pcitag->saveDeviceState();
    if (saveRet != kIOReturnSuccess) {
        XYLogE("%s: PCIe FLR saveDeviceState failed (0x%x)\n", DEVNAME(sc), saveRet);
        return false;
    }

    sc->sc_pcitag->setBusMasterEnable(false);
    for (int i = 0; i < 100; ++i) {
        uint32_t dcsr = pci_conf_read(sc->sc_pct, sc->sc_pcitag, sc->sc_cap_off + PCI_PCIE_DCSR);
        if ((dcsr & PCI_PCIE_DCSR_TRANS_PEND) == 0)
            break;
        IOSleep(1);
    }

    UInt8 pmCap = 0;
    if (sc->sc_pcitag->findPCICapability(kIOPCIPowerManagementCapability, &pmCap) && pmCap) {
        uint16_t pmcsr = sc->sc_pcitag->configRead16(pmCap + 4);
        sc->sc_pcitag->configWrite16(pmCap + 4, static_cast<uint16_t>((pmcsr & ~0x3u) | 0x3u));
        IOSleep(25);
        sc->sc_pcitag->configWrite16(pmCap + 4, static_cast<uint16_t>(pmcsr & ~0x3u));
        IOSleep(25);
    }

    uint16_t devctl = sc->sc_pcitag->configRead16(sc->sc_cap_off + PCI_PCIE_DCSR);
    sc->sc_pcitag->configWrite16(sc->sc_cap_off + PCI_PCIE_DCSR,
                                 static_cast<uint16_t>(devctl | PCI_PCIE_DCSR_INITIATE_FLR));
    IOSleep(110);

    uint16_t vid = 0xFFFF;
    for (int i = 0; i < 50; ++i) {
        vid = sc->sc_pcitag->configRead16(kIOPCIConfigVendorID);
        if (vid != 0xFFFF)
            break;
        IOSleep(10);
    }

    IOReturn restoreRet = sc->sc_pcitag->restoreDeviceState();
    uint32_t reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag, 0x40);
    pci_conf_write(sc->sc_pct, sc->sc_pcitag, 0x40, reg & ~0xff00);
    sc->sc_pcitag->setMemoryEnable(true);
    sc->sc_pcitag->setBusMasterEnable(true);

    sc->sc_pcie_flr_count++;
    sc->sc_scan_zero_mgmt_streak = 0;
    sc->sc_flr_last_us = iwx_uptime_us();
    sc->sc_pcitag->setProperty("AirportItlwm-PcieFlrCount", sc->sc_pcie_flr_count, 32);
#ifdef AIRPORT_WCL
    iwx_record_diagnostic(sc, "pcie-flr", __FUNCTION__, __LINE__,
                          static_cast<int>(restoreRet), static_cast<int>(sc->sc_pcie_flr_count));
    iwx_publish_diagnostics(sc);
#endif
    XYLog("%s: BE200 PCIe FLR completed (count=%u vid=0x%04x restore=0x%x)\n",
          DEVNAME(sc), sc->sc_pcie_flr_count, vid, restoreRet);
    return vid != 0xFFFF && restoreRet == kIOReturnSuccess;
}

void ItlIwx::
iwx_init_msix_hw(struct iwx_softc *sc)
{
    iwx_conf_msix_hw(sc, 0);

    if (!sc->sc_msix)
        return;

    sc->sc_fh_init_mask = ~IWX_READ(sc, IWX_CSR_MSIX_FH_INT_MASK_AD);
    sc->sc_fh_mask = sc->sc_fh_init_mask;
    sc->sc_hw_init_mask = ~IWX_READ(sc, IWX_CSR_MSIX_HW_INT_MASK_AD);
    sc->sc_hw_mask = sc->sc_hw_init_mask;
}

void ItlIwx::
iwx_conf_msix_hw(struct iwx_softc *sc, int stopped)
{
    int vector = 0;

    if (!sc->sc_msix) {
        /* Newer chips default to MSIX. */
        if (!stopped) {
            if (iwx_nic_lock(sc)) {
                iwx_write_umac_prph(sc, IWX_UREG_CHICK,
                               IWX_UREG_CHICK_MSI_ENABLE);
                iwx_nic_unlock(sc);
            } else {
                XYLogE("%s: iwx_nic_lock failed (MSI)\n", __FUNCTION__);
            }
        }
        return;
    }

    if (!stopped) {
        if (iwx_nic_lock(sc)) {
            iwx_write_umac_prph(sc, IWX_UREG_CHICK, IWX_UREG_CHICK_MSIX_ENABLE);
            iwx_nic_unlock(sc);
        } else {
            XYLogE("%s: iwx_nic_lock failed (MSIX)\n", __FUNCTION__);
        }
    }

    /* Disable all interrupts */
    IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_MASK_AD, ~0);
    IWX_WRITE(sc, IWX_CSR_MSIX_HW_INT_MASK_AD, ~0);

    // Restore the verified routing after reset or retained D3. Only
    // dedicated causes may be cleared automatically by the device.
    IWX_WRITE_1(sc, IWX_CSR_MSIX_RX_IVAR(0), IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    for (unsigned q = 1; q < sc->sc_rx_queues; ++q)
        IWX_WRITE_1(sc, IWX_CSR_MSIX_RX_IVAR(q),
            (sc->sc_rx_shared_mask & (1U << q)) ? IWX_MSIX_NON_AUTO_CLEAR_CAUSE : q);
    IWX_CLRBITS(sc, IWX_CSR_MSIX_FH_INT_MASK_AD, (1U << sc->sc_rx_queues) - 1);

    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_D2S_CH0_NUM),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_D2S_CH1_NUM),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_S2D),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_FH_ERR),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_ALIVE),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_WAKEUP),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_RESET_DONE),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_TOP_FATAL_ERR),
                    vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_CT_KILL),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_RF_KILL),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_PERIODIC),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_SW_ERR_V2),
                    vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    } else {
        IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_SW_ERR),
                    vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    }
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_SCD),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_FH_TX),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_HW_ERR),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);
    IWX_WRITE_1(sc, IWX_CSR_MSIX_IVAR(IWX_MSIX_IVAR_CAUSE_REG_HAP),
                vector | IWX_MSIX_NON_AUTO_CLEAR_CAUSE);

    /* Enable non-RX causes interrupts */
    IWX_CLRBITS(sc, IWX_CSR_MSIX_FH_INT_MASK_AD,
                IWX_MSIX_FH_INT_CAUSES_D2S_CH0_NUM |
                IWX_MSIX_FH_INT_CAUSES_D2S_CH1_NUM |
                IWX_MSIX_FH_INT_CAUSES_S2D |
                IWX_MSIX_FH_INT_CAUSES_FH_ERR);
    IWX_CLRBITS(sc, IWX_CSR_MSIX_HW_INT_MASK_AD,
                IWX_MSIX_HW_INT_CAUSES_REG_ALIVE |
                IWX_MSIX_HW_INT_CAUSES_REG_WAKEUP |
                IWX_MSIX_HW_INT_CAUSES_REG_RESET_DONE |
                IWX_MSIX_HW_INT_CAUSES_REG_CT_KILL |
                IWX_MSIX_HW_INT_CAUSES_REG_RF_KILL |
                IWX_MSIX_HW_INT_CAUSES_REG_PERIODIC |
                IWX_MSIX_HW_INT_CAUSES_REG_SCD |
                IWX_MSIX_HW_INT_CAUSES_REG_FH_TX |
                IWX_MSIX_HW_INT_CAUSES_REG_HW_ERR |
                IWX_MSIX_HW_INT_CAUSES_REG_HAP);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        IWX_CLRBITS(sc, IWX_CSR_MSIX_HW_INT_MASK_AD,
                    IWX_MSIX_HW_INT_CAUSES_REG_SW_ERR_V2 | IWX_MSIX_HW_INT_CAUSES_REG_TOP_FATAL_ERR);
    else
        IWX_CLRBITS(sc, IWX_CSR_MSIX_HW_INT_MASK_AD,
                    IWX_MSIX_HW_INT_CAUSES_REG_SW_ERR);
}

int ItlIwx::
iwx_start_hw(struct iwx_softc *sc)
{
#ifdef AIRPORT_VTD
    if (dmaDetaching)
        return ENXIO;
    sc->sc_pcitag->setBusMasterEnable(true);
#endif
    XYLog("%s\n", __FUNCTION__);
    int err;

    err = iwx_prepare_card_hw(sc);
    if (err)
        return err;

    iwx_clear_persistence_bit(sc);

    /* Reset the entire device */
    iwx_sw_reset(sc);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        IWX_CLRBITS(sc, IWX_CSR_GP_CNTRL, IWX_CSR_GP_CNTRL_REG_FLAG_MAC_INIT);
    err = iwx_prepare_card_hw(sc);
    if (err)
        return err;

    if (sc->sc_device_family == IWX_DEVICE_FAMILY_22000 && sc->sc_integrated) {
        IWX_SETBITS(sc, IWX_CSR_GP_CNTRL,
                    IWX_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
        DELAY(20);
        if (!iwx_poll_bit(sc, IWX_CSR_GP_CNTRL,
                          IWX_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
                          IWX_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY, 25000)) {
            XYLogE("%s: timeout waiting for clock stabilization\n",
                  DEVNAME(sc));
            return ETIMEDOUT;
        }

        iwx_force_power_gating(sc);

        /* Reset the entire device */
        iwx_sw_reset(sc);
        err = iwx_prepare_card_hw(sc);
        if (err)
            return err;
    }

    err = iwx_apm_init(sc);
    if (err)
        return err;

    iwx_init_msix_hw(sc);

    iwx_enable_rfkill_int(sc);
    iwx_check_rfkill(sc);

    return 0;
}


// Teardown holds the workloop gate. Poll the masked cause register rather
// than waiting for an interrupt handler on the same workloop.
int ItlIwx::
iwx_fw_reset_handshake(struct iwx_softc *sc)
{
    const uint32_t cause = sc->sc_msix ? IWX_CSR_MSIX_HW_INT_CAUSES_AD : IWX_CSR_INT;
    const uint32_t ack = sc->sc_msix ? (uint32_t)IWX_MSIX_HW_INT_CAUSES_REG_RESET_DONE :
        IWX_CSR_INT_BIT_RESET_DONE;
    const auto offline = [](uint32_t v) {
        return v == 0xffffffffU || (v & 0xfffffff0U) == 0xa5a5a5a0U;
    };
    if (offline(IWX_READ(sc, cause)))
        return ENXIO;
    if (sc->sc_flags & IWX_FLAG_USE_ICT)
        IWX_WRITE(sc, IWX_CSR_DRAM_INT_TBL_REG, 0);
    IWX_WRITE(sc, cause, ack);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_WRITE(sc, IWX_CSR_DOORBELL_VECTOR, IWX_UREG_DOORBELL_TO_ISR6_RESET_HANDSHAKE);
    } else {
        if (!iwx_nic_lock(sc))
            return EBUSY;
        iwx_write_umac_prph(sc, IWX_UREG_DOORBELL_TO_ISR6,
            IWX_UREG_DOORBELL_TO_ISR6_RESET_HANDSHAKE);
        iwx_nic_unlock(sc);
    }

    const uint64_t deadline = iwx_uptime_us() + 200000; // Linux FW_RESET_TIMEOUT
    int err = ETIMEDOUT;
    for (;;) {
        const uint32_t value = IWX_READ(sc, cause);
        if (offline(value))
            return ENXIO;
        if (value & ack) {
            IWX_WRITE(sc, cause, ack);
            err = 0;
            break;
        }
        if (iwx_uptime_us() >= deadline)
            break;
        IOSleep(1);
    }
    // IMR_UREG_CHICK is UREG_CHICK plus the Gen3 UMAC PRPH offset.
    if (!iwx_nic_lock(sc))
        return err ? err : EBUSY;
    const uint32_t control = iwx_read_umac_prph(sc, IWX_UREG_CHICK);
    if (!offline(control))
        iwx_write_umac_prph(sc, IWX_UREG_CHICK, control | IWX_UREG_CHICK_HALT_UMAC);
    else if (!err)
        err = ENXIO;
    iwx_nic_unlock(sc);
    return err;
}

void ItlIwx::
iwx_stop_device(struct iwx_softc *sc)
{
    if (!getMainWorkLoop()->inGate()) {
        getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *, void *) -> IOReturn {
                ItlIwx *that = (ItlIwx *)arg0;
                that->iwx_stop_device((struct iwx_softc *)arg1);
                return kIOReturnSuccess;
            }, this, sc);
        return;
    }
#ifdef ITL_WFD_IWX
    if (displayRadio) wfdReset();
#endif

#ifdef AIRPORT_VTD
    dmaEpoch++;
#endif
    XYLog("%s\n", __FUNCTION__);
    int qid, err;

    if (sc->sc_timing.active || sc->sc_timing.configuring) {
        timeout_del(&sc->sc_timing_timer);
        sc->sc_timing = {};
        sc->sc_pcitag->setProperty("AirportItlwm-Timing", "reset");
        sc->sc_pcitag->removeProperty("AirportItlwm-TimingSample");
    }
    iwx_disable_interrupts(sc);
    iwx_stop_rx_workers();
    if (sc->sc_uc.uc_ok && sc->sc_fw_api > 77 && !wowlanEntered() &&
        iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_FW_RESET_HANDSHAKE) &&
        (!(sc->sc_flags & IWX_FLAG_HW_ERR) ||
         iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_RESET_DURING_ASSERT))) {
        sc->sc_uc.uc_ok = 0;
        const int reset = iwx_fw_reset_handshake(sc);
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareResetError", reset, 32);
        if (reset)
            XYLogE("%s: firmware reset handshake failed: %d\n", DEVNAME(sc), reset);
    }
    sc->sc_flags &= ~IWX_FLAG_USE_ICT;

    iwx_disable_rx_dma(sc);
    sc->sc_pcitag->setProperty("AirportItlwm-RssActive", false);
    sc->sc_pcitag->setProperty("AirportItlwm-RxSplit", false);
#ifndef AIRPORT_VTD
    for (qid = 0; qid < nitems(sc->txq); qid++)
        iwx_reset_tx_ring(sc, &sc->txq[qid]);
#endif

    /* Make sure (redundant) we've released our request to stay awake */
    IWX_CLRBITS(sc, IWX_CSR_GP_CNTRL,
                sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ?
                IWX_CSR_GP_CNTRL_REG_FLAG_BZ_MAC_ACCESS_REQ :
                IWX_CSR_GP_CNTRL_REG_FLAG_MAC_ACCESS_REQ);
    if (sc->sc_nic_locks > 0)
        XYLog("%s: %d active NIC locks forcefully cleared\n",
              DEVNAME(sc), sc->sc_nic_locks);
    sc->sc_nic_locks = 0;

    /* Stop the device, and put it in low power state */
    iwx_apm_stop(sc);

    /* Reset the on-board processor (escalate to PCIe FLR if BE200 radio wedged). */
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ && sc->sc_flr_pending) {
        sc->sc_flr_pending = 0;
        if (!iwx_pcie_flr(sc))
            iwx_sw_reset(sc);
    } else {
        iwx_sw_reset(sc);
    }
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        IWX_CLRBITS(sc, IWX_CSR_GP_CNTRL, IWX_CSR_GP_CNTRL_REG_FLAG_MAC_INIT);
#ifdef AIRPORT_VTD
    sc->sc_pcitag->setBusMasterEnable(false);
    for (qid = 0; qid < nitems(sc->txq); qid++)
        iwx_reset_tx_ring(sc, &sc->txq[qid]);
#endif
    iwx_reset_rx_rings(sc);
    sc->first_data_qid = IWX_INVALID_QUEUE;
    for (auto &tid : sc->sc_tid_data)
        tid.qid = IWX_INVALID_QUEUE;
    for (qid = IWX_DQA_CMD_QUEUE + 1; qid < nitems(sc->txq); qid++) {
        if (sc->txq[qid].qid != IWX_INVALID_QUEUE)
            iwx_free_tx_ring(sc, &sc->txq[qid]);
    }

    err = iwx_prepare_card_hw(sc);
    if (err)
        XYLogE("%s: unable to retake hardware ownership after reset (error %d)\n",
              DEVNAME(sc), err);

    /*
     * Upon stop, the IVAR table gets erased, so msi-x won't
     * work. This causes a bug in RF-KILL flows, since the interrupt
     * that enables radio won't fire on the correct irq, and the
     * driver won't be able to handle the interrupt.
     * Configure the IVAR table again after reset.
     */
    iwx_conf_msix_hw(sc, 1);

    /*
     * Upon stop, the APM issues an interrupt if HW RF kill is set.
     * Clear the interrupt again.
     */
    iwx_disable_interrupts(sc);

    /* Even though we stop the HW we still want the RF kill interrupt. */
    iwx_enable_rfkill_int(sc);
    iwx_check_rfkill(sc);

    sc->sc_aux_roc_fail_streak = 0;
    iwx_free_gen3_fw_and_mld_state(sc);
    if (sc->sc_sap.stack || sc->sc_sap.active)
        iwx_sap_reset_soft_state(sc, true);
}

void ItlIwx::
iwx_free_gen3_fw_and_mld_state(struct iwx_softc *sc)
{
    iwx_ctxt_info_free_paging(sc);
    /* free gen3 devices related firmware DMA resource */
    iwx_dma_contig_free(&sc->prph_info_dma);
    iwx_dma_contig_free(&sc->prph_scratch_dma);
    iwx_dma_contig_free(&sc->iml_dma);
    iwx_free_pnvm_dma(sc->pnvm_dma);
    iwx_free_pnvm_dma(sc->reduced_power_dma);
    sc->sc_mld_link_active = 0;
    sc->sc_mld_phy_active = 0;
    sc->sc_mld_active_links = 0;
    sc->sc_mld_primary_link = 0;
    sc->sc_mld_sta_mask = 0;
    sc->sc_mld_active_sta_mask = 0;
    sc->sc_mld_emlsr_active = 0;
    sc->sc_mld_txq_tidmask = 0;
}

void ItlIwx::
iwx_nic_config(struct iwx_softc *sc)
{
    /*
     * CSR_HW_IF_CONFIG_REG aliases CSR_CTXT_INFO_BOOT_CTRL at offset 0 on
     * BZ; never write the legacy MAC/PHY fields into the Gen3 boot-control
     * register.
     */
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        return;

    uint8_t radio_cfg_type, radio_cfg_step, radio_cfg_dash;
    uint32_t mask, val, reg_val = 0;

    radio_cfg_type = (sc->sc_fw_phy_config & IWX_FW_PHY_CFG_RADIO_TYPE) >>
    IWX_FW_PHY_CFG_RADIO_TYPE_POS;
    radio_cfg_step = (sc->sc_fw_phy_config & IWX_FW_PHY_CFG_RADIO_STEP) >>
    IWX_FW_PHY_CFG_RADIO_STEP_POS;
    radio_cfg_dash = (sc->sc_fw_phy_config & IWX_FW_PHY_CFG_RADIO_DASH) >>
    IWX_FW_PHY_CFG_RADIO_DASH_POS;

    reg_val |= IWX_CSR_HW_REV_STEP(sc->sc_hw_rev) <<
    IWX_CSR_HW_IF_CONFIG_REG_POS_MAC_STEP;
    reg_val |= IWX_CSR_HW_REV_DASH(sc->sc_hw_rev) <<
    IWX_CSR_HW_IF_CONFIG_REG_POS_MAC_DASH;

    /* radio configuration */
    reg_val |= radio_cfg_type << IWX_CSR_HW_IF_CONFIG_REG_POS_PHY_TYPE;
    reg_val |= radio_cfg_step << IWX_CSR_HW_IF_CONFIG_REG_POS_PHY_STEP;
    reg_val |= radio_cfg_dash << IWX_CSR_HW_IF_CONFIG_REG_POS_PHY_DASH;

    mask = IWX_CSR_HW_IF_CONFIG_REG_MSK_MAC_DASH |
    IWX_CSR_HW_IF_CONFIG_REG_MSK_MAC_STEP |
    IWX_CSR_HW_IF_CONFIG_REG_MSK_PHY_STEP |
    IWX_CSR_HW_IF_CONFIG_REG_MSK_PHY_DASH |
    IWX_CSR_HW_IF_CONFIG_REG_MSK_PHY_TYPE |
    IWX_CSR_HW_IF_CONFIG_REG_BIT_RADIO_SI |
    IWX_CSR_HW_IF_CONFIG_REG_BIT_MAC_SI;

    val = IWX_READ(sc, IWX_CSR_HW_IF_CONFIG_REG);
    val &= ~mask;
    val |= reg_val;
    IWX_WRITE(sc, IWX_CSR_HW_IF_CONFIG_REG, val);

    XYLog("%s Radio type=0x%x-0x%x-0x%x\n", __FUNCTION__, radio_cfg_type,
          radio_cfg_step, radio_cfg_dash);
}

int ItlIwx::
iwx_nic_rx_init(struct iwx_softc *sc)
{
    IWX_WRITE_1(sc, IWX_CSR_INT_COALESCING, IWX_HOST_INT_TIMEOUT_DEF);

    iwx_reset_rx_rings(sc);
    auto &ring = sc->rxq;
    const bool pooled = sc->sc_rx_queues > 1 || sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ;
    ring.write = pooled ? ring.count - 1 : 0;
    ring.published = ring.write & ~7;
    for (int i = 0; i < ring.count; ++i) {
        ring.data[i].posted = i < ring.published;
        if (!pooled || i < ring.write)
            iwx_update_rx_desc(sc, &ring, i, i);
    }
    __sync_synchronize();
    return 0;
}

int ItlIwx::
iwx_nic_init(struct iwx_softc *sc)
{
    int err;

    err = iwx_apm_init(sc);
    if (err)
        return err;
    iwx_nic_config(sc);

    err = iwx_nic_rx_init(sc);
    if (err)
        return err;

    IWX_SETBITS(sc, IWX_CSR_MAC_SHADOW_REG_CTRL, 0x800fffff);

    return 0;
}
