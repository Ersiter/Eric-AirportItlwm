// Copyright and license notices are in ItlIwxInternal.hpp.

#include "ItlIwxInternal.hpp"
#include "if_iwxapi86.h"
#include <FwData.h>
#include <crypto/sha1.h>

uint8_t ItlIwx::
iwx_lookup_cmd_ver(struct iwx_softc *sc, uint8_t grp, uint8_t cmd)
{
    const struct iwx_fw_cmd_version *entry;
    int i;

    for (i = 0; i < sc->n_cmd_versions; i++) {
        entry = &sc->cmd_versions[i];
        if (entry->group == grp && entry->cmd == cmd)
            return entry->cmd_ver;
    }

    return IWX_FW_CMD_VER_UNKNOWN;
}

uint8_t ItlIwx::
iwx_lookup_notif_ver(struct iwx_softc *sc, uint8_t grp, uint8_t cmd)
{
    const struct iwx_fw_cmd_version *entry;
    int i;

    for (i = 0; i < sc->n_cmd_versions; i++) {
        entry = &sc->cmd_versions[i];
        if (entry->group == grp && entry->cmd == cmd)
            return entry->notif_ver;
    }

    return IWX_FW_CMD_VER_UNKNOWN;
}

uint32_t ItlIwx::
iwx_lmac_id(struct iwx_softc *sc, ieee80211_channel *chan)
{
    if (!isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_CDB_SUPPORT) ||
        IEEE80211_IS_CHAN_2GHZ(chan))
        return IWX_LMAC_24G_INDEX;
    return IWX_LMAC_5G_INDEX;
}

int ItlIwx::
iwx_store_cscheme(struct iwx_softc *sc, uint8_t *data, size_t dlen)
{
    struct iwx_fw_cscheme_list *l = (struct iwx_fw_cscheme_list *)data;

    if (dlen < sizeof(*l) ||
        dlen < sizeof(l->size) + l->size * sizeof(*l->cs))
        return EINVAL;

    /* we don't actually store anything for now, always use s/w crypto */

    return 0;
}

int ItlIwx::
iwx_ctxt_info_alloc_dma(struct iwx_softc *sc,
                        const struct iwx_fw_onesect *sec, struct iwx_dma_info *dram)
{
    int err = iwx_dma_contig_alloc(sc->sc_dmat, dram, sec->fws_len, 0);
    if (err) {
        XYLog("%s: could not allocate context info DMA memory\n",
              DEVNAME(sc));
        return err;
    }

    memcpy(dram->vaddr, sec->fws_data, sec->fws_len);

    return 0;
}

void ItlIwx::
iwx_ctxt_info_free_paging(struct iwx_softc *sc)
{
    struct iwx_self_init_dram *dram = &sc->init_dram;
    int i;

    if (!dram->paging)
        return;

    /* free paging*/
    for (i = 0; i < dram->paging_cnt; i++)
        iwx_dma_contig_free(&dram->paging[i]);

    IOFree(dram->paging, dram->paging_cnt * sizeof(*dram->paging));
    dram->paging_cnt = 0;
    dram->paging = NULL;
}

int ItlIwx::
iwx_get_num_sections(const struct iwx_fw_sects *fws, int start)
{
    int i = 0;

    while (start < fws->fw_count &&
           fws->fw_sect[start].fws_devoff != IWX_CPU1_CPU2_SEPARATOR_SECTION &&
           fws->fw_sect[start].fws_devoff != IWX_PAGING_SEPARATOR_SECTION) {
        start++;
        i++;
    }

    return i;
}

int ItlIwx::
iwx_init_fw_sec(struct iwx_softc *sc, const struct iwx_fw_sects *fws,
                struct iwx_context_info_dram *ctxt_dram)
{
    struct iwx_self_init_dram *dram = &sc->init_dram;
    int i, ret, fw_cnt = 0;

    KASSERT(dram->paging == NULL, "dram->paging == NULL");

    dram->lmac_cnt = iwx_get_num_sections(fws, 0);
    /* add 1 due to separator */
    dram->umac_cnt = iwx_get_num_sections(fws, dram->lmac_cnt + 1);
    /* add 2 due to separators */
    dram->paging_cnt = iwx_get_num_sections(fws,
    dram->lmac_cnt + dram->umac_cnt + 2);
    if (dram->lmac_cnt > nitems(ctxt_dram->lmac_img) ||
        dram->umac_cnt > nitems(ctxt_dram->umac_img) ||
        dram->paging_cnt > nitems(ctxt_dram->virtual_img))
        return EINVAL;

    dram->fw = (struct iwx_dma_info *)kcalloc(dram->umac_cnt + dram->lmac_cnt, sizeof(*dram->fw));
    if (!dram->fw) {
        XYLog("%s: could not allocate memory for firmware sections\n",
        DEVNAME(sc));
        return ENOMEM;
    }
    dram->paging = (struct iwx_dma_info *)kcalloc(dram->paging_cnt, sizeof(*dram->paging));
    if (!dram->paging) {
        XYLog("%s: could not allocate memory for firmware paging\n",
        DEVNAME(sc));
        return ENOMEM;
    }

    /* initialize lmac sections */
    for (i = 0; i < dram->lmac_cnt; i++) {
        ret = iwx_ctxt_info_alloc_dma(sc, &fws->fw_sect[i],
                           &dram->fw[fw_cnt]);
        if (ret)
            return ret;
        ctxt_dram->lmac_img[i] =
            htole64(dram->fw[fw_cnt].paddr);
        DPRINTFN(3, ("%s: firmware LMAC section %d at 0x%llx size %lld\n", __func__, i,
            (unsigned long long)dram->fw[fw_cnt].paddr,
            (unsigned long long)dram->fw[fw_cnt].size));
        fw_cnt++;
    }

    /* initialize umac sections */
    for (i = 0; i < dram->umac_cnt; i++) {
        /* access FW with +1 to make up for lmac separator */
        ret = iwx_ctxt_info_alloc_dma(sc,
            &fws->fw_sect[fw_cnt + 1], &dram->fw[fw_cnt]);
        if (ret)
            return ret;
        ctxt_dram->umac_img[i] =
            htole64(dram->fw[fw_cnt].paddr);
        DPRINTFN(3, ("%s: firmware UMAC section %d at 0x%llx size %lld\n", __func__, i,
            (unsigned long long)dram->fw[fw_cnt].paddr,
            (unsigned long long)dram->fw[fw_cnt].size));
        fw_cnt++;
    }

    /*
     * Initialize paging.
     * Paging memory isn't stored in dram->fw as the umac and lmac - it is
     * stored separately.
     * This is since the timing of its release is different -
     * while fw memory can be released on alive, the paging memory can be
     * freed only when the device goes down.
     * Given that, the logic here in accessing the fw image is a bit
     * different - fw_cnt isn't changing so loop counter is added to it.
     */
    for (i = 0; i < dram->paging_cnt; i++) {
        /* access FW with +2 to make up for lmac & umac separators */
        int fw_idx = fw_cnt + i + 2;

        ret = iwx_ctxt_info_alloc_dma(sc,
            &fws->fw_sect[fw_idx], &dram->paging[i]);
        if (ret)
            return ret;

        ctxt_dram->virtual_img[i] = htole64(dram->paging[i].paddr);
        DPRINTFN(3, ("%s: firmware paging section %d at 0x%llx size %lld\n", __func__, i,
            (unsigned long long)dram->paging[i].paddr,
            (unsigned long long)dram->paging[i].size));
    }

    return 0;
}

void ItlIwx::
iwx_fw_version_str(char *buf, size_t bufsize,
                   uint32_t major, uint32_t minor, uint32_t api)
{
    /*
     * Starting with major version 35 the Linux driver prints the minor
     * version in hexadecimal.
     */
    if (major >= 35)
        snprintf(buf, bufsize, "%u.%08x.%u", major, minor, api);
    else
        snprintf(buf, bufsize, "%u.%u.%u", major, minor, api);
}

int ItlIwx::
iwx_alloc_fw_monitor_block(struct iwx_softc *sc, uint8_t max_power,
                           uint8_t min_power)
{
    struct iwx_dma_info *fw_mon = &sc->fw_mon;
    uint32_t size = 0;
    uint8_t power;
    int err = 0;

    if (fw_mon->size)
        return 0;

    for (power = max_power; power >= min_power; power--) {
        size = (1 << power);

        err = iwx_dma_contig_alloc(sc->sc_dmat, fw_mon, size, 0);
        if (err)
            continue;

        DPRINTF(("%s: allocated 0x%08x bytes for firmware monitor.\n",
                 DEVNAME(sc), size));
        break;
    }

    if (err) {
        fw_mon->size = 0;
        return err;
    }

    if (power != max_power)
        DPRINTF(("%s: Sorry - debug buffer is only %luK while you requested %luK\n",
                 DEVNAME(sc), (unsigned long)(1 << (power - 10)),
                 (unsigned long)(1 << (max_power - 10))));

    return 0;
}

int ItlIwx::
iwx_alloc_fw_monitor(struct iwx_softc *sc, uint8_t max_power)
{
    if (!max_power) {
        /* default max_power is maximum */
        max_power = 26;
    } else {
        max_power += 11;
    }

    if (max_power > 26) {
        DPRINTF(("%s: External buffer size for monitor is too big %d, "
                 "check the FW TLV\n", DEVNAME(sc), max_power));
        return 0;
    }

    if (sc->fw_mon.size)
        return 0;

    return iwx_alloc_fw_monitor_block(sc, max_power, 11);
}

int ItlIwx::
iwx_apply_debug_destination(struct iwx_softc *sc)
{
    struct iwx_fw_dbg_dest_tlv_v1 *dest_v1;
    int i, err;
    uint8_t mon_mode, size_power, base_shift, end_shift;
    uint32_t base_reg, end_reg;

    dest_v1 = sc->sc_fw.dbg_dest_tlv_v1;
    mon_mode = dest_v1->monitor_mode;
    size_power = dest_v1->size_power;
    base_reg = le32toh(dest_v1->base_reg);
    end_reg = le32toh(dest_v1->end_reg);
    base_shift = dest_v1->base_shift;
    end_shift = dest_v1->end_shift;

    DPRINTF(("%s: applying debug destination %d\n", DEVNAME(sc), mon_mode));

    if (mon_mode == EXTERNAL_MODE) {
        err = iwx_alloc_fw_monitor(sc, size_power);
        if (err)
            return err;
    }

    if (!iwx_nic_lock(sc))
        return EBUSY;

    for (i = 0; i < sc->sc_fw.n_dest_reg; i++) {
        uint32_t addr, val;
        uint8_t op;

        addr = le32toh(dest_v1->reg_ops[i].addr);
        val = le32toh(dest_v1->reg_ops[i].val);
        op = dest_v1->reg_ops[i].op;

        DPRINTF(("%s: op=%u addr=%u val=%u\n", __func__, op, addr, val));
        switch (op) {
            case CSR_ASSIGN:
                IWX_WRITE(sc, addr, val);
                break;
            case CSR_SETBIT:
                IWX_SETBITS(sc, addr, (1 << val));
                break;
            case CSR_CLEARBIT:
                IWX_CLRBITS(sc, addr, (1 << val));
                break;
            case PRPH_ASSIGN:
                iwx_write_prph(sc, addr, val);
                break;
            case PRPH_SETBIT:
                iwx_set_bits_prph(sc, addr, (1 << val));
                break;
            case PRPH_CLEARBIT:
                iwx_clear_bits_prph(sc, addr, (1 << val));
                break;
            case PRPH_BLOCKBIT:
                if (iwx_read_prph(sc, addr) & (1 << val))
                    goto monitor;
                break;
            default:
                DPRINTF(("%s: FW debug - unknown OP %d\n",
                         DEVNAME(sc), op));
                break;
        }
    }

monitor:
    if (mon_mode == EXTERNAL_MODE && sc->fw_mon.size) {
        iwx_write_prph(sc, le32toh(base_reg),
                       sc->fw_mon.paddr >> base_shift);
        iwx_write_prph(sc, end_reg,
                       (sc->fw_mon.paddr + sc->fw_mon.size - 256)
                       >> end_shift);
    }

    iwx_nic_unlock(sc);
    return 0;
}

