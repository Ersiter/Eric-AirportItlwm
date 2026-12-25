// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"

/*
 * Every ENXIO out of the command path comes from one of these gates; the
 * diagnostic record names the gate so "device gone" and "wrong generation"
 * can be told apart.
 */
#define IWX_CMD_STAGE_NONE       0
#define IWX_CMD_STAGE_DETACHING  1
#define IWX_CMD_STAGE_SHUTDOWN   2
#define IWX_CMD_STAGE_HW_ERR     3
#define IWX_CMD_STAGE_RING_EMPTY 4
#define IWX_CMD_STAGE_DMA_EPOCH  5
#define IWX_CMD_STAGE_GENERATION 6
#define IWX_CMD_STAGE_RING_FULL  7
#define IWX_CMD_STAGE_SLOT_BUSY  8
#define IWX_CMD_STAGE_RESP_BUSY  9

int ItlIwx::
iwx_send_cmd(struct iwx_softc *sc, struct iwx_host_cmd *hcmd)
{
    if (!getMainWorkLoop()->inGate()) {
        return getMainCommandGate()->runAction(
            [](OSObject *, void *arg0, void *arg1, void *arg2, void *) -> IOReturn {
                ItlIwx *that = (ItlIwx *)arg0;
                return that->iwx_send_cmd((struct iwx_softc *)arg1, (struct iwx_host_cmd *)arg2);
            }, this, sc, hcmd);
    }

    int error = iwx_send_cmd_impl(sc, hcmd);
#ifdef AIRPORT_WCL
    if (error) {
        iwx_record_diagnostic(sc, "command-error", __FUNCTION__,
            sc->sc_cmd_error_stage, error, hcmd->id);
        iwx_publish_diagnostics(sc);
        if (error == ENOSPC && !sc->sc_pcitag->getProperty("AirportItlwm-CmdFirstNoSpace")) {
            const auto &ring = sc->txq[IWX_DQA_CMD_QUEUE];
            const unsigned idx = ring.cur & (ring.ring_count - 1);
            const uint64_t now = iwx_uptime_us();
            char value[320];
            snprintf(value, sizeof(value),
                "gen=%d uptime_us=%llu cmd=0x%x stage=%u queued=%d count=%u cur=%d slot=%u flags=0x%x resp=%d last_cmd=0x%x last_slot=%d last_done_us=%llu last_latency_us=%llu last_queued=%d",
                sc->sc_generation, now, hcmd->id, sc->sc_cmd_error_stage, ring.queued,
                ring.ring_count, ring.cur, idx, ring.data[idx].flags, sc->sc_cmd_resp_pkt[idx] != nullptr,
                sc->sc_cmd_last_done, sc->sc_cmd_last_done_slot, sc->sc_cmd_last_done_us,
                sc->sc_cmd_last_latency_us, sc->sc_cmd_last_done_queued);
            sc->sc_pcitag->setProperty("AirportItlwm-CmdFirstNoSpace", value);
            // Keep each property within the collector's per-line limit.
            for (unsigned first = 0; first < ring.ring_count; first += 16) {
                char name[48], slots[1792];
                size_t used = 0;
                for (unsigned i = first; i < MIN(first + 16, ring.ring_count); ++i) {
                    const auto &trace = sc->sc_cmd_trace[i];
                    const unsigned flags = ring.data[i].flags;
                    if (!(flags & (IWX_TXDATA_FLAG_CMD_PENDING | IWX_TXDATA_FLAG_CMD_WAITING)) &&
                        !sc->sc_cmd_resp_pkt[i])
                        continue;
                    used += snprintf(slots + used, sizeof(slots) - used,
                        "%u:cmd=0x%x,flags=0x%x,age_us=%llu,unhandled=0x%x,resp=%u ",
                        i, trace.command, flags, trace.sent_us ? now - trace.sent_us : 0,
                        trace.unhandled_reply, sc->sc_cmd_resp_pkt[i] != nullptr);
                }
                if (used) {
                    snprintf(name, sizeof(name), "AirportItlwm-CmdSlots%03u", first);
                    sc->sc_pcitag->setProperty(name, slots);
                }
            }
        }
    }
#endif
    return error;
}

