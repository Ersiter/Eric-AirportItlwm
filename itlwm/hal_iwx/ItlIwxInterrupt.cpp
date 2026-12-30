// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"

void ItlIwx::
iwx_update_phy_load(struct iwx_softc *sc, const uint8_t *data, size_t phy_size)
{
    for (int phy = 0; phy < IWX_STATS_MAX_PHY_OPERATIONAL; phy++) {
        const uint8_t *entry = data + phy * phy_size;
        const uint32_t by_us = le32toh(*(const uint32_t *)(entry + 4));
        const uint32_t not_by_us = le32toh(*(const uint32_t *)(entry + 8));

        if (by_us <= 100)
            sc->sc_mld_phy_load_by_us[phy] = by_us;
        if (not_by_us > 100)
            continue;
        /* Weight the old value by one half, as iwlmld does. */
        sc->sc_mld_phy_load[phy] = (not_by_us >> 1) +
            (sc->sc_mld_phy_load[phy] >> 1);
    }
}

// Average power, not dB (iwlwifi iwl_average_neg_dbm). Q24 relative to
// the strongest sample keeps 22 contributions in a 32-bit accumulator.
static int iwx_survey_noise(const iwx_channel_survey &survey)
{
    static const uint32_t power[] = {
        16777216, 13326616, 10585708, 8408526, 6679130,
        5305422, 4214246, 3347495, 2659010, 2112126
    };
    auto relative = [](unsigned db) {
        uint32_t value = power[db % 10];
        for (; db >= 10 && value; db -= 10)
            value /= 10;
        return value;
    };
    unsigned strongest = 128;
    for (uint8_t sample : survey.noise)
        if (sample && sample < strongest)
            strongest = sample;
    if (strongest == 128)
        return 0;
    unsigned sum = 0, count = 0;
    for (uint8_t sample : survey.noise) {
        if (!sample || sample >= 128)
            continue;
        sum += relative(sample - strongest);
        count++;
    }
    unsigned loss = 0;
    // Round at a half-dB power ratio (10^-0.05 in Q16).
    while (sum / count < ((uint64_t)relative(loss) * 58409 >> 16))
        loss++;
    return -int(strongest + loss);
}

// Whether a notification's payload holds a whole T. The fixed-size notifications in iwx_rx_bmiss and iwx_rx_pkt were read without
// checking, so a short record made the driver read past it or into the next one (audit HL05).
#define IWX_NOTIF_FITS(pkt, T) (iwx_rx_packet_payload_len(pkt) >= sizeof(T))

void ItlIwx::
iwx_rx_bmiss(struct iwx_softc *sc, struct iwx_rx_packet *pkt,
             struct iwx_rx_data *data)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwx_missed_beacons_notif *mbn = (struct iwx_missed_beacons_notif *)pkt->data;
    uint32_t missed;

    if (!IWX_NOTIF_FITS(pkt, struct iwx_missed_beacons_notif))     // audit HL05
        return;
    if ((ic->ic_opmode != IEEE80211_M_STA) ||
        (ic->ic_state != IEEE80211_S_RUN) ||
        sc->sc_ic.ic_awdl_sta_link_suspended)
        return;

    if (sc->sc_use_mld_api && (pkt->hdr.group_id == IWX_MAC_CONF_GROUP ||
            iwx_fw_notif_ver_at_least(sc, IWX_LEGACY_GROUP,
            IWX_MISSED_BEACONS_NOTIFICATION, 4))) {
        const uint32_t linkId = le32toh(mbn->id);
        // The standing AWDL link has its own firmware ID outside the STA slots.
        if (linkId >= IWX_NUM_PHY_CTX || !(sc->sc_mld_active_links & (1U << linkId)))
            return;
    }

    missed = le32toh(mbn->consec_missed_beacons_since_last_rx);
    // On >=3 missed beacons outside active AWDL transfers, tear down idle off-home GO
    // immediately by state rather than holding an isolated 5s retry timer.
    if (sc->sc_use_mld_api && missed >= 3 && !iwx_awdl_transfer_active(sc, iwx_uptime_us())) {
        if (iwx_awdl_listener_is_up(sc) && sc->sc_listener_go &&
            sc->sc_listener_chan != iwx_awdl_station_channel(sc))
            task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
    }
    if (missed > ic->ic_bmissthres && ic->ic_mgt_timer == 0) {
        if (ic->ic_if.if_flags & IFF_DEBUG) {
            XYLog("%s: receiving no beacons from %s; checking if "
                  "this AP is still responding to probe requests\n",
                  DEVNAME(sc), ether_sprintf(ic->ic_bss->ni_macaddr));
            /* Dump driver status (TX and RX rings) while we're here. */
            XYLog("%s driver queue status:\n", __FUNCTION__);
            for (int i = 0; i < IWX_MAX_QUEUES; i++) {
                struct iwx_tx_ring *ring = &sc->txq[i];
                XYLog("  tx ring %2d: qid=%-2d cur=%-3d "
                      "queued=%-3d\n",
                      i, ring->qid, ring->cur, ring->queued);
            }
            XYLog("  rx ring: cur=%d\n", sc->rxq.cur);
            XYLog("  802.11 state %s\n",
                  ieee80211_state_name[sc->sc_ic.ic_state]);
        }
        /*
         * Rather than go directly to scan state, try to send a
         * directed probe request first. If that fails then the
         * state machine will drop us into scanning after timing
         * out waiting for a probe response.
         */
        ieee80211_beacon_miss(ic);
    }

}

/*
 * Note: This structure is read from the device with IO accesses,
 * and the reading already does the endian conversion. As it is
 * read with uint32_t-sized accesses, any members with a different size
 * need to be ordered correctly though!
 */
struct iwx_error_event_table {
    uint32_t valid;        /* (nonzero) valid, (0) log is empty */
    uint32_t error_id;        /* type of error */
    uint32_t trm_hw_status0;    /* TRM HW status */
    uint32_t trm_hw_status1;    /* TRM HW status */
    uint32_t blink2;        /* branch link */
    uint32_t ilink1;        /* interrupt link */
    uint32_t ilink2;        /* interrupt link */
    uint32_t data1;        /* error-specific data */
    uint32_t data2;        /* error-specific data */
    uint32_t data3;        /* error-specific data */
    uint32_t bcon_time;        /* beacon timer */
    uint32_t tsf_low;        /* network timestamp function timer */
    uint32_t tsf_hi;        /* network timestamp function timer */
    uint32_t gp1;        /* GP1 timer register */
    uint32_t gp2;        /* GP2 timer register */
    uint32_t fw_rev_type;    /* firmware revision type */
    uint32_t major;        /* uCode version major */
    uint32_t minor;        /* uCode version minor */
    uint32_t hw_ver;        /* HW Silicon version */
    uint32_t brd_ver;        /* HW board version */
    uint32_t log_pc;        /* log program counter */
    uint32_t frame_ptr;        /* frame pointer */
    uint32_t stack_ptr;        /* stack pointer */
    uint32_t hcmd;        /* last host command header */
    uint32_t isr0;        /* isr status register LMPM_NIC_ISR0:
                         * rxtx_flag */
    uint32_t isr1;        /* isr status register LMPM_NIC_ISR1:
                         * host_flag */
    uint32_t isr2;        /* isr status register LMPM_NIC_ISR2:
                         * enc_flag */
    uint32_t isr3;        /* isr status register LMPM_NIC_ISR3:
                         * time_flag */
    uint32_t isr4;        /* isr status register LMPM_NIC_ISR4:
                         * wico interrupt */
    uint32_t last_cmd_id;    /* last HCMD id handled by the firmware */
    uint32_t wait_event;        /* wait event() caller address */
    uint32_t l2p_control;    /* L2pControlField */
    uint32_t l2p_duration;    /* L2pDurationField */
    uint32_t l2p_mhvalid;    /* L2pMhValidBits */
    uint32_t l2p_addr_match;    /* L2pAddrMatchStat */
    uint32_t lmpm_pmg_sel;    /* indicate which clocks are turned on
                             * (LMPM_PMG_SEL) */
    uint32_t u_timestamp;    /* indicate when the date and time of the
                             * compilation */
    uint32_t flow_handler;    /* FH read/write pointers, RX credit */
} __packed /* LOG_ERROR_TABLE_API_S_VER_3 */;

/*
 * UMAC error struct - relevant starting from family 8000 chip.
 * Note: This structure is read from the device with IO accesses,
 * and the reading already does the endian conversion. As it is
 * read with u32-sized accesses, any members with a different size
 * need to be ordered correctly though!
 */
struct iwx_umac_error_event_table {
    uint32_t valid;        /* (nonzero) valid, (0) log is empty */
    uint32_t error_id;    /* type of error */
    uint32_t blink1;    /* branch link */
    uint32_t blink2;    /* branch link */
    uint32_t ilink1;    /* interrupt link */
    uint32_t ilink2;    /* interrupt link */
    uint32_t data1;        /* error-specific data */
    uint32_t data2;        /* error-specific data */
    uint32_t data3;        /* error-specific data */
    uint32_t umac_major;
    uint32_t umac_minor;
    uint32_t frame_pointer;    /* core register 27*/
    uint32_t stack_pointer;    /* core register 28 */
    uint32_t cmd_header;    /* latest host cmd sent to UMAC */
    uint32_t nic_isr_pref;    /* ISR status register */
} __packed;

#define ERROR_START_OFFSET  (1 * sizeof(uint32_t))
#define ERROR_ELEM_SIZE     (7 * sizeof(uint32_t))

void ItlIwx::
iwx_nic_umac_error(struct iwx_softc *sc)
{
    struct iwx_umac_error_event_table table;
    uint32_t base;

    base = sc->sc_uc.uc_umac_error_event_table;

    if (base < (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ? 0xd0000U : 0x400000U)) {
        XYLogE("%s: Invalid error log pointer 0x%08x\n",
              DEVNAME(sc), base);
#ifdef AIRPORT_WCL
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorUm",
            "invalid-pointer");
#endif
        return;
    }

    if (iwx_read_mem(sc, base, &table, sizeof(table)/sizeof(uint32_t))) {
        XYLogE("%s: reading errlog failed\n", DEVNAME(sc));
#ifdef AIRPORT_WCL
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorUm",
            "read-failed");
#endif
        return;
    }

    if (!table.valid) {
#ifdef AIRPORT_WCL
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorUm", "no-errlog");
#endif
        return;
    }

    if (ERROR_START_OFFSET <= table.valid * ERROR_ELEM_SIZE) {
        XYLogE("%s: Start UMAC Error Log Dump:\n", DEVNAME(sc));
        XYLogE("%s: Status: 0x%x, count: %d\n", DEVNAME(sc),
              sc->sc_flags, table.valid);
    }

    XYLogE("%s: 0x%08X | %s\n", DEVNAME(sc), table.error_id,
          iwx_desc_lookup(table.error_id));
    XYLogE("%s: 0x%08X | umac branchlink1\n", DEVNAME(sc), table.blink1);
    XYLogE("%s: 0x%08X | umac branchlink2\n", DEVNAME(sc), table.blink2);
    XYLogE("%s: 0x%08X | umac interruptlink1\n", DEVNAME(sc), table.ilink1);
    XYLogE("%s: 0x%08X | umac interruptlink2\n", DEVNAME(sc), table.ilink2);
    XYLogE("%s: 0x%08X | umac data1\n", DEVNAME(sc), table.data1);
    XYLogE("%s: 0x%08X | umac data2\n", DEVNAME(sc), table.data2);
    XYLogE("%s: 0x%08X | umac data3\n", DEVNAME(sc), table.data3);
    XYLogE("%s: 0x%08X | umac major\n", DEVNAME(sc), table.umac_major);
    XYLogE("%s: 0x%08X | umac minor\n", DEVNAME(sc), table.umac_minor);
    XYLogE("%s: 0x%08X | frame pointer\n", DEVNAME(sc),
          table.frame_pointer);
    XYLogE("%s: 0x%08X | stack pointer\n", DEVNAME(sc),
          table.stack_pointer);
    XYLogE("%s: 0x%08X | last host cmd\n", DEVNAME(sc), table.cmd_header);
    XYLogE("%s: 0x%08X | isr status reg\n", DEVNAME(sc),
          table.nic_isr_pref);
#ifdef AIRPORT_WCL
    char error_umac[384];
    snprintf(error_umac, sizeof(error_umac),
        "id=0x%08x name=%s data1=0x%08x data2=0x%08x data3=0x%08x "
        "blink1=0x%08x blink2=0x%08x ilink1=0x%08x ilink2=0x%08x "
        "last_hcmd=0x%08x fp=0x%08x sp=0x%08x isr=0x%08x ucode=%u.%08x",
        table.error_id, iwx_desc_lookup(table.error_id),
        table.data1, table.data2, table.data3, table.blink1, table.blink2,
        table.ilink1, table.ilink2, table.cmd_header, table.frame_pointer,
        table.stack_pointer, table.nic_isr_pref, table.umac_major,
        table.umac_minor);
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorUm", error_umac);
    if (sc->sc_ftm.active)
        sc->sc_pcitag->setProperty("AirportItlwm-FtmFaultUm", error_umac);
    if (sc->sc_fw_error_count == 1)
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstUm", error_umac);
#endif
}

#define IWX_FW_SYSASSERT_CPU_MASK 0xf0000000
static struct {
    const char *name;
    uint8_t num;
} advanced_lookup[] = {
    { "NMI_INTERRUPT_WDG", 0x34 },
    { "SYSASSERT", 0x35 },
    { "UCODE_VERSION_MISMATCH", 0x37 },
    { "BAD_COMMAND", 0x38 },
    { "BAD_COMMAND", 0x39 },
    { "NMI_INTERRUPT_DATA_ACTION_PT", 0x3C },
    { "FATAL_ERROR", 0x3D },
    { "NMI_TRM_HW_ERR", 0x46 },
    { "NMI_INTERRUPT_TRM", 0x4C },
    { "NMI_INTERRUPT_BREAK_POINT", 0x54 },
    { "NMI_INTERRUPT_WDG_RXF_FULL", 0x5C },
    { "NMI_INTERRUPT_WDG_NO_RBD_RXF_FULL", 0x64 },
    { "NMI_INTERRUPT_HOST", 0x66 },
    { "NMI_INTERRUPT_LMAC_FATAL", 0x70 },
    { "NMI_INTERRUPT_UMAC_FATAL", 0x71 },
    { "NMI_INTERRUPT_OTHER_LMAC_FATAL", 0x73 },
    { "NMI_INTERRUPT_ACTION_PT", 0x7C },
    { "NMI_INTERRUPT_UNKNOWN", 0x84 },
    { "NMI_INTERRUPT_INST_ACTION_PT", 0x86 },
    { "ADVANCED_SYSASSERT", 0 },
};