void ItlIwx::
iwx_set_ltr(struct iwx_softc *sc)
{
    uint32_t ltr_val = IWX_CSR_LTR_LONG_VAL_AD_NO_SNOOP_REQ |
                    u32_encode_bits(IWX_CSR_LTR_LONG_VAL_AD_SCALE_USEC,
                    IWX_CSR_LTR_LONG_VAL_AD_NO_SNOOP_SCALE) |
                    u32_encode_bits(250,
                    IWX_CSR_LTR_LONG_VAL_AD_NO_SNOOP_VAL) |
                    IWX_CSR_LTR_LONG_VAL_AD_SNOOP_REQ |
                    u32_encode_bits(IWX_CSR_LTR_LONG_VAL_AD_SCALE_USEC,
                    IWX_CSR_LTR_LONG_VAL_AD_SNOOP_SCALE) |
                    u32_encode_bits(250, IWX_CSR_LTR_LONG_VAL_AD_SNOOP_VAL);

    /*
     * To workaround hardware latency issues during the boot process,
     * initialize the LTR to ~250 usec (see ltr_val above).
     * The firmware initializes this again later (to a smaller value).
     */
    if ((sc->sc_device_family == IWX_DEVICE_FAMILY_AX210 ||
         sc->sc_device_family == IWX_DEVICE_FAMILY_22000) &&
        !sc->sc_integrated) {
        IWX_WRITE(sc, IWX_CSR_LTR_LONG_VAL_AD, ltr_val);
    } else if (sc->sc_integrated &&
           sc->sc_device_family == IWX_DEVICE_FAMILY_22000) {
        if (iwx_nic_lock(sc)) {
            iwx_write_prph(sc, IWX_HPM_MAC_LTR_CSR, IWX_HPM_MAC_LRT_ENABLE_ALL);
            iwx_write_prph(sc, IWX_HPM_UMAC_LTR, ltr_val);
            iwx_nic_unlock(sc);
        }
    }
}

int ItlIwx::
iwx_ctxt_info_init(struct iwx_softc *sc, const struct iwx_fw_sects *fws)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_context_info *ctxt_info;
    struct iwx_context_info_rbd_cfg *rx_cfg;
    uint32_t control_flags = 0, rb_size;
    int err;

    ctxt_info = (struct iwx_context_info *)sc->ctxt_info_dma.vaddr;

    ctxt_info->version.version = 0;
    ctxt_info->version.mac_id =
    htole16((uint16_t)IWX_READ(sc, IWX_CSR_HW_REV));
    /* size is in DWs */
    ctxt_info->version.size = htole16(sizeof(*ctxt_info) / 4);

    rb_size = IWX_CTXT_INFO_RB_SIZE_4K;

    KASSERT(IWX_RX_QUEUE_CB_SIZE(IWX_MQ_RX_TABLE_SIZE) < 0xF, "IWX_RX_QUEUE_CB_SIZE(IWX_MQ_RX_TABLE_SIZE) < 0xF");
    control_flags = IWX_CTXT_INFO_TFD_FORMAT_LONG |
    (IWX_RX_QUEUE_CB_SIZE(IWX_MQ_RX_TABLE_SIZE) <<
     IWX_CTXT_INFO_RB_CB_SIZE_POS) |
    (rb_size << IWX_CTXT_INFO_RB_SIZE_POS);
    ctxt_info->control.control_flags = htole32(control_flags);

    /* initialize RX default queue */
    rx_cfg = &ctxt_info->rbd_cfg;
    rx_cfg->free_rbd_addr = htole64(sc->rxq.free_desc_dma.paddr);
    rx_cfg->used_rbd_addr = htole64(sc->rxq.used_desc_dma.paddr);
    rx_cfg->status_wr_ptr = htole64(sc->rxq.stat_dma.paddr);

    /* initialize TX command queue */
    ctxt_info->hcmd_cfg.cmd_queue_addr =
    htole64(sc->txq[IWX_DQA_CMD_QUEUE].desc_dma.paddr);
    ctxt_info->hcmd_cfg.cmd_queue_size =
    IWX_TFD_QUEUE_CB_SIZE(IWX_CMD_QUEUE_SIZE);

    /* allocate ucode sections in dram and set addresses */
    err = iwx_init_fw_sec(sc, fws, &ctxt_info->dram);
    if (err) {
        iwx_ctxt_info_free_fw_img(sc);
        return err;
    }

    //zxystd: I don't know if it is necessary, but it is also works without the debug info, comment it to avoid DMA memory leak
#if 0
    /* Configure debug, if exists */
    if (sc->sc_fw.dbg_dest_tlv_v1) {
        err = iwx_apply_debug_destination(sc);
        if (err) {
            iwx_ctxt_info_free_fw_img(sc);
            return err;
        }
    }
#endif

    iwx_enable_fwload_interrupt(sc);

    IWX_WRITE64(sc, IWX_CSR_CTXT_INFO_BA, sc->ctxt_info_dma.paddr);

    iwx_set_ltr(sc);

    /* kick FW self load */
    if (!iwx_nic_lock(sc)) {
        iwx_ctxt_info_free_fw_img(sc);
        return EBUSY;
    }
    iwx_write_prph(sc, IWX_UREG_CPU_INIT_RUN, 1);
    iwx_nic_unlock(sc);

    /* Context info will be released upon alive or failure to get one */

    return 0;
}

int ItlIwx::
iwx_ctxt_info_gen3_init(struct iwx_softc *sc, const struct iwx_fw_sects *fws)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_context_info_gen3 *ctxt_info_gen3;
    struct iwx_prph_scratch *prph_scratch;
    struct iwx_prph_scratch_ctrl_cfg *prph_sc_ctrl;
    uint32_t control_flags = 0;
    int err;

    /* Allocate prph scratch. */
    err = iwx_dma_contig_alloc(sc->sc_dmat, &sc->prph_scratch_dma,
                               sizeof(struct iwx_prph_scratch), 0);
    if (err) {
        XYLog("%s: could not allocate prph scratch\n", DEVNAME(sc));
        return err;
    }

    prph_scratch = (struct iwx_prph_scratch *)sc->prph_scratch_dma.vaddr;
    memset(prph_scratch, 0, sizeof(*prph_scratch));

    prph_sc_ctrl = &prph_scratch->ctrl_cfg;
    prph_sc_ctrl->version.version = 0;
    uint16_t mac_id = (uint16_t)IWX_READ(sc, IWX_CSR_HW_REV);
    if (sc->sc_be.family == IwxBE::BZ || sc->sc_be.family == IwxBE::SC) {
        mac_id = ((uint16_t)sc->sc_hw_rev & ~0xfU) | IWX_CSR_HW_REV_STEP(sc->sc_hw_rev);
        sc->sc_pcitag->setProperty("AirportItlwm-FirmwareMacId", mac_id, 32);
    }
    prph_sc_ctrl->version.mac_id = htole16(mac_id);
    prph_sc_ctrl->version.size = htole16(sizeof(*prph_scratch) / 4);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        sc->sc_pcitag->setProperty("AirportItlwm-ScratchSize",
            (uint32_t)sizeof(*prph_scratch), 32);
        sc->sc_pcitag->setProperty("AirportItlwm-ScratchDramOffset",
            (uint32_t)offsetof(struct iwx_prph_scratch, dram), 32);
    }

    control_flags = IWX_PRPH_SCRATCH_RB_SIZE_4K;
    control_flags |= IWX_PRPH_SCRATCH_MTR_MODE;
    control_flags |= (uint32_t)IWX_PRPH_MTR_FORMAT_256B & (uint32_t)IWX_PRPH_SCRATCH_MTR_FORMAT;

    /* initialize RX default queue */
    prph_sc_ctrl->rbd_cfg.free_rbd_addr =
        htole64(sc->rxq.free_desc_dma.paddr);

    prph_sc_ctrl->control.control_flags = htole32(control_flags);
    prph_sc_ctrl->step_cfg.mbx_addr_0 = 0;
    prph_sc_ctrl->step_cfg.mbx_addr_1 = 0;

    /* allocate ucode sections in dram and set addresses */
    err = iwx_init_fw_sec(sc, fws, &prph_scratch->dram);
    if (err) {
        iwx_ctxt_info_free_fw_img(sc);
        iwx_dma_contig_free(&sc->prph_scratch_dma);
        return err;
    }

    /* Allocate prph information. */
    err = iwx_dma_contig_alloc(sc->sc_dmat, &sc->prph_info_dma,
                               PAGE_SIZE, 0);
    if (err) {
        XYLog("%s: could not allocate prph information\n", DEVNAME(sc));
        goto fail0;
    }

    ctxt_info_gen3 = (struct iwx_context_info_gen3 *)sc->ctxt_info_dma.vaddr;
    memset(ctxt_info_gen3, 0, sizeof(*ctxt_info_gen3));

    ctxt_info_gen3->prph_info_base_addr =
        htole64(sc->prph_info_dma.paddr);
    ctxt_info_gen3->prph_scratch_base_addr =
        htole64(sc->prph_scratch_dma.paddr);
    ctxt_info_gen3->prph_scratch_size =
        htole32(sizeof(*prph_scratch));
    ctxt_info_gen3->cr_head_idx_arr_base_addr =
        htole64(sc->rxq.stat_dma.paddr);
    ctxt_info_gen3->tr_tail_idx_arr_base_addr =
        htole64((uint8_t *)sc->prph_info_dma.paddr + PAGE_SIZE / 2);
    ctxt_info_gen3->cr_tail_idx_arr_base_addr =
        htole64((uint8_t *)sc->prph_info_dma.paddr + 3 * PAGE_SIZE / 4);
    ctxt_info_gen3->mtr_base_addr =
        htole64(sc->txq[IWX_DQA_CMD_QUEUE].desc_dma.paddr);
    ctxt_info_gen3->mcr_base_addr =
        htole64(sc->rxq.used_desc_dma.paddr);
    ctxt_info_gen3->mtr_size =
        htole16(IWX_TFD_QUEUE_CB_SIZE(IWX_CMD_QUEUE_SIZE_GEN3));
    ctxt_info_gen3->mcr_size =
        htole16(IWX_RX_QUEUE_CB_SIZE(sc->rxq.count));
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        sc->sc_pcitag->setProperty("AirportItlwm-ContextInfoSize",
            (uint32_t)sizeof(*ctxt_info_gen3), 32);

    /* Allocate IML. */
    err = iwx_dma_contig_alloc(sc->sc_dmat, &sc->iml_dma,
                               sc->sc_iml_len, 0);
    if (err) {
        XYLog("%s: could not allocate IML\n", DEVNAME(sc));
        goto fail1;
    }

    memcpy(sc->iml_dma.vaddr, sc->sc_iml, sc->sc_iml_len);

    iwx_enable_fwload_interrupt(sc);

    /* kick FW self load */
    IWX_WRITE64(sc, IWX_CSR_CTXT_INFO_ADDR,
            sc->ctxt_info_dma.paddr);
    IWX_WRITE64(sc, IWX_CSR_IML_DATA_ADDR,
            sc->iml_dma.paddr);
    IWX_WRITE(sc, IWX_CSR_IML_SIZE_ADDR, sc->sc_iml_len);
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
        sc->sc_pcitag->setProperty("AirportItlwm-ImlSize", sc->sc_iml_len, 32);

    IWX_SETBITS(sc, IWX_CSR_CTXT_INFO_BOOT_CTRL,
            IWX_CSR_AUTO_FUNC_BOOT_ENA);

    iwx_set_ltr(sc);

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        IWX_WRITE(sc, IWX_CSR_FUNC_SCRATCH, IWX_CSR_FUNC_SCRATCH_INIT_VALUE);
        IWX_SETBITS(sc, IWX_CSR_GP_CNTRL, IWX_CSR_GP_CNTRL_REG_FLAG_ROM_START);
    } else {
        if (!iwx_nic_lock(sc))
            return EBUSY;
        iwx_write_umac_prph(sc, IWX_UREG_CPU_INIT_RUN, 1);
        iwx_nic_unlock(sc);
    }

    return 0;