int ItlIwx::
iwx_send_cmd_impl(struct iwx_softc *sc, struct iwx_host_cmd *hcmd)
{
    struct iwx_tx_ring *ring = &sc->txq[IWX_DQA_CMD_QUEUE];
    struct iwx_tfh_tfd *desc;
    struct iwx_tx_data *txdata;
    struct iwx_device_cmd *cmd;
    mbuf_t m;

    sc->sc_cmd_error_stage = IWX_CMD_STAGE_NONE;
    bus_addr_t paddr;
    uint64_t addr;
    int err = 0, i, paylen, off;
    int idx, code, async, group_id;
    size_t hdrlen, datasz;
    uint8_t *data;
    int generation = sc->sc_generation;
#ifdef AIRPORT_VTD
    uint64_t epoch = dmaEpoch;
#endif
    unsigned int max_chunks = 1;
    IOPhysicalSegment seg;
    AbsoluteTime deadline;

    hcmd->resp_pkt = NULL;
#ifdef AIRPORT_VTD
    if (dmaDetaching) {
        sc->sc_cmd_error_stage = IWX_CMD_STAGE_DETACHING;
        return ENXIO;
    }
#endif
    if (sc->sc_flags & IWX_FLAG_SHUTDOWN) {
        sc->sc_cmd_error_stage = IWX_CMD_STAGE_SHUTDOWN;
        return ENXIO;
    }
    if (sc->sc_flags & IWX_FLAG_HW_ERR) {
        sc->sc_cmd_error_stage = IWX_CMD_STAGE_HW_ERR;
        return (sc->sc_flags & IWX_FLAG_INIT_HW) ? EIO : ENXIO;
    }
    if (ring->ring_count == 0) {
        sc->sc_cmd_error_stage = IWX_CMD_STAGE_RING_EMPTY;
        return ENXIO;
    }

    code = hcmd->id;
    async = hcmd->flags & IWX_CMD_ASYNC;
    idx = (ring->cur & (ring->ring_count - 1));
    desc = &ring->desc[idx];
    txdata = &ring->data[idx];
    /* A completed synchronous command owns its slot until its caller wakes. */
    if (ring->queued >= ring->ring_count - 1) {
        sc->sc_cmd_error_stage = IWX_CMD_STAGE_RING_FULL;
        return ENOSPC;
    }
    if (txdata->flags & (IWX_TXDATA_FLAG_CMD_PENDING | IWX_TXDATA_FLAG_CMD_WAITING)) {
        sc->sc_cmd_error_stage = IWX_CMD_STAGE_SLOT_BUSY;
        return ENOSPC;
    }
    if ((hcmd->flags & IWX_CMD_WANT_RESP) && async)
        return EINVAL;

    for (i = 0, paylen = 0; i < nitems(hcmd->len); i++) {
        paylen += hcmd->len[i];
    }

    /* If this command waits for a response, allocate response buffer. */
    hcmd->resp_pkt = NULL;
    if (hcmd->flags & IWX_CMD_WANT_RESP) {
        uint8_t *resp_buf;
        //        KASSERT(!async);
        //        KASSERT(hcmd->resp_pkt_len >= sizeof(struct iwx_rx_packet));
        //        KASSERT(hcmd->resp_pkt_len <= IWX_CMD_RESP_MAX);
        if (sc->sc_cmd_resp_pkt[idx] != NULL) {
            sc->sc_cmd_error_stage = IWX_CMD_STAGE_RESP_BUSY;
            return ENOSPC;
        }
        resp_buf = (uint8_t *)malloc(hcmd->resp_pkt_len, 0,
                                     M_NOWAIT | M_ZERO);
        if (resp_buf == NULL)
            return ENOMEM;
        bzero(resp_buf, hcmd->resp_pkt_len);
        sc->sc_cmd_resp_pkt[idx] = resp_buf;
        sc->sc_cmd_resp_len[idx] = hcmd->resp_pkt_len;
    } else {
        sc->sc_cmd_resp_pkt[idx] = NULL;
    }

    /*
     * XXX Intel inside (tm)
     * Firmware API versions >= 50 reject old-style commands in
     * group 0 with a "BAD_COMMAND" firmware error. We must pretend
     * that such commands were in the LONG_GROUP instead in order
     * for firmware to accept them.
     */
    if (iwx_cmd_groupid(code) == 0) {
        code = IWX_WIDE_ID(IWX_LONG_GROUP, code);
        txdata->flags |= IWX_TXDATA_FLAG_CMD_IS_NARROW;
    } else
        txdata->flags &= ~IWX_TXDATA_FLAG_CMD_IS_NARROW;

    group_id = iwx_cmd_groupid(code);
    hdrlen = sizeof(cmd->hdr_wide);
    datasz = sizeof(cmd->data_wide);

    if (paylen > datasz) {
                /* Command is too large to fit in pre-allocated space. */
        size_t totlen = hdrlen + paylen;
        if (paylen > IWX_MAX_CMD_PAYLOAD_SIZE) {
            XYLog("%s: firmware command too long (%zd bytes)\n",
                  DEVNAME(sc), totlen);
            err = EINVAL;
            goto out;
        }
        m = NULL;
        mbuf_allocpacket(MBUF_DONTWAIT, totlen, &max_chunks, &m);
        if (m == NULL) {
            XYLog("%s: could not get fw cmd mbuf (%zd bytes)\n",
                  DEVNAME(sc), totlen);
            err = ENOMEM;
            goto out;
        }
        mbuf_setlen(m, totlen);
        mbuf_pkthdr_setlen(m, totlen);
        cmd = mtod(m, struct iwx_device_cmd *);
        txdata->map->dm_nsegs = bus_dmamap_packet(txdata->map, m, &seg, 1, false);
        if (txdata->map->dm_nsegs == 0) {
            XYLog("%s: could not load fw cmd mbuf (%zd bytes)\n",
                  DEVNAME(sc), totlen);
            mbuf_freem(m);
            err = EIO;
            goto out;
        }
//                XYLog("map fw cmd dm_nsegs=%d\n", txdata->map->dm_nsegs);
        txdata->m = m; /* mbuf will be freed in iwm_cmd_done() */
        paddr = seg.location;
    } else {
        cmd = iwx_tx_cmd_slot(ring, idx);
        paddr = txdata->cmd_paddr;
    }

    cmd->hdr_wide.cmd = iwx_cmd_opcode(code);
    cmd->hdr_wide.group_id = group_id;
    cmd->hdr_wide.qid = ring->qid;
    cmd->hdr_wide.idx = idx;
    cmd->hdr_wide.length = htole16(paylen);
    cmd->hdr_wide.reserved = htole16(0);
    cmd->hdr_wide.version = iwx_cmd_version(code);
    data = cmd->data_wide;

    for (i = 0, off = 0; i < nitems(hcmd->data); i++) {
        if (hcmd->len[i] == 0)
            continue;
        memcpy(data + off, hcmd->data[i], hcmd->len[i]);
        off += hcmd->len[i];
    }
    KASSERT(off == paylen, "off == paylen");
    if (paylen > datasz && !bus_dmamap_write(txdata->map, txdata->m)) {
        mbuf_freem(txdata->m);
        txdata->m = nullptr;
        err = EIO;
        goto out;
    }


    desc->tbs[0].tb_len = htole16(MIN(hdrlen + paylen, IWX_FIRST_TB_SIZE));
    addr = htole64(paddr);
    memcpy(&desc->tbs[0].addr, &addr, sizeof(addr));
    if (hdrlen + paylen > IWX_FIRST_TB_SIZE) {
        desc->tbs[1].tb_len = htole16(hdrlen + paylen -
                                      IWX_FIRST_TB_SIZE);
        addr = htole64(paddr + IWX_FIRST_TB_SIZE);
        memcpy(&desc->tbs[1].addr, &addr, sizeof(addr));
        desc->num_tbs = htole16(2);
    } else
        desc->num_tbs = htole16(1);


    //    if (paylen > datasz) {
    //        bus_dmamap_sync(sc->sc_dmat, txdata->map, 0,
    //            hdrlen + paylen, BUS_DMASYNC_PREWRITE);
    //    } else {
    //        bus_dmamap_sync(sc->sc_dmat, ring->cmd_dma.map,
    //            (char *)(void *)cmd - (char *)(void *)ring->cmd_dma.vaddr,
    //            hdrlen + paylen, BUS_DMASYNC_PREWRITE);
    //    }
    //    bus_dmamap_sync(sc->sc_dmat, ring->desc_dma.map,
    //        (char *)(void *)desc - (char *)(void *)ring->desc_dma.vaddr,
    //        sizeof (*desc), BUS_DMASYNC_PREWRITE);
    /* Kick command ring. */
    DPRINTFN(1, ("%s: Sending command (%.2x.%.2x), %d bytes at [%d]:%d ver: %d\n", __func__, group_id, cmd->hdr.cmd, cmd->hdr_wide.length, cmd->hdr.idx, cmd->hdr.qid, cmd->hdr_wide.version));
    txdata->flags &= ~IWX_TXDATA_FLAG_CMD_FAILED;
    txdata->host_cmd_id = hcmd->id & 0xffff;
    txdata->flags |= IWX_TXDATA_FLAG_CMD_PENDING;
#ifdef AIRPORT_WCL
    sc->sc_cmd_trace[idx] = { iwx_uptime_us(), hcmd->id, 0 };
    if (hcmd->id == IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD) &&
        paylen == sizeof(struct iwx_mld_rx_baid_cfg_cmd)) {
        char value[160];
        snprintf(value, sizeof(value),
            "gen=%d slot=%d uptime_us=%llu op=%u payload=%08x/%08x/%08x",
            generation, idx, sc->sc_cmd_trace[idx].sent_us,
            LE_READ_4(data), LE_READ_4(data + 4), LE_READ_4(data + 8), LE_READ_4(data + 12));
        sc->sc_pcitag->setProperty("AirportItlwm-RxBaidLast", value);
    }
