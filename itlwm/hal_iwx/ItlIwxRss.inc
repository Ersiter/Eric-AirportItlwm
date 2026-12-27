// Copyright and license notices are in ItlIwxInternal.hpp.
// Intel fw/api/rx.h, RFH_QUEUE_CONFIG_API_S_VER_1..3 and RSS_CONFIG_CMD_API_S_VER_1.

struct iwx_rfh_queue_data {
    uint8_t q_num, enable;
    uint16_t reserved;
    uint64_t urbd_stts_wrptr, fr_bd_cb, ur_bd_cb;
    uint32_t fr_bd_wid;
} __packed;

struct iwx_rfh_queue_config {
    uint8_t num_queues, rx_queue_no_rss_mode, en_split_rb, reserved;
    iwx_rfh_queue_data data[IWX_MAX_RX_QUEUES - 1];
} __packed;

struct iwx_rss_config_cmd {
    uint32_t flags;
    uint8_t hash_mask, reserved[3];
    uint8_t secret_key[40];
    uint8_t indirection_table[128];
} __packed;

static_assert(sizeof(iwx_rfh_queue_data) == 32 && offsetof(iwx_rfh_queue_data, urbd_stts_wrptr) == 4 &&
    offsetof(iwx_rfh_queue_config, data) == 4, "RFH queue wire layout");
static_assert(sizeof(iwx_rss_config_cmd) == 176 && offsetof(iwx_rss_config_cmd, indirection_table) == 48,
    "RSS configuration wire layout");

int ItlIwx::
iwx_configure_rss(struct iwx_softc *sc)
{
    // Q0 is in the boot context. GL c110 asserts on an empty split-only request.
    const unsigned queues = sc->sc_rx_queues;
    if (queues == 1)
        return 0;
    if (!queues || queues > IWX_MAX_RX_QUEUES)
        return EINVAL;

    const auto rfhVer = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_RFH_QUEUE_CONFIG_CMD);
    const auto rssVer = iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_RSS_CONFIG_CMD);
    // API 77 omits the RFH v1 entry. RSS v1 is also implicit in the command tables.
    if (!iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_MULTI_QUEUE_RX_SUPPORT) ||
        (rfhVer == IWX_FW_CMD_VER_UNKNOWN ? sc->sc_use_mld_api : (rfhVer < 1 || rfhVer > 3)) ||
        (rssVer != IWX_FW_CMD_VER_UNKNOWN && rssVer != 1) ||
        (sc->sc_rx_split && (rfhVer != 3 || sc->sc_device_family < IWX_DEVICE_FAMILY_AX210)))
        return ENOTSUP;

    iwx_rfh_queue_config rfh = {};
    rfh.num_queues = static_cast<uint8_t>(queues - 1);
    rfh.en_split_rb = sc->sc_rx_split;
    // Only Q0 owns posted buffers at startup. Secondary write indices start at zero.
    for (uint8_t qid = 1; qid < queues; ++qid) {
        const auto &ring = sc->sc_rx_extra[qid - 1];
        if (ring.count != sc->rxq.count || !ring.free_desc_dma.vaddr ||
            !ring.used_desc_dma.vaddr || !ring.stat_dma.vaddr)
            return EINVAL;
        auto &entry = rfh.data[qid - 1];
        entry.q_num = qid;
        entry.urbd_stts_wrptr = htole64(ring.stat_dma.paddr);
        entry.fr_bd_cb = htole64(ring.free_desc_dma.paddr);
        entry.ur_bd_cb = htole64(ring.used_desc_dma.paddr);
    }

    const int generation = sc->sc_generation;
    const auto send = [&](uint32_t id, uint16_t length, const void *data) {
        int err = iwx_send_cmd_pdu(sc, id, 0, length, data);
        if (generation != sc->sc_generation || (sc->sc_flags & IWX_FLAG_SHUTDOWN))
            return ENXIO;
        if (!err && (sc->sc_flags & IWX_FLAG_HW_ERR))
            return EIO;
        return err;
    };
    const uint16_t length = offsetof(iwx_rfh_queue_config, data) + rfh.num_queues * sizeof(rfh.data[0]);
    int err = send(IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RFH_QUEUE_CONFIG_CMD), length, &rfh);
    if (err)
        return err;

    iwx_rss_config_cmd rss = {};
    rss.flags = htole32(1);
    rss.hash_mask = 0x3f; // IPv4 and IPv6 TCP, UDP and payload.
    static_assert(sizeof(sc->sc_rss_key) == sizeof(rss.secret_key), "RSS key length");
    memcpy(rss.secret_key, sc->sc_rss_key, sizeof(rss.secret_key));
    for (unsigned i = 0; i < nitems(rss.indirection_table); ++i)
        rss.indirection_table[i] = 1 + i % rfh.num_queues;
    return send(IWX_RSS_CONFIG_CMD, sizeof(rss), &rss);
}

// RFH echoes the driver payload in order on each selected completion ring.
// MVM uses two 16-bit fields, MLD an 8-bit type followed by three zeros.
struct iwx_rxq_sync_payload {
    uint16_t type, sync;
    uint32_t cookie, baid;
} __packed;