fail1:
    iwx_dma_contig_free(&sc->iml_dma);
fail0:
    iwx_ctxt_info_free_fw_img(sc);
    iwx_dma_contig_free(&sc->prph_info_dma);
    iwx_dma_contig_free(&sc->prph_scratch_dma);
    return err;
}

void ItlIwx::
iwx_force_power_gating(struct iwx_softc *sc)
{
   iwx_set_bits_prph(sc, IWX_HPM_HIPM_GEN_CFG,
       IWX_HPM_HIPM_GEN_CFG_CR_FORCE_ACTIVE);
   DELAY(20);
   iwx_set_bits_prph(sc, IWX_HPM_HIPM_GEN_CFG,
       IWX_HPM_HIPM_GEN_CFG_CR_PG_EN |
       IWX_HPM_HIPM_GEN_CFG_CR_SLP_EN);
   DELAY(20);
   iwx_clear_bits_prph(sc, IWX_HPM_HIPM_GEN_CFG,
       IWX_HPM_HIPM_GEN_CFG_CR_FORCE_ACTIVE);
}

void ItlIwx::
iwx_clear_persistence_bit(struct iwx_softc *sc)
{
    uint32_t hpm, wprot;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        return;

    wprot = IWX_PREG_PRPH_WPROT_22000;
    hpm = iwx_read_prph_unlocked(sc, IWX_HPM_DEBUG);
    if (hpm != 0xa5a5a5a0 && (hpm & IWX_PERSISTENCE_BIT)) {
        uint32_t wprot_val = iwx_read_prph_unlocked(sc, wprot);

        if (wprot_val & IWX_PREG_WFPM_ACCESS) {
            XYLogE("Error, can not clear persistence bit\n");
            return;
        }
        iwx_write_prph_unlocked(sc, IWX_HPM_DEBUG,
                                hpm & ~IWX_PERSISTENCE_BIT);
    }
}

void ItlIwx::
iwx_ctxt_info_free_fw_img(struct iwx_softc *sc)
{
    struct iwx_self_init_dram *dram = &sc->init_dram;
    int i;

    if (!dram->fw)
        return;

    for (i = 0; i < dram->lmac_cnt + dram->umac_cnt; i++)
        iwx_dma_contig_free(&dram->fw[i]);

    IOFree(dram->fw,
        (dram->lmac_cnt + dram->umac_cnt) * sizeof(*dram->fw));
    dram->lmac_cnt = 0;
    dram->umac_cnt = 0;
    dram->fw = NULL;
}

int ItlIwx::
iwx_firmware_store_section(struct iwx_softc *sc, enum iwx_ucode_type type,
                           uint8_t *data, size_t dlen)
{
    struct iwx_fw_sects *fws;
    struct iwx_fw_onesect *fwone;

    if (type >= IWX_UCODE_TYPE_MAX)
        return EINVAL;
    if (dlen < sizeof(uint32_t))
        return EINVAL;

    fws = &sc->sc_fw.fw_sects[type];
    DPRINTFN(3, ("%s: ucode type %d section %d\n", DEVNAME(sc), type, fws->fw_count));
    if (fws->fw_count >= IWX_UCODE_SECT_MAX)
        return EINVAL;

    fwone = &fws->fw_sect[fws->fw_count];

    /* first 32bit are device load offset */
    memcpy(&fwone->fws_devoff, data, sizeof(uint32_t));

    /* rest is data */
    fwone->fws_data = data + sizeof(uint32_t);
    fwone->fws_len = dlen - sizeof(uint32_t);

    fws->fw_count++;
    fws->fw_totlen += fwone->fws_len;

    return 0;
}

#define IWX_DEFAULT_SCAN_CHANNELS    40
/* Newer firmware might support more channels. Raise this value if needed. */
#define IWX_MAX_SCAN_CHANNELS        256 /* as of 8265-34 firmware image */
#define IWX_STATION_COUNT_MAX        16

struct iwx_tlv_calib_data {
    uint32_t ucode_type;
    struct iwx_tlv_calib_ctrl calib;
} __packed;

int ItlIwx::
iwx_set_default_calib(struct iwx_softc *sc, const void *data)
{
    const struct iwx_tlv_calib_data *def_calib = (const struct iwx_tlv_calib_data *)data;
    uint32_t ucode_type = le32toh(def_calib->ucode_type);

    if (ucode_type >= IWX_UCODE_TYPE_MAX)
        return EINVAL;

    sc->sc_default_calib[ucode_type].flow_trigger =
    def_calib->calib.flow_trigger;
    sc->sc_default_calib[ucode_type].event_trigger =
    def_calib->calib.event_trigger;

    return 0;
}

void ItlIwx::
iwx_fw_info_free(struct iwx_fw_info *fw)
{
    iwx_pnvm_free(fw);
    ::free(fw->fw_rawdata);
    memset(fw, 0, sizeof(*fw));
}

void ItlIwx::
iwx_pnvm_free(struct iwx_fw_info *fw)
{
    if (fw->pnvm_rawdata) {
        ::free(fw->pnvm_rawdata);
        fw->pnvm_rawdata = NULL;
        fw->pnvm_rawsize = 0;
    }
}

void ItlIwx::
iwx_free_pnvm_dma(struct iwx_pnvm_dma &dma)
{
    for (int i = 0; i < dma.count; i++)
        iwx_dma_contig_free(&dma.segments[i]);
    dma.count = 0;
    iwx_dma_contig_free(&dma.image);
}

#define IWX_FW_ADDR_CACHE_CONTROL 0xC0000000


bool iwx_is_ma(const struct iwx_softc *sc)
{
    return CSR_HW_REV_TYPE(sc->sc_hw_rev) == IWL_CFG_MAC_TYPE_MA;
}