#endif
    if (!async)
        txdata->flags |= IWX_TXDATA_FLAG_CMD_WAITING;
    ring->queued++;
    ring->cur = (ring->cur + 1) % getTxQueueSize();
    IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR, ring->qid << 16 | ring->cur);

    if (!async) {
        clock_interval_to_deadline(1, kSecondScale,
            reinterpret_cast<uint64_t *>(&deadline));
        while (generation == sc->sc_generation &&
            !(sc->sc_flags & IWX_FLAG_HW_ERR) &&
            (txdata->flags & IWX_TXDATA_FLAG_CMD_PENDING)) {
            int result = getMainCommandGate()->commandSleep(desc, deadline, THREAD_UNINT);
            if (result != THREAD_AWAKENED) {
                if (txdata->flags & IWX_TXDATA_FLAG_CMD_PENDING)
                    err = (result == THREAD_TIMED_OUT) ? EWOULDBLOCK : EINTR;
                break;
            }
        }
        /* Reset owns the old buffers, including after a timed-out sleep. */
#ifdef AIRPORT_VTD
        if (epoch != dmaEpoch) {
            sc->sc_cmd_error_stage = IWX_CMD_STAGE_DMA_EPOCH;
            return ENXIO;
        }
#endif
        if (generation != sc->sc_generation) {
            sc->sc_cmd_error_stage = IWX_CMD_STAGE_GENERATION;
            return ENXIO;
        }
        if (sc->sc_flags & IWX_FLAG_HW_ERR) {
            sc->sc_cmd_error_stage = IWX_CMD_STAGE_HW_ERR;
            err = (sc->sc_flags & IWX_FLAG_INIT_HW) ? EIO : ENXIO;
        }
#ifdef AIRPORT_WCL
        if (err == EWOULDBLOCK && !sc->sc_pcitag->getProperty("AirportItlwm-CmdFirstTimeout")) {
            char value[192];
            const auto &trace = sc->sc_cmd_trace[idx];
            snprintf(value, sizeof(value),
                "gen=%d cmd=0x%x slot=%d sent_us=%llu age_us=%llu queued=%d unhandled=0x%x",
                generation, hcmd->id, idx, trace.sent_us,
                iwx_uptime_us() - trace.sent_us, ring->queued, trace.unhandled_reply);
            sc->sc_pcitag->setProperty("AirportItlwm-CmdFirstTimeout", value);
        }
#endif
        txdata->flags &= ~IWX_TXDATA_FLAG_CMD_WAITING;
        if (!err && (txdata->flags & IWX_TXDATA_FLAG_CMD_FAILED))
            err = EIO;
        if (!err) {
            hcmd->resp_pkt = (struct iwx_rx_packet *)sc->sc_cmd_resp_pkt[idx];
            sc->sc_cmd_resp_pkt[idx] = NULL;
            sc->sc_cmd_resp_len[idx] = 0;
        }
    }