const char *ItlIwx::
iwx_desc_lookup(uint32_t num)
{
    int i;

    for (i = 0; i < nitems(advanced_lookup) - 1; i++)
        if (advanced_lookup[i].num ==
            (num & ~IWX_FW_SYSASSERT_CPU_MASK))
            return advanced_lookup[i].name;

    /* No entry matches 'num', so it is the last: ADVANCED_SYSASSERT */
    return advanced_lookup[i].name;
}

/*
 * Support for dumping the error log seemed like a good idea ...
 * but it's mostly hex junk and the only sensible thing is the
 * hw/ucode revision (which we know anyway).  Since it's here,
 * I'll just leave it in, just in case e.g. the Intel guys want to
 * help us decipher some "ADVANCED_SYSASSERT" later.
 */

/*
 * A TX_CMD assert names its frame only as queue and index (last_cmd). The last TX commands and the TLC request
 * go into the registry with it, and the first of each is kept apart, because later asserts of a recovery loop
 * overwrite everything else.
 */
void
iwx_publish_tx_state(struct iwx_softc *sc)
{
#ifdef AIRPORT_WCL
    char line[160];
    char map[80];
    int n = 0;
    map[0] = 0;
    for (int tid = 0; tid < IWX_MAX_TID_COUNT; tid++)
        n += snprintf(map + n, sizeof(map) - n, "%d:%d ", tid, (int)sc->sc_tid_data[tid].qid);
    snprintf(line, sizeof(line), "tidq=%s first_data_qid=%d tlcver=%u tlclen=%u", map, (int)sc->first_data_qid,
        sc->sc_tlc_req_ver, sc->sc_tlc_req_len);
    OSString *text = OSString::withCString(line);
    if (text) {
        sc->sc_pcitag->setProperty("AirportItlwm-TxQueueMap", text);
        if (!sc->sc_pcitag->getProperty("AirportItlwm-TxQueueMapFirst"))
            sc->sc_pcitag->setProperty("AirportItlwm-TxQueueMapFirst", text);
        text->release();
    }
    OSData *tlc = OSData::withBytes(sc->sc_tlc_req, sc->sc_tlc_req_len);
    if (tlc) {
        sc->sc_pcitag->setProperty("AirportItlwm-TLCConfigRequest", tlc);
        tlc->release();
    }
    OSData *trace = OSData::withCapacity(sizeof(sc->sc_tx_trace));
    if (trace) {
        const uint32_t next = sc->sc_tx_trace_next;
        const uint32_t count = next < IWX_TX_TRACE_COUNT ? next : IWX_TX_TRACE_COUNT;
        for (uint32_t k = 0; k < count; k++)
            trace->appendBytes(&sc->sc_tx_trace[(next - count + k) % IWX_TX_TRACE_COUNT], sizeof(struct iwx_tx_trace));
        sc->sc_pcitag->setProperty("AirportItlwm-TxTrace", trace);
        if (!sc->sc_pcitag->getProperty("AirportItlwm-TxTraceFirst"))
            sc->sc_pcitag->setProperty("AirportItlwm-TxTraceFirst", trace);
        trace->release();
    }
#endif
}

void ItlIwx::
iwx_record_sta_config(struct iwx_softc *sc, const char *caller,
    const struct iwx_mld_sta_cfg_cmd_v2 *cmd)
{
#ifdef AIRPORT_WCL
    if (!sc || !sc->sc_pcitag || !cmd)
        return;
    char staConfig[160];
    snprintf(staConfig, sizeof(staConfig),
        "gen=%d caller=%s sta=%u link=%u type=%u mfp=%u aid=%u ampdu=%u/%u addr=%02x:%02x:%02x:%02x:%02x:%02x",
        sc->sc_generation, caller ? caller : "unknown",
        le32toh(cmd->sta_id), le32toh(cmd->link_id),
        le32toh(cmd->station_type), le32toh(cmd->mfp), le32toh(cmd->assoc_id),
        le32toh(cmd->tx_ampdu_spacing), le32toh(cmd->tx_ampdu_max_size),
        cmd->peer_link_address[0], cmd->peer_link_address[1],
        cmd->peer_link_address[2], cmd->peer_link_address[3],
        cmd->peer_link_address[4], cmd->peer_link_address[5]);
    sc->sc_pcitag->setProperty("AirportItlwm-StaConfigLast", staConfig);
#else
    (void)sc;
    (void)caller;
    (void)cmd;
#endif
}

void ItlIwx::
iwx_nic_error(struct iwx_softc *sc)
{
    struct iwx_error_event_table table;
    uint32_t base;

    XYLogE("%s: dumping device error log\n", DEVNAME(sc));
#ifdef AIRPORT_WCL
    /*
     * dmesg is a ring buffer: the dump below survives only until the next
     * few seconds of output, and a fatal assert usually arrives together
     * with a flood of recovery traffic. Mirror the fields that identify the
     * assert into the registry so a later report still has them.
     */
    if (sc->sc_awdl_he_active && !sc->sc_awdl_he_disabled) {
        iwx_awdl_he_disable(sc, iwx_uptime_us());
        sc->sc_pcitag->setProperty("AWDLHeState", "tripped-fw-assert");
    }
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorCount",
        ++sc->sc_fw_error_count, 32);
    char error_driver[128];
    snprintf(error_driver, sizeof(error_driver),
        "flags=0x%x state=%d ifflags=0x%x gen=%d uptime_us=%llu",
        (unsigned)sc->sc_flags, sc->sc_ic.ic_state,
        (unsigned)sc->sc_ic.ic_if.if_flags, sc->sc_generation, iwx_uptime_us());
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorDriver", error_driver);
    // A second assert during init can replace the normal last-error fields.
    // Preserve the runtime command context without copying any key material.
    if (sc->sc_ftm.active) {
        const auto &ftm = sc->sc_ftm;
        const auto &ring = sc->txq[IWX_DQA_CMD_QUEUE];
        const auto &tx = sc->sc_cmd_trace[(ring.cur - 1) & (ring.ring_count - 1)];
        char detail[320];
        snprintf(detail, sizeof(detail),
            "%s token=%u request=%u response=%u channel=%u budget_ms=%u submitting=%u ending=%u "
            "roc=%u listener=%u last_sent=0x%x sent_us=%llu last_done=0x%x done_us=%llu",
            error_driver, ftm.token, ftm.caps.requestVersion, ftm.caps.responseVersion,
            ftm.request.peers[0].channel, ftm.request.timeoutMs, ftm.submitting, unsigned(ftm.ending),
            unsigned(sc->sc_awdl_roc_state), sc->sc_listener_chan, tx.command, tx.sent_us,
            sc->sc_cmd_last_done, sc->sc_cmd_last_done_us);
        sc->sc_pcitag->setProperty("AirportItlwm-FtmFault", detail);
        sc->sc_pcitag->removeProperty("AirportItlwm-FtmFaultUm");
        sc->sc_pcitag->removeProperty("AirportItlwm-FtmFaultLmac");
    }
    if (!sc->sc_uc.uc_umac_error_event_table)
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorUm", "no-table");
    iwx_publish_tx_state(sc);
    if (sc->sc_fw_error_count == 1) {
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstDriver", error_driver);
        if (auto setup = sc->sc_pcitag->getProperty("AirportItlwm-AWDLSetupStage"))
            sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstSetupStage", setup);
        if (auto queue = sc->sc_pcitag->getProperty("AirportItlwm-SCDQueueLast"))
            sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstSCDQueue", queue);
        if (auto staCfg = sc->sc_pcitag->getProperty("AirportItlwm-StaConfigLast"))
            sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstStaConfig", staCfg);
        if (auto baid = sc->sc_pcitag->getProperty("AirportItlwm-RxBaidLast"))
            sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstRxBaid", baid);
    }
#endif
    base = sc->sc_uc.uc_lmac_error_event_table[0];
    if (base < (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ? 0xd0000U : 0x400000U)) {
        XYLogE("%s: Invalid error log pointer 0x%08x\n",
              DEVNAME(sc), base);
#ifdef AIRPORT_WCL
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorLmac",
            "invalid-pointer");
#endif
        if (sc->sc_uc.uc_umac_error_event_table)
            iwx_nic_umac_error(sc);
        return;
    }

    if (iwx_read_mem(sc, base, &table, sizeof(table)/sizeof(uint32_t))) {
        XYLogE("%s: reading errlog failed\n", DEVNAME(sc));
#ifdef AIRPORT_WCL
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorLmac",
            "read-failed");
#endif
        if (sc->sc_uc.uc_umac_error_event_table)
            iwx_nic_umac_error(sc);
        return;
    }

    if (!table.valid) {
        XYLogE("%s: errlog not found, skipping\n", DEVNAME(sc));
#ifdef AIRPORT_WCL
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorLmac",
            "no-errlog");
#endif
        if (sc->sc_uc.uc_umac_error_event_table)
            iwx_nic_umac_error(sc);
        return;
    }

    if (ERROR_START_OFFSET <= table.valid * ERROR_ELEM_SIZE) {
        XYLogE("%s: Start Error Log Dump:\n", DEVNAME(sc));
        XYLogE("%s: Status: 0x%x, count: %d\n", DEVNAME(sc),
              sc->sc_flags, table.valid);
    }

    if (sc->sc_listener_vsta && sc->sc_listener_phy_owned &&
        (table.error_id & ~IWX_FW_SYSASSERT_CPU_MASK) == 0x0970) {
        auto &fault = sc->sc_awdl_vsta_faults[sc->sc_ic.ic_state == IEEE80211_S_RUN];
        if (fault.note(sc->sc_listener_chan, sc->sc_generation, iwx_uptime_us()))
            sc->sc_pcitag->setProperty("AWDLVstaAsserts", ++sc->sc_awdl_vsta_asserts, 32);
    }
    XYLogE("%s: 0x%08X | %-28s\n", DEVNAME(sc), table.error_id,
          iwx_desc_lookup(table.error_id));
    XYLogE("%s: %08X | trm_hw_status0\n", DEVNAME(sc),
          table.trm_hw_status0);
    XYLogE("%s: %08X | trm_hw_status1\n", DEVNAME(sc),
          table.trm_hw_status1);
    XYLogE("%s: %08X | branchlink2\n", DEVNAME(sc), table.blink2);
    XYLogE("%s: %08X | interruptlink1\n", DEVNAME(sc), table.ilink1);
    XYLogE("%s: %08X | interruptlink2\n", DEVNAME(sc), table.ilink2);
    XYLogE("%s: %08X | data1\n", DEVNAME(sc), table.data1);
    XYLogE("%s: %08X | data2\n", DEVNAME(sc), table.data2);
    XYLogE("%s: %08X | data3\n", DEVNAME(sc), table.data3);
    XYLogE("%s: %08X | beacon time\n", DEVNAME(sc), table.bcon_time);
    XYLogE("%s: %08X | tsf low\n", DEVNAME(sc), table.tsf_low);
    XYLogE("%s: %08X | tsf hi\n", DEVNAME(sc), table.tsf_hi);
    XYLogE("%s: %08X | time gp1\n", DEVNAME(sc), table.gp1);
    XYLogE("%s: %08X | time gp2\n", DEVNAME(sc), table.gp2);
    XYLogE("%s: %08X | uCode revision type\n", DEVNAME(sc),
          table.fw_rev_type);
    XYLogE("%s: %08X | uCode version major\n", DEVNAME(sc),
          table.major);
    XYLogE("%s: %08X | uCode version minor\n", DEVNAME(sc),
          table.minor);
    XYLogE("%s: %08X | hw version\n", DEVNAME(sc), table.hw_ver);
    XYLogE("%s: %08X | board version\n", DEVNAME(sc), table.brd_ver);
    XYLogE("%s: %08X | hcmd\n", DEVNAME(sc), table.hcmd);
    XYLogE("%s: %08X | isr0\n", DEVNAME(sc), table.isr0);
    XYLogE("%s: %08X | isr1\n", DEVNAME(sc), table.isr1);
    XYLogE("%s: %08X | isr2\n", DEVNAME(sc), table.isr2);
    XYLogE("%s: %08X | isr3\n", DEVNAME(sc), table.isr3);
    XYLogE("%s: %08X | isr4\n", DEVNAME(sc), table.isr4);
    XYLogE("%s: %08X | last cmd Id\n", DEVNAME(sc), table.last_cmd_id);
    XYLogE("%s: %08X | wait_event\n", DEVNAME(sc), table.wait_event);
    XYLogE("%s: %08X | l2p_control\n", DEVNAME(sc), table.l2p_control);
    XYLogE("%s: %08X | l2p_duration\n", DEVNAME(sc), table.l2p_duration);
    XYLogE("%s: %08X | l2p_mhvalid\n", DEVNAME(sc), table.l2p_mhvalid);
    XYLogE("%s: %08X | l2p_addr_match\n", DEVNAME(sc), table.l2p_addr_match);
    XYLogE("%s: %08X | lmpm_pmg_sel\n", DEVNAME(sc), table.lmpm_pmg_sel);
    XYLogE("%s: %08X | timestamp\n", DEVNAME(sc), table.u_timestamp);
    XYLogE("%s: %08X | flow_handler\n", DEVNAME(sc), table.flow_handler);