int ItlIwx::
iwx_read_firmware(struct iwx_softc *sc)
{
    if (sc->sc_be.family == IwxBE::None)
        return iwx_read_firmware_file(sc);
    if (sc->sc_fw.fw_status == IWX_FW_STATUS_DONE)
        return 0;
    if (sc->sc_fw.fw_status == IWX_FW_STATUS_INPROGRESS)
        return EBUSY;
    /* Clear only when a new load actually starts, not on DONE/INPROGRESS reentry. */
    if (sc->sc_be.family == IwxBE::BZ)
        sc->sc_pcitag->removeProperty("AirportItlwm-BZCoreLoaded");
    if (sc->sc_be.family == IwxBE::SC)
        sc->sc_pcitag->removeProperty("AirportItlwm-FWCoreLoaded");

    unsigned mac = CSR_HW_REV_TYPE(sc->sc_hw_rev);
    unsigned step = IWX_CSR_HW_REV_STEP(sc->sc_hw_rev);
    const bool bz = sc->sc_be.family == IwxBE::BZ;
    const auto validRF = [](uint32_t id) {
        return id != 0xffffffffU && id != 0xa5a5a5a0U && CSR_HW_RFID_TYPE(id);
    };
    if (bz || (sc->sc_be.family == IwxBE::SC && !validRF(sc->sc_hw_rf_id))) {
        sc->sc_pcitag->setProperty("AirportItlwm-BEProbe", "nic-lock");
        if (!iwx_nic_lock(sc))
            return EBUSY;
        if (!bz) {
            // SC blank OTP: wait for CNVR_TOP before accessing CRF registers.
            uint32_t req = iwx_read_umac_prph(sc, IWX_WFPM_RSRCS_4PHS_REQ_STTS);
            if (!(req & IWX_RSRC_CNVR_TOP)) {
                iwx_nic_unlock(sc);
                return EIO;
            }
            int tries;
            for (tries = 0; tries < 5000; ++tries) {
                if (iwx_read_umac_prph(sc, IWX_WFPM_RSRCS_4PHS_ACK_STTS) & IWX_RSRC_CNVR_TOP)
                    break;
                DELAY(10);
            }
            if (tries == 5000) {
                iwx_nic_unlock(sc);
                return ETIMEDOUT;
            }
        }
        uint32_t control = iwx_read_umac_prph(sc, IWX_WFPM_CTRL_REG);
        iwx_write_umac_prph(sc, IWX_WFPM_CTRL_REG,
            control | IWX_WFPM_AUX_CTL_AUX_IF_MAC_OWNER_MSK);
        uint32_t cnvi = iwx_read_prph(sc, IWX_CNVI_AUX_MISC_CHIP);
        if (bz)
            step = IwxBE::bzStep(mac, cnvi);
        uint32_t hw_rf_id = IWX_READ(sc, IWX_CSR_HW_RF_ID);
        if (validRF(hw_rf_id))
            sc->sc_hw_rf_id = hw_rf_id;
        if (!validRF(sc->sc_hw_rf_id)) {
            uint32_t crf = iwx_read_prph(sc, IWX_SD_REG_VER_GEN2);
            uint32_t otp = iwx_read_umac_prph(sc, IWX_WFPM_OTP_CFG1_ADDR);
            sc->sc_hw_rf_id = IwxBE::mappedRF(crf, cnvi, otp);
            sc->sc_pcitag->setProperty("AirportItlwm-BECRF", crf, 32);
            sc->sc_pcitag->setProperty("AirportItlwm-BEOTP", otp, 32);
        }
        sc->sc_pcitag->setProperty("AirportItlwm-BECNVI", cnvi, 32);
        sc->sc_pcitag->setProperty("AirportItlwm-BERFID", sc->sc_hw_rf_id, 32);
        iwx_nic_unlock(sc);
        if (step > 3)
            return ENOTSUP;
        sc->sc_hw_rev = (sc->sc_hw_rev & ~0xc) | (step << 2);
    }
    if (!IwxBE::makePrefix(sc->sc_be, mac, step, sc->sc_hw_rf_id)) {
        XYLogE("BE unsupported MAC/RF: rev=0x%x rfid=0x%x\n", sc->sc_hw_rev, sc->sc_hw_rf_id);
        return ENOTSUP;
    }
    // Apply radio capabilities after the final RF ID is available.
    const unsigned radio = CSR_HW_RFID_TYPE(sc->sc_hw_rf_id);
    const uint16_t subdevice = sc->sc_hw_id & 0xffff;
    const bool wh = radio == IWL_CFG_RF_TYPE_WH;
    const bool hr = radio == IWL_CFG_RF_TYPE_HR1 || radio == IWL_CFG_RF_TYPE_HR2;
    sc->sc_uhb_supported = !hr;
    sc->sc_tx_with_siso_diversity = radio == IWL_CFG_RF_TYPE_HR1;
    sc->sc_eht_supported = radio == IWL_CFG_RF_TYPE_FM ||
        (wh && subdevice != 0x0514 && subdevice != 0x4514);
    sc->sc_uhb_320_supported = sc->sc_eht_supported &&
        !(wh && (IWL_SUBDEVICE_NO_160(subdevice) || subdevice == 0x1735 || subdevice == 0x1736));
    sc->sc_pcitag->setProperty("AirportItlwm-EHTSupported", sc->sc_eht_supported, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-UHB320Supported", sc->sc_uhb_320_supported, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwarePrefix", sc->sc_be.prefix);
    sc->sc_pcitag->setProperty("AirportItlwm-FirmwareAPILimit", sc->sc_be.max_api, 32);
    int err = ENOENT;
    sc->sc_pcitag->setProperty("AirportItlwmLibFwState", "pending");
    for (unsigned index = 0; IwxBE::candidate(sc->sc_be, index); ++index) {
        sc->sc_fwname = sc->sc_be.firmware;
        XYLogE("BE firmware candidate %s PNVM %s\n", sc->sc_fwname,
            sc->sc_be.pnvm[0] ? sc->sc_be.pnvm : "embedded");
        const bool havePnvm = sc->sc_be.pnvm[0] == '\0' ||
            getFWDescByName(sc->sc_be.pnvm) != NULL;
        if (getFWDescByName(sc->sc_fwname) == NULL || !havePnvm) {
            XYLog("BE candidate resource pair unavailable\n");
            sc->sc_pcitag->setProperty("AirportItlwmLibFwState", "missing-resource");
            continue;
        }
        err = iwx_read_firmware_file(sc);
        if (err == ENOMEM || err == EBUSY)
            return err;
        if (!err && (sc->sc_fw_api != sc->sc_be.selected_api ||
            !IwxBE::compatible(sc->sc_fw_api,
                iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_MLD_API_SUPPORT),
                [this, sc](unsigned group, unsigned cmd) { return iwx_lookup_cmd_ver(sc, group, cmd); },
                sc->sc_be.family))) {
            XYLog("BE firmware API/command ABI rejected: %s api %u expected %u\n",
                sc->sc_fwname, sc->sc_fw_api, sc->sc_be.selected_api);
            const char *state = "abi-reject";
            if (sc->sc_fw_api != sc->sc_be.selected_api)
                state = "api-mismatch";
            else if (sc->sc_be.family == IwxBE::SC &&
                    iwx_lookup_cmd_ver(sc, IWX_MAC_CONF_GROUP,
                        IWX_MLD_LINK_CONFIG_CMD) != (sc->sc_fw_api == 100 ? 7 : 8))
                state = "unsupported-link-version";
            sc->sc_pcitag->setProperty("AirportItlwmLibFwState", state);
            iwx_fw_info_free(&sc->sc_fw);
            err = ENOTSUP;
        }
        if (!err) {
            sc->sc_pcitag->setProperty("AirportItlwm-FirmwareAPI", sc->sc_fw_api, 32);
            if (sc->sc_be.family == IwxBE::BZ)
                sc->sc_pcitag->setProperty("AirportItlwm-BZCoreLoaded", sc->sc_fw_api, 32);
            else if (sc->sc_be.family == IwxBE::SC)
                sc->sc_pcitag->setProperty("AirportItlwm-FWCoreLoaded", sc->sc_fw_api, 32);
            if (sc->sc_fw_api >= 102)
                sc->sc_pcitag->setProperty("AirportItlwm-CoreFeatureSet", "sta-mld-awdl-sap");
            sc->sc_pcitag->setProperty("AirportItlwm-PNVMName",
                sc->sc_be.pnvm[0] ? sc->sc_be.pnvm : "embedded");
            sc->sc_pcitag->setProperty("AirportItlwm-FirmwareCandidateIndex", index, 32);
            sc->sc_pcitag->setProperty("AirportItlwmLibFwState", "loaded");
            return 0;
        }
    }
    if (err) {
        uint32_t api_limit = sc->sc_be.max_api ? sc->sc_be.max_api : 92;
        if (err == ENOENT) {
            XYLogE("BE firmware: no usable %s image and calibration (api limit %u)\n",
                sc->sc_be.prefix, api_limit);
            if (sc->sc_be.family == IwxBE::BZ)
                err = ENOTSUP;
        } else {
            XYLogE("BE firmware: %s load/parse/ABI failed: err=%d (api limit %u)\n",
                sc->sc_be.prefix, err, api_limit);
        }
    }
    return err;
}