out:
    if (err) {
        ::free(sc->sc_cmd_resp_pkt[idx]);
        sc->sc_cmd_resp_pkt[idx] = NULL;
        sc->sc_cmd_resp_len[idx] = 0;
    }
    return err;
}

int ItlIwx::
iwx_send_cmd_pdu(struct iwx_softc *sc, uint32_t id, uint32_t flags,
                 uint16_t len, const void *data)
{
    struct iwx_host_cmd cmd = {
        .id = id,
        .len = { len, },
        .data = { data, },
        .flags = flags,
    };

    return iwx_send_cmd(sc, &cmd);
}

int ItlIwx::
iwx_send_cmd_status(struct iwx_softc *sc, struct iwx_host_cmd *cmd,
                    uint32_t *status)
{
    struct iwx_rx_packet *pkt;
    struct iwx_cmd_response *resp;
    int err, resp_len;

    KASSERT((cmd->flags & IWX_CMD_WANT_RESP) == 0, "(cmd->flags & IWX_CMD_WANT_RESP) == 0");
    cmd->flags |= IWX_CMD_WANT_RESP;
    cmd->resp_pkt_len = sizeof(*pkt) + sizeof(*resp);

    err = iwx_send_cmd(sc, cmd);
    if (err)
        return err;

    pkt = cmd->resp_pkt;
    if (pkt == NULL || (pkt->hdr.group_id & IWX_CMD_FAILED_MSK)) {
#ifdef AIRPORT_WCL
        iwx_record_diagnostic(sc, "command-response-failed", __FUNCTION__, __LINE__, EIO, cmd->id);
        iwx_publish_diagnostics(sc);
#endif
        iwx_free_resp(sc, cmd);
        return EIO;
    }

    resp_len = iwx_rx_packet_payload_len(pkt);
    if (resp_len != sizeof(*resp)) {
#ifdef AIRPORT_WCL
        iwx_record_diagnostic(sc, "command-response-length", __FUNCTION__, __LINE__, EIO, cmd->id);
        iwx_publish_diagnostics(sc);
#endif
        iwx_free_resp(sc, cmd);
        return EIO;
    }

    resp = (struct iwx_cmd_response *)pkt->data;
    *status = le32toh(resp->status);
    iwx_free_resp(sc, cmd);
    return err;
}

