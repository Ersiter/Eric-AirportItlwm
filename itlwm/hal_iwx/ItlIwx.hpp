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
/*    $OpenBSD: if_iwx.c,v 1.43 2020/08/02 11:11:07 stsp Exp $    */

/*
 * Copyright (c) 2014, 2016 genua gmbh <info@genua.de>
 *   Author: Stefan Sperling <stsp@openbsd.org>
 * Copyright (c) 2014 Fixup Software Ltd.
 * Copyright (c) 2017, 2019, 2020 Stefan Sperling <stsp@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

/*-
 * Based on BSD-licensed source modules in the Linux iwlwifi driver,
 * which were used as the reference documentation for this implementation.
 *
 ******************************************************************************
 *
 * This file is provided under a dual BSD/GPLv2 license.  When using or
 * redistributing this file, you may do so under either license.
 *
 * GPL LICENSE SUMMARY
 *
 * Copyright(c) 2017 Intel Deutschland GmbH
 * Copyright(c) 2018 - 2019 Intel Corporation
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of version 2 of the GNU General Public License as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * BSD LICENSE
 *
 * Copyright(c) 2017 Intel Deutschland GmbH
 * Copyright(c) 2018 - 2019 Intel Corporation
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *  * Neither the name Intel Corporation nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 *****************************************************************************
 */