#ifdef AIRPORT_WCL
    char error_lmac[384];
    snprintf(error_lmac, sizeof(error_lmac),
        "id=0x%08x name=%s data1=0x%08x data2=0x%08x hcmd=0x%08x "
        "last_cmd=0x%08x wait=0x%08x isr=%08x/%08x/%08x/%08x/%08x "
        "rtype=0x%x ucode=%u.%08x hw=0x%08x brd=0x%08x",
        table.error_id, iwx_desc_lookup(table.error_id),
        table.data1, table.data2, table.hcmd, table.last_cmd_id,
        table.wait_event, table.isr0, table.isr1, table.isr2, table.isr3,
        table.isr4, table.fw_rev_type, table.major, table.minor,
        table.hw_ver, table.brd_ver);
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorLmac", error_lmac);
    if (sc->sc_ftm.active)
        sc->sc_pcitag->setProperty("AirportItlwm-FtmFaultLmac", error_lmac);
    if (sc->sc_fw_error_count == 1)
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareErrorFirstLmac", error_lmac);
#endif

    if (sc->sc_uc.uc_umac_error_event_table)
        iwx_nic_umac_error(sc);
}

//#define SYNC_RESP_STRUCT(_var_, _pkt_)                    \
//do {                                    \
//    bus_dmamap_sync(sc->sc_dmat, data->map, sizeof(*(_pkt_)),    \
//        sizeof(*(_var_)), BUS_DMASYNC_POSTREAD);            \
//    _var_ = (void *)((_pkt_)+1);                    \
//} while (/*CONSTCOND*/0)
//
//#define SYNC_RESP_PTR(_ptr_, _len_, _pkt_)                \
//do {                                    \
//    bus_dmamap_sync(sc->sc_dmat, data->map, sizeof(*(_pkt_)),    \
//        sizeof(len), BUS_DMASYNC_POSTREAD);                \
//    _ptr_ = (void *)((_pkt_)+1);                    \
//} while (/*CONSTCOND*/0)

#define SYNC_RESP_STRUCT(_var_, _pkt_, t)                    \
do {                                    \
bus_dmamap_sync(sc->sc_dmat, data->map, sizeof(*(_pkt_)),    \
sizeof(*(_var_)), BUS_DMASYNC_POSTREAD);            \
_var_ = (t)((_pkt_)+1);                    \
} while (/*CONSTCOND*/0)

int ItlIwx::
iwx_rx_pkt_valid(struct iwx_rx_packet *pkt)
{
    int qid, idx, code;

    qid = pkt->hdr.qid & ~0x80;
    idx = pkt->hdr.idx;
    code = IWX_WIDE_ID(pkt->hdr.group_id, pkt->hdr.cmd);

    return (!(qid == 0 && idx == 0 && code == 0) &&
            pkt->len_n_flags != htole32(IWX_FH_RSCSR_FRAME_INVALID));
}

/**
 * struct iwl_pnvm_init_complete_ntfy - PNVM initialization complete
 * @status: PNVM image loading status
 */
struct iwl_pnvm_init_complete_ntfy {
    uint32_t status;
} __packed; /* PNVM_INIT_COMPLETE_NTFY_S_VER_1 */

static void
iwx_record_pnvm_notification(struct iwx_softc *sc, struct iwx_rx_packet *pkt)
{
    struct iwl_pnvm_init_complete_ntfy *pnvm_ntf;
    sc->sc_pnvm_payload_len = (uint32_t)iwx_rx_packet_payload_len(pkt);
    sc->sc_pnvm_status = UINT32_MAX;
    if (sc->sc_pnvm_payload_len == sizeof(*pnvm_ntf)) {
        pnvm_ntf = (struct iwl_pnvm_init_complete_ntfy *)pkt->data;
        sc->sc_pnvm_status = le32toh(pnvm_ntf->status);
    }
}

/*
 * Number of bytes of an RX buffer that iwx_rx_pkt() will consume. Must
 * stop exactly where the packet loop in iwx_rx_pkt() stops; the bytes
 * after this point are zeroed instead of copied from the bounce buffer.
 */
size_t ItlIwx::
iwx_rx_buf_used(struct iwx_softc *sc, const uint8_t *buf)
{
    struct iwx_rx_packet *pkt;
    const size_t minsz = sizeof(pkt->len_n_flags) + sizeof(pkt->hdr);
    uint32_t offset = 0, len;

    while (offset + minsz < IWX_RBUF_SIZE) {
        pkt = (struct iwx_rx_packet *)(buf + offset);
        if (!iwx_rx_pkt_valid(pkt))
            break;
        len = sizeof(pkt->len_n_flags) + iwx_rx_packet_len(pkt);
        if (len < minsz || len > (IWX_RBUF_SIZE - offset))
            break;
        offset += roundup(len, IWX_FH_RSCSR_FRAME_ALIGN);
        if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
            break;
    }
    return MIN(offset, IWX_RBUF_SIZE);
}

/*
 * One AUX queue is allowed to keep a frame across the window boundary -- that hand-off is
 * what iwx_awdl_tx_frame's EAGAIN protects -- so a frame still queued at the bell is not a
 * leak by itself. Record whether the boundary ever holds more than that. Both ROC paths
 * (legacy time-event and MLD) call this, since the MLD one is the one BE200 uses.
 */
static void
iwx_awdl_aux_end_note(struct iwx_softc *sc)
{
    const int auxQid = iwx_awdl_roc_is_ch6(sc) ? sc->sc_awdl_ch6_qid : sc->sc_aux_roc_qid;
    sc->sc_awdl_aux_end_events++;
    if (auxQid > 0 && auxQid < (int)nitems(sc->txq) && sc->txq[auxQid].queued > 0) {
        sc->sc_awdl_aux_end_queued++;
        if ((uint32_t)sc->txq[auxQid].queued > sc->sc_awdl_aux_end_maxqueued)
            sc->sc_awdl_aux_end_maxqueued = (uint32_t)sc->txq[auxQid].queued;
    }
    if (sc->sc_pcitag && (sc->sc_awdl_aux_end_events % 8) == 0) {
        char auxEnd[72];
        snprintf(auxEnd, sizeof(auxEnd), "events=%u queued=%u max=%u",
            sc->sc_awdl_aux_end_events, sc->sc_awdl_aux_end_queued,
            sc->sc_awdl_aux_end_maxqueued);
        sc->sc_pcitag->setProperty("AWDLAuxEndQueue", auxEnd);
    }
}

void ItlIwx::
iwx_rx_pkt(struct iwx_softc *sc, struct iwx_rx_data *data, struct mbuf_list *ml, mbuf_t joined, unsigned rxq)
{
    struct _ifnet *ifp = IC2IFP(&sc->sc_ic);
    struct iwx_rx_packet *pkt;
    uint32_t offset = 0, nextoff = 0, nmpdu = 0, len;
    mbuf_t m0, m;
    const size_t minsz = sizeof(pkt->len_n_flags) + sizeof(pkt->hdr);
    int qid, idx, code, handled;
    const int generation = sc->sc_generation;
    const uint64_t cookie = iwx_rxq(sc, rxq).service_cookie;

    const size_t capacity = joined ? mbuf_len(joined) : IWX_RBUF_SIZE;
    if (!joined) {
        const auto *rxbuf = static_cast<const uint8_t *>(bus_dmamap_rx_data(data->map, IWX_RBUF_SIZE));
        const bool ok = rxbuf ?
            bus_dmamap_read_used(data->map, data->m, iwx_rx_buf_used(sc, rxbuf), IWX_RBUF_SIZE) :
            bus_dmamap_read(data->map, data->m, IWX_RBUF_SIZE);
        if (!ok) {
            if (ifp->netStat)
                ifp->netStat->inputErrors++;
            return;
        }
    }
    m0 = joined ? joined : data->m;
    while (m0 && offset + minsz <= capacity) {
        handled = 1;
        pkt = (struct iwx_rx_packet *)((uint8_t*)mbuf_data(m0) + offset);
        qid = pkt->hdr.qid;
        idx = pkt->hdr.idx;

        code = IWX_WIDE_ID(pkt->hdr.group_id, pkt->hdr.cmd);

        DPRINTFN(3, ("%s gid=%d cmd=%d code=0x%02x qid=%d idx=%d packet_len=%d payload_len=%d\n", __FUNCTION__, pkt->hdr.group_id, pkt->hdr.cmd, code, qid, idx, iwx_rx_packet_len(pkt), iwx_rx_packet_payload_len(pkt)));

        if (!iwx_rx_pkt_valid(pkt))
            break;
        if (rxq && (code != IWX_REPLY_RX_MPDU_CMD &&
            code != IWX_FRAME_RELEASE && code != IWX_BAR_FRAME_RELEASE &&
            code != IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RSC_NOTIF) &&
            code != IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RX_QUEUES_NOTIFICATION)))
            break;
#ifdef AIRPORT_WCL
        if (!(qid & 0x80) && qid == IWX_DQA_CMD_QUEUE &&
            idx < sc->txq[qid].ring_count &&
            (sc->txq[qid].data[idx].flags & IWX_TXDATA_FLAG_CMD_PENDING)) {
            uint32_t context_code = IWX_WIDE_ID(pkt->hdr.group_id & ~IWX_CMD_FAILED_MSK, pkt->hdr.cmd);
            if (context_code == IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_MAC_CONFIG_CMD) ||
                context_code == IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD) ||
                context_code == IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_STA_CONFIG_CMD))
                iwx_record_diagnostic(sc, "context-response", __FUNCTION__, __LINE__,
                    (pkt->hdr.group_id & IWX_CMD_FAILED_MSK) ? EIO : 0,
                    context_code, -1, -1, pkt);
        }