int ItlIwx::
iwx_send_cmd_pdu_status(struct iwx_softc *sc, uint32_t id, uint16_t len,
                        const void *data, uint32_t *status)
{
    struct iwx_host_cmd cmd = {
        .id = id,
        .len = { len, },
        .data = { data, },
    };

    return iwx_send_cmd_status(sc, &cmd, status);
}

void ItlIwx::
iwx_free_resp(struct iwx_softc *sc, struct iwx_host_cmd *hcmd)
{
    KASSERT((hcmd->flags & (IWX_CMD_WANT_RESP)) == IWX_CMD_WANT_RESP, "(hcmd->flags & (IWX_CMD_WANT_RESP)) == IWX_CMD_WANT_RESP");
    ::free(hcmd->resp_pkt);
    hcmd->resp_pkt = NULL;
}

void ItlIwx::
iwx_cmd_done(struct iwx_softc *sc, int qid, int idx, int code)
{
    struct iwx_tx_ring *ring = &sc->txq[IWX_DQA_CMD_QUEUE];
    struct iwx_tx_data *data;

    if (qid != IWX_DQA_CMD_QUEUE || idx < 0 || idx >= ring->ring_count) {
        return;    /* Not a command ack. */
    }

    data = &ring->data[idx];
    if (!(data->flags & IWX_TXDATA_FLAG_CMD_PENDING))
        return;
    data->flags &= ~IWX_TXDATA_FLAG_CMD_PENDING;

    if (data->m != NULL) {
        //        bus_dmamap_sync(sc->sc_dmat, data->map, 0,
        //            data->map->dm_mapsize, BUS_DMASYNC_POSTWRITE);
        //        bus_dmamap_unload(sc->sc_dmat, data->map);
        mbuf_freem(data->m);
        data->m = NULL;
    }
    getMainCommandGate()->commandWakeup(&ring->desc[idx]);

    DPRINTFN(1, ("%s: command 0x%x done\n", __func__, code));
    if (ring->queued == 0) {
        DPRINTFN(1, ("%s: unexpected firmware response to command 0x%x\n",
                 DEVNAME(sc), code));
    } else if (ring->queued > 0)
        ring->queued--;
#ifdef AIRPORT_WCL
    const auto &trace = sc->sc_cmd_trace[idx];
    sc->sc_cmd_last_done_us = iwx_uptime_us();
    sc->sc_cmd_last_latency_us = sc->sc_cmd_last_done_us - trace.sent_us;
    sc->sc_cmd_last_done = trace.command;
    sc->sc_cmd_last_done_slot = idx;
    sc->sc_cmd_last_done_queued = ring->queued;
#endif
}