struct iwx_rxq_sync_cmd {
    uint32_t flags, rxq_mask, count;
    iwx_rxq_sync_payload payload;
} __packed;

struct iwx_rxq_sync_notification {
    uint32_t count;
    iwx_rxq_sync_payload payload;
} __packed;

static_assert(sizeof(iwx_rxq_sync_cmd) == 24 && sizeof(iwx_rxq_sync_notification) == 16 &&
    offsetof(iwx_rxq_sync_payload, baid) == 8, "RX queue sync v1");

int ItlIwx::
iwx_sync_rx_queues(struct iwx_softc *sc, struct iwx_rxba_data *rxba)
{
    if (sc->sc_rx_queues <= 1)
        return 0;
    const unsigned slot = rxba ? rxba->baid : IWX_MAX_BAID;
    if (rxba && slot >= IWX_MAX_BAID)
        return EINVAL;
    auto &state = sc->sc_rx_sync[slot];
    const int generation = sc->sc_generation;
    const uint32_t epoch = rxba ? rxba->epoch : 0;
    if (state.cookie && state.generation == generation && state.epoch == epoch)
        return EBUSY;

    // The gate can sleep while another link removes a different BA session.
    const int mask = (1 << sc->sc_rx_queues) - 1;
    if (!++sc->sc_rx_sync_cookie)
        ++sc->sc_rx_sync_cookie;
    const uint32_t cookie = sc->sc_rx_sync_cookie;
    state = {cookie, epoch, generation, 0};

    iwx_rxq_sync_cmd cmd = {};
    cmd.rxq_mask = htole32(static_cast<uint32_t>(mask));
    cmd.count = htole32(rxba ? sizeof(cmd.payload) : offsetof(iwx_rxq_sync_payload, baid));
    cmd.payload.type = htole16(rxba ? 1 : 0);
    cmd.payload.sync = htole16(sc->sc_use_mld_api ? 0 : 1);
    cmd.payload.cookie = htole32(cookie);
    cmd.payload.baid = htole32(slot);
    const uint16_t len = rxba ? sizeof(cmd) : offsetof(iwx_rxq_sync_cmd, payload.baid);
    int err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
        IWX_TRIGGER_RX_QUEUES_NOTIF_CMD), 0, len, &cmd);
    if (!err && cookie == state.cookie && generation == sc->sc_generation &&
        !(sc->sc_flags & IWX_FLAG_SHUTDOWN))
        err = iwx_wait_notification(sc, &state.done, mask, 1000);
    if (cookie != state.cookie)
        return ENXIO;
    state.cookie = 0;
    if (generation != sc->sc_generation || (sc->sc_flags & IWX_FLAG_SHUTDOWN) ||
        (rxba && (rxba->epoch != epoch || rxba->baid != slot)))
        return ENXIO;
    if (sc->sc_flags & IWX_FLAG_HW_ERR)
        return EIO;
    if (err && rxba)
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    return err;
}

void ItlIwx::
iwx_rx_queue_notif(struct iwx_softc *sc, struct iwx_rx_packet *pkt,
                   unsigned queue, struct mbuf_list *ml)
{
    const unsigned len = iwx_rx_packet_payload_len(pkt);
    const bool delba = len == sizeof(iwx_rxq_sync_notification);
    if (queue >= sc->sc_rx_queues || (!delba && len != offsetof(iwx_rxq_sync_notification, payload.baid)))
        return;
    const auto *notif = reinterpret_cast<const iwx_rxq_sync_notification *>(pkt->data);
    const auto &echo = notif->payload;
    if (le32toh(notif->count) != len - sizeof(notif->count) ||
        le16toh(echo.type) != unsigned(delba) || le16toh(echo.sync) != unsigned(!sc->sc_use_mld_api))
        return;
    const unsigned slot = delba ? le32toh(echo.baid) : IWX_MAX_BAID;
    if (delba && slot >= IWX_MAX_BAID)
        return;
    auto &state = sc->sc_rx_sync[slot];
    const uint32_t cookie = le32toh(echo.cookie);
    if (!cookie || state.cookie != cookie || state.generation != sc->sc_generation ||
        (state.done & (1 << queue)))
        return;

    if (delba) {
        auto *rxba = &sc->sc_rxba_data[slot];
        if (rxba->baid != slot || rxba->epoch != state.epoch || queue >= rxba->queue_count)
            return;
        auto *buf = iwx_rx_window(rxba, queue);
        iwx_release_frames(sc, sc->sc_ic.ic_bss, rxba, buf, (buf->head_sn + buf->buf_size) & 0xfff, ml);
        if (cookie != state.cookie || state.generation != sc->sc_generation ||
            rxba->epoch != state.epoch || rxba->baid != slot)
            return;
    }
    state.done |= 1 << queue;
    if (state.done == (1 << sc->sc_rx_queues) - 1)
        getMainCommandGate()->commandWakeup(&state.done);
}