#endif

        /*
         * XXX Intel inside (tm)
         * Any commands in the LONG_GROUP could actually be in the
         * LEGACY group. Firmware API versions >= 50 reject commands
         * in group 0, forcing us to use this hack.
         */
        if (iwx_cmd_groupid(code) == IWX_LONG_GROUP &&
            qid == IWX_DQA_CMD_QUEUE && idx < sc->txq[qid].ring_count) {
            struct iwx_tx_ring *ring = &sc->txq[qid];
            struct iwx_tx_data *txdata = &ring->data[idx];
            if (txdata->flags & IWX_TXDATA_FLAG_CMD_IS_NARROW)
                code = iwx_cmd_opcode(code);
        }

        len = sizeof(pkt->len_n_flags) + iwx_rx_packet_len(pkt);
        if (len < minsz || len > (capacity - offset)) {
            if (ifp->netStat)
                ifp->netStat->inputErrors++;
            DPRINTFN(1, ("%s: invalid rx packet len=%u offset=%u\n", __FUNCTION__, len, offset));
            break;
        }

        // A rejection sets a flag in the group byte of the command reply.
        if ((pkt->hdr.group_id & IWX_CMD_FAILED_MSK) && qid == IWX_DQA_CMD_QUEUE &&
            idx < sc->txq[qid].ring_count) {
            auto &txdata = sc->txq[qid].data[idx];
            if (txdata.flags & IWX_TXDATA_FLAG_CMD_PENDING) {
                txdata.flags |= IWX_TXDATA_FLAG_CMD_FAILED;
                iwx_cmd_done(sc, qid, idx, code);
            }
            offset += roundup(len, IWX_FH_RSCSR_FRAME_ALIGN);
            if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
                break;
            continue;
        }

        if (sc->sc_monitor.active && sc->sc_monitor.awaiting_data &&
            code == IWX_REPLY_RX_MPDU_CMD && IWX_NOTIF_FITS(pkt, struct iwx_rx_mpdu_desc)) {
            const auto *desc = reinterpret_cast<const iwx_rx_mpdu_desc *>(pkt->data);
            if (desc->v3.channel == sc->sc_monitor.channel &&
                le32toh(desc->v3.gp2_on_air_rise) == sc->sc_monitor.last_gp2) {
                ++sc->sc_monitor.with_data;
                sc->sc_monitor.awaiting_data = false;
            }
        }
        // Account for received frames even when allocation of a replacement fails.
        const unsigned awdl_flags = code == IWX_REPLY_RX_MPDU_CMD && !sc->sc_monitor.active ?
            iwx_awdl_rx_mpdu(sc, pkt->data, iwx_rx_packet_payload_len(pkt)) : 0;
        if (code == IWX_REPLY_RX_MPDU_CMD && !joined && ++nmpdu == 1) {
            /* Take mbuf m0 off the RX ring. */
            if (iwx_rx_addbuf(sc, IWX_RBUF_SIZE, (int)(data - sc->rxq.data))) {
                ifp->netStat->inputErrors++;
                break;
            }
            KASSERT(data->m != m0, "data->m != m0");
        }

        if (code != IWX_REPLY_RX_MPDU_CMD && code != IWX_REPLY_RX_PHY_CMD) {
            const uint32_t key = (uint32_t)(pkt->hdr.group_id & ~IWX_CMD_FAILED_MSK) << 8 | pkt->hdr.cmd;
            unsigned slot = 0;
            for (; slot < nitems(sc->sc_ic.ic_awdl_notif_code); slot++)
                if (sc->sc_ic.ic_awdl_notif_count[slot] && sc->sc_ic.ic_awdl_notif_code[slot] == key)
                    break;
            if (slot == nitems(sc->sc_ic.ic_awdl_notif_code))
                for (slot = 0; slot < nitems(sc->sc_ic.ic_awdl_notif_code) - 1 && sc->sc_ic.ic_awdl_notif_count[slot]; slot++)
                    ;
            if (!sc->sc_ic.ic_awdl_notif_count[slot])
                sc->sc_ic.ic_awdl_notif_code[slot] = key;
            sc->sc_ic.ic_awdl_notif_count[slot]++;
        }
        const auto copy_command_response = [&] {
            if (qid != IWX_DQA_CMD_QUEUE || idx >= sc->txq[qid].ring_count ||
                !(sc->txq[qid].data[idx].flags & IWX_TXDATA_FLAG_CMD_PENDING) ||
                !sc->sc_cmd_resp_pkt[idx])
                return;
            if (len > sc->sc_cmd_resp_len[idx]) {
                DPRINTFN(1, ("%s: cmd resp overflow code=0x%x len=%u max=%zu\n",
                    __FUNCTION__, code, len, sc->sc_cmd_resp_len[idx]));
                ::free(sc->sc_cmd_resp_pkt[idx]);
                sc->sc_cmd_resp_pkt[idx] = NULL;
                return;
            }
            memcpy(sc->sc_cmd_resp_pkt[idx], pkt, len);
        };
        switch (code) {
            case IWX_REPLY_RX_PHY_CMD:
                iwx_rx_rx_phy_cmd(sc, pkt, data);
                break;

            case IWX_REPLY_RX_MPDU_CMD: {
                nextoff = offset +
                roundup(len, IWX_FH_RSCSR_FRAME_ALIGN);
                if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ||
                    nextoff + minsz >= capacity ||
                    !iwx_rx_pkt_valid(reinterpret_cast<iwx_rx_packet *>(
                        static_cast<uint8_t *>(mbuf_data(m0)) + nextoff))) {
                    /* No need to copy last frame in buffer. */
                    if (offset > 0)
                        mbuf_adj(m0, offset);
                    iwx_rx_mpdu_mq(sc, m0, pkt->data,
                        iwx_rx_packet_payload_len(pkt), awdl_flags, ml, rxq);
                    m0 = NULL; /* stack owns m0 now; abort loop */
                } else {
                    /*
                     * Create an mbuf which points to the current
                     * packet. Always copy from offset zero to
                     * preserve m_pkthdr.
                     */
                    mbuf_copym(m0, 0, MBUF_COPYALL, MBUF_DONTWAIT, &m);
                    if (m == NULL) {
                        ifp->netStat->inputErrors++;
                        mbuf_freem(m0);
                        m0 = NULL;
                        break;
                    }
                    mbuf_adj(m, offset);
                    iwx_rx_mpdu_mq(sc, m, pkt->data,
                        iwx_rx_packet_payload_len(pkt), awdl_flags, ml, rxq);
                }
                break;
            }
            case IWX_BA_NOTIF:
                iwx_rx_tx_ba_notif(sc, pkt, data);
                break;

            case IWX_TX_CMD:
                iwx_rx_tx_cmd(sc, pkt, data);
                break;

            case IWX_BT_PROFILE_NOTIFICATION:
                if (iwx_lookup_notif_ver(sc, 0, IWX_BT_PROFILE_NOTIFICATION) == 5)
                    sc->sc_bt_activity.update(pkt->data, iwx_rx_packet_payload_len(pkt));
                break;

            case IWX_WIDE_ID(IWX_BT_COEX_GROUP, IWX_BT_COEX_PROFILE_NOTIF): {
                const ItlBtCoex::Profile idle = {};
                if (iwx_lookup_notif_ver(sc, IWX_BT_COEX_GROUP, IWX_BT_COEX_PROFILE_NOTIF) != 1 ||
                    iwx_rx_packet_payload_len(pkt) != sizeof(idle))
                    break;
                const bool active = memcmp(pkt->data, &idle, sizeof(idle)) != 0;
                if (active != sc->sc_bt_active) {
                    sc->sc_bt_active = active;
                    sc->sc_pcitag->setProperty("AirportItlwm-BtCoexActive", active);
#ifdef AIRPORT_WCL
                    iwx_mld_bt_changed(sc);
#endif
                }
                break;
            }

            case IWX_MISSED_BEACONS_NOTIFICATION:
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_MISSED_BEACONS_NOTIF):
                iwx_rx_bmiss(sc, pkt, data);
                break;

            case IWX_MFUART_LOAD_NOTIFICATION:
                break;

            case IWX_ALIVE: {
                struct iwx_alive_resp_v4 *resp4;
                struct iwx_alive_resp_v5 *resp5;
                uint8_t alive_ver = iwx_lookup_notif_ver(sc, IWX_LEGACY_GROUP, IWX_ALIVE);
                size_t alive_len = iwx_rx_packet_payload_len(pkt);
                sc->sc_uc.uc_ok = 0;
                if (alive_len != sizeof(*resp4) && alive_len != sizeof(*resp5) &&
                    !((alive_ver == 6 || alive_ver == 7) && alive_len == sizeof(struct iwx_alive_resp_v6)) &&
                    !(alive_ver == 8 && alive_len == sizeof(struct iwx_alive_resp_v8))) {
                    XYLogE("Invalid ALIVE payload: version %u size %zu\n", alive_ver, alive_len);
                    sc->sc_uc.uc_intr = 1;
                    getMainCommandGate()->commandWakeup(&sc->sc_uc.uc_intr);
                    break;
                }

                DPRINTFN(1, ("%s: firmware alive, size=%d\n", __FUNCTION__, iwx_rx_packet_payload_len(pkt)));
                if (iwx_rx_packet_payload_len(pkt) == sizeof(*resp4)) {
                    SYNC_RESP_STRUCT(resp4, pkt, struct iwx_alive_resp_v4 *);
                    sc->sc_uc.uc_lmac_error_event_table[0] = le32toh(
                                                                     resp4->lmac_data[0].dbg_ptrs.error_event_table_ptr);
                    sc->sc_uc.uc_lmac_error_event_table[1] = le32toh(
                                                                     resp4->lmac_data[1].dbg_ptrs.error_event_table_ptr);
                    sc->sc_uc.uc_log_event_table = le32toh(
                                                           resp4->lmac_data[0].dbg_ptrs.log_event_table_ptr);
                    sc->sc_uc.uc_umac_error_event_table = le32toh(
                                                                  resp4->umac_data.dbg_ptrs.error_info_addr);
                    if (resp4->status == IWX_ALIVE_STATUS_OK)
                        sc->sc_uc.uc_ok = 1;
                    else
                        sc->sc_uc.uc_ok = 0;
                } else if (IWX_NOTIF_FITS(pkt, struct iwx_alive_resp_v5)) {
                    SYNC_RESP_STRUCT(resp5, pkt, struct iwx_alive_resp_v5 *);
                    sc->sc_uc.uc_lmac_error_event_table[0] = le32toh(
                                                                     resp5->lmac_data[0].dbg_ptrs.error_event_table_ptr);
                    sc->sc_uc.uc_lmac_error_event_table[1] = le32toh(
                                                                     resp5->lmac_data[1].dbg_ptrs.error_event_table_ptr);
                    sc->sc_uc.uc_log_event_table = le32toh(
                                                           resp5->lmac_data[0].dbg_ptrs.log_event_table_ptr);
                    sc->sc_uc.uc_umac_error_event_table = le32toh(
                                                                  resp5->umac_data.dbg_ptrs.error_info_addr);
                    if (resp5->status == IWX_ALIVE_STATUS_OK)
                        sc->sc_uc.uc_ok = 1;
                    else
                        sc->sc_uc.uc_ok = 0;

                    sc->sku_id[0] = le32toh(resp5->sku_id.data[0]);
                    sc->sku_id[1] = le32toh(resp5->sku_id.data[1]);
                    sc->sku_id[2] = le32toh(resp5->sku_id.data[2]);

                    XYLog("Got sku_id: 0x0%x 0x0%x 0x0%x\n",
                                 sc->sku_id[0],
                                 sc->sku_id[1],
                                 sc->sku_id[2]);
                }

                sc->sc_uc.uc_intr = 1;
                getMainCommandGate()->commandWakeup(&sc->sc_uc.uc_intr);
                break;
            }

            case IWX_WIDE_ID(IWX_SCAN_GROUP, IWX_CHANNEL_SURVEY_NOTIF): {
                if (iwx_rx_packet_payload_len(pkt) != sizeof(iwx_channel_survey) ||
                    !sc->sc_noise_capable)
                    break;
                const iwx_channel_survey *survey;
                SYNC_RESP_STRUCT(survey, pkt, const iwx_channel_survey *);
                const uint32_t band = le32toh(survey->band);
                const unsigned flags = band == IWX_PHY_BAND_24 ? IEEE80211_CHAN_2GHZ :
                    band == IWX_PHY_BAND_5 ? IEEE80211_CHAN_5GHZ :
                    band == IWX_PHY_BAND_6 ? IEEE80211_CHAN_6GHZ : 0;
                if (!flags)
                    break;
                const unsigned index = ieee80211_ieee2chanidx(&sc->sc_ic,
                    le32toh(survey->channel), flags);
                if (!index)
                    break;
                const int noise = iwx_survey_noise(*survey);
                if (noise < 0) {
                    const uint64_t now = iwx_uptime_us();
                    __atomic_store_n(&sc->sc_noise_sample[index],
                        (now << 8) | uint64_t(-noise), __ATOMIC_RELAXED);
                    auto &ic = sc->sc_ic;
                    if (ic.ic_state == IEEE80211_S_RUN && ic.ic_bss &&
                        ieee80211_mld_active_node(&ic)->ni_chan == &ic.ic_channels[index]) {
                        char sample[96];
                        snprintf(sample, sizeof(sample), "us=%llu band=%u ch=%u dBm=%d",
                            now, band, le32toh(survey->channel), noise);
                        sc->sc_pcitag->setProperty("AirportItlwm-NoiseSurvey", sample);
                        XYLog("home survey band=%u channel=%u noise=%d dBm\n",
                            band, le32toh(survey->channel), noise);
                    }
                }
                break;
            }

            case IWX_STATISTICS_NOTIFICATION: {
                if (!IWX_NOTIF_FITS(pkt, struct iwx_stats_oper_v15))
                    break;
                const iwx_stats_oper_v15 *stats;
                SYNC_RESP_STRUCT(stats, pkt, const iwx_stats_oper_v15 *);
                if ((stats->type & 0x7f) == 0 && stats->version == 15 &&
                    le16toh(stats->size) == sizeof(*stats))
                    iwx_update_phy_load(sc, stats->per_phy[0], sizeof(stats->per_phy[0]));
                break;
            }

            case IWX_DTS_MEASUREMENT_NOTIFICATION:
            case IWX_WIDE_ID(IWX_PHY_OPS_GROUP,
                             IWX_DTS_MEASUREMENT_NOTIF_WIDE):
            case IWX_WIDE_ID(IWX_PHY_OPS_GROUP,
                             IWX_TEMP_REPORTING_THRESHOLDS_CMD):
                break;

            case IWX_WIDE_ID(IWX_PHY_OPS_GROUP,
                             IWX_CT_KILL_NOTIFICATION): {
                struct iwx_ct_kill_notif *notif;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_ct_kill_notif *);
                XYLogE("%s: device at critical temperature (%u degC), "
                       "stopping device\n",
                       DEVNAME(sc), IWX_NOTIF_FITS(pkt, struct iwx_ct_kill_notif) ?
                       le16toh(notif->temperature) : 0);
                sc->sc_flags |= IWX_FLAG_HW_ERR;
                sc->sc_hw_err_final = 1;
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                break;
            }

            case IWX_WIDE_ID(IWX_PROT_OFFLOAD_GROUP,
                    IWX_WOWLAN_WAKE_PKT_NOTIFICATION):
                iwx_handle_wowlan_info(pkt, IwxWowPacket);
                break;
            case IWX_WIDE_ID(IWX_PROT_OFFLOAD_GROUP,
                    IWX_WOWLAN_INFO_NOTIFICATION):
                iwx_handle_wowlan_info(pkt, IwxWowInfo);
                break;
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RX_QUEUES_NOTIFICATION):
                iwx_rx_queue_notif(sc, pkt, rxq, ml);
                break;
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RSC_NOTIF):
                iwx_handle_wowlan_info(pkt, IwxWowRsc, rxq);
                break;
            case IWX_WIDE_ID(IWX_PROT_OFFLOAD_GROUP, IWX_D3_END_NOTIFICATION):
                iwx_handle_wowlan_info(pkt, IwxWowEnd);
                break;

            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP,
                IWX_NVM_GET_INFO):
            case IWX_ADD_STA_KEY:
            case IWX_PHY_CONFIGURATION_CMD:
            case IWX_WIDE_ID(IWX_PHY_OPS_GROUP, IWX_PER_PLATFORM_ANT_GAIN_CMD):
            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_SAR_OFFSET_MAPPING_TABLE_CMD):
            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_TAS_CONFIG):
            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_MCC_ALLOWED_AP_TYPE_CMD):
            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_LARI_CONFIG_CHANGE):
            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_LARI_CONFIG_EXTENSION):
            case IWX_REDUCE_TX_POWER_CMD:
            case IWX_WIDE_ID(IWX_PHY_OPS_GROUP, IWX_PER_CHAIN_LIMIT_OFFSET_CMD):
            case IWX_TX_ANT_CONFIGURATION_CMD:
            case IWX_ADD_STA:
            case IWX_MAC_CONTEXT_CMD:
            case IWX_REPLY_SF_CFG_CMD:
            case IWX_POWER_TABLE_CMD:
            case IWX_LTR_CONFIG:
            case IWX_PHY_CONTEXT_CMD:
            case IWX_BINDING_CONTEXT_CMD:
            case IWX_WIDE_ID(IWX_LONG_GROUP, IWX_SCAN_CFG_CMD):
            case IWX_WIDE_ID(IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC):
            case IWX_WIDE_ID(IWX_LONG_GROUP, IWX_SCAN_ABORT_UMAC):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_CMD):
            case IWX_REPLY_BEACON_FILTERING_CMD:
            case IWX_MAC_PM_POWER_TABLE:
            case IWX_TIME_QUOTA_CMD:
            case IWX_REMOVE_STA:
            case IWX_TXPATH_FLUSH:
            case IWX_BT_COEX_CI:
            case IWX_BT_CONFIG:
            case IWX_MCC_UPDATE_CMD:
            case IWX_TIME_EVENT_CMD:
            case IWX_STATISTICS_CMD:
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_LOW_LATENCY_CMD):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_MAC_CONFIG_CMD):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_LINK_CONFIG_CMD):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_STA_CONFIG_CMD):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_STA_REMOVE_CMD):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_AUX_STA_CMD):
            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_ROC_CMD):
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_SEC_KEY_CMD):
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_SCD_QUEUE_CONFIG_CMD):
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_RX_BAID_CONFIG_CMD):
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_TRIGGER_RX_QUEUES_NOTIF_CMD):
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RFH_QUEUE_CONFIG_CMD):
            case IWX_RSS_CONFIG_CMD:
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MLD_RLC_CONFIG_CMD):
            case IWX_SCD_QUEUE_CFG:
                copy_command_response();
                break;

            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP, IWX_PNVM_INIT_COMPLETE_NTFY): {
                iwx_record_pnvm_notification(sc, pkt);
                sc->sc_init_complete |= IWX_PNVM_COMPLETE;
                getMainCommandGate()->commandWakeup(&sc->sc_init_complete);
                XYLog("PNVM complete notification length %u status 0x%0x\n",
                      sc->sc_pnvm_payload_len, sc->sc_pnvm_status);
                break;
            }

            case IWX_INIT_COMPLETE_NOTIF:
                sc->sc_init_complete |= IWX_INIT_COMPLETE;
                getMainCommandGate()->commandWakeup(&sc->sc_init_complete);
                break;

            case IWX_SCAN_COMPLETE_UMAC: {
                struct iwx_umac_scan_complete *notif;
                if (!IWX_NOTIF_FITS(pkt, struct iwx_umac_scan_complete))
                    break;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_umac_scan_complete *);
                if (le32toh(notif->uid) == IWX_AWDL_LISTEN_UID) {
                    sc->sc_awdl_v14_scan_active = false;
                    sc->sc_ic.ic_awdl_listen_done++;
                    break;
                }
                if (le32toh(notif->uid) == sc->sc_scan_uid)
                    iwx_endscan(sc, notif->status, true);
                break;
            }

            case IWX_SCAN_ITERATION_COMPLETE_UMAC: {
                struct iwx_umac_scan_iter_complete_notif *notif;
                if (!IWX_NOTIF_FITS(pkt, struct iwx_umac_scan_iter_complete_notif))
                    break;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_umac_scan_iter_complete_notif *);
                if (le32toh(notif->uid) == IWX_AWDL_LISTEN_UID)
                    break;
                if (!sc->sc_use_mld_api && !sc->sc_scan_active &&
                    !(sc->sc_flags & IWX_FLAG_SCAN_ABORTING))
                    iwx_endscan(sc, IWX_SCAN_OFFLOAD_COMPLETED, true);
                break;
            }

            case IWX_MCC_CHUB_UPDATE_CMD: {
                struct iwx_mcc_chub_notif *notif;
                if (sc->sc_mcc_fixed || !IWX_NOTIF_FITS(pkt, struct iwx_mcc_chub_notif))
                    break;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_mcc_chub_notif *);
                uint16_t mcc = le16toh(notif->mcc);
                char alpha2[3] = {
                    static_cast<char>((mcc >> 8) & 0xff),
                    static_cast<char>(mcc & 0xff),
                    '\0'
                };
                if (iwx_valid_mcc(alpha2)) {
                    int s = splnet();
                    memcpy(sc->sc_mcc_request, alpha2, sizeof(alpha2));
                    sc->sc_mcc_source = notif->source_id;
                    sc->sc_mcc_request_pending = 1;
                    splx(s);
                    iwx_add_task(sc, systq, &sc->mcc_task);
                }
                break;
            }

            case IWX_REPLY_ERROR: {
                struct iwx_error_resp *resp;
                if (!IWX_NOTIF_FITS(pkt, struct iwx_error_resp))
                    break;
                SYNC_RESP_STRUCT(resp, pkt, struct iwx_error_resp *);
                XYLogE("%s: firmware error 0x%x, cmd 0x%x\n",
                      DEVNAME(sc), le32toh(resp->error_type),
                      resp->cmd_id);
                break;
            }

            case IWX_HOT_SPOT_CMD: {
                /* Async aux ROC response: carries the time event uid. */
                struct iwx_hs20_roc_res *res;
                if (sc->sc_awdl_roc_kind != IWX_AWDL_ROC_AUX_TE ||
                    !iwx_awdl_roc_pending(sc) || sc->sc_aux_roc_uid ||
                    qid != IWX_DQA_CMD_QUEUE || idx != sc->sc_aux_roc_cmd_idx)
                    break;
                if ((pkt->hdr.group_id & IWX_CMD_FAILED_MSK) ||
                    iwx_rx_packet_payload_len(pkt) < sizeof(*res)) {
                    iwx_awdl_roc_reset(sc);
                    sc->sc_aux_roc_resp_err++;
                    iwx_aux_roc_sync_counters(sc);
                    break;
                }
                SYNC_RESP_STRUCT(res, pkt, struct iwx_hs20_roc_res *);
                if (le32toh(res->status) != 0) {
                    iwx_awdl_roc_reset(sc);
                    sc->sc_aux_roc_resp_err++;
                } else {
                    sc->sc_aux_roc_uid = le32toh(res->event_unique_id);
                    if (sc->sc_aux_roc_uid)
                        sc->sc_aux_roc_uid_deadline_us = 0;
                }
                iwx_aux_roc_sync_counters(sc);
                break;
            }

            case IWX_TIME_EVENT_NOTIFICATION: {
                struct iwx_time_event_notif *notif;
                uint32_t action;
                if (!IWX_NOTIF_FITS(pkt, struct iwx_time_event_notif))
                    break;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_time_event_notif *);

                if (sc->sc_awdl_roc_kind == IWX_AWDL_ROC_AUX_TE && sc->sc_aux_roc_uid &&
                    sc->sc_aux_roc_uid == le32toh(notif->unique_id)) {
                    action = le32toh(notif->action);
                    if (iwx_awdl_roc_canceling(sc)) {
                        if (!le32toh(notif->status) || (action & IWX_TE_V2_NOTIF_HOST_EVENT_END))
                            sc->sc_p2p_roc_chan = 0;
                        break;
                    }
                    if (!le32toh(notif->status)) {
                        sc->sc_aux_roc_not_sched++;
                        iwx_awdl_roc_reset(sc);
                    } else if (action & IWX_TE_V2_NOTIF_HOST_EVENT_END) {
                        uint32_t us = le32toh(notif->timestamp) - sc->sc_aux_roc_start_gp2;
                        struct ieee80211com *ric = &sc->sc_ic;
                        ric->ic_awdl_roc_last_us = us;
                        if (!ric->ic_awdl_roc_min_us || us < ric->ic_awdl_roc_min_us)
                            ric->ic_awdl_roc_min_us = us;
                        if (us > ric->ic_awdl_roc_max_us)
                            ric->ic_awdl_roc_max_us = us;
                        sc->sc_aux_roc_ended++;
                        iwx_awdl_aux_end_note(sc);
                        /*
                         * Upstream (iwl_mld_destroy_roc) flushes the aux station's queues at this
                         * boundary because it tears the station down per remain-on-channel. This
                         * driver keeps one aux station across windows and admits at most one frame
                         * per aux queue (iwx_awdl_tx_frame returns EAGAIN while one is in flight),
                         * so a frame still queued at the bell is the one meant for the next window.
                         * Dropping it here would break that hand-off; iwx_awdl_aux_end_note records
                         * whether the boundary ever holds more than that instead.
                         */
                        iwx_awdl_roc_reset(sc);
                        sc->sc_ic.ic_awdl_listen_done++;
                    } else if ((action & IWX_TE_V2_NOTIF_HOST_EVENT_START) &&
                        iwx_awdl_roc_pending(sc)) {
                        sc->sc_awdl_roc_state = IWX_AWDL_ROC_RUNNING;
                        sc->sc_aux_roc_started++;
                        sc->sc_aux_roc_start_gp2 = le32toh(notif->timestamp);
                        sc->sc_ic.ic_awdl_roc_delay_us =
                            sc->sc_aux_roc_start_gp2 - sc->sc_aux_roc_apply_gp2;
                    }
                    iwx_aux_roc_sync_counters(sc);
                    break;
                }
                if (sc->sc_time_event_uid != le32toh(notif->unique_id))
                    break;
                action = le32toh(notif->action);
                if (action & IWX_TE_V2_NOTIF_HOST_EVENT_END)
                    sc->sc_flags &= ~IWX_FLAG_TE_ACTIVE;
                break;
            }

            case IWX_WIDE_ID(IWX_SYSTEM_GROUP,
                             IWX_FSEQ_VER_MISMATCH_NOTIFICATION):
                break;

                /*
                 * Firmware versions 21 and 22 generate some DEBUG_LOG_MSG
                 * messages. Just ignore them for now.
                 */
            case IWX_DEBUG_LOG_MSG:
                break;

            case IWX_MCAST_FILTER_CMD:
                break;

            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_DQA_ENABLE_CMD):
                break;

            case IWX_WIDE_ID(IWX_SYSTEM_GROUP, IWX_SOC_CONFIGURATION_CMD):
                break;

            case IWX_WIDE_ID(IWX_SYSTEM_GROUP, IWX_INIT_EXTENDED_CFG_CMD):
                break;

            case IwxTiming::Receive:
            case IwxTiming::Confirm:
                if ((qid & 0x80) && sc->sc_timing.active)
                    iwx_timing_notification(sc, pkt);
                break;
            case IWX_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeResponse):
                iwx_ftm_response(sc, pkt);
                break;
            case IWX_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeRequest):
                copy_command_response();
                break;
            case IWX_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeAbort):
                break;
            case IWX_WIDE_ID(IWX_SYSTEM_GROUP, IWX_SHARED_MEM_CFG_CMD):
                break;

            case IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP,
                             IWX_NVM_ACCESS_COMPLETE):
                break;

            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_HE_AIR_SNIFFER_CONFIG_CMD):
                // Apply the filter in RX order, before the next PHY indication.
                if (sc->sc_ic.ic_opmode == IEEE80211_M_MONITOR && qid == IWX_DQA_CMD_QUEUE &&
                    idx < sc->txq[qid].ring_count &&
                    (sc->txq[qid].data[idx].flags & IWX_TXDATA_FLAG_CMD_PENDING) &&
                    sc->txq[qid].data[idx].host_cmd_id == code)
                    sc->sc_monitor.active = true;
                break;
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MU_GROUP_MGMT_NOTIF): {
                auto &mon = sc->sc_monitor;
                if (mon.active && iwx_lookup_notif_ver(sc, IWX_DATA_PATH_GROUP,
                    IWX_MU_GROUP_MGMT_NOTIF) == 1 && iwx_rx_packet_payload_len(pkt) ==
                    sizeof(mon.membership) + sizeof(mon.user_position)) {
                    memcpy(mon.membership, pkt->data, sizeof(mon.membership));
                    memcpy(mon.user_position, pkt->data + sizeof(mon.membership), sizeof(mon.user_position));
                }
                break;
            }
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_PHY_AIR_SNIFFER_NOTIF): {
                auto &mon = sc->sc_monitor;
                if (!mon.active || !IWX_NOTIF_FITS(pkt, struct iwx_phy_air_sniffer_notif))
                    break;
                const auto *event = reinterpret_cast<const iwx_phy_air_sniffer_notif *>(pkt->data);
                if (event->status > 1 || event->channel != mon.channel || event->band != mon.band)
                    break;
                // Intel fw/api/rx.h. Trigger-based HE/EHT frames carry different SIG fields.
                const uint32_t rate = le32toh(event->rate);
                const auto mode = rate & IWX_RATE_MCS_MOD_TYPE_MSK;
                const bool trigger = (rate & IWX_RATE_MCS_HE_TYPE_MSK) == IWX_RATE_MCS_HE_TYPE_TRIG;
                bool ndp = false;
                if (mode == IWX_RATE_MCS_HT_MSK) {
                    ndp = !(le32toh(event->sigs[0]) & 0x03ffff00);
                } else if (mode == IWX_RATE_MCS_VHT_MSK || (!trigger &&
                    (mode == IWX_RATE_MCS_HE_MSK || mode == IWX_RATE_MCS_EHT_MSK))) {
                    const unsigned index = mode == IWX_RATE_MCS_VHT_MSK ? 0 :
                        mode == IWX_RATE_MCS_HE_MSK ? 2 : 4;
                    const uint32_t sig = le32toh(event->sigs[index]);
                    ndp = (sig & (1U << 31)) && !(sig & 0x7ff);
                }
                mon.record(le32toh(event->gp2), le32toh(event->frame_time),
                    rate, event->status == 1, event->flags, ndp,
                    mode == IWX_RATE_MCS_VHT_MSK ? le32toh(event->sigs[1]) : 0);
                break;
            }
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_RX_NO_DATA_NOTIF): {
                auto &mon = sc->sc_monitor;
                if (!mon.active || !IWX_NOTIF_FITS(pkt, struct iwx_rx_no_data))
                    break;
                const auto *event = reinterpret_cast<const iwx_rx_no_data *>(pkt->data);
                const uint32_t info = le32toh(event->info);
                const uint32_t type = info & IWX_RX_NO_DATA_INFO_TYPE_MSK;
                if (!(info & IWX_RX_NO_DATA_INFO_ERR_MSK) &&
                    ((le32toh(event->rssi) & IWX_RX_NO_DATA_CHANNEL_MSK) >> IWX_RX_NO_DATA_CHANNEL_POS) == mon.channel) {
                    mon.record(le32toh(event->on_air_rise_time),
                        le32toh(event->fr_time) & IWX_RX_NO_DATA_FRAME_TIME_MSK,
                        le32toh(event->rate), type == IWX_RX_NO_DATA_INFO_TYPE_MU_UNMATCHED ||
                        type == IWX_RX_NO_DATA_INFO_TYPE_HE_TB_UNMATCHED, 0,
                        type == IWX_RX_NO_DATA_INFO_TYPE_NDP);
                    mon.awaiting_data = false;
                }
                break;
            }
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD):
                break;
            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_STA_HE_CTXT_CMD):
                /* Empty command ACK; complete the synchronous HE setup below. */
                break;

            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_MONITOR_NOTIF): {
                if (iwx_lookup_notif_ver(sc, IWX_DATA_PATH_GROUP, IWX_MONITOR_NOTIF) != 1 ||
                    iwx_rx_packet_payload_len(pkt) != sizeof(iwx_datapath_monitor_notif))
                    break;
                const auto *report = reinterpret_cast<const iwx_datapath_monitor_notif *>(pkt->data);
                if (!report->type && report->link_id < IWX_MLD_MAX_LINKS &&
                    (sc->sc_mld_active_links & (1U << report->link_id)) &&
                    sc->sc_ic.ic_state == IEEE80211_S_RUN && !sc->sc_ext_cca_request) {
                    sc->sc_ext_cca_request = report->link_id + 1;
                    iwx_add_task(sc, sc->sc_nswq, &sc->mld_link_task);
                }
                break;
            }

            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_BEACON_FILTER_IN_NOTIF):
                iwx_mld_handle_beacon_filter_notif(sc, pkt);
                break;

            case IWX_WIDE_ID(IWX_STATISTICS_GROUP, IWX_STATISTICS_OPER_NOTIF):
                iwx_mld_handle_stats_oper_notif(sc, pkt);
                break;

            case IWX_WIDE_ID(IWX_STATISTICS_GROUP, IWX_STATISTICS_OPER_PART1_NOTIF):
            case IWX_WIDE_ID(IWX_SYSTEM_GROUP, IWX_SYSTEM_STATISTICS_END_NOTIF):
                break;

            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP, IWX_EMLSR_MODE_NOTIF): {
                uint8_t version = iwx_lookup_notif_ver(sc,
                    IWX_DATA_PATH_GROUP, IWX_EMLSR_MODE_NOTIF);
                size_t payload_len = iwx_rx_packet_payload_len(pkt);
                uint32_t action;
                uint8_t active_link;

                if (!sc->sc_ic.ic_mld_emlsr_supported ||
#ifdef AIRPORT_WCL
                    !sc->sc_ic.ic_mld_emlsr_peer_supported ||
#endif
                    !sc->sc_mld_active_links)
                    break;
                if (version == 1 &&
                    payload_len == sizeof(struct iwx_esr_mode_notif_v1)) {
                    struct iwx_esr_mode_notif_v1 *notif =
                        (struct iwx_esr_mode_notif_v1 *)pkt->data;
                    action = le32toh(notif->action);
                } else if (version == 2 &&
                    payload_len == sizeof(struct iwx_esr_mode_notif)) {
                    struct iwx_esr_mode_notif *notif =
                        (struct iwx_esr_mode_notif *)pkt->data;
                    action = le32toh(notif->action);
                } else {
                    XYLogE("Invalid EMLSR_MODE_NOTIF version=%u length=%zu\n",
                        version, payload_len);
                    break;
                }
                active_link = sc->sc_mld_primary_link;
                if (active_link >= IWX_MLD_MAX_LINKS ||
                    !(sc->sc_mld_active_links & (1U << active_link)))
                    active_link = __builtin_ctz((unsigned)sc->sc_mld_active_links);
                switch (action) {
                case IWX_ESR_RECOMMEND_LEAVE:
                    iwx_mld_exit_emlsr(sc, IWX_MLD_EMLSR_EXIT_FW_REQUEST);
                    break;
                case IWX_ESR_FORCE_LEAVE:
                    XYLog("Unexpected EMLSR force-leave notification\n");
                    break;
                case IWX_ESR_RECOMMEND_ENTER:
                    /* iwlmld enters EMLSR by its own decision, never on this. */
                    XYLog("Unexpected EMLSR enter recommendation\n");
                    break;
                default:

                    XYLogE("Unknown EMLSR mode action %u\n", action);
                    break;
                }
                break;
            }

            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_EMLSR_TRANS_FAIL_NOTIF): {
                struct iwx_esr_trans_fail_notif *notif;
                uint32_t link_id, activation;

                if (!sc->sc_ic.ic_mld_emlsr_supported ||
#ifdef AIRPORT_WCL
                    !sc->sc_ic.ic_mld_emlsr_peer_supported ||
#endif
                    iwx_lookup_notif_ver(sc, IWX_MAC_CONF_GROUP,
                        IWX_EMLSR_TRANS_FAIL_NOTIF) != 1 ||
                    iwx_rx_packet_payload_len(pkt) != sizeof(*notif))
                    break;
                notif = (struct iwx_esr_trans_fail_notif *)pkt->data;
                link_id = le32toh(notif->link_id);
                activation = le32toh(notif->activation);
                if (link_id >= IWX_MLD_MAX_LINKS ||
                    sc->sc_mld_sta_ids[link_id] == 0xff ||
                    !(sc->sc_mld_sta_mask &
                        (1U << sc->sc_mld_sta_ids[link_id]))) {
                    XYLogE("EMLSR transition failure references unknown link %u\n",
                        link_id);
                    break;
                }
                iwx_mld_schedule_active_links(sc, 1U << link_id, link_id,
                    false, activation == 0);
                if (activation != 0)
                    iwx_mld_note_emlsr_exit(sc, IWX_MLD_EMLSR_EXIT_FAIL_ENTRY);
                break;
            }

            case IWX_WIDE_ID(IWX_DATA_PATH_GROUP,
                             IWX_TLC_MNG_UPDATE_NOTIF): {
                struct iwx_tlc_update_notif *notif;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_tlc_update_notif *);
                if (iwx_rx_packet_payload_len(pkt) == sizeof(*notif))
                    iwx_rs_update(sc, notif);
                break;
            }

            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_MLD_ROC_NOTIF):
                iwx_mld_roc_notif(sc, pkt);
                break;

            case IWX_WIDE_ID(IWX_MAC_CONF_GROUP, IWX_SESSION_PROTECTION_NOTIF): {
                struct iwx_session_prot_notif *notif;
                if (!IWX_NOTIF_FITS(pkt, struct iwx_session_prot_notif))
                    break;
                SYNC_RESP_STRUCT(notif, pkt, struct iwx_session_prot_notif *);
                const uint32_t id = le32toh(notif->mac_id);
                const uint32_t config = le32toh(notif->conf_id);
                // A late end for the listener must not cancel the real AP's protection.
                if (sc->sc_use_mld_api && config == IWX_SESSION_PROTECT_CONF_ASSOC &&
                    id == IWX_LISTENER_LINK_ID)
                    break;
                if (config == IWX_SESSION_PROTECT_CONF_P2P_DEVICE_DISCOV ||
                    config == IWX_SESSION_PROTECT_CONF_P2P_GO_NEGOTIATION) {
                    if (config == IWX_SESSION_PROTECT_CONF_P2P_GO_NEGOTIATION && sc->sc_awdl_discovery_state &&
                        id == sc->sc_awdl_discovery_context) {
                        const uint64_t now = iwx_uptime_us();
                        auto &ic = sc->sc_ic;
                        const bool start = le32toh(notif->start) == 1;
                        if (start && le32toh(notif->status) == 1) {
                            sc->sc_aux_roc_started++;
                            sc->sc_awdl_discovery_start_us = now;
                            const uint32_t delay = (uint32_t)(now - sc->sc_awdl_discovery_request_us);
                            ic.ic_awdl_roc_delay_us = delay;
                            sc->sc_awdl_discovery_start_delay_tu =
                                MIN((delay + IEEE80211_DUR_TU - 1) / IEEE80211_DUR_TU, 12U);
                            sc->sc_awdl_discovery_deadline_us = MIN(sc->sc_awdl_discovery_deadline_us,
                                now + uint64_t(sc->sc_awdl_discovery_duration_tu) * IEEE80211_DUR_TU);
                            sc->sc_awdl_discovery_ready =
                                sc->sc_awdl_discovery_state == IWX_AWDL_DISCOVERY_REQUESTED &&
                                now < sc->sc_awdl_discovery_deadline_us &&
                                !iwx_awdl_listener_refitting(sc);
                            if (sc->sc_awdl_discovery_ready) {
                                if (!sc->sc_use_mld_api && id == IWX_P2P_MAC_ID &&
                                    sc->sc_awdl_legacy_sched_gen != sc->sc_generation) {
                                    sc->sc_awdl_legacy_sched_gen = sc->sc_generation;
                                    sc->sc_awdl_legacy_sched_us = now;
                                }
                                if (sc->sc_awdl_ba_reply_pending || sc->sc_awdl_dropped.pending())
                                    iwx_awdl_ba_reply(sc);
                                bool legacyBaPending = false;
                                for (const auto &p : sc->sc_legacy_peers) {
                                    if (!p.used || p.generation != sc->sc_generation)
                                        continue;
                                    for (const auto &r : p.requests)
                                        legacyBaPending |= r.awdl_ba_pending || r.awdl_ba_reply_pending;
                                    if (legacyBaPending)
                                        break;
                                }
                                if (legacyBaPending)
                                    task_add(sc->sc_nswq, &sc->sc_awdl_peer_task);
                            }
                        } else {
                            sc->sc_awdl_discovery_ready = false;
                            // The legacy notification ABI also sends END after a rejected START.
                            if (!start)
                                sc->sc_awdl_discovery_state = IWX_AWDL_DISCOVERY_IDLE;
                            if (start) {
                                sc->sc_aux_roc_not_sched++;
                                sc->sc_p2p_start_fail++;
                            } else {
                                sc->sc_aux_roc_ended++;
                                iwx_awdl_aux_end_note(sc);
                                ic.ic_awdl_listen_done++;
                                if (!le32toh(notif->status))
                                    sc->sc_p2p_end_fail++;
                                if (sc->sc_awdl_discovery_start_us) {
                                    const uint32_t elapsed = (uint32_t)(now - sc->sc_awdl_discovery_start_us);
                                    ic.ic_awdl_roc_last_us = elapsed;
                                    if (!ic.ic_awdl_roc_min_us || elapsed < ic.ic_awdl_roc_min_us)
                                        ic.ic_awdl_roc_min_us = elapsed;
                                    ic.ic_awdl_roc_max_us = MAX(ic.ic_awdl_roc_max_us, elapsed);
                                }
                            }
                        }
                        iwx_aux_roc_sync_counters(sc);
                    } else if (config == IWX_SESSION_PROTECT_CONF_P2P_DEVICE_DISCOV &&
                        !sc->sc_use_mld_api && !sc->sc_ic.ic_awdl_legacy_protection &&
                        id == IWX_P2P_MAC_ID && sc->sc_awdl_roc_kind == IWX_AWDL_ROC_P2P_DISC &&
                        !iwx_awdl_roc_preparing(sc)) {
                        const bool start = le32toh(notif->start) != 0;
                        const int status = le32toh(notif->status) ? 0 : EIO;
                        if (iwx_awdl_roc_canceling(sc)) {
                            if (!start)
                                sc->sc_p2p_roc_chan = 0;
                        } else if (start ? iwx_awdl_roc_pending(sc) : iwx_awdl_roc_busy(sc)) {
                            iwx_p2p_roc_event(sc, status, start);
                            if (start && status) {
                                // Legacy session protection always sends END after a failed START.
                                sc->sc_awdl_roc_kind = IWX_AWDL_ROC_P2P_DISC;
                                sc->sc_awdl_roc_state = IWX_AWDL_ROC_START_REJECTED;
                            }
                        }
                    }
                    break;
                }
                if (!notif->status) {
                    XYLogE("Session protection failure\n");
                    sc->sc_flags &= ~IWX_FLAG_TE_ACTIVE;
                    break;
                }
                if (!notif->start) {
                    /*
                     * By now, we should have finished association
                     * and know the dtim period.
                     */
                    sc->sc_flags &= ~IWX_FLAG_TE_ACTIVE;
                    XYLogE("%s finish association\n", __FUNCTION__);
                }
                break;
            }

            case IWX_WIDE_ID(IWX_LEGACY_GROUP, IWX_FRAME_RELEASE): {
                struct iwx_frame_release *release;
                if (iwx_rx_packet_payload_len(pkt) < sizeof(*release)) {
                    DPRINTFN(1, ("%s: short IWX_FRAME_RELEASE\n", __FUNCTION__));
                    break;
                }
                SYNC_RESP_STRUCT(release, pkt, struct iwx_frame_release *);
                unsigned int baid = release->baid;
                unsigned int nssn = le16toh(release->nssn) & 0xfff;
                if (baid >= nitems(sc->sc_rxba_data)) {
                    DPRINTFN(1, ("%s: invalid FRAME_RELEASE baid=%u\n", __FUNCTION__, baid));
                    break;
                }
                struct iwx_rxba_data *rxba = &sc->sc_rxba_data[baid];
                if (rxba->baid != baid || rxq >= rxba->queue_count || rxba->reorder_buf.removed ||
                    rxba->reorder_buf.buf_size == 0) {
                    DPRINTFN(1, ("%s: inactive FRAME_RELEASE baid=%u\n", __FUNCTION__, baid));
                    break;
                }
                iwx_release_frames(sc, sc->sc_ic.ic_bss, rxba,
                    iwx_rx_window(rxba, rxq), nssn, ml);
                break;
            }
            case IWX_WIDE_ID(IWX_LEGACY_GROUP, IWX_BAR_FRAME_RELEASE): {
                struct iwx_bar_frame_release *release;
                if (!IWX_NOTIF_FITS(pkt, struct iwx_bar_frame_release)) {
                    DPRINTFN(1, ("%s: short IWX_BAR_FRAME_RELEASE\n", __FUNCTION__));
                    break;
                }
                SYNC_RESP_STRUCT(release, pkt, struct iwx_bar_frame_release *);
                unsigned int baid = le32_get_bits(release->ba_info,
                                  IWX_BAR_FRAME_RELEASE_BAID_MASK);
                unsigned int nssn = le32_get_bits(release->ba_info,
                                  IWX_BAR_FRAME_RELEASE_NSSN_MASK);
                unsigned int sta_id = le32_get_bits(release->sta_tid,
                                    IWX_BAR_FRAME_RELEASE_STA_MASK);
                unsigned int tid = le32_get_bits(release->sta_tid,
                                 IWX_BAR_FRAME_RELEASE_TID_MASK);
                struct iwx_rxba_data *baid_data;

                if (baid == IWX_RX_REORDER_DATA_INVALID_BAID || baid >= IWX_MAX_BAID) {
                    DPRINTFN(1, ("%s: invalid BAR_FRAME_RELEASE baid=%u\n", __FUNCTION__, baid));
                    break;
                }

                baid_data = &sc->sc_rxba_data[baid];

                if (baid_data->baid != baid || rxq >= baid_data->queue_count) {
                    DPRINTFN(1, ("Got valid BAID %d but not allocated, invalid BAR release!\n",
                     baid));
                    break;
                }

                if (tid != baid_data->tid || sta_id >= 32 ||
                    !(baid_data->sta_mask & (1U << sta_id))) {
                    DPRINTFN(1, ("baid 0x%x is mapped to sta mask:0x%x tid:%d, but BAR release received for sta:%d tid:%d\n",
                                 baid, baid_data->sta_mask, baid_data->tid, sta_id,
                                 tid));
                    break;
                }

                iwx_release_frames(sc, sc->sc_ic.ic_bss, baid_data, iwx_rx_window(baid_data, rxq), nssn, ml);

                break;
            }

            case IWX_WIDE_ID(IWX_SYSTEM_GROUP, IWX_SYSTEM_NOTIF_FC):
                // KGP firmware reference treats this system notification as informational.
                if (qid & (1 << 7))
                    break;
                [[fallthrough]];
            default:
                // A direct reply can complete its command without a notification handler.
                if (qid == IWX_DQA_CMD_QUEUE && idx < sc->txq[qid].ring_count &&
                    (sc->txq[qid].data[idx].flags & IWX_TXDATA_FLAG_CMD_PENDING) &&
                    code == sc->txq[qid].data[idx].host_cmd_id) {
                    copy_command_response();
                    break;
                }
                handled = 0;
                XYLog("%s: unhandled firmware response 0x%x/0x%x "
                      "rx ring %d[%d]\n",
                      DEVNAME(sc), code, pkt->len_n_flags,
                      (qid & ~0x80), idx);
                break;
        }

        if (generation != sc->sc_generation || cookie != iwx_rxq(sc, rxq).service_cookie) {
            /* An attached notification buffer belongs to the new ring now. */
            if (m0 && (joined || nmpdu != 0))
                mbuf_freem(m0);
            return;
        }
        /*
         * uCode sets bit 0x80 when it originates the notification,
         * i.e. when the notification is not a direct response to a
         * command sent by the driver.
         * For example, uCode issues IWX_REPLY_RX when it sends a
         * received frame to the driver.
         */
        if (!rxq && handled && !(qid & (1 << 7))) {
            iwx_cmd_done(sc, qid, idx, code);
        }