int ItlIwx::
iwx_read_firmware_file(struct iwx_softc *sc)
{
    struct iwx_fw_info *fw = &sc->sc_fw;
    struct iwx_tlv_ucode_header *uhdr;
    bool haveEmbeddedPnvm = false;
    struct iwx_ucode_tlv tlv;
    uint32_t tlv_type = 0;
    uint8_t *data;
    int err = 0;
    size_t len;

    if (fw->fw_status == IWX_FW_STATUS_DONE)
        return 0;

    if (fw->fw_status == IWX_FW_STATUS_INPROGRESS)
        return EBUSY;
    if (fw->fw_rawdata)
        iwx_fw_info_free(fw);
    fw->fw_status = IWX_FW_STATUS_INPROGRESS;

    err = loadFirmwareImage(sc->sc_fwname, fw->fw_rawdata, fw->fw_rawsize);
    if (err)
        goto out;

    sc->sc_capaflags = 0;
    sc->sc_capa_n_scan_channels = IWX_DEFAULT_SCAN_CHANNELS;
    memset(sc->sc_enabled_capa, 0, sizeof(sc->sc_enabled_capa));
    memset(sc->sc_ucode_api, 0, sizeof(sc->sc_ucode_api));
    sc->n_cmd_versions = 0;
    sc->sc_fw_api = 0;
    sc->sc_iml_len = 0;
    memcpy(sc->sc_fw_mcc, "ZZ", sizeof(sc->sc_fw_mcc));
    sc->sc_fw_mcc_int = htole16(0x5a5a);

    uhdr = (struct iwx_tlv_ucode_header *)fw->fw_rawdata;
    if (fw->fw_rawsize < sizeof(*uhdr) || *(uint32_t *)fw->fw_rawdata != 0
        || le32toh(uhdr->magic) != IWX_TLV_UCODE_MAGIC) {
        XYLogE("%s: invalid firmware %s\n",
              DEVNAME(sc), sc->sc_fwname);
        err = EINVAL;
        goto out;
    }

    iwx_fw_version_str(sc->sc_fwver, sizeof(sc->sc_fwver),
             IWX_UCODE_MAJOR(le32toh(uhdr->ver)),
             IWX_UCODE_MINOR(le32toh(uhdr->ver)),
             IWX_UCODE_API(le32toh(uhdr->ver)));
    data = uhdr->data;
    len = fw->fw_rawsize - sizeof(*uhdr);

    XYLog("parsing firmware %s\n", sc->sc_fwname);
    while (len >= sizeof(tlv)) {
        size_t tlv_len;
        void *tlv_data;

        memcpy(&tlv, data, sizeof(tlv));
        tlv_len = le32toh(tlv.length);
        tlv_type = le32toh(tlv.type);

        len -= sizeof(tlv);
        data += sizeof(tlv);
        tlv_data = data;

        if (len < tlv_len) {
            XYLog("%s: firmware too short: %zu bytes\n",
                  DEVNAME(sc), len);
            err = EINVAL;
            goto parse_out;
        }

        switch (tlv_type) {
            case IWX_UCODE_TLV_PNVM_DATA:
                if (haveEmbeddedPnvm || tlv_len < sizeof(struct iwx_ucode_tlv)) {
                    err = EINVAL;
                    goto parse_out;
                }
                haveEmbeddedPnvm = true;
                break;
            case IWX_UCODE_TLV_PROBE_MAX_LEN:
                if (tlv_len < sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_capa_max_probe_len
                = le32toh(*(uint32_t *)tlv_data);
                if (sc->sc_capa_max_probe_len >
                    IWX_SCAN_OFFLOAD_PROBE_REQ_SIZE) {
                    err = EINVAL;
                    goto parse_out;
                }
                break;
            case IWX_UCODE_TLV_PAN:
                if (tlv_len) {
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_capaflags |= IWX_UCODE_TLV_FLAGS_PAN;
                break;
            case IWX_UCODE_TLV_FLAGS:
                if (tlv_len < sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                /*
                 * Apparently there can be many flags, but Linux driver
                 * parses only the first one, and so do we.
                 *
                 * XXX: why does this override IWX_UCODE_TLV_PAN?
                 * Intentional or a bug?  Observations from
                 * current firmware file:
                 *  1) TLV_PAN is parsed first
                 *  2) TLV_FLAGS contains TLV_FLAGS_PAN
                 * ==> this resets TLV_PAN to itself... hnnnk
                 */
                sc->sc_capaflags = le32toh(*(uint32_t *)tlv_data);
                break;
            case IWX_UCODE_TLV_CSCHEME:
                err = iwx_store_cscheme(sc, (uint8_t *)tlv_data, tlv_len);
                if (err)
                    goto parse_out;
                break;
            case IWX_UCODE_TLV_NUM_OF_CPU: {
                uint32_t num_cpu;
                if (tlv_len != sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                num_cpu = le32toh(*(uint32_t *)tlv_data);
                if (num_cpu < 1 || num_cpu > 2) {
                    err = EINVAL;
                    goto parse_out;
                }
                break;
            }
            case IWX_UCODE_TLV_SEC_RT:
                err = iwx_firmware_store_section(sc,
                                                 IWX_UCODE_TYPE_REGULAR, (uint8_t *)tlv_data, tlv_len);
                if (err)
                    goto parse_out;
                break;
            case IWX_UCODE_TLV_SEC_INIT:
                err = iwx_firmware_store_section(sc,
                                                 IWX_UCODE_TYPE_INIT, (uint8_t *)tlv_data, tlv_len);
                if (err)
                    goto parse_out;
                break;
            case IWX_UCODE_TLV_SEC_WOWLAN:
                err = iwx_firmware_store_section(sc,
                                                 IWX_UCODE_TYPE_WOW, (uint8_t *)tlv_data, tlv_len);
                if (err)
                    goto parse_out;
                break;
            case IWX_UCODE_TLV_DEF_CALIB:
                if (tlv_len != sizeof(struct iwx_tlv_calib_data)) {
                    err = EINVAL;
                    goto parse_out;
                }
                err = iwx_set_default_calib(sc, tlv_data);
                if (err)
                    goto parse_out;
                break;
            case IWX_UCODE_TLV_PHY_SKU:
                if (tlv_len != sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_fw_phy_config = le32toh(*(uint32_t *)tlv_data);
                break;

            case IWX_UCODE_TLV_API_CHANGES_SET: {
                struct iwx_ucode_api *api;
                int idx, i;
                if (tlv_len != sizeof(*api)) {
                    err = EINVAL;
                    goto parse_out;
                }
                api = (struct iwx_ucode_api *)tlv_data;
                idx = le32toh(api->api_index);
                if (idx >= howmany(IWX_NUM_UCODE_TLV_API, 32)) {
                    break;
                }
                for (i = 0; i < 32; i++) {
                    if ((le32toh(api->api_flags) & (1 << i)) == 0)
                        continue;
                    setbit(sc->sc_ucode_api, i + (32 * idx));
                }
                break;
            }

            case IWX_UCODE_TLV_ENABLED_CAPABILITIES: {
                struct iwx_ucode_capa *capa;
                int idx, i;
                if (tlv_len != sizeof(*capa)) {
                    err = EINVAL;
                    goto parse_out;
                }
                capa = (struct iwx_ucode_capa *)tlv_data;
                idx = le32toh(capa->api_index);
                if (idx >= howmany(IWX_NUM_UCODE_TLV_CAPA, 32)) {
                    break;
                }
                for (i = 0; i < 32; i++) {
                    if ((le32toh(capa->api_capa) & (1 << i)) == 0)
                        continue;
                    setbit(sc->sc_enabled_capa, i + (32 * idx));
                }
                break;
            }

            case IWX_UCODE_TLV_SDIO_ADMA_ADDR:
            case IWX_UCODE_TLV_FW_GSCAN_CAPA:
                /* ignore, not used by current driver */
                break;

            case IWX_UCODE_TLV_SEC_RT_USNIFFER:
                err = iwx_firmware_store_section(sc,
                                                 IWX_UCODE_TYPE_REGULAR_USNIFFER, (uint8_t *)tlv_data,
                                                 tlv_len);
                if (err)
                    goto parse_out;
                break;

            case IWX_UCODE_TLV_PAGING:
                if (tlv_len != sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                break;

            case IWX_UCODE_TLV_N_SCAN_CHANNELS:
                if (tlv_len != sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_capa_n_scan_channels =
                le32toh(*(uint32_t *)tlv_data);
                if (sc->sc_capa_n_scan_channels > IWX_MAX_SCAN_CHANNELS) {
                    err = ERANGE;
                    goto parse_out;
                }
                break;

            case IWX_UCODE_TLV_FW_VERSION:
                if (tlv_len != sizeof(uint32_t) * 3) {
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_fw_api = le32toh(((uint32_t *)tlv_data)[0]);
                iwx_fw_version_str(sc->sc_fwver, sizeof(sc->sc_fwver),
                         sc->sc_fw_api,
                         le32toh(((uint32_t *)tlv_data)[1]),
                         le32toh(((uint32_t *)tlv_data)[2]));
                break;

            case IWX_UCODE_TLV_FW_DBG_DEST: {
                struct iwx_fw_dbg_dest_tlv_v1 *dest_v1 = NULL;

                fw->dbg_dest_ver = (uint8_t *)tlv_data;
                if (*fw->dbg_dest_ver != 0) {
                    err = EINVAL;
                    goto parse_out;
                }

                if (fw->dbg_dest_tlv_init)
                    break;
                fw->dbg_dest_tlv_init = true;

                dest_v1 = (struct iwx_fw_dbg_dest_tlv_v1 *)tlv_data;
                fw->dbg_dest_tlv_v1 = dest_v1;
                fw->n_dest_reg = tlv_len -
                offsetof(struct iwx_fw_dbg_dest_tlv_v1, reg_ops);
                fw->n_dest_reg /= sizeof(dest_v1->reg_ops[0]);
                DPRINTF(("%s: found debug dest; n_dest_reg=%d\n", __func__, fw->n_dest_reg));
                break;
            }

            case IWX_UCODE_TLV_FW_DBG_CONF: {
                struct iwx_fw_dbg_conf_tlv *conf = (struct iwx_fw_dbg_conf_tlv *)tlv_data;

                if (!fw->dbg_dest_tlv_init ||
                    conf->id >= nitems(fw->dbg_conf_tlv) ||
                    fw->dbg_conf_tlv[conf->id] != NULL)
                    break;

                DPRINTF(("Found debug configuration: %d\n", conf->id));
                fw->dbg_conf_tlv[conf->id] = conf;
                fw->dbg_conf_tlv_len[conf->id] = tlv_len;
                break;
            }

            case IWX_UCODE_TLV_UMAC_DEBUG_ADDRS: {
                struct iwx_umac_debug_addrs *dbg_ptrs =
                (struct iwx_umac_debug_addrs *)tlv_data;

                if (tlv_len != sizeof(*dbg_ptrs)) {
                    err = EINVAL;
                    goto parse_out;
                }
                if (sc->sc_device_family < IWX_DEVICE_FAMILY_22000)
                    break;
                sc->sc_uc.uc_umac_error_event_table =
                le32toh(dbg_ptrs->error_info_addr) &
                ~IWX_FW_ADDR_CACHE_CONTROL;
                sc->sc_uc.error_event_table_tlv_status |=
                IWX_ERROR_EVENT_TABLE_UMAC;
                break;
            }

            case IWX_UCODE_TLV_LMAC_DEBUG_ADDRS: {
                struct iwx_lmac_debug_addrs *dbg_ptrs =
                (struct iwx_lmac_debug_addrs *)tlv_data;

                if (tlv_len != sizeof(*dbg_ptrs)) {
                    err = EINVAL;
                    goto parse_out;
                }
                if (sc->sc_device_family < IWX_DEVICE_FAMILY_22000)
                    break;
                sc->sc_uc.uc_lmac_error_event_table[0] =
                le32toh(dbg_ptrs->error_event_table_ptr) &
                ~IWX_FW_ADDR_CACHE_CONTROL;
                sc->sc_uc.error_event_table_tlv_status |=
                IWX_ERROR_EVENT_TABLE_LMAC1;
                break;
            }

            case IWX_UCODE_TLV_FW_MEM_SEG:
                break;

            case IWX_UCODE_TLV_IML:
                if (sizeof(sc->sc_iml) < tlv_len) {
                    XYLog("IML max len mismatch. len1: %zu len2: %zu\n", sizeof(sc->sc_iml), tlv_len);
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_iml_len = (uint32_t)tlv_len;
                memcpy(sc->sc_iml, tlv_data, sc->sc_iml_len);
                break;

            case IWX_UCODE_TLV_CMD_VERSIONS:
                if (tlv_len % sizeof(struct iwx_fw_cmd_version)) {
                    tlv_len /= sizeof(struct iwx_fw_cmd_version);
                    tlv_len *= sizeof(struct iwx_fw_cmd_version);
                }
                if (sc->n_cmd_versions != 0) {
                    err = EINVAL;
                    goto parse_out;
                }
                if (tlv_len > sizeof(sc->cmd_versions)) {
                    err = EINVAL;
                    goto parse_out;
                }
                memcpy(&sc->cmd_versions[0], tlv_data, tlv_len);
                sc->n_cmd_versions = tlv_len / sizeof(struct iwx_fw_cmd_version);
                break;

            case IWX_UCODE_TLV_FW_RECOVERY_INFO:
                break;

            case IWX_UCODE_TLV_FW_FSEQ_VERSION: {
                struct sfseq_ver {
                    uint8_t version[32];
                    uint8_t sha1[20];
                };
                sfseq_ver *seq_ver = (sfseq_ver *)tlv_data;
                if (tlv_len != sizeof(struct sfseq_ver)) {
                    err = EINVAL;
                    goto parse_out;
                }
                XYLog("TLV_FW_FSEQ_VERSION: %s\n", seq_ver->version);
            }
                break;

            case IWX_UCODE_PHY_INTEGRATION_VERSION:
                break;
            case IWX_UCODE_TLV_FW_NUM_STATIONS:
                if (tlv_len != sizeof(uint32_t)) {
                    err = EINVAL;
                    goto parse_out;
                }
                sc->sc_capa_num_stations = le32toh(*(uint32_t *)tlv_data);
                if (sc->sc_capa_num_stations > IWX_STATION_COUNT_MAX) {
                    XYLogE("%d is an invalid number of station\n",
                          sc->sc_capa_num_stations);
                    err = EINVAL;
                    goto parse_out;
                }
                break;

                /* undocumented TLVs found in iwx-cc-a0-48 image */
            case 58:
            case 0x1000003:
            case 0x1000004:
                break;

                /* undocumented TLVs found in iwx-cc-a0-48 image */
            case 0x1000000:
            case 0x1000002:
            case IWX_UCODE_TLV_TYPE_DEBUG_INFO:
            case IWX_UCODE_TLV_TYPE_BUFFER_ALLOCATION:
            case IWX_UCODE_TLV_TYPE_HCMD:
            case IWX_UCODE_TLV_TYPE_REGIONS:
            case IWX_UCODE_TLV_TYPE_TRIGGERS:
            case IWX_UCODE_TLV_TYPE_CONF_SET:
                break;

                /* undocumented TLV found in iwx-cc-a0-67 image */
            case 0x100000b:
                break;

            default:
                //            err = EINVAL;
                //            goto parse_out;
                XYLog("%s unhandle section type= %d\n", __FUNCTION__, tlv_type);
                break;
        }

        /*
         * Check for size_t overflow and ignore missing padding at
         * end of firmware file.
         */
        if (roundup(tlv_len, 4) > len)
            break;

        len -= roundup(tlv_len, 4);
        data += roundup(tlv_len, 4);
    }

parse_out:
    if (!err && sc->sc_be.family != IwxBE::None && !sc->sc_be.pnvm[0] && !haveEmbeddedPnvm)
        err = ENOENT;
    if (!err && iwx_is_ma(sc) && (sc->sc_fw_api != 89 ||
        !iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_MLD_API_SUPPORT) ||
        iwx_lookup_cmd_ver(sc, IWX_LONG_GROUP, IWX_SCAN_REQ_UMAC) != 17))
        err = ENOTSUP;
    // Reject an incomplete candidate before it becomes the cached boot image.
    if (!err && (!fw->fw_sects[IWX_UCODE_TYPE_REGULAR].fw_count ||
        (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 && !sc->sc_iml_len)))
        err = EINVAL;
    if (err) {
        XYLogE("%s: firmware parse error %d, "
              "section type %d\n", DEVNAME(sc), err, tlv_type);
    }

out:
    if (err) {
        sc->sc_iml_len = 0;
        iwx_fw_info_free(fw);
    } else
        fw->fw_status = IWX_FW_STATUS_DONE;
    if (!err && sc->sc_device_family < IWX_DEVICE_FAMILY_BZ &&
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_MULTI_QUEUE_RX_SUPPORT))
        sc->sc_ic.ic_caps |= IEEE80211_C_GCMP_256;
    wakeupOn(&sc->sc_fw);


    return err;
}

struct iwx_pnvm_sku_package {
    uint8_t rev;
    uint32_t total_size;
    uint8_t n_skus;
    uint32_t reserved[2];
} __packed;

static_assert(sizeof(iwx_pnvm_sku_package) == 14, "Intel UEFI SKU package header");

static int
iwx_uefi_read_table(bool reduced, void *&buffer, size_t &len)
{
    IORegistryEntry *options = IORegistryEntry::fromPath("IODeviceTree:/options");
    if (!options)
        return ENOENT;
    OSObject *object = options->copyProperty(reduced ?
        "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlanReducedPower" :
        "92DAAF2F-C02B-455B-B2EC-F5A3594F4AEA:UefiCnvWlanOemSignedPnvm");
    options->release();
    if (!object)
        return ENOENT;

    OSData *package = OSDynamicCast(OSData, object);
    int err = ENOENT;
    if (package && package->getLength() > sizeof(iwx_pnvm_sku_package)) {
        // The packed header leaves TLVs unaligned. Keep an aligned, owned copy.
        len = package->getLength() - sizeof(iwx_pnvm_sku_package);
        buffer = malloc(len, 0, 0);
        if (buffer)
            memcpy(buffer, package->getBytesNoCopy(sizeof(iwx_pnvm_sku_package), len), len);
        err = buffer ? 0 : ENOMEM;
    }
    object->release();
    return err;
}

int ItlIwx::
iwx_pnvm_handle_section(struct iwx_softc *sc, const uint8_t *data, size_t len, bool reduced)
{
    const uint8_t *chunks[IWX_MAX_DRAM_ENTRY];
    uint32_t sizes[IWX_MAX_DRAM_ENTRY];
    unsigned count = 0;
    uint32_t size = 0;
    bool hw_match = false;
    uint32_t version = 0;

    while (len >= sizeof(iwx_ucode_tlv)) {
        auto *tlv = (const iwx_ucode_tlv *)data;
        uint32_t type = le32toh(tlv->type);
        if (type == IWX_UCODE_TLV_PNVM_SKU)
            break;
        uint32_t n = le32toh(tlv->length);
        size_t padded = roundup((size_t)n, 4);
        if (padded > len - sizeof(*tlv))
            return EINVAL;
        const uint8_t *payload = data + sizeof(*tlv);
        data = payload + padded;
        len -= sizeof(*tlv) + padded;

        if (type == IWX_UCODE_TLV_MEM_DESC) {
            if (n < 8 || le32_to_cpup((const __le32 *)(payload + 4)) != n - 8)
                return EINVAL;
            payload += 8;
            n -= 8;
        } else if (!reduced && type == IWX_UCODE_TLV_SEC_RT) {
            if (n < 4)
                return EINVAL;
            if (le32_to_cpup((const __le32 *)payload) == 0xddddeeee)
                continue;
            payload += 4;
            n -= 4;
        } else {
            if (!reduced && type == IWX_UCODE_TLV_PNVM_VERSION && n >= 4)
                version = le32_to_cpup((const __le32 *)payload);
            if (!reduced && type == IWX_UCODE_TLV_HW_TYPE && n >= 4 &&
                le16_to_cpup((const __le16 *)payload) == CSR_HW_REV_TYPE(sc->sc_hw_rev) &&
                le16_to_cpup((const __le16 *)(payload + 2)) == CSR_HW_RFID_TYPE(sc->sc_hw_rf_id))
                hw_match = true;
            continue;
        }
        if (!n || count == IWX_MAX_DRAM_ENTRY || n > UINT32_MAX - size)
            return EINVAL;
        chunks[count] = payload;
        sizes[count++] = n;
        size += n;
    }
    if (!count || (!reduced && !hw_match))
        return ENOENT;

    const bool fragmented = isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_FRAGMENTED_PNVM_IMG);
    if (!fragmented && count != 2)
        return EINVAL;
    auto &dma = reduced ? sc->reduced_power_dma : sc->pnvm_dma;
    int err = iwx_dma_contig_alloc(sc->sc_dmat, &dma.image,
        fragmented ? sizeof(iwx_pnvm_info_dram) : size, 0);
    if (err)
        return err;
    if (fragmented) {
        auto *info = (iwx_pnvm_info_dram *)dma.image.vaddr;
        memset(info, 0, sizeof(*info));
        for (unsigned i = 0; i < count; i++) {
            err = iwx_dma_contig_alloc(sc->sc_dmat, &dma.segments[i], sizes[i], 0);
            if (err) {
                iwx_free_pnvm_dma(dma);
                return err;
            }
            dma.count++;
            memcpy(dma.segments[i].vaddr, chunks[i], sizes[i]);
            info->pnvm_img[i] = htole64(dma.segments[i].paddr);
        }
    } else {
        memcpy(dma.image.vaddr, chunks[0], sizes[0]);
        memcpy((uint8_t *)dma.image.vaddr + sizes[0], chunks[1], sizes[1]);
    }
    auto &ctrl = ((iwx_prph_scratch *)sc->prph_scratch_dma.vaddr)->ctrl_cfg;
    if (reduced) {
        ctrl.reduce_power_cfg.base_addr = htole64(dma.image.paddr);
        ctrl.reduce_power_cfg.size = htole32(size);
    } else {
        XYLogE("loaded PNVM version %08x\n", version);
        ctrl.pnvm_cfg.pnvm_base_addr = htole64(dma.image.paddr);
        ctrl.pnvm_cfg.pnvm_size = htole32(size);
    }
    return 0;
}

int ItlIwx::
iwx_read_pnvm(struct iwx_softc *sc, bool reduced)
{
    int err = ENOENT;
    struct iwx_fw_info *fw = &sc->sc_fw;
    char fwname_copy[64];
    char pnvm_name[64];
    struct iwx_ucode_tlv *tlv;
    uint8_t *data;
    size_t len;
    const char *find;
    if (fw->pnvm_rawdata != NULL)
        iwx_pnvm_free(fw);
    // Linux iwl_select_pnvm_source treats a zero third SKU word as Intel.
    if (reduced || sc->sku_id[2])
        err = iwx_uefi_read_table(reduced, fw->pnvm_rawdata, fw->pnvm_rawsize);
    if (err && (reduced || err != ENOENT))
        return err;
    if (err == ENOENT && sc->sc_device_family == IWX_DEVICE_FAMILY_AX210 &&
        CSR_HW_RFID_TYPE(sc->sc_hw_rf_id) != IWL_CFG_RF_TYPE_GF) {
        sc->sc_pcitag->setProperty("AirportItlwm-PNVMName", "none");
        return 0;
    }
    bool embedded = err && sc->sc_be.family != IwxBE::None && !sc->sc_be.pnvm[0];
    if (!err) {
        data = (uint8_t *)fw->pnvm_rawdata;
        len = fw->pnvm_rawsize;
        if (!reduced)
            sc->sc_pcitag->setProperty("AirportItlwm-PNVMName", "UefiCnvWlanOemSignedPnvm");
    } else if (embedded) {
        sc->sc_pcitag->setProperty("AirportItlwm-PNVMName", "embedded");
        // Borrow the validated firmware buffer. External and UEFI tables use pnvm_rawdata.
        auto *header = (struct iwx_tlv_ucode_header *)fw->fw_rawdata;
        data = header->data;
        len = fw->fw_rawsize - sizeof(*header);
    } else {
        if (sc->sc_be.family != IwxBE::None) {
            strlcpy(pnvm_name, sc->sc_be.pnvm, sizeof(pnvm_name));
        } else {
            strlcpy(fwname_copy, sc->sc_fwname, sizeof(fwname_copy));
            find = strrchr(fwname_copy, '-');
            if (!find || find == fwname_copy)
                return EINVAL;
            fwname_copy[find - fwname_copy] = '\0';
            snprintf(pnvm_name, sizeof(pnvm_name), "%s.pnvm", fwname_copy);
        }
        sc->sc_pcitag->setProperty("AirportItlwm-PNVMName", pnvm_name);
        err = loadFirmwareImage(pnvm_name, fw->pnvm_rawdata, fw->pnvm_rawsize);
        if (err)
            return err;
        data = (uint8_t *)fw->pnvm_rawdata;
        len = fw->pnvm_rawsize;
    }

    while (len >= sizeof(*tlv)) {
        uint32_t tlv_len, tlv_type;

        len -= sizeof(*tlv);
        tlv = (struct iwx_ucode_tlv *)data;

        tlv_len = le32toh(tlv->length);
        tlv_type = le32toh(tlv->type);

        if (len < tlv_len || roundup((size_t)tlv_len, 4) > len) {
            XYLogE("invalid TLV len: %zd/%u\n",
                len, tlv_len);
            return EINVAL;
        }

        if (embedded && tlv_type == IWX_UCODE_TLV_PNVM_DATA) {
            data += sizeof(*tlv);
            len = tlv_len;
            embedded = false;
            continue;
        }
        if (!embedded && tlv_type == IWX_UCODE_TLV_PNVM_SKU) {
            if (tlv_len < sizeof(struct iwx_sku_id))
                return EINVAL;
            struct iwx_sku_id *sku_id =
                (struct iwx_sku_id *)(data + sizeof(*tlv));

            XYLog("Got IWL_UCODE_TLV_PNVM_SKU len %d\n",
                     tlv_len);
            XYLog("sku_id 0x%0x 0x%0x 0x%0x\n",
                     le32toh(sku_id->data[0]),
                     le32toh(sku_id->data[1]),
                     le32toh(sku_id->data[2]));

            data += sizeof(*tlv) + roundup((size_t)tlv_len, 4);
            len -= roundup((size_t)tlv_len, 4);

            if (sc->sku_id[0] == le32toh(sku_id->data[0]) &&
                sc->sku_id[1] == le32toh(sku_id->data[1]) &&
                sc->sku_id[2] == le32toh(sku_id->data[2])) {

                err = iwx_pnvm_handle_section(sc, data, len, reduced);
                if (err != ENOENT)
                    return err;
            } else {
                XYLog("SKU ID didn't match!\n");
            }
        } else {
            data += sizeof(*tlv) + roundup((size_t)tlv_len, 4);
            len -= roundup((size_t)tlv_len, 4);
        }
    }
    return ENOENT;
}

int ItlIwx::
iwx_load_pnvm(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    int err;
    sc->sc_pnvm_status = UINT32_MAX;
    sc->sc_pnvm_payload_len = UINT32_MAX;
    /* if the SKU_ID is empty, there's nothing to do */
    if (!sc->sku_id[0] && !sc->sku_id[1] && !sc->sku_id[2])
        return 0;

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210) {
        auto &ctrl = ((iwx_prph_scratch *)sc->prph_scratch_dma.vaddr)->ctrl_cfg;
        ctrl.pnvm_cfg = {};
        ctrl.reduce_power_cfg = {};
        iwx_free_pnvm_dma(sc->pnvm_dma);
        iwx_free_pnvm_dma(sc->reduced_power_dma);
        sc->sc_pcitag->removeProperty("AirportItlwm-PNVMReadError");
        int read_err = iwx_read_pnvm(sc, false);
        if (read_err) {
            sc->sc_pcitag->setProperty("AirportItlwm-PNVMReadError", read_err, 32);
            XYLogE("%s: PNVM image unavailable (error %d), notifying firmware\n",
                DEVNAME(sc), read_err);
        }
        int power_err = iwx_read_pnvm(sc, true);
        sc->sc_pcitag->setProperty("AirportItlwm-ReducedPowerStatus", power_err, 32);
        iwx_pnvm_free(&sc->sc_fw);
    }
    sc->sc_init_complete &= ~IWX_PNVM_COMPLETE;
    sc->sc_pnvm_status = UINT32_MAX;
    /* kick the doorbell */
    if (iwx_nic_lock(sc)) {
        iwx_write_umac_prph(sc, IWX_UREG_DOORBELL_TO_ISR6,
        IWX_UREG_DOORBELL_TO_ISR6_PNVM);
        iwx_nic_unlock(sc);
    } else
        return EBUSY;

    err = iwx_wait_notification(sc, &sc->sc_init_complete, IWX_PNVM_COMPLETE, 2000);
    if (err == ENXIO)
        return err;

    // Match linux-iwlwifi (iwl_pnvm_complete_fn): validate payload size and log
    // non-zero status without aborting firmware startup.
    if (!err && sc->sc_pnvm_payload_len != sizeof(uint32_t))
        return EINVAL;
    if (!err && sc->sc_pnvm_status != 0) {
        XYLog("%s: PNVM complete notification status=0x%x (continuing)\n",
            __FUNCTION__, sc->sc_pnvm_status);
    }

    return err;
}

static void iwx_flip_hw_address(uint32_t mac_addr0, uint32_t mac_addr1, uint8_t *dest)
{
    const u8 *hw_addr;

    hw_addr = (const u8 *)&mac_addr0;
    dest[0] = hw_addr[3];
    dest[1] = hw_addr[2];
    dest[2] = hw_addr[1];
    dest[3] = hw_addr[0];

    hw_addr = (const u8 *)&mac_addr1;
    dest[4] = hw_addr[1];
    dest[5] = hw_addr[0];
}

int ItlIwx::
iwx_set_mac_addr_from_csr(struct iwx_softc *sc, struct iwx_nvm_data *data)
{
    uint32_t mac_addr0, mac_addr1;


    if (!iwx_nic_lock(sc))
        return EBUSY;

    mac_addr0 = htole32(IWX_READ(sc, IWX_CSR_MAC_ADDR0_STRAP(sc)));
    mac_addr1 = htole32(IWX_READ(sc, IWX_CSR_MAC_ADDR1_STRAP(sc)));

    iwx_flip_hw_address(mac_addr0, mac_addr1, data->hw_addr);

    /*
     * If the OEM fused a valid address, use it instead of the one in the
     * OTP
     */
    if (iwx_is_valid_mac_addr(data->hw_addr))
        goto done;

    mac_addr0 = htole32(IWX_READ(sc, IWX_CSR_MAC_ADDR0_OTP(sc)));
    mac_addr1 = htole32(IWX_READ(sc, IWX_CSR_MAC_ADDR1_OTP(sc)));

    iwx_flip_hw_address(mac_addr0, mac_addr1, data->hw_addr);

done:

    iwx_nic_unlock(sc);
    return 0;
}

int ItlIwx::
iwx_is_valid_mac_addr(const uint8_t *addr)
{
    return (memcmp(etherbroadcastaddr, addr, sizeof(etherbroadcastaddr)) != 0 &&
            memcmp(etheranyaddr, addr, sizeof(etheranyaddr)) != 0 &&
            !ETHER_IS_MULTICAST(addr));
}

int ItlIwx::
iwx_nvm_get(struct iwx_softc *sc)
{
    struct iwx_nvm_get_info cmd = {};
    struct iwx_nvm_data *nvm = &sc->sc_nvm;
    struct iwx_host_cmd hcmd = {
        .flags = IWX_CMD_WANT_RESP | IWX_CMD_SEND_IN_RFKILL,
        .data = { &cmd, },
        .len = { sizeof(cmd) },
        .id = IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP,
                          IWX_NVM_GET_INFO)
    };
    int err;
    uint32_t mac_flags;
    /*
     * All the values in iwx_nvm_get_info_rsp v4 are the same as
     * in v3, except for the channel profile part of the
     * regulatory.  So we can just access the new struct, with the
     * exception of the latter.
     */
    struct iwx_nvm_get_info_rsp *rsp;
    struct iwx_nvm_get_info_rsp_v3 *rsp_v3;
    uint8_t nvm_ver = iwx_lookup_notif_ver(sc, IWX_REGULATORY_AND_NVM_GROUP,
        IWX_NVM_GET_INFO);
    int v4 = isset(sc->sc_ucode_api, IWX_UCODE_TLV_API_REGULATORY_NVM_INFO);
    int valid_mac_addr;
    size_t resp_len;
    if (nvm_ver == 5)
        resp_len = sizeof(struct iwx_nvm_get_info_rsp_v5);
    else if (nvm_ver == 4 || (nvm_ver == IWX_FW_CMD_VER_UNKNOWN && v4))
        resp_len = sizeof(*rsp);
    else
        resp_len = sizeof(*rsp_v3);


    hcmd.resp_pkt_len = sizeof(struct iwx_rx_packet) + resp_len;
    err = iwx_send_cmd(sc, &hcmd);
    if (err)
        return err;

    size_t actual_resp_len = iwx_rx_packet_payload_len(hcmd.resp_pkt);

    if (actual_resp_len != resp_len) {
        err = EIO;
        goto out;
    }

    memset(nvm, 0, sizeof(*nvm));

    err = iwx_set_mac_addr_from_csr(sc, nvm);
    if (err)
        goto out;
    valid_mac_addr = iwx_is_valid_mac_addr(nvm->hw_addr);
    if (!valid_mac_addr) {
        XYLog("%s: no valid mac address was found\n", DEVNAME(sc));
        err = EINVAL;
        goto out;
    }

    rsp = (struct iwx_nvm_get_info_rsp *)hcmd.resp_pkt->data;

    /* Initialize general data */
    nvm->nvm_version = le16toh(rsp->general.nvm_version);
    nvm->n_hw_addrs = rsp->general.n_hw_addrs;

    /* Initialize MAC sku data */
    mac_flags = le32toh(rsp->mac_sku.mac_sku_flags);
    nvm->sku_cap_11ac_enable =
    !!(mac_flags & IWX_NVM_MAC_SKU_FLAGS_802_11AC_ENABLED);
    nvm->sku_cap_11n_enable =
    !!(mac_flags & IWX_NVM_MAC_SKU_FLAGS_802_11N_ENABLED);
    nvm->sku_cap_11ax_enable =
    !!(mac_flags & IWX_NVM_MAC_SKU_FLAGS_802_11AX_ENABLED);
    nvm->sku_cap_band_24GHz_enable =
    !!(mac_flags & IWX_NVM_MAC_SKU_FLAGS_BAND_2_4_ENABLED);
    nvm->sku_cap_band_52GHz_enable =
    !!(mac_flags & IWX_NVM_MAC_SKU_FLAGS_BAND_5_2_ENABLED);
    nvm->sku_cap_mimo_disable =
    !!(mac_flags & IWX_NVM_MAC_SKU_FLAGS_MIMO_DISABLED);

    /* Initialize PHY sku data */
    nvm->valid_tx_ant = (uint8_t)le32toh(rsp->phy_sku.tx_chains);
    nvm->valid_rx_ant = (uint8_t)le32toh(rsp->phy_sku.rx_chains);

    if (le32toh(rsp->regulatory.lar_enabled) &&
        isset(sc->sc_enabled_capa, IWX_UCODE_TLV_CAPA_LAR_SUPPORT)) {
        nvm->lar_enabled = 1;
    }

    if (v4 || nvm_ver >= 4) {
        const int nchan = (nvm_ver == 5) ? IWX_NUM_CHANNELS_V3 : IWX_NUM_CHANNELS;
        iwx_init_channel_map(sc, NULL,
                             rsp->regulatory.channel_profile, nchan, "nvm", sc->sc_fw_mcc);
    } else {
        rsp_v3 = (struct iwx_nvm_get_info_rsp_v3 *)rsp;
        iwx_init_channel_map(sc, rsp_v3->regulatory.channel_profile,
                             NULL, IWX_NUM_CHANNELS_V1, "nvm", sc->sc_fw_mcc);
    }
out:
    iwx_free_resp(sc, &hcmd);
    return err;
}

int ItlIwx::
iwx_wait_notification(struct iwx_softc *sc, int *value, int bits, uint32_t milliseconds)
{
    int generation = sc->sc_generation;
    AbsoluteTime deadline;
    clock_interval_to_deadline(milliseconds, kMillisecondScale,
        reinterpret_cast<uint64_t *>(&deadline));
    while (generation == sc->sc_generation && (*value & bits) != bits) {
        if (sc->sc_flags & IWX_FLAG_HW_ERR)
            return EIO;
        int result = getMainCommandGate()->commandSleep(value, deadline, THREAD_UNINT);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (sc->sc_flags & IWX_FLAG_HW_ERR)
            return EIO;
        if (result != THREAD_AWAKENED && (*value & bits) != bits)
            return (result == THREAD_TIMED_OUT) ? EWOULDBLOCK : EINTR;
    }
    return generation == sc->sc_generation ? 0 : ENXIO;
}

void ItlIwx::
iwx_bz_boot_snapshot(struct iwx_softc *sc, const char *when)
{
    uint32_t scratch = IWX_READ(sc, IWX_CSR_FUNC_SCRATCH);
    uint32_t gp = IWX_READ(sc, IWX_CSR_GP_CNTRL);
    uint32_t iml = IWX_READ(sc, IWX_CSR_IML_SIZE_ADDR);
    uint32_t stage = 0, ipc = 0;

    if (sc->prph_info_dma.vaddr) {
        struct iwx_prph_info *info =
            (struct iwx_prph_info *)sc->prph_info_dma.vaddr;
        stage = le32toh(info->boot_stage_mirror);
        ipc = le32toh(info->ipc_status_mirror);
    }
    sc->sc_pcitag->setProperty("AirportItlwm-BootFuncScratch", scratch, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-BootGpControl", gp, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-BootImlSizeReadback", iml, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-BootPrphStage", stage, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-BootIpcStatus", ipc, 32);
    XYLogE("BZ %s: FUNC_SCRATCH=0x%x (want 0x%x) GP_CNTRL=0x%x IML_SIZE=%u boot_stage=%u ipc=0x%x\n",
        when, scratch, IWX_CSR_FUNC_SCRATCH_INIT_VALUE, gp, iml, stage, ipc);
}

int ItlIwx::
iwx_load_firmware(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_fw_sects *fws;
    int err;

    sc->sc_uc.uc_intr = 0;
    sc->sc_uc.uc_ok = 0;

    fws = &sc->sc_fw.fw_sects[IWX_UCODE_TYPE_REGULAR];
    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "context-info");
    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210)
        err = iwx_ctxt_info_gen3_init(sc, fws);
    else
        err = iwx_ctxt_info_init(sc, fws);
    if (err) {
        XYLog("%s: could not init context info\n", DEVNAME(sc));
        return err;
    }

    if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ) {
        /*
         * Let ROM fetch the context before sampling the boot handshake.
         * These registers tell us whether the 2 s ALIVE wait can succeed
         * instead of leaving only a timeout as the failure signal.
         */
        DELAY(10000);
        iwx_bz_boot_snapshot(sc, "post-kick");
    }
    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "wait-alive");
    err = iwx_wait_notification(sc, &sc->sc_uc.uc_intr, 1, 3000);
    if (err == ENXIO)
        return err;
    if (!err && !sc->sc_uc.uc_ok)
        err = EIO;
    if (err || !sc->sc_uc.uc_ok) {
        // Upstream stops bus master before the firmware DMA memory is released, and the buffers below are
        // freed right after this block.
        iwx_apm_stop(sc);
        if (sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ)
            iwx_bz_boot_snapshot(sc, "wait-alive-fail");
        if (iwx_nic_lock(sc)) {
            XYLog("SecBoot CPU1 Status: 0x%x, CPU2 Status: 0x%x\n",
                  iwx_read_umac_prph(sc, IWX_UMAG_SB_CPU_1_STATUS),
                  iwx_read_umac_prph(sc, IWX_UMAG_SB_CPU_2_STATUS));
            XYLog("UMAC PC: 0x%x\n",
                  iwx_read_umac_prph(sc,
                                     IWX_UREG_UMAC_CURRENT_PC));
            XYLog("LMAC PC: 0x%x\n",
                  iwx_read_umac_prph(sc,
                                     IWX_UREG_LMAC1_CURRENT_PC));
            iwx_nic_unlock(sc);
        }
        iwx_ctxt_info_free_paging(sc);
        XYLog("%s: could not load firmware\n", DEVNAME(sc));
    }

    // MA may still read boot DMA until the PNVM handshake completes.
    if (err || !iwx_is_ma(sc)) {
        iwx_ctxt_info_free_fw_img(sc);
        iwx_dma_contig_free(&sc->iml_dma);
    }

    if (err)
        return err;

    XYLog("%s: load firmware ok\n", DEVNAME(sc));

    return err;
}