/*-
 * Copyright (c) 2007-2010 Damien Bergamini <damien.bergamini@free.fr>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#ifndef _ITLWMX_H
#define _ITLWMX_H
#include <compat.h>
#include <linux/kernel.h>

#include <sys/param.h>
#include <sys/conf.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/proc.h>
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/systm.h>
#include <sys/endian.h>
#include <sys/kpi_mbuf.h>

#include "if_iwxreg.h"
#include "if_iwxvar.h"
#include "if_iwxmld.h"
#include <sys/pcireg.h>

#include <IOKit/network/IOEthernetController.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/network/IOGatedOutputQueue.h>
#include <libkern/c++/OSString.h>
#include <IOKit/IOService.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOLib.h>
#include <libkern/OSKextLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <IOKit/IOFilterInterruptEventSource.h>

#include <HAL/ItlHalService.hpp>
#include <HAL/ItlDriverInfo.hpp>
#include <HAL/ItlDriverController.hpp>

void iwx_schedule_recovery(struct iwx_softc *, const char *, int);
namespace ItlLari { struct Tables; }

class ItlIwx : public ItlHalService, ItlDriverInfo, ItlDriverController {
    OSDeclareDefaultStructors(ItlIwx)
    
public:
    //kext
    bool initWithController(IOEthernetController *, IOWorkLoop *,
        IOCommandGate *) override;
    void free() override;
    bool init() override;
    virtual bool attach(IOPCIDevice *device) override;
    virtual void detach(IOPCIDevice *device) override;
    IOReturn enable(IONetworkInterface *netif) override;
    IOReturn disable(IONetworkInterface *netif) override;
    IOReturn applyMacAddress() override;
    void leaveNetwork() override;
    virtual struct ieee80211com *get80211Controller() override;
    bool supportsSoftAP() const override { return true; }
#if defined(AIRPORT_WCL) && __IO80211_TARGET >= __MAC_26_0
    bool supportsSoftAPChannel(uint8_t channel) override {
        return iwx_sap_channel(&com, channel) == channel;
    }
#endif
    IOReturn startSoftAP(const ItlSapConfig &) override;
    IOReturn stopSoftAP() override;
    IOReturn configureSoftAP(ItlSapAction, const void *) override;
    IOReturn configureSoftAPMulticast(const ether_addr *, uint32_t,
                                      bool) override;
    IOReturn installSoftAPKey(const ItlSapKey &, bool) override;
    IOReturn addSoftAPStation(const uint8_t *, uint16_t) override;
    IOReturn removeSoftAPStation(const uint8_t *, uint16_t) override;
    IOReturn transmitSoftAP(mbuf_t) override;
    IOReturn kickSoftAPStation(const uint8_t *, uint16_t) override;
    struct ieee80211com *getSoftAPController() override;
    bool supportsWowlan() const override;
    IOReturn configureWow(const ItlWowConfig &) override;
    IOReturn setWowEnabled(bool) override;
    bool getWowEnabled() const override;
    IOReturn setMagicPacketEnabled(bool) override;
    IOReturn setWowRekeyMaterial(const ItlWowRekeyMaterial &) override;
    IOReturn enterD3Wowlan() override;
    IOReturn exitD3Wowlan() override;
    bool wowlanEntered() const override;
#ifdef AIRPORT_WCL
#ifdef ITL_MACOS27
    IOReturn setStationPowerSave(bool enabled) override;
#endif
    IOReturn setScanHomeAwayTime(uint32_t milliseconds) override {
        com.sc_ic.ic_wcl_scan_away_time_ms = milliseconds;
        return kIOReturnSuccess;
    }
#endif
    
    static bool intrFilter(OSObject *object, IOFilterInterruptEventSource *src);
    static IOReturn _iwx_start_task(OSObject *target, void *arg0, void *arg1, void *arg2, void *arg3);
    static void iwx_start_deferred(void *arg);
    static void iwx_drop_pending_tx(struct iwx_softc *);
    
    IOReturn tuneRadioMonitor(unsigned, uint32_t, unsigned, bool) override;
    IOReturn setRadioMonitor(bool enable) override;
    int iwx_mld_start_monitor(iwx_softc *sc);
    virtual ItlDriverInfo *getDriverInfo() override;
    
    virtual ItlDriverController *getDriverController() override;
    
    //driver info
    virtual const char *getFirmwareVersion() override;
    
    virtual int16_t getBSSNoise(const struct ieee80211_channel *channel = nullptr) override;
    
    virtual bool is5GBandSupport() override;
    
    virtual int getTxNSS() override;
    
    virtual const char *getFirmwareName() override;
    
    virtual UInt32 supportedFeatures() override;

    virtual const char *getFirmwareCountryCode() override;

    virtual uint32_t getTxQueueSize() override;
    
    //driver controller
    virtual void clearScanningFlags() override;
#ifdef AIRPORT_WCL
    void requestBSSNoise() override;
#endif
    
    virtual IOReturn setMulticastList(IOEthernetAddress *addr, int count) override;

    virtual bool setCountryCode(const char *countryCode) override;
    
    void releaseAll();
    void joinSSID(const char *ssid, const char *pwd);
    
    //utils
    static void *mallocarray(size_t, size_t, int, int);
    
//    static void onLoadFW(OSKextRequestTag requestTag, OSReturn result, const void *resourceData, uint32_t resourceDataLength, void *context);
    
    uint8_t    iwx_lookup_cmd_ver(struct iwx_softc *, uint8_t, uint8_t);
    uint8_t    iwx_lookup_notif_ver(struct iwx_softc *, uint8_t, uint8_t);
    static inline bool iwx_fw_has_capa(const struct iwx_softc *sc, unsigned capa) {
        return isset(sc->sc_enabled_capa, capa);
    }
    static inline bool iwx_fw_has_api(const struct iwx_softc *sc, unsigned api) {
        return isset(sc->sc_ucode_api, api);
    }
    inline bool iwx_fw_cmd_ver_at_least(struct iwx_softc *sc, uint8_t grp, uint8_t cmd,
                                        uint8_t min_ver) {
        const uint8_t ver = iwx_lookup_cmd_ver(sc, grp, cmd);
        return ver != IWX_FW_CMD_VER_UNKNOWN && ver >= min_ver;
    }
    inline bool iwx_fw_notif_ver_at_least(struct iwx_softc *sc, uint8_t grp, uint8_t cmd,
                                          uint8_t min_ver) {
        const uint8_t ver = iwx_lookup_notif_ver(sc, grp, cmd);
        return ver != IWX_FW_CMD_VER_UNKNOWN && ver >= min_ver;
    }
    inline bool iwx_fw_supports_mld_emlsr(struct iwx_softc *sc) {
        if (!sc->sc_use_mld_api)
            return false;
        const uint8_t queue = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP,
            IWX_MLD_SCD_QUEUE_CONFIG_CMD);
        const uint8_t baid = iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP,
            IWX_MLD_RX_BAID_CONFIG_CMD);
        const uint8_t mode_notif = iwx_lookup_notif_ver(sc, IWX_DATA_PATH_GROUP,
            IWX_EMLSR_MODE_NOTIF);
        const uint8_t trans_fail = iwx_lookup_notif_ver(sc, IWX_MAC_CONF_GROUP,
            IWX_EMLSR_TRANS_FAIL_NOTIF);
        return queue == 3 && baid == 2 &&
            (mode_notif == 1 || mode_notif == 2) &&
            trans_fail == 1;
    }
    inline bool iwx_fw_supports_eht(struct iwx_softc *sc) {
        if (!sc->sc_use_mld_api ||
            sc->sc_device_family < IWX_DEVICE_FAMILY_BZ ||
            !sc->sc_eht_supported ||
            CSR_HW_RFID_TYPE(sc->sc_hw_rf_id) < IWL_CFG_RF_TYPE_FM)
            return false;
        return iwx_fw_cmd_ver_at_least(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD, 4);
    }
    int    iwx_mld_send_mac_cfg(struct iwx_softc *, const struct iwx_mld_mac_config_cmd *);
    int    iwx_mld_send_sta_cfg(struct iwx_softc *, const struct iwx_mld_sta_cfg_cmd_v2 *);
    int    iwx_mld_send_link_cfg(struct iwx_softc *, const struct iwx_mld_link_config_cmd *);
    uint32_t    iwx_lmac_id(struct iwx_softc *, ieee80211_channel *);
    int    iwx_store_cscheme(struct iwx_softc *, uint8_t *, size_t);
    int    iwx_ctxt_info_init(struct iwx_softc *, const struct iwx_fw_sects *);
    int    iwx_ctxt_info_gen3_init(struct iwx_softc *, const struct iwx_fw_sects *);
    void iwx_ctxt_info_free_fw_img(struct iwx_softc *sc);
    int iwx_ctxt_info_alloc_dma(struct iwx_softc *sc,
                                const struct iwx_fw_onesect *sec, struct iwx_dma_info *dram);
    void    iwx_ctxt_info_free_paging(struct iwx_softc *);
    int iwx_get_num_sections(const struct iwx_fw_sects *fws, int start);
    int    iwx_init_fw_sec(struct iwx_softc *, const struct iwx_fw_sects *,
            struct iwx_context_info_dram *);
    void    iwx_fw_version_str(char *, size_t, uint32_t, uint32_t, uint32_t);
    int    iwx_firmware_store_section(struct iwx_softc *, enum iwx_ucode_type,
            uint8_t *, size_t);
    int    iwx_set_default_calib(struct iwx_softc *, const void *);
    void    iwx_fw_info_free(struct iwx_fw_info *);
    void    iwx_pnvm_free(struct iwx_fw_info *);
    void    iwx_free_pnvm_dma(struct iwx_pnvm_dma &);
    int    iwx_read_firmware(struct iwx_softc *);
    int    iwx_read_firmware_file(struct iwx_softc *);
    int    iwx_read_pnvm(struct iwx_softc *, bool reduced);
    int     iwx_load_pnvm(struct iwx_softc *);
    int     iwx_pnvm_handle_section(struct iwx_softc *, const uint8_t *, size_t, bool reduced);
    uint32_t iwx_read_prph_unlocked(struct iwx_softc *, uint32_t);
    uint32_t iwx_read_prph(struct iwx_softc *, uint32_t);
    uint32_t iwx_read_umac_prph(struct iwx_softc *, uint32_t);
    void    iwx_write_prph(struct iwx_softc *, uint32_t, uint32_t);
    void    iwx_write_prph_unlocked(struct iwx_softc *, uint32_t, uint32_t);
    void    iwx_write_umac_prph(struct iwx_softc *, uint32_t, uint32_t);
    void iwx_write_prph64(struct iwx_softc *sc, uint64_t addr, uint64_t val);
    int    iwx_read_mem(struct iwx_softc *, uint32_t, void *, int);
    int    iwx_write_mem(struct iwx_softc *, uint32_t, const void *, int);
    int    iwx_write_mem32(struct iwx_softc *, uint32_t, uint32_t);
    int    iwx_poll_bit(struct iwx_softc *, int, uint32_t, uint32_t, int);
    int    iwx_nic_lock(struct iwx_softc *);
    void    iwx_nic_assert_locked(struct iwx_softc *);
    void    iwx_nic_unlock(struct iwx_softc *);
    void    iwx_set_bits_mask_prph(struct iwx_softc *, uint32_t, uint32_t,
            uint32_t);
    void    iwx_set_bits_prph(struct iwx_softc *, uint32_t, uint32_t);
    void    iwx_clear_bits_prph(struct iwx_softc *, uint32_t, uint32_t);
    int    iwx_dma_contig_alloc(bus_dma_tag_t, struct iwx_dma_info *, bus_size_t,
            bus_size_t);
    void    iwx_dma_contig_free(struct iwx_dma_info *);
    void   iwx_disable_irq_sources();
    void   iwx_release_irq_sources();
    int    iwx_alloc_rx_rings(struct iwx_softc *);
    void   iwx_free_rx_rings(struct iwx_softc *);
    void   iwx_reset_rx_rings(struct iwx_softc *);
    int    iwx_prepare_rss(struct iwx_softc *);
    int    iwx_fill_rx_pool(struct iwx_softc *);
    int    iwx_sync_rx_queues(struct iwx_softc *, struct iwx_rxba_data *);
    void   iwx_rx_queue_notif(struct iwx_softc *, struct iwx_rx_packet *, unsigned, struct mbuf_list *);
    int    iwx_configure_rss(struct iwx_softc *);
    void   iwx_publish_rx_credits(struct iwx_softc *, unsigned);
    int    iwx_alloc_rx_ring(struct iwx_softc *, unsigned);
    void    iwx_disable_rx_dma(struct iwx_softc *);
    void    iwx_reset_rx_ring(struct iwx_softc *, struct iwx_rx_ring *);
    void    iwx_free_rx_ring(struct iwx_softc *, struct iwx_rx_ring *);
    void    iwx_tx_ring_init(struct iwx_softc *, struct iwx_tx_ring *, int);
    int    iwx_alloc_tx_ring(struct iwx_softc *, struct iwx_tx_ring *, uint32_t, bus_size_t);
    void    iwx_discard_tx_slot(struct iwx_softc *, struct iwx_tx_data *);
    void    iwx_reset_tx_ring(struct iwx_softc *, struct iwx_tx_ring *);
    void    iwx_free_tx_ring(struct iwx_softc *, struct iwx_tx_ring *);
    void    iwx_enable_rfkill_int(struct iwx_softc *);
    int    iwx_check_rfkill(struct iwx_softc *);
    void    iwx_enable_interrupts(struct iwx_softc *);
    void    iwx_enable_fwload_interrupt(struct iwx_softc *);
    void    iwx_restore_interrupts(struct iwx_softc *);
    void    iwx_disable_interrupts(struct iwx_softc *);
    void    iwx_ict_reset(struct iwx_softc *);
    int    iwx_set_hw_ready(struct iwx_softc *);
    int    iwx_prepare_card_hw(struct iwx_softc *);
    void    iwx_force_power_gating(struct iwx_softc *);
    void    iwx_clear_persistence_bit(struct iwx_softc *);
    void    iwx_apm_config(struct iwx_softc *);
    int    iwx_apm_init(struct iwx_softc *);
    void    iwx_apm_stop(struct iwx_softc *);
    void    iwx_sw_reset(struct iwx_softc *);
    bool    iwx_pcie_flr(struct iwx_softc *);
    int    iwx_allow_mcast(struct iwx_softc *);
    void   iwx_awdl_mcast_variant(struct iwx_softc *, uint8_t);
    void    iwx_init_msix_hw(struct iwx_softc *);
    void    iwx_conf_msix_hw(struct iwx_softc *, int);
    int    iwx_start_hw(struct iwx_softc *);
    int     iwx_fw_reset_handshake(struct iwx_softc *);
    void    iwx_stop_device(struct iwx_softc *);
    void    iwx_free_gen3_fw_and_mld_state(struct iwx_softc *);
    void    iwx_nic_config(struct iwx_softc *);
    int    iwx_nic_rx_init(struct iwx_softc *);
    int    iwx_nic_init(struct iwx_softc *);
    int     iwx_tvqm_alloc_txq(struct iwx_softc *, int, int);
    int     iwx_tvqm_enable_txq(struct iwx_softc *, int, int, uint32_t, int sta_id = IWX_STATION_ID, const iwx_legacy_peer *owner = nullptr, uint32_t ownerEpoch = 0);
    void    iwx_post_alive(struct iwx_softc *);
    int iwx_send_time_event_cmd(struct iwx_softc *sc,
                            const struct iwx_time_event_cmd *cmd);
    void    iwx_protect_session(struct iwx_softc *, struct iwx_node *, uint32_t,
            uint32_t);
    int    iwx_schedule_protect_session(struct iwx_softc *, struct iwx_node *, uint32_t);
    int     iwx_cancel_session_protection(struct iwx_softc *, struct iwx_node *);
    void    iwx_unprotect_session(struct iwx_softc *, struct iwx_node *);
    uint8_t iwx_fw_valid_tx_ant(struct iwx_softc *sc);
    uint8_t iwx_fw_valid_rx_ant(struct iwx_softc *sc);
    void    iwx_init_channel_map(struct iwx_softc *, uint16_t *, uint32_t *, int, const char *, const char *);
    void    iwx_setup_ht_rates(struct iwx_softc *);
    void    iwx_setup_vht_rates(struct iwx_softc *);
    void    iwx_setup_he_rates(struct iwx_softc *);
    int     iwx_config_he_sta(struct iwx_softc *, struct ieee80211_node *);
    int    iwx_mimo_enabled(struct iwx_softc *);
    static void    iwx_mac_ctxt_task(void *);
    static void    iwx_chan_ctxt_task(void *);
    static void    iwx_updateprot(struct ieee80211com *);
    static void    iwx_updateslot(struct ieee80211com *);
    static void    iwx_updateedca(struct ieee80211com *);
    static void    iwx_updatedtim(struct ieee80211com *);
    void    iwx_init_reorder_buffer(struct iwx_reorder_buffer *, uint16_t,
            uint16_t);
    int     iwx_setup_rx_windows(struct iwx_softc *, struct iwx_rxba_data *, uint16_t, uint16_t);
    void    iwx_clear_reorder_buffer(struct iwx_softc *, struct iwx_rxba_data *);
    static int    iwx_ampdu_rx_start(struct ieee80211com *, struct ieee80211_node *,
            uint8_t);
    static void    iwx_ampdu_rx_stop(struct ieee80211com *, struct ieee80211_node *,
            uint8_t);
    static void    iwx_rx_ba_session_expired(void *);
    static void    iwx_reorder_timer_expired(void *);
    static void    iwx_update_chw(struct ieee80211com *);
    int     iwx_rx_ba_config(struct iwx_softc *, uint32_t, uint32_t, uint8_t,
                             uint16_t, uint16_t, bool, uint32_t &, uint32_t * = nullptr);
    int     iwx_sta_rx_agg(struct iwx_softc *, struct ieee80211_node *, uint8_t,
                           uint16_t, uint16_t, int, int);
    static int    iwx_ampdu_tx_start(struct ieee80211com *, struct ieee80211_node *,
            uint8_t);
    static void    iwx_ampdu_tx_stop(struct ieee80211com *, struct ieee80211_node *,
            uint8_t);
    static void    iwx_ba_task(void *);

    int    iwx_set_mac_addr_from_csr(struct iwx_softc *, struct iwx_nvm_data *);
    int    iwx_is_valid_mac_addr(const uint8_t *);
    int    iwx_nvm_get(struct iwx_softc *);
    int    iwx_load_firmware(struct iwx_softc *);
    void   iwx_set_ltr(struct iwx_softc *);
    int    iwx_start_fw(struct iwx_softc *);
    int    iwx_send_tx_ant_cfg(struct iwx_softc *, uint8_t);
    int    iwx_send_phy_cfg_cmd(struct iwx_softc *);
    int    iwx_load_ucode_wait_alive(struct iwx_softc *);
    int    iwx_send_dqa_cmd(struct iwx_softc *);
    int    iwx_run_init_mvm_ucode(struct iwx_softc *, int);
    int    iwx_config_ltr(struct iwx_softc *);
    void    iwx_update_rx_desc(struct iwx_softc *, struct iwx_rx_ring *, int,
            int);
    int    iwx_rx_addbuf(struct iwx_softc *, int, int);
    int    iwx_rxmq_get_signal_strength(struct iwx_softc *, struct iwx_rx_mpdu_desc *);
    void    iwx_rx_rx_phy_cmd(struct iwx_softc *, struct iwx_rx_packet *,
            struct iwx_rx_data *);
    void iwx_update_phy_load(struct iwx_softc *, const uint8_t *, size_t);
    int    iwx_rx_hwdecrypt(struct iwx_softc *, mbuf_t, uint32_t,
            struct ieee80211_rxinfo *, struct ieee80211com * = nullptr);
    int    iwx_ccmp_decap(struct iwx_softc *, mbuf_t,
                          struct ieee80211_node *, struct ieee80211_rxinfo *,
                          struct ieee80211com * = nullptr);
    void    iwx_rx_frame(struct iwx_softc *, mbuf_t, int, uint32_t, int, int,
           uint32_t, struct ieee80211_rxinfo *, struct mbuf_list *,
           struct ieee80211com * = nullptr);
    void iwx_rx_mpdu_mq(struct iwx_softc *sc, mbuf_t m, void *pktdata,
                        size_t packet_len, unsigned awdl_flags, struct mbuf_list *ml, unsigned rxq);
    void    iwx_rx_tx_cmd_single(struct iwx_softc *, struct iwx_rx_packet *,
            struct iwx_tx_data *, bool);
    void iwx_txd_done(struct iwx_softc *sc, struct iwx_tx_data *txd);
#ifndef AIRPORT_VTD
    bool iwx_tx_bounce_tbs(struct iwx_softc *sc, struct iwx_tx_data *data, mbuf_t m,
                           struct IOPhysicalSegment *segs, int nsegs);
    void iwx_tx_bounce_free(struct iwx_tx_data *data);
#endif
    void iwx_clear_oactive(struct iwx_softc *sc, struct iwx_tx_ring *ring);
    void iwx_ampdu_txq_advance(struct iwx_softc *sc, struct iwx_tx_ring *ring, int idx,
                               const struct iwx_compressed_ba_notif *ba = nullptr);
    void iwx_rx_tx_ba_notif(struct iwx_softc *sc, struct iwx_rx_packet *pkt, struct iwx_rx_data *data);
    void    iwx_rx_tx_cmd(struct iwx_softc *, struct iwx_rx_packet *,
            struct iwx_rx_data *);
    void    iwx_rx_bmiss(struct iwx_softc *, struct iwx_rx_packet *,
            struct iwx_rx_data *);
    int    iwx_binding_cmd(struct iwx_softc *, struct iwx_node *, uint32_t);
    int    iwx_phy_ctxt_cmd_uhb(struct iwx_softc *, struct iwx_phy_ctxt *, uint8_t,
                                uint8_t, uint32_t, uint32_t);
    int    iwx_phy_ctxt_cmd_v3(struct iwx_softc *, struct iwx_phy_ctxt *, uint8_t,
                                uint8_t, uint32_t, uint32_t);
    int    iwx_phy_ctxt_cmd(struct iwx_softc *, struct iwx_phy_ctxt *, uint8_t,
            uint8_t, uint32_t, uint32_t);
    int    iwx_send_cmd(struct iwx_softc *, struct iwx_host_cmd *);
    int    iwx_send_cmd_impl(struct iwx_softc *, struct iwx_host_cmd *);
    int    iwx_wait_notification(struct iwx_softc *, int *, int, uint32_t);
    void   iwx_bz_boot_snapshot(struct iwx_softc *, const char *);
    int    iwx_send_cmd_pdu(struct iwx_softc *, uint32_t, uint32_t, uint16_t,
            const void *);
    int    iwx_send_cmd_status(struct iwx_softc *, struct iwx_host_cmd *,
            uint32_t *);
    int    iwx_send_cmd_pdu_status(struct iwx_softc *, uint32_t, uint16_t,
            const void *, uint32_t *);
    void    iwx_free_resp(struct iwx_softc *, struct iwx_host_cmd *);
    void    iwx_cmd_done(struct iwx_softc *, int, int, int);
    const struct iwx_rate *iwx_tx_fill_cmd(struct iwx_softc *, struct iwx_node *,
            struct ieee80211_frame *, uint32_t *, uint32_t *);
    uint32_t iwx_get_tx_ant(struct iwx_softc *sc, struct ieee80211_node *ni,
                            const struct iwx_rate *rinfo, int type, struct ieee80211_frame *wh);
    void    iwx_toggle_tx_ant(struct iwx_softc *sc, uint8_t *ant);
    static bool iwx_tx_length_fits(const iwx_softc *sc, size_t bytes)
    {
        // The upper bits encode fetch chunks. AX210 counts bytes, earlier devices count dwords.
        return bytes <= (sc->sc_device_family >= IWX_DEVICE_FAMILY_AX210 ? 0x3fff : 4 * 0xfff);
    }
    void    iwx_tx_update_byte_tbl(struct iwx_softc *, struct iwx_tx_ring *, int, uint16_t, uint16_t);
    int    iwx_tx(struct iwx_softc *, mbuf_t, struct ieee80211_node *, int);
    int    iwx_flush_sta_tids(struct iwx_softc *, int, uint16_t);
    int    iwx_flush_sta(struct iwx_softc *, struct iwx_node *);
    int    iwx_drain_sta(struct iwx_softc *sc, struct iwx_node *, int);
    int    iwx_beacon_filter_send_cmd(struct iwx_softc *,
            struct iwx_beacon_filter_cmd *);
    int    iwx_update_beacon_abort(struct iwx_softc *, struct iwx_node *, int);
    void    iwx_power_build_cmd(struct iwx_softc *, struct iwx_node *,
            struct iwx_mac_power_cmd *);
    uint8_t iwx_tlc_config_version(struct iwx_softc *sc)
    {
        return iwx_lookup_cmd_ver(sc, IWX_DATA_PATH_GROUP, IWX_TLC_MNG_CONFIG_CMD);
    }
    int    iwx_send_mac_power(struct iwx_softc *, struct iwx_mac_power_cmd &);
    int    iwx_send_rlc_v2(struct iwx_softc *, uint32_t, unsigned, unsigned);
    int    iwx_power_mac_update_mode(struct iwx_softc *, struct iwx_node *);
    int    iwx_power_update_device(struct iwx_softc *);
    int    iwx_enable_beacon_filter(struct iwx_softc *, struct iwx_node *);
    int    iwx_disable_beacon_filter(struct iwx_softc *);
    int    iwx_add_sta_cmd(struct iwx_softc *, struct iwx_node *, int);
    int    iwx_add_aux_sta(struct iwx_softc *);
    int    iwx_rm_sta_cmd(struct iwx_softc *, struct iwx_node *);
    int    iwx_rm_sta(struct iwx_softc *, struct iwx_node *);
    uint8_t iwx_umac_scan_fill_channels(struct iwx_softc *sc,
                                struct iwx_scan_channel_cfg_umac *chan, int n_ssids, int bgscan);
    int    iwx_fill_probe_req(struct iwx_softc *, struct iwx_scan_probe_req *, bool wfd = false);
    int    iwx_config_umac_scan(struct iwx_softc *);
    int    iwx_umac_scan(struct iwx_softc *, int);
    int    iwx_umac_scan_v14(struct iwx_softc *, int);
    int    iwx_umac_scan_v17(struct iwx_softc *, int);
    void    iwx_mcc_update(struct iwx_softc *, struct iwx_mcc_chub_notif *);
    uint8_t    iwx_ridx2rate(struct ieee80211_rateset *, int);
    int    iwx_rval2ridx(int);
    int    iwx_rate2idx(int);
    void    iwx_ack_rates(struct iwx_softc *, struct iwx_node *, int *, int *);
    void    iwx_mac_ctxt_cmd_common(struct iwx_softc *, struct iwx_node *,
            struct iwx_mac_ctx_cmd *, uint32_t);
    void    iwx_mac_ctxt_cmd_fill_sta(struct iwx_softc *, struct iwx_node *,
            struct iwx_mac_data_sta *, int);
    int    iwx_mac_ctxt_cmd(struct iwx_softc *, struct iwx_node *, uint32_t, int);
    int    iwx_clear_statistics(struct iwx_softc *);
    int    iwx_update_quotas(struct iwx_softc *, struct iwx_node *, int);
    void    iwx_add_task(struct iwx_softc *, struct taskq *, struct task *);
    void    iwx_del_task(struct iwx_softc *, struct taskq *, struct task *);
    int    iwx_scan(struct iwx_softc *);
    static int    iwx_bgscan(struct ieee80211com *);
    static int    iwx_awdl_listen(struct ieee80211com *, uint8_t, uint16_t);
    static int    iwx_awdl_tx(struct ieee80211com *, uint8_t, const uint8_t *, size_t);
    static size_t iwx_awdl_tx_amsdu_limit(struct ieee80211com *, const uint8_t *, uint8_t tid);
    static void   iwx_awdl_peer_cache(struct ieee80211com *, uint32_t, const uint8_t *, int);
    static int    iwx_awdl_key(struct ieee80211com *, const uint8_t *, uint8_t,
                        const uint8_t *, uint8_t, uint32_t, uint64_t, int);
    static int    iwx_awdl_crypto(struct ieee80211com *, mbuf_t *, int);
    static int    iwx_awdl_set_encryption(struct ieee80211com *, uint32_t);
    static int    iwx_awdl_set_low_latency(struct ieee80211com *, int);
    void   iwx_awdl_clear_keys(struct iwx_softc *);
    int    iwx_awdl_update_low_latency(struct iwx_softc *);
    int    iwx_awdl_tx_frame(struct iwx_softc *, const uint8_t *, size_t, int, uint8_t, uint32_t *token = nullptr);
    int    iwx_awdl_configure_tlc(struct iwx_softc *, uint32_t, uint8_t, uint8_t,
               const struct ieee80211_ie_htcap *, const struct ieee80211_ie_vhtcap *, uint16_t maxMpduLen = 0,
               bool peerHe = false);
    static void iwx_awdl_peer_task(void *);
    static void iwx_awdl_sta_coex_task(void *);
    static void iwx_awdl_listen_rebuild_task(void *);
    int iwx_awdl_secondary_update(struct iwx_softc *, unsigned);
    int iwx_awdl_secondary_remove(struct iwx_softc *, unsigned);
    int iwx_awdl_secondary_txq(struct iwx_softc *, const uint8_t *, bool, bool, bool neighbor = false);
    static void iwx_record_sta_config(struct iwx_softc *, const char *,
        const struct iwx_mld_sta_cfg_cmd_v2 *);
    ItlFtm::Capabilities ftmCapabilities() override;
    int setFtmKey(const ItlFtm::PeerKey &) override;
    int startFtm(const ItlFtm::Request &, ItlFtm::Completion, void *) override;
    int cancelFtm(uint64_t) override;
    int abortFtm(uint64_t, ItlFtm::End);
    static void iwx_ftm_timeout(void *);
    void iwx_ftm_response(struct iwx_softc *, struct iwx_rx_packet *);
    void observeTiming(const uint8_t *peer) override;
    static void iwx_timing_timeout(void *);
    void iwx_timing_notification(struct iwx_softc *, struct iwx_rx_packet *);
    int iwx_sap_setup(struct iwx_softc *);
    int iwx_sap_setup_legacy(struct iwx_softc *);
    int iwx_sap_teardown(struct iwx_softc *);
    int iwx_sap_teardown_legacy(struct iwx_softc *);
    void iwx_sap_reset_soft_state(struct iwx_softc *, bool);
    int iwx_sap_demote_awdl(struct iwx_softc *);
    int iwx_sap_restore_awdl(struct iwx_softc *);
    int iwx_sap_beacon(struct iwx_softc *);
    int iwx_sap_update_ies(struct iwx_softc *);
    int iwx_sap_change_channel(struct iwx_softc *, uint8_t);
    int iwx_sap_program_legacy_phy(struct iwx_softc *, uint8_t);
    int iwx_sap_bind_phy(struct iwx_softc *, struct iwx_phy_ctxt);
    int iwx_sap_update_quota(struct iwx_softc *);
    int iwx_sap_add_client(struct iwx_softc *, const uint8_t *, uint16_t);
    int iwx_sap_remove_client(struct iwx_softc *, const uint8_t *, uint16_t);
    int iwx_sap_install_key(struct iwx_softc *, const ItlSapKey &, bool);
    int iwx_sap_install_key_legacy(struct iwx_softc *, const ItlSapKey &, bool);
    int iwx_sap_tx_mpdu(struct iwx_softc *, struct ieee80211com *, mbuf_t,
                        struct ieee80211_node *, int);
    uint8_t iwx_sap_channel(struct iwx_softc *, uint8_t);
    uint8_t iwx_sap_alloc_tsf(struct iwx_softc *);
    void iwx_sap_free_tsf(struct iwx_softc *, uint8_t);
    struct ieee80211com *iwx_rx_ic(struct iwx_softc *,
                                   const struct ieee80211_frame *);
    static void iwx_sap_start(struct _ifnet *);
    static void iwx_sap_newassoc(struct ieee80211com *, struct ieee80211_node *, int);
    static void iwx_sap_node_leave(struct ieee80211com *, struct ieee80211_node *);
    static int iwx_sap_set_key(struct ieee80211com *, struct ieee80211_node *,
                               struct ieee80211_key *);
    static void iwx_sap_delete_key(struct ieee80211com *, struct ieee80211_node *,
                                   struct ieee80211_key *);

    static bool iwx_legacy_ready(const struct iwx_softc *);
    void   iwx_legacy_ba_step(struct iwx_softc *, struct iwx_legacy_peer &, struct iwx_legacy_ba_request &);
    int    iwx_legacy_ba_peer_add(struct iwx_softc *, struct iwx_legacy_peer &, const uint8_t *);
    int    iwx_legacy_ba_peer_remove(struct iwx_softc *, struct iwx_legacy_peer &);
    void   iwx_legacy_ba_publish(struct iwx_softc *, struct iwx_legacy_peer &);
    static int iwx_awdl_rx_ba(struct ieee80211com *, const uint8_t *, uint8_t, uint16_t, uint16_t, int, const uint8_t *, uint8_t);
    int    iwx_awdl_rx_window_open(struct iwx_softc *, uint32_t, uint8_t, uint8_t,
                                   uint16_t, uint16_t, uint8_t);
    int    iwx_awdl_rx_window_close(struct iwx_softc *, uint8_t, int);
    int iwx_awdl_ba_apply(struct iwx_softc *, uint8_t, uint8_t, uint16_t, uint16_t, int,
                          uint8_t = 0, uint32_t * = nullptr);
    void iwx_awdl_ba_reply(struct iwx_softc *);
    static bool iwx_awdl_service_ba(struct ieee80211com *);
    void iwx_legacy_tx_ba_step(struct iwx_softc *, struct iwx_legacy_peer &);
    void iwx_legacy_tx_ba_rx(struct iwx_softc *, struct iwx_legacy_peer &, const struct ieee80211_frame *, size_t, uint8_t);
    void iwx_legacy_tx_ba_request(struct iwx_softc *, struct iwx_legacy_peer &);
    int    iwx_awdl_listen_v14(struct iwx_softc *, uint8_t, uint16_t);
    static void iwx_awdl_stop(struct ieee80211com *);
    int    iwx_awdl_listen_abort(struct iwx_softc *);
    int    iwx_aux_roc(struct iwx_softc *, uint8_t, uint16_t);
    int    iwx_legacy_binding_cmd(struct iwx_softc *, struct iwx_phy_ctxt *, uint32_t, uint8_t,
                                  uint8_t second = 0, const iwx_legacy_share *station = nullptr,
                                  bool *refused = nullptr);
    int    iwx_legacy_move(struct iwx_softc *, uint8_t, bool);
    int    iwx_p2p_setup(struct iwx_softc *, uint8_t, enum iwx_awdl_roc_kind);
    int    iwx_p2p_set_channel(struct iwx_softc *, uint8_t);
    int    iwx_p2p_roc(struct iwx_softc *, uint8_t, uint16_t,
                       enum iwx_awdl_roc_kind = IWX_AWDL_ROC_P2P_DISC);
    int    iwx_p2p_session_cmd(struct iwx_softc *, uint32_t, uint32_t);
    void   iwx_p2p_roc_event(struct iwx_softc *, int, bool);
    int    iwx_mld_p2p_setup(struct iwx_softc *);
    int    iwx_mld_p2p_stop(struct iwx_softc *);
    int    iwx_mld_p2p_mac_cmd(struct iwx_softc *, uint32_t, bool, bool, bool = false);
    int    iwx_mld_aux_sta_add(struct iwx_softc *, bool = false);
    int    iwx_mld_roc_cancel(struct iwx_softc *);
    int    iwx_mld_listener_setup(struct iwx_softc *, uint8_t);
    int    iwx_legacy_awdl_queue(struct iwx_softc *, struct iwx_phy_ctxt *, uint8_t, uint8_t, int &);
    int    iwx_legacy_awdl_unbind(struct iwx_softc *, struct iwx_phy_ctxt *, uint8_t, bool);
    enum class LegacyRelease { Retune, Stop, SharePhy };
    int    iwx_legacy_listener_release(struct iwx_softc *, LegacyRelease);
    int    iwx_legacy_listener_setup(struct iwx_softc *);
    int    iwx_legacy_protection_setup(struct iwx_softc *);
    static int iwx_awdl_peer_pause(struct ieee80211com *, const uint8_t (*)[IEEE80211_ADDR_LEN], unsigned);
    int    iwx_legacy_listener_mac(struct iwx_softc *, uint32_t, uint8_t);
    void   iwx_legacy_peer_step(struct iwx_softc *);
    void   iwx_legacy_filter_step(struct iwx_softc *);
    void   iwx_legacy_listener_refit(struct iwx_softc *, uint8_t);
    int    iwx_legacy_peer_pause(struct iwx_softc *, const uint8_t (*)[IEEE80211_ADDR_LEN], unsigned);
    void   iwx_legacy_resume(struct iwx_softc *, struct iwx_legacy_peer &);
    void   iwx_awdl_listener_refit(struct iwx_softc *, uint8_t requested = 0);
    uint8_t iwx_awdl_standing_channel(struct iwx_softc *, uint8_t preferred = 0);
    int    iwx_awdl_go_beacon(struct iwx_softc *);
    int    iwx_awdl_discovery_cancel(struct iwx_softc *);
    int    iwx_awdl_discovery_window(struct iwx_softc *, uint64_t, uint8_t);
    int    iwx_legacy_awdl_context(struct iwx_softc *, struct iwx_phy_ctxt *, uint8_t, bool);
    int    iwx_awdl_mld_standing_stop(struct iwx_softc *, bool, bool notifyBa = false);
    int    iwx_mld_listener_link(struct iwx_softc *, uint32_t, uint32_t, uint32_t);
    int    iwx_mld_roc_cmd(struct iwx_softc *, uint32_t, uint32_t, uint32_t);
    void   iwx_mld_roc_notif(struct iwx_softc *, struct iwx_rx_packet *);
    void   iwx_mld_roc_block_emlsr(struct iwx_softc *);
    void   iwx_mld_roc_unblock_emlsr(struct iwx_softc *);

    int    iwx_aux_roc_add_sta(struct iwx_softc *, uint8_t);
    void   iwx_aux_roc_rm_sta(struct iwx_softc *);
    void   iwx_aux_roc_sync_counters(struct iwx_softc *);
    int    iwx_umac_scan_abort(struct iwx_softc *);
    int    iwx_scan_abort(struct iwx_softc *);
    static void iwx_wcl_scan_abort(struct ieee80211com *);
    static void iwx_scan_abort_task(void *);
    int    iwx_rs_rval2idx(uint8_t);
    uint16_t iwx_rs_ht_rates(struct iwx_softc *, struct ieee80211_node *, int);
    uint16_t iwx_rs_fw_get_config_flags(struct iwx_softc *sc, struct ieee80211_node *ni);
    int    iwx_rs_init(struct iwx_softc *, struct iwx_node *, bool update, bool awdlPeer = false, uint8_t awdlStation = IWX_AWDL_PEER_STA_ID);
    void iwx_rs_update(struct iwx_softc *sc, struct iwx_tlc_update_notif *notif);
    static void iwx_rs_reset_amsdu(struct iwx_node *);
    int    iwx_enable_mgmt_queue(struct iwx_softc *, int sta_id = IWX_STATION_ID);
    int    iwx_phy_ctxt_apply(struct iwx_softc *, struct iwx_phy_ctxt *, struct iwx_phy_ctxt,
                              uint8_t, uint8_t, uint32_t);
    int    iwx_phy_ctxt_update(struct iwx_softc *, struct iwx_phy_ctxt *,
                               struct ieee80211_channel *, uint8_t, uint8_t, uint32_t);
    int    iwx_auth(struct iwx_softc *, bool reuseMac = false);
    int    iwx_deauth(struct iwx_softc *, bool retainMac = false);
    int    iwx_run(struct iwx_softc *);
    int    iwx_run_stop(struct iwx_softc *, bool peerDisconnected);
    static struct ieee80211_node *iwx_node_alloc(struct ieee80211com *);
    static int    iwx_set_key(struct ieee80211com *, struct ieee80211_node *,
           struct ieee80211_key *);
    static int    iwx_set_key_hw(struct ieee80211com *, struct ieee80211_node *,
           struct ieee80211_key *);
    static void    iwx_setkey_task(void *);
    static void    iwx_delete_key(struct ieee80211com *,
           struct ieee80211_node *, struct ieee80211_key *);
    int    iwx_media_change(struct _ifnet *);
    static void    iwx_newstate_task(void *);
    static void    iwx_scan_task(void *);
    static int     iwx_defer_sae_join(struct ieee80211com *, const uint8_t *, int);
    static void    iwx_sae_join_task(void *);
    void iwx_mld_modify_link_fill(iwx_softc *, iwx_node *, iwx_mld_link_config_cmd *, int, int);
    int iwx_mld_mac_ctxt_cmd(iwx_softc *, iwx_node *, uint32_t, int, bool authorized = false);
    int iwx_mld_add_link(iwx_softc *, iwx_node *, int);
    static int iwx_mld_authorize_sta(ieee80211com *, ieee80211_node *);
    int iwx_mld_program_link_sta(iwx_softc *, iwx_node *, int, int, bool);
    int iwx_mld_add_sta_cmd(iwx_softc *, iwx_node *, int);
    int iwx_mld_wait_sta_queues_empty(iwx_softc *, int);
    int iwx_mld_flush_sta_queues(iwx_softc *);
    int iwx_mld_remove_sta_queues(iwx_softc *);
    int iwx_mld_remove_sta_keys(iwx_softc *, iwx_node *);
    int iwx_mld_remove_link(iwx_softc *, iwx_node *, int);
    int iwx_mld_rm_sta_cmd(iwx_softc *, iwx_node *);
    void iwx_mld_rm_sta_local(iwx_softc *, iwx_node *);
    int iwx_mld_auth(iwx_softc *, bool reuseMac);
    int iwx_mld_run(iwx_softc *);
    int iwx_mld_run_stop(iwx_softc *);
    int iwx_mld_deauth(iwx_softc *, bool retainMac = false);
    int iwx_mld_set_key(iwx_softc *, ieee80211_node *, ieee80211_key *, int);
    int iwx_mld_queue_cmd(iwx_softc *, uint32_t, int, int, uint32_t, uint64_t, uint64_t, uint16_t *, uint16_t *);
    int iwx_mld_set_fw_link_active(iwx_softc *, int, int);
    int iwx_mld_update_active_links(iwx_softc *, uint8_t, uint8_t, bool);
    bool iwx_mld_associated_channels_valid(iwx_softc *);
    bool iwx_mld_associated_channel_usable(iwx_softc *);
    int iwx_mld_restrict_eht(iwx_softc *);
#ifdef AIRPORT_WCL
    uint8_t iwx_mld_select_links(iwx_softc *, uint8_t *, bool *);
    void iwx_mld_apply_link_selection(iwx_softc *);
    bool iwx_mld_mlo_scan(iwx_softc *);
    void iwx_mld_mlo_scan_done(iwx_softc *);
    void iwx_mld_bt_changed(iwx_softc *);
    int iwx_mld_request_periodic_stats(iwx_softc *, bool);
    void iwx_mld_handle_stats_oper_notif(iwx_softc *, struct iwx_rx_packet *);
    void iwx_mld_handle_beacon_filter_notif(iwx_softc *, struct iwx_rx_packet *);
    void iwx_mld_emlsr_start(iwx_softc *);
    void iwx_mld_emlsr_stop(iwx_softc *);
    static void iwx_mld_exit_emlsr(iwx_softc *, int);
    static void iwx_mld_note_emlsr_exit(iwx_softc *, int);

    static void iwx_mld_tpt_timer(void *);
    static void iwx_mld_tpt_task(void *);

    static void iwx_ttlm_schedule(ieee80211com *);
    static int iwx_ttlm_apply(ieee80211com *, uint16_t);
#else
    // Without WCL there is no MLO or EMLSR; the firmware-notification dispatch still names these, so they exist as no-ops.
    void iwx_mld_handle_stats_oper_notif(iwx_softc *, struct iwx_rx_packet *);
    void iwx_mld_handle_beacon_filter_notif(iwx_softc *, struct iwx_rx_packet *);
    static void iwx_mld_exit_emlsr(iwx_softc *, int);
    static void iwx_mld_note_emlsr_exit(iwx_softc *, int);
    static void iwx_mld_tpt_timer(void *);
    static void iwx_mld_tpt_task(void *);
#endif
    static void iwx_mld_schedule_active_links(iwx_softc *, uint8_t, uint8_t, bool, bool);
    static void    iwx_mld_active_link_task(void *);
    static int    iwx_newstate(struct ieee80211com *, enum ieee80211_state, int);
    void    iwx_endscan(struct iwx_softc *, uint8_t, bool = true);
    void    iwx_fill_sf_command(struct iwx_softc *, struct iwx_sf_cfg_cmd *,
            struct ieee80211_node *);
    int    iwx_sf_config(struct iwx_softc *, int);
    int iwx_bt_station(struct iwx_softc *, const struct ieee80211_node *);
    int    iwx_send_bt_init_conf(struct iwx_softc *);
    int    iwx_send_soc_conf(struct iwx_softc *);
    int    iwx_send_update_mcc_cmd(struct iwx_softc *, const char *, uint8_t, bool manual = false);
    int iwx_configure_platform(struct iwx_softc *);
    int iwx_send_lari_config_cmd(struct iwx_softc *, const ItlLari::Tables &);
    int    iwx_process_mcc_request(struct iwx_softc *, const char *, uint8_t);
    int    iwx_send_temp_report_ths_cmd(struct iwx_softc *);
    int    iwx_init_hw(struct iwx_softc *);
    int    iwx_init(struct _ifnet *);
    static void    iwx_start(struct _ifnet *);
    void    iwx_leave_bss(struct iwx_softc *);
    void    iwx_stop(struct _ifnet *);
    static void    iwx_watchdog(struct _ifnet *);
    static int    iwx_ioctl(struct _ifnet *, u_long, caddr_t);
    const char *iwx_desc_lookup(uint32_t);
    void    iwx_nic_error(struct iwx_softc *);
    void    iwx_nic_umac_error(struct iwx_softc *);
    void    iwx_flip_address(uint8_t *);
    int    iwx_detect_duplicate(struct iwx_softc *, mbuf_t,
            struct iwx_rx_mpdu_desc *, struct ieee80211_rxinfo *);
    int    iwx_is_sn_less(uint16_t, uint16_t, uint16_t);
    void    iwx_release_frames(struct iwx_softc *, struct ieee80211_node *,
            struct iwx_rxba_data *, struct iwx_reorder_buffer *, uint16_t,
            struct mbuf_list *);
    int    iwx_oldsn_workaround(struct iwx_softc *, struct ieee80211_node *,
            int, struct iwx_reorder_buffer *, uint32_t, uint32_t);
    int    iwx_rx_reorder(struct iwx_softc *, mbuf_t, int,
            struct iwx_rx_mpdu_desc *, int, int, uint32_t,
            struct ieee80211_rxinfo *, struct mbuf_list *);
    int    iwx_rx_pkt_valid(struct iwx_rx_packet *);
    size_t iwx_rx_buf_used(struct iwx_softc *, const uint8_t *);
    void    iwx_rx_pkt(struct iwx_softc *, struct iwx_rx_data *,
            struct mbuf_list *, mbuf_t joined, unsigned rxq);
    void    iwx_start_refill();
    int     iwx_start_rx_workers();
    void    iwx_stop_rx_workers();
    void    iwx_collect_rx(unsigned);
    void    iwx_service_rss(unsigned);
    void    iwx_rx_fault(unsigned, int, int, int);
    void    iwx_notif_intr(struct iwx_softc *, unsigned rxq);
    static int    iwx_intr(OSObject *object, IOInterruptEventSource* sender, int count);
    static int    iwx_intr_msix(OSObject *object, IOInterruptEventSource* sender, int count);
    static int    iwx_match(IOPCIDevice *);
    int    iwx_preinit(struct iwx_softc *);
    void    iwx_attach_hook(struct device *);
    bool    iwx_attach(struct iwx_softc *, struct pci_attach_args *);
    static void    iwx_init_task(void *);
    static void    iwx_mcc_task(void *);
    int    iwx_activate(struct iwx_softc *, int);
    int    iwx_resume(struct iwx_softc *);

    ItlWowConfig wowConfig;
    bool wowEnabled;
    bool wowSupported;
    bool wowInD3;
    int iwx_d3_handshake(bool suspend);
    void iwx_sx_wakeup();
    void iwx_handle_wowlan_info(struct iwx_rx_packet *, int, unsigned rxq = 0);
#ifdef ITL_MACOS27
    bool updatingStationPower = false;
#endif
    
public:
    IOInterruptEventSource* fInterrupt;
    struct pci_attach_args pci;
    struct iwx_softc com;
#if __IO80211_TARGET >= __MAC_14_0
#define ITL_WFD_IWX 1
    class ItlDisplayRadio *displayRadio = nullptr;
    void wfdAttach(IOPCIDevice *);
    void wfdDetach();
    void wfdReset();
    int wfdYield();
    bool wfdReserved(const struct ieee80211com *awdl = nullptr) const;
    bool wfdReceive(const uint8_t *, size_t, uint32_t, uint8_t);
    bool wfdCompletion(int, int, bool);
#endif
};

#endif