#ifdef AIRPORT_WCL
        if (!handled && qid == IWX_DQA_CMD_QUEUE && idx < sc->txq[qid].ring_count &&
            (sc->txq[qid].data[idx].flags & IWX_TXDATA_FLAG_CMD_PENDING)) {
            sc->sc_cmd_trace[idx].unhandled_reply = code;
            iwx_record_diagnostic(sc, "command-unhandled-reply", __FUNCTION__, idx,
                0, sc->sc_cmd_trace[idx].command, -1, -1, pkt, code);
        }
#endif

        offset += roundup(len, IWX_FH_RSCSR_FRAME_ALIGN);

        if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
            break;
    }

    if (m0 && (joined || m0 != data->m) && mbuf_type(m0) != MBUF_TYPE_FREE)
        mbuf_freem(m0);
}

#include "ItlIwxRxRefill.inc"

// AX210 and BZ deliver one packet per group. Keep a partial group on the
// ring until its last completion arrives, including across a wrap.
struct iwx_rx_group {
    uint16_t ids[howmany(IWX_FH_RSCSR_FRAME_SIZE_MSK, IWX_RBUF_HALF)];
    unsigned count;
    bool more;
};

static int
iwx_rx_group_read(const iwx_rx_ring &ring, unsigned cursor, bool discard, unsigned hw, bool bz, bool pooled, bool legacy, bool multi, iwx_rx_group &group)
{
    const void *used = ring.used_desc_dma.vaddr;
    group.count = 0;
    do {
        const unsigned slot = (cursor + group.count) & (ring.count - 1);
        if (slot == hw)
            return EAGAIN;
        uint16_t id;
        if (legacy) {
            id = le32toh(static_cast<const uint32_t *>(used)[slot]) & 0xfff;
            group.more = false;
        } else if (bz) {
            const auto &desc = static_cast<const iwx_rx_completion_desc_bz *>(used)[slot];
            id = le16toh(desc.rbid);
            group.more = desc.flags & 1;
        } else {
            const auto &desc = static_cast<const iwx_rx_completion_desc *>(used)[slot];
            id = le16toh(desc.rbid);
            group.more = desc.flags & 1;
        }
        group.ids[group.count] = id;
        if (id >= ring.count || (pooled && !id))
            return ERANGE;
        for (unsigned i = 0; i < group.count; i++)
            if (group.ids[i] == id)
                return EINVAL;
        group.count++;
    } while (group.more && group.count < howmany(IWX_FH_RSCSR_FRAME_SIZE_MSK, ring.rb_size) && !discard);
    // Wait for the terminator before taking any ID. A failed claim is
    // fatal: reset owns the preceding claims, never repost a partial chain.
    if (multi) {
        for (unsigned i = 0; i < group.count; ++i) {
            if (!__atomic_exchange_n(&ring.data[group.ids[i] - 1].posted, false, __ATOMIC_ACQUIRE)) {
                group.count = i;
                return EINVAL;
            }
        }
    }
    return 0;
}