int ItlIwx::
iwx_start_fw(struct iwx_softc *sc)
{

    XYLog("%s\n", __FUNCTION__);
    int err;

    err = iwx_prepare_card_hw(sc);
    if (err) {
        XYLog("%s: could not initialize hardware\n", DEVNAME(sc));
        return err;
    }

    iwx_enable_rfkill_int(sc);

    IWX_WRITE(sc, IWX_CSR_INT, 0xFFFFFFFF);

    iwx_disable_interrupts(sc);

    /* make sure rfkill handshake bits are cleared */
    IWX_WRITE(sc, IWX_CSR_UCODE_DRV_GP1_CLR, IWX_CSR_UCODE_SW_BIT_RFKILL);
    IWX_WRITE(sc, IWX_CSR_UCODE_DRV_GP1_CLR,
              IWX_CSR_UCODE_DRV_GP1_BIT_CMD_BLOCKED);

    /* clear (again), then enable firwmare load interrupt */
    IWX_WRITE(sc, IWX_CSR_INT, ~0);

    err = iwx_nic_init(sc);
    if (err) {
        XYLogE("%s: unable to init nic\n", DEVNAME(sc));
        return err;
    }

    return iwx_load_firmware(sc);
}

int ItlIwx::
iwx_send_tx_ant_cfg(struct iwx_softc *sc, uint8_t valid_tx_ant)
{
    struct iwx_tx_ant_cfg_cmd tx_ant_cmd = {
        .valid = htole32(valid_tx_ant),
    };

    XYLog("%s select valid tx ant: %u\n", __FUNCTION__, valid_tx_ant);
    return iwx_send_cmd_pdu(sc, IWX_TX_ANT_CONFIGURATION_CMD,
                            0, sizeof(tx_ant_cmd), &tx_ant_cmd);
}

int ItlIwx::
iwx_send_phy_cfg_cmd(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_phy_cfg_cmd_v3 phy_cfg_cmd = {};

    phy_cfg_cmd.phy_cfg = htole32(sc->sc_fw_phy_config);
    phy_cfg_cmd.calib_control.event_trigger =
    sc->sc_default_calib[IWX_UCODE_TYPE_REGULAR].event_trigger;
    phy_cfg_cmd.calib_control.flow_trigger =
    sc->sc_default_calib[IWX_UCODE_TYPE_REGULAR].flow_trigger;

    return iwx_send_cmd_pdu(sc, IWX_PHY_CONFIGURATION_CMD, 0,
                            iwx_fw_cmd_ver_at_least(sc, IWX_LONG_GROUP,
                                IWX_PHY_CONFIGURATION_CMD, 3) ?
                            sizeof(struct iwx_phy_cfg_cmd_v3) :
                            sizeof(struct iwx_phy_cfg_cmd_v1), &phy_cfg_cmd);
}

int ItlIwx::
iwx_send_dqa_cmd(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_dqa_enable_cmd dqa_cmd = {
        .cmd_queue = htole32(IWX_DQA_CMD_QUEUE),
    };
    uint32_t cmd_id;

    cmd_id = iwx_cmd_id(IWX_DQA_ENABLE_CMD, IWX_DATA_PATH_GROUP, 0);
    return iwx_send_cmd_pdu(sc, cmd_id, 0, sizeof(dqa_cmd), &dqa_cmd);
}