// The packet parser and the AWDL/MPDU consumers require contiguous bytes.
// Paired mappings stay in the pool even for a one-RB packet.
static mbuf_t
iwx_join_rx_buffers(iwx_rx_ring &ring, const iwx_rx_group &group, bool pooled, bool packed = false)
{
    mbuf_t m = nullptr;
    size_t length = 0;
    for (unsigned i = 0; i < group.count; i++) {
        const unsigned idx = group.ids[i] - int(pooled);
        const bool paired = ring.rb_size == IWX_RBUF_HALF;
        auto &slot = ring.data[idx];
        const auto &data = ring.data[paired ? idx / 2 : idx];
        const bool native = slot.native_address != 0;
        if (native)
            OSSynchronizeIO();
        const void *src = native ? mbuf_data(slot.m) : bus_dmamap_rx_data(data.map, IWX_RBUF_SIZE);
        if (src && !native && paired && (idx & 1))
            src = static_cast<const uint8_t *>(src) + IWX_RBUF_HALF;
        if (!src) {
            if (paired || !bus_dmamap_read(data.map, data.m, IWX_RBUF_SIZE)) {
                if (m)
                    mbuf_freem(m);
                return nullptr;
            }
            src = mbuf_data(data.m);
        }
        if (!i) {
            const auto *pkt = static_cast<const iwx_rx_packet *>(src);
            // A pre-AX210 RB may contain multiple aligned notifications.
            length = packed ? ring.rb_size : sizeof(pkt->len_n_flags) + iwx_rx_packet_len(pkt);
            if (length < sizeof(pkt->len_n_flags) + sizeof(pkt->hdr) ||
                howmany(length, ring.rb_size) != group.count)
                return nullptr;
            // The arena half remains reserved as the replacement when the
            // supplier runs dry. A detached mbuf never aliases a posted RB.
            if (native && group.count == 1) {
                m = slot.m;
                slot.native_address = 0;
                slot.m = iwx_take_rx_buffer(ring, ring.rb_size, &slot.native_address);
                mbuf_setlen(m, length);
                mbuf_pkthdr_setlen(m, length);
                __atomic_fetch_add(&ring.direct_packets, 1, __ATOMIC_RELAXED);
                return m;
            }
            m = iwx_take_rx_buffer(ring, length);
            unsigned chunks = 1;
            if (!m && mbuf_allocpacket(MBUF_DONTWAIT, length, &chunks, &m))
                return nullptr;
            mbuf_setlen(m, length);
            mbuf_pkthdr_setlen(m, length);
            if (paired && group.count == 1)
                slot.m = iwx_take_rx_buffer(ring, ring.rb_size, &slot.native_address);
        }
        const size_t offset = i * ring.rb_size;
        memcpy(static_cast<uint8_t *>(mbuf_data(m)) + offset, src,
            MIN(length - offset, size_t(ring.rb_size)));
    }
    __atomic_fetch_add(&ring.join_copy_bytes, length, __ATOMIC_RELAXED);
    return m;
}