int ItlIwx::
iwx_load_ucode_wait_alive(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    int err;

    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "read-firmware");
    err = iwx_read_firmware(sc);
    if (err)
        return err;

    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "start-firmware");
    const int generation = sc->sc_generation;
    err = iwx_start_fw(sc);
    if (err)
        return err;

    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "load-pnvm");
    err = iwx_load_pnvm(sc);
    if (iwx_is_ma(sc)) {
        if (generation != sc->sc_generation)
            return err ? err : ENXIO;
        iwx_ctxt_info_free_fw_img(sc);
        iwx_dma_contig_free(&sc->iml_dma);
    }
    if (err)
        return err;

    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "post-alive");
    iwx_post_alive(sc);

    return 0;
}

int ItlIwx::
iwx_run_init_mvm_ucode(struct iwx_softc *sc, int readnvm)
{
    XYLog("%s\n", __FUNCTION__);
    const int wait_flags = IWX_INIT_COMPLETE;
    struct iwx_nvm_access_complete_cmd nvm_complete = {};
    struct iwx_init_extended_cfg_cmd init_cfg = {
        .init_flags = htole32(IWX_INIT_NVM),
    };
    int err;

    if ((sc->sc_flags & IWX_FLAG_RFKILL) && !readnvm) {
        XYLog("%s: radio is disabled by hardware switch\n",
            DEVNAME(sc));
        return EPERM;
    }

    sc->sc_init_complete = 0;
    err = iwx_load_ucode_wait_alive(sc);
    if (err) {
        XYLogE("%s: failed to load init firmware\n", DEVNAME(sc));
        return err;
    }

    if (sc->sc_tx_with_siso_diversity)
        init_cfg.init_flags |= htole32(IWX_INIT_PHY);

    sc->sc_use_mld_api = iwx_requires_mld(sc) &&
        iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_MLD_API_SUPPORT);
    sc->first_data_qid = IWX_INVALID_QUEUE;
    sc->sc_ic.ic_tx_qos_without_ba = sc->sc_use_mld_api;
    sc->sc_ic.ic_awdl_standalone_roc = 1;
    sc->sc_ic.ic_awdl_listen_home = 1;
    sc->sc_ic.ic_awdl_stop = iwx_awdl_stop;
    const bool canPausePeer = sc->sc_use_mld_api ?
        iwx_fw_cmd_ver_known(sc, IWX_MAC_CONF_GROUP, kIWXStationDisableTxCmd) :
        iwx_awdl_legacy_ba_enabled();
    sc->sc_ic.ic_awdl_peer_pause = canPausePeer ? iwx_awdl_peer_pause : nullptr;
    sc->sc_ic.ic_awdl_service_ba = sc->sc_use_mld_api || iwx_awdl_legacy_ba_enabled() ?
        iwx_awdl_service_ba : nullptr;
    sc->sc_ic.ic_awdl_rx_ba = sc->sc_use_mld_api || iwx_awdl_legacy_ba_enabled() ? iwx_awdl_rx_ba : NULL;
    sc->sc_ic.ic_awdl_peer_cache = sc->sc_use_mld_api || iwx_awdl_legacy_ba_enabled() ? iwx_awdl_peer_cache : NULL;
#ifdef AIRPORT_VTD
    sc->sc_ic.ic_authorize_sta = sc->sc_use_mld_api ? iwx_mld_authorize_sta : NULL;
#endif
    if (iwx_requires_mld(sc) && !sc->sc_use_mld_api) {
        XYLogE("Device firmware does not advertise the required MLD API\n");
        return ENOTSUP;
    }

    if (sc->sc_use_mld_api) {
        struct ieee80211com *ic = &sc->sc_ic;
        // Firmware command versions are available only after the ALIVE load.
        ic->ic_mld_gmac = iwx_fw_supports_mld_sec_key(sc);
        ic->ic_beacon_prot = ic->ic_mld_gmac &&
            iwx_fw_has_capa(sc, IWX_UCODE_TLV_CAPA_BIGTK_SUPPORT);
        if (ic->ic_mld_gmac) {
            ic->ic_caps |= IEEE80211_C_MFP | IEEE80211_C_GCMP_256;
        } else {
            ic->ic_caps &= ~(IEEE80211_C_MFP | IEEE80211_C_GCMP_256);
        }
    }

    /*
     * Send init config command to mark that we are sending NVM
     * access commands
     */
    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "init-config");
    err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_SYSTEM_GROUP,
                                           IWX_INIT_EXTENDED_CFG_CMD), IWX_CMD_SEND_IN_RFKILL, sizeof(init_cfg), &init_cfg);
    if (err)
        return err;

    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "nvm-access-complete");
    err = iwx_send_cmd_pdu(sc, IWX_WIDE_ID(IWX_REGULATORY_AND_NVM_GROUP,
                                           IWX_NVM_ACCESS_COMPLETE), IWX_CMD_SEND_IN_RFKILL, sizeof(nvm_complete), &nvm_complete);
    if (err)
        return err;

    /*
     * Devices with SISO diversity (AX101) set IWX_INIT_PHY above and the
     * firmware waits for PHY_CONFIGURATION_CMD before INIT_COMPLETE.
     */
    if (sc->sc_tx_with_siso_diversity) {
        err = iwx_send_phy_cfg_cmd(sc);
        if (err) {
            XYLogE("%s: could not send init phy config (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
    }

    /* INIT_COMPLETE can arrive before NVM_ACCESS_COMPLETE is acknowledged. */
    sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "wait-init-complete");
    err = iwx_wait_notification(sc, &sc->sc_init_complete, wait_flags, 2000);
    if (err)
        return err;

    if (readnvm) {
        sc->sc_pcitag->setProperty("AirportItlwm-StartupStage", "read-nvm");
        err = iwx_nvm_get(sc);
        if (err) {
            XYLogE("%s: failed to read nvm\n", DEVNAME(sc));
            return err;
        }
        if (IEEE80211_ADDR_EQ(etheranyaddr, sc->sc_ic.ic_myaddr))
            IEEE80211_ADDR_COPY(sc->sc_ic.ic_myaddr,
                sc->sc_nvm.hw_addr);

    }
    return 0;
}

int ItlIwx::
iwx_config_ltr(struct iwx_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwx_ltr_config_cmd cmd = {
        .flags = htole32(IWX_LTR_CFG_FLAG_FEATURE_ENABLE),
    };

    if (!sc->sc_ltr_enabled)
        return 0;

    return iwx_send_cmd_pdu(sc, IWX_LTR_CONFIG, 0, sizeof(cmd), &cmd);
}