void ItlIwx::
iwx_publish_rx_credits(iwx_softc *sc, unsigned rxq)
{
    auto &ring = iwx_rxq(sc, rxq);
    if (sc->sc_rx_queues > 1) {
        // Release ownership only for the complete groups of eight that
        // firmware will see. The last few slots remain host-owned.
        while (ring.published != (ring.write & ~7)) {
            const unsigned id = sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ?
                le16toh(static_cast<iwx_rx_transfer_desc *>(ring.desc)[ring.published].rbid) :
                le64toh(static_cast<uint64_t *>(ring.desc)[ring.published]) & 0xfff;
            if (!id || id >= unsigned(ring.count)) {
                sc->sc_flags |= IWX_FLAG_HW_ERR;
                iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
                return;
            }
            __atomic_store_n(&ring.data[id - 1].posted, true, __ATOMIC_RELEASE);
            ring.published = (ring.published + 1) & (ring.count - 1);
        }
    }
    __sync_synchronize();
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_WRITE(sc, IWX_HBUS_TARG_WRPTR,
            (ring.write & ~7U) | IWX_HBUS_TARG_WRPTR_RX_Q(rxq));
    } else {
        const unsigned last = sc->sc_rx_queues > 1 ? ring.write :
            ((ring.cur - 1) & (ring.count - 1));
        IWX_WRITE(sc, IWX_RFH_Q_FRBDCB_WIDX_TRG(rxq), last & ~7U);
    }
}

void ItlIwx::
iwx_rx_fault(unsigned rxq, int slot, int id, int error)
{
    auto *sc = &com;
    XYLogE("Invalid RX completion: q=%u slot=%d rbid=%d error=%d\n", rxq, slot, id, error);
    sc->sc_rx_last_completion = slot;
    sc->sc_rx_last_rbid = id;
    ++sc->sc_rx_bad_rbid;
#ifdef AIRPORT_WCL
    iwx_record_diagnostic(sc, "rx-invalid-rbid", __FUNCTION__,
        __LINE__, error, slot, -1, -1, nullptr, id);
    iwx_publish_rx_diagnostics(sc);
#endif
    sc->sc_flags |= IWX_FLAG_HW_ERR;
    iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
}

#include "ItlIwxRxWorker.inc"

void ItlIwx::
iwx_notif_intr(struct iwx_softc *sc, unsigned rxq)
{
    if (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR))
        return;
    if (rxq) {
        iwx_service_rss(rxq);
        return;
    }
    struct mbuf_list ml = MBUF_LIST_INITIALIZER();
    const int generation = sc->sc_generation;
    auto &ring = iwx_rxq(sc, rxq);
    const uint64_t cookie = ++ring.service_cookie;
    unsigned processed = 0;
    const bool bz = sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ;
    const bool multi = sc->sc_rx_queues > 1;
    const bool pooled = bz || multi;
    const bool legacy = sc->sc_device_family < IWX_DEVICE_FAMILY_AX210;
    const unsigned hw = iwx_rx_closed(ring, legacy);
    while (ring.cur != hw) {
        iwx_rx_group group;
        if (pooled || !legacy) {
            const int error = iwx_rx_group_read(ring, ring.cur, ring.discard_fragments,
                hw, bz, pooled, legacy, multi, group);
            if (error == EAGAIN)
                break;
            if (error) {
                const int slot = (ring.cur + group.count) & (ring.count - 1);
                const int id = group.ids[group.count];
                iwx_rx_fault(rxq, slot, id, error);
                ml_purge(&ml);
                return;
            }
        } else {
            group.ids[0] = ring.cur;
            group.count = 1;
            group.more = false;
        }
        const unsigned fragments = group.count - 1 + group.more;
        if (fragments && !sc->sc_rx_frag_count) {
            sc->sc_rx_frag_first_rbid = group.ids[0];
#ifdef AIRPORT_WCL
            iwx_record_diagnostic(sc, "rx-fragment", __FUNCTION__,
                __LINE__, 0, ring.cur, -1, -1, nullptr, group.ids[0]);
#endif
        }
        sc->sc_rx_frag_count += fragments;
        if (ring.discard_fragments || group.more) {
            // Drain an overlong group through its terminator, counting one error.
            if (!ring.discard_fragments && sc->sc_ic.ic_if.netStat)
                sc->sc_ic.ic_if.netStat->inputErrors++;
            ring.discard_fragments = group.more;
        } else {
            const bool paired = ring.rb_size == IWX_RBUF_HALF;
            const bool copy = paired || group.count > 1;
            mbuf_t joined = copy ? iwx_join_rx_buffers(ring, group, pooled) : nullptr;
            const unsigned idx = group.ids[0] - int(pooled);
            if (!copy || joined)
                iwx_rx_pkt(sc, &ring.data[paired ? idx / 2 : idx], &ml, joined, rxq);
            else if (sc->sc_ic.ic_if.netStat)
                sc->sc_ic.ic_if.netStat->inputErrors++;
        }
        if (generation != sc->sc_generation ||
            (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR))) {
            ml_purge(&ml);
            return;
        }
        if (cookie != ring.service_cookie) {
            if_input(&sc->sc_ic.ic_if, &ml);
            return;
        }
        for (unsigned i = 0; i < group.count; i++) {
            sc->sc_rx_last_completion = ring.cur;
            sc->sc_rx_last_rbid = group.ids[i];
            sc->sc_rx_completed++;
            ++ring.completed;
            iwx_update_rx_desc(sc, &ring, pooled ? ring.write : ring.cur, group.ids[i] - int(pooled));
            if (pooled) {
                ring.write = (ring.write + 1) & (ring.count - 1);
                sc->sc_rx_refilled++;
            }
            ring.cur = (ring.cur + 1) & (ring.count - 1);
#ifdef AIRPORT_WCL
            if (!(sc->sc_rx_completed & (sc->sc_rx_completed - 1)))
                iwx_publish_rx_diagnostics(sc);
#endif
        }
        // Replenish the queue that consumed the global buffer ID.
        processed += group.count;
        if (pooled && processed >= 32) {
            iwx_publish_rx_credits(sc, rxq);
            if_input(&sc->sc_ic.ic_if, &ml);
            if (generation != sc->sc_generation || cookie != ring.service_cookie ||
                (sc->sc_flags & (IWX_FLAG_SHUTDOWN | IWX_FLAG_HW_ERR)))
                return;
            processed = 0;
        }
    }
    if (processed) {
        iwx_publish_rx_credits(sc, rxq);
        if_input(&sc->sc_ic.ic_if, &ml);
    }
}

// The synchronous init loop already retries with a new generation. A second
// task queued here would tear down the fresh link after the retry succeeds.
static void
iwx_fatal_interrupt(IOCommandGate *gate, struct iwx_softc *sc, const char *source, int line)
{
    if (sc->sc_flags & IWX_FLAG_SHUTDOWN)
        return;
    sc->sc_flags |= IWX_FLAG_HW_ERR;
    gate->commandWakeup(&sc->sc_wow_events);
    for (auto &sync : sc->sc_rx_sync)
        if (sync.cookie)
            gate->commandWakeup(&sync.done);
    gate->commandWakeup(&sc->sc_init_complete);
    gate->commandWakeup(&sc->sc_uc.uc_intr);
    auto &ring = sc->txq[IWX_DQA_CMD_QUEUE];
    for (unsigned i = 0; i < ring.ring_count; i++)
        if (ring.data[i].flags & IWX_TXDATA_FLAG_CMD_WAITING)
            gate->commandWakeup(&ring.desc[i]);
    if (!(sc->sc_flags & IWX_FLAG_INIT_HW) && (sc->sc_ic.ic_if.if_flags & (IFF_UP | IFF_RUNNING)))
        iwx_schedule_recovery(sc, source, line);
}

void ItlIwx::
iwx_sx_wakeup()
{
    auto *sc = &com;
    if (!sc->sc_sx_target || !sc->prph_info_dma.vaddr)
        return;
    const auto *info = reinterpret_cast<const volatile struct iwx_prph_info *>(
        sc->prph_info_dma.vaddr);
    if (le32toh(info->sleep_notif) == sc->sc_sx_target) {
        sc->sc_wow_events |= IwxSxComplete;
        getMainCommandGate()->commandWakeup(&sc->sc_wow_events);
    }
}

int ItlIwx::
iwx_intr(OSObject *object, IOInterruptEventSource* sender, int count)
{
    ItlIwx *that = (ItlIwx*)object;
    struct iwx_softc *sc = &that->com;
    const int generation = sc->sc_generation;
    int r1, r2, rv = 0;

//    IWX_WRITE(&that->com, IWX_CSR_INT_MASK, 0);

    if (sc->sc_flags & IWX_FLAG_USE_ICT) {
        uint32_t *ict = (uint32_t *)sc->ict_dma.vaddr;
        int tmp;

        tmp = htole32(ict[sc->ict_cur]);
        if (!tmp)
            goto out_ena;

        /*
         * ok, there was something.  keep plowing until we have all.
         */
        r1 = r2 = 0;
        while (tmp) {
            r1 |= tmp;
            ict[sc->ict_cur] = 0;
            sc->ict_cur = (sc->ict_cur+1) % IWX_ICT_COUNT;
            tmp = htole32(ict[sc->ict_cur]);
        }

        /* this is where the fun begins.  don't ask */
        if (r1 == 0xffffffff)
            r1 = 0;

        /* i am not expected to understand this */
        if (r1 & 0xc0000)
            r1 |= 0x8000;
        r1 = (0xff & r1) | ((0xff00 & r1) << 16);
    } else {
        r1 = IWX_READ(sc, IWX_CSR_INT);
        if (r1 == 0xffffffff || (r1 & 0xfffffff0) == 0xa5a5a5a0)
            goto out;
        r2 = IWX_READ(sc, IWX_CSR_FH_INT_STATUS);
    }
    if (r1 == 0 && r2 == 0) {
        goto out_ena;
    }

    IWX_WRITE(sc, IWX_CSR_INT, r1 | ~sc->sc_intmask);

    if (r1 & IWX_CSR_INT_BIT_ALIVE) {
        if (sc->sc_rx_queues > 1 || sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
            that->iwx_publish_rx_credits(sc, 0);
        else
            IWX_WRITE(sc, IWX_RFH_Q0_FRBDCB_WIDX_TRG, 8);
    }

    if (r1 & IWX_CSR_INT_BIT_RF_KILL) {
        XYLog("%s RF_KILL has been toggled\n", __FUNCTION__);
        that->iwx_check_rfkill(sc);
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
        rv = 1;
        goto out_ena;
    }

    if (r1 & IWX_CSR_INT_BIT_SW_ERR) {
        int i;

        that->iwx_nic_error(sc);

        /* Dump driver status (TX and RX rings) while we're here. */
        XYLog("driver status:\n");
        for (i = 0; i < IWX_MAX_QUEUES; i++) {
            struct iwx_tx_ring *ring = &sc->txq[i];
            XYLog("  tx ring %2d: qid=%-2d cur=%-3d "
                  "queued=%-3d\n",
                  i, ring->qid, ring->cur, ring->queued);
        }
        XYLog("  rx ring: cur=%d\n", sc->rxq.cur);
        XYLog("  802.11 state %s\n",
              ieee80211_state_name[sc->sc_ic.ic_state]);

        XYLogE("%s: fatal firmware error\n", DEVNAME(sc));
        iwx_fatal_interrupt(that->getMainCommandGate(), sc, __FUNCTION__, __LINE__);
        rv = 1;
        goto out;

    }

    if (r1 & IWX_CSR_INT_BIT_HW_ERR) {
        XYLogE("%s: hardware error, stopping device \n", DEVNAME(sc));
        iwx_fatal_interrupt(that->getMainCommandGate(), sc, __FUNCTION__, __LINE__);
        rv = 1;
        goto out;
    }

    /* firmware chunk loaded */
    if (r1 & IWX_CSR_INT_BIT_FH_TX) {
        IWX_WRITE(sc, IWX_CSR_FH_INT_STATUS, IWX_CSR_FH_INT_TX_MASK);

        sc->sc_fw_chunk_done = 1;
        that->wakeupOn(&sc->sc_fw);
    }

    if (r1 & IWX_CSR_INT_BIT_WAKEUP)
        that->iwx_sx_wakeup();

    if (r1 & (IWX_CSR_INT_BIT_FH_RX | IWX_CSR_INT_BIT_SW_RX |
              IWX_CSR_INT_BIT_RX_PERIODIC)) {
        if (r1 & (IWX_CSR_INT_BIT_FH_RX | IWX_CSR_INT_BIT_SW_RX)) {
            IWX_WRITE(sc, IWX_CSR_FH_INT_STATUS, IWX_CSR_FH_INT_RX_MASK);
        }
        if (r1 & IWX_CSR_INT_BIT_RX_PERIODIC) {
            IWX_WRITE(sc, IWX_CSR_INT, IWX_CSR_INT_BIT_RX_PERIODIC);
        }

        /* Disable periodic interrupt; we use it as just a one-shot. */
        IWX_WRITE_1(sc, IWX_CSR_INT_PERIODIC_REG, IWX_CSR_INT_PERIODIC_DIS);

        /*
         * Enable periodic interrupt in 8 msec only if we received
         * real RX interrupt (instead of just periodic int), to catch
         * any dangling Rx interrupt.  If it was just the periodic
         * interrupt, there was no dangling Rx activity, and no need
         * to extend the periodic interrupt; one-shot is enough.
         */
        if (r1 & (IWX_CSR_INT_BIT_FH_RX | IWX_CSR_INT_BIT_SW_RX))
            IWX_WRITE_1(sc, IWX_CSR_INT_PERIODIC_REG,
                        IWX_CSR_INT_PERIODIC_ENA);

        that->iwx_notif_intr(sc, 0);
    }

    rv = 1;

out_ena:
    if (generation == sc->sc_generation)
        that->iwx_restore_interrupts(sc);
out:
    return rv;
}

int ItlIwx::
iwx_intr_msix(OSObject *object, IOInterruptEventSource* sender, int count)
{
    ItlIwx *that = (ItlIwx*)object;
    struct iwx_softc *sc = &that->com;
    const int generation = sc->sc_generation;
    unsigned vector = 0;
    if (!sc->sc_rx_vectors)
        return 0;
    if (sender != sc->sc_ih) {
        for (vector = 1; vector < sc->sc_rx_vectors; ++vector)
            if (sender == sc->sc_rx_irqs[vector])
                break;
        if (vector == sc->sc_rx_vectors)
            return 0;
    }
    const uint32_t cause = 1U << vector;
    if (vector) {
        // The MSI-X message itself identifies this queue. Its FH bit may
        // already be clear, including on the worker's software completion.
        if (vector >= sc->sc_rx_queues || !(sc->sc_fh_mask & cause))
            return 0;
        // Shared rings still use their own software worker completion.
        if (sc->sc_rx_shared_mask & cause) {
            if (iwx_rxq(sc, vector).poll_pending)
                that->iwx_notif_intr(sc, vector);
            return 1;
        }
        that->iwx_notif_intr(sc, vector);
        if (generation == sc->sc_generation && !iwx_rxq(sc, vector).poll_pending &&
            (sc->sc_fh_mask & cause))
            IWX_WRITE(sc, IWX_CSR_MSIX_AUTOMASK_ST_AD, cause);
        return 1;
    }
    uint32_t inta_fh = IWX_READ(sc, IWX_CSR_MSIX_FH_INT_CAUSES_AD);
    if (inta_fh == 0xffffffffU || (inta_fh & 0xfffffff0U) == 0xa5a5a5a0U)
        return 0;
    inta_fh &= 1U | sc->sc_rx_shared_mask | (~0U << IWX_MAX_RX_QUEUES);
    IWX_WRITE(sc, IWX_CSR_MSIX_FH_INT_CAUSES_AD, inta_fh);
    uint32_t inta_hw = IWX_READ(sc, IWX_CSR_MSIX_HW_INT_CAUSES_AD);
    IWX_WRITE(sc, IWX_CSR_MSIX_HW_INT_CAUSES_AD, inta_hw);
    inta_hw &= sc->sc_hw_mask;
    inta_fh &= sc->sc_fh_mask;
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ &&
        (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_TOP_FATAL_ERR)) {
        sc->sc_flr_pending = 1;
        iwx_fatal_interrupt(that->getMainCommandGate(), sc, __FUNCTION__, __LINE__);
        return 1;
    }
    // Snapshot and acknowledge shared causes once. A busy worker rechecks
    // its own closed pointer before going idle, including split groups.
    for (uint32_t pending = inta_fh & sc->sc_rx_shared_mask; pending; pending &= pending - 1) {
        const unsigned q = __builtin_ctz(pending);
        if (!iwx_rxq(sc, q).poll_pending)
            that->iwx_notif_intr(sc, q);
    }
    if ((inta_fh & cause) && sc->sc_rx_queues) {
        that->iwx_notif_intr(sc, 0);
        if (generation != sc->sc_generation)
            return 1;
    }

    /* firmware chunk loaded */
    if (inta_fh & IWX_MSIX_FH_INT_CAUSES_D2S_CH0_NUM) {
        sc->sc_fw_chunk_done = 1;
        that->wakeupOn(&sc->sc_fw);
    }

    if ((inta_fh & IWX_MSIX_FH_INT_CAUSES_FH_ERR) ||
        (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ &&
         (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_SW_ERR_V2)) ||
        (sc->sc_device_family < IWX_DEVICE_FAMILY_BZ &&
         (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_SW_ERR))) {
        int i;

        that->iwx_nic_error(sc);

        /* Dump driver status (TX and RX rings) while we're here. */
        XYLog("driver status:\n");
        for (i = 0; i < IWX_MAX_QUEUES; i++) {
            struct iwx_tx_ring *ring = &sc->txq[i];
            XYLog("  tx ring %2d: qid=%-2d cur=%-3d "
                  "queued=%-3d\n",
                  i, ring->qid, ring->cur, ring->queued);
        }
        XYLog("  rx ring: cur=%d\n", sc->rxq.cur);
        XYLog("  802.11 state %s\n",
              ieee80211_state_name[sc->sc_ic.ic_state]);

        XYLogE("%s: fatal firmware error\n", DEVNAME(sc));
        iwx_fatal_interrupt(that->getMainCommandGate(), sc, __FUNCTION__, __LINE__);
        return 1;
    }

    if (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_RF_KILL) {
        that->iwx_check_rfkill(sc);
        iwx_schedule_recovery(sc, __FUNCTION__, __LINE__);
    }

    if (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_HW_ERR) {
        XYLogE("%s: hardware error, stopping device \n", DEVNAME(sc));
        iwx_fatal_interrupt(that->getMainCommandGate(), sc, __FUNCTION__, __LINE__);
        return 1;
    }

    if (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_WAKEUP)
        that->iwx_sx_wakeup();

    if (inta_hw & IWX_MSIX_HW_INT_CAUSES_REG_ALIVE) {
        if (sc->sc_rx_queues > 1 || sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
            that->iwx_publish_rx_credits(sc, 0);
        else
            IWX_WRITE(sc, IWX_RFH_Q0_FRBDCB_WIDX_TRG, 8);
    }

    /*
     * Before sending the interrupt the HW disables it to prevent
     * a nested interrupt. This is done by writing 1 to the corresponding
     * bit in the mask register. After handling the interrupt, it should be
     * re-enabled by clearing this bit. This register is defined as
     * write 1 clear (W1C) register, meaning that it's being clear
     * by writing 1 to the bit.
     */
    IWX_WRITE(sc, IWX_CSR_MSIX_AUTOMASK_ST_AD, 1 << vector);
    return 1;
}
