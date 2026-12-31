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
/*    $OpenBSD: if_iwxvar.h,v 1.13 2020/10/11 07:05:28 mpi Exp $    */

/*
 * Copyright (c) 2014 genua mbh <info@genua.de>
 * Copyright (c) 2014 Fixup Software Ltd.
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
#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_amrr.h>
#include <net80211/ieee80211_mira.h>
#include <net80211/ieee80211_radiotap.h>

#include <IOKit/network/IOMbufMemoryCursor.h>
#include <IOKit/IODMACommand.h>
#include <HAL/ItlTx.hpp>
#include <HAL/ItlSap.hpp>
#include <HAL/ItlBtCoex.hpp>

#define IWL_CFG_ANY (~0)

#define IWL_CFG_MAC_TYPE_PU        0x31
#define IWL_CFG_MAC_TYPE_PNJ        0x32
#define IWL_CFG_MAC_TYPE_TH        0x32
#define IWL_CFG_MAC_TYPE_QU        0x33
#define IWL_CFG_MAC_TYPE_QUZ        0x35
#define IWL_CFG_MAC_TYPE_QNJ        0x36
#define IWL_CFG_MAC_TYPE_SO        0x37
#define IWL_CFG_MAC_TYPE_SNJ        0x42
#define IWL_CFG_MAC_TYPE_SOF        0x43
#define IWL_CFG_MAC_TYPE_MA        0x44
#define IWL_CFG_MAC_TYPE_BZ        0x46
#define IWL_CFG_MAC_TYPE_GL        0x47
#define IWL_CFG_MAC_TYPE_SC        0x48
#define IWL_CFG_MAC_TYPE_SC2       0x49
#define IWL_CFG_MAC_TYPE_SC2F      0x4A
#define IWL_CFG_MAC_TYPE_BZ_W      0x4B

#define IWL_CFG_RF_TYPE_TH        0x105
#define IWL_CFG_RF_TYPE_TH1        0x108
#define IWL_CFG_RF_TYPE_JF2        0x105
#define IWL_CFG_RF_TYPE_JF1        0x108
#define IWL_CFG_RF_TYPE_HR2        0x10A
#define IWL_CFG_RF_TYPE_HR1        0x10C
#define IWL_CFG_RF_TYPE_GF        0x10D
#define IWL_CFG_RF_TYPE_MR        0x110
#define IWL_CFG_RF_TYPE_FM        0x112
#define IWL_CFG_RF_TYPE_WH        0x113

#define IWL_CFG_RF_ID_TH        0x1
#define IWL_CFG_RF_ID_TH1        0x1
#define IWL_CFG_RF_ID_JF        0x3
#define IWL_CFG_RF_ID_JF1        0x6
#define IWL_CFG_RF_ID_JF1_DIV        0xA
#define IWL_CFG_RF_ID_HR        0x7
#define IWL_CFG_RF_ID_HR1        0x4

#define IWL_CFG_NO_160            0x1
#define IWL_CFG_160            0x0

#define IWL_CFG_CORES_BT        0x0
#define IWL_CFG_CORES_BT_GNSS        0x5

#define IWL_CFG_NO_CDB            0x0
#define IWL_CFG_CDB            0x1

#define IWL_SUBDEVICE_RF_ID(subdevice)    ((u16)((subdevice) & 0x00F0) >> 4)
#define IWL_SUBDEVICE_NO_160(subdevice)    ((u16)((subdevice) & 0x0200) >> 9)
#define IWL_SUBDEVICE_CORES(subdevice)    ((u16)((subdevice) & 0x1C00) >> 10)

/* HW REV */
#define CSR_HW_REV_TYPE(_val)          (((_val) & 0x000FFF0) >> 4)

/* HW RFID */
#define CSR_HW_RFID_FLAVOR(_val)       (((_val) & 0x000000F) >> 0)
#define CSR_HW_RFID_DASH(_val)         (((_val) & 0x00000F0) >> 4)
#define CSR_HW_RFID_STEP(_val)         (((_val) & 0x0000F00) >> 8)
#define CSR_HW_RFID_TYPE(_val)         (((_val) & 0x0FFF000) >> 12)
#define CSR_HW_RFID_IS_CDB(_val)       (((_val) & 0x10000000) >> 28)
#define CSR_HW_RFID_IS_JACKET(_val)    (((_val) & 0x20000000) >> 29)

#define CSR_HW_REV_TYPE_MSK        (0x000FFF0)
#define CSR_HW_REV_TYPE_NONE        (0x00001F0)
#define CSR_HW_REV_TYPE_QNJ        (0x0000360)
#define CSR_HW_REV_TYPE_QNJ_B0        (0x0000364)
#define CSR_HW_REV_TYPE_QU_B0        (0x0000334)
#define CSR_HW_REV_TYPE_QU_C0        (0x0000338)
#define CSR_HW_REV_TYPE_QUZ        (0x0000354)
#define CSR_HW_REV_TYPE_HR_CDB        (0x0000340)
#define CSR_HW_REV_TYPE_SO        (0x0000370)
#define CSR_HW_REV_TYPE_TY        (0x0000420)

/* RF_ID value */
#define CSR_HW_RF_ID_TYPE_JF        (0x00105100)
#define CSR_HW_RF_ID_TYPE_HR        (0x0010A000)
#define CSR_HW_RF_ID_TYPE_HR1        (0x0010c100)
#define CSR_HW_RF_ID_TYPE_HRCDB        (0x00109F00)
#define CSR_HW_RF_ID_TYPE_GF        (0x0010D000)
#define CSR_HW_RF_ID_TYPE_GF4        (0x0010E000)

/* HW_RF CHIP ID  */
#define CSR_HW_RF_ID_TYPE_CHIP_ID(_val) (((_val) >> 12) & 0xFFF)

/* HW_RF CHIP STEP  */
#define CSR_HW_RF_STEP(_val) (((_val) >> 8) & 0xF)

struct iwx_rx_radiotap_header {
	struct ieee80211_radiotap_header wr_ihdr;
	uint64_t	wr_tsft;
	uint8_t		wr_flags;
	uint8_t		wr_rate;
	uint16_t	wr_chan_freq;
	uint16_t	wr_chan_flags;
	int8_t		wr_dbm_antsignal;
	int8_t		wr_dbm_antnoise;
} __packed;

#define IWX_RX_RADIOTAP_PRESENT						\
	((1 << IEEE80211_RADIOTAP_TSFT) |				\
	 (1 << IEEE80211_RADIOTAP_FLAGS) |				\
	 (1 << IEEE80211_RADIOTAP_RATE) |				\
	 (1 << IEEE80211_RADIOTAP_CHANNEL) |				\
	 (1 << IEEE80211_RADIOTAP_DBM_ANTSIGNAL) |			\
	 (1 << IEEE80211_RADIOTAP_DBM_ANTNOISE))

struct iwx_tx_radiotap_header {
	struct ieee80211_radiotap_header wt_ihdr;
	uint8_t		wt_flags;
	uint8_t		wt_rate;
	uint16_t	wt_chan_freq;
	uint16_t	wt_chan_flags;
} __packed;

#define IWX_TX_RADIOTAP_PRESENT						\
	((1 << IEEE80211_RADIOTAP_FLAGS) |				\
	 (1 << IEEE80211_RADIOTAP_RATE) |				\
	 (1 << IEEE80211_RADIOTAP_CHANNEL))

/* BZ/SC/SC2 c107 images reach 79 sections (including CPU/paging separators). */
#define IWX_UCODE_SECT_MAX 128

/*
 * fw_status is used to determine if we've already parsed the firmware file
 *
 * In addition to the following, status < 0 ==> -error
 */
#define IWX_FW_STATUS_NONE		0
#define IWX_FW_STATUS_INPROGRESS	1
#define IWX_FW_STATUS_DONE		2

enum iwx_ucode_type {
	IWX_UCODE_TYPE_REGULAR,
	IWX_UCODE_TYPE_INIT,
	IWX_UCODE_TYPE_WOW,
	IWX_UCODE_TYPE_REGULAR_USNIFFER,
	IWX_UCODE_TYPE_MAX
};

struct iwx_fw_onesect {
    void *fws_data;
    uint32_t fws_len;
    uint32_t fws_devoff;
};

struct iwx_fw_sects {
    struct iwx_fw_onesect fw_sect[IWX_UCODE_SECT_MAX];
    size_t fw_totlen;
    int fw_count;
};

struct iwx_fw_info {
	void *fw_rawdata;
	size_t fw_rawsize;
    void *pnvm_rawdata;
    size_t pnvm_rawsize;
	int fw_status;

	struct iwx_fw_sects fw_sects[IWX_UCODE_TYPE_MAX];
};

struct iwx_nvm_data {
	int n_hw_addrs;
	uint8_t hw_addr[ETHER_ADDR_LEN];

	int sku_cap_band_24GHz_enable;
	int sku_cap_band_52GHz_enable;
	int sku_cap_11n_enable;
    int sku_cap_11ac_enable;
    int sku_cap_11ax_enable;
	int sku_cap_amt_enable;
	int sku_cap_ipan_enable;
	int sku_cap_mimo_disable;
    int lar_enabled;
    bool vht160_supported;

	uint8_t valid_tx_ant, valid_rx_ant;

	uint16_t nvm_version;
};

/* max bufs per tfd the driver will use */
#define IWX_MAX_CMD_TBS_PER_TFD 2

struct iwx_host_cmd {
	const void *data[IWX_MAX_CMD_TBS_PER_TFD];
	struct iwx_rx_packet *resp_pkt;
	size_t resp_pkt_len;
	unsigned long _rx_page_addr;
	uint32_t _rx_page_order;
	int handler_status;

	uint32_t flags;
	uint16_t len[IWX_MAX_CMD_TBS_PER_TFD];
	uint8_t dataflags[IWX_MAX_CMD_TBS_PER_TFD];
	uint32_t id;
};

/*
 * DMA glue is from iwn
 */

struct iwx_dma_info {
#ifdef AIRPORT_VTD
    ItlDmaBuffer mapping;
#endif
	IOBufferMemoryDescriptor* buffer;
    bus_addr_t        paddr;
    void             *vaddr;
    bus_size_t        size;
    IOBufferMemoryDescriptor *bmd;
    IODMACommand *cmd;
};

struct iwx_pnvm_dma {
    struct iwx_dma_info image;
    struct iwx_dma_info segments[IWX_MAX_DRAM_ENTRY];
    int count;
};

#define IWX_TX_TRACE_COUNT 48
/* One TX_CMD as it went to the ring: enough to tell which frame a firmware assert named by queue and index. */
struct iwx_tx_trace {
	uint16_t qid, idx;
	uint8_t tid, fc0, fc1, ntbs;
	uint16_t len, hdrlen;
	uint32_t offload, flags, rate;
	uint16_t tb[4];
	uint8_t cross4g;
};

struct iwx_tx_data {
	bus_dmamap_t	map;
	bus_addr_t	cmd_paddr;
	mbuf_t m;
	struct iwx_node *in;
    struct ieee80211com *ic;
    int flags;
#define IWX_TXDATA_FLAG_CMD_IS_NARROW  0x01
#define IWX_TXDATA_FLAG_CMD_PENDING    0x02
#define IWX_TXDATA_FLAG_CMD_WAITING    0x04
#define IWX_TXDATA_FLAG_CMD_FAILED     0x08
    uint16_t host_cmd_id;
    uint8_t type;
    uint8_t tx_key_id;
    uint64_t host_tx_pn;
    uint32_t awdl_token;
    uint32_t awdl_peer_epoch;
    uint32_t awdl_cmd_rate;
    uint64_t awdl_queued_us;
    int32_t awdl_generation;
    uint16_t awdl_seq;
    uint8_t awdl_sta_id;
    uint8_t awdl_tid;
    uint8_t awdl_phy_id;
    uint8_t awdl_channel;
    uint8_t awdl_fc0;
    uint8_t awdl_fc1;
#ifndef AIRPORT_VTD
    /* Copy of the payload TBs that had to avoid a 4 GiB boundary; see iwx_tx_bounce_tbs(). */
    struct iwx_dma_info bounce;
    uint32_t bounce_used;
#endif
};

#define IWX_TX_CMD_SLOTS_PER_PAGE 8
#define IWX_TX_CMD_SLOT_STRIDE    512

struct iwx_tx_ring {
	struct iwx_dma_info	desc_dma;
	struct iwx_dma_info	cmd_dma;
	struct iwx_dma_info	bc_tbl;
	struct iwx_tfh_tfd	*desc;
	struct iwx_device_cmd	*cmd;
	struct iwx_dma_info	*cmd_pages;
	uint16_t		cmd_page_count;
	struct iwx_tx_data	data[IWX_MIN_256_BA_QUEUE_SIZE_GEN3];
    unsigned int    ring_count;
    unsigned int    hi_mark;
    unsigned int    low_mark;
	int			qid;
	int			queued;
	bool			awdl_tx_backpressure;
	int			cur;
	int			tail;
};

static inline struct iwx_device_cmd *
iwx_tx_cmd_slot(struct iwx_tx_ring *ring, int idx)
{
	if (ring->cmd_pages) {
		uint8_t *base = (uint8_t *)ring->cmd_pages[idx / IWX_TX_CMD_SLOTS_PER_PAGE].vaddr;
		return (struct iwx_device_cmd *)(base + (idx % IWX_TX_CMD_SLOTS_PER_PAGE) * IWX_TX_CMD_SLOT_STRIDE);
	}
	return &ring->cmd[idx];
}

static inline const struct iwx_device_cmd *
iwx_tx_cmd_slot(const struct iwx_tx_ring *ring, int idx)
{
	if (ring->cmd_pages) {
		const uint8_t *base = (const uint8_t *)ring->cmd_pages[idx / IWX_TX_CMD_SLOTS_PER_PAGE].vaddr;
		return (const struct iwx_device_cmd *)(base + (idx % IWX_TX_CMD_SLOTS_PER_PAGE) * IWX_TX_CMD_SLOT_STRIDE);
	}
	return &ring->cmd[idx];
}

#define IWX_MAX_RX_QUEUES 16
#define IWX_RX_MQ_RING_COUNT	512
// The arena maps whole pages. Split RB descriptors can address either half.
#define IWX_RBUF_SIZE		4096
#define IWX_RBUF_HALF           (IWX_RBUF_SIZE / 2)

#define IWX_RX_POLL_BUDGET 64

struct iwx_rx_data {
    uint64_t native_address;
    bool posted;
	mbuf_t m;
	bus_dmamap_t	map;
};

struct iwx_rx_ring {
	struct iwx_dma_info	free_desc_dma;
	struct iwx_dma_info	used_desc_dma;
	void			*desc;
	bus_addr_t		stat_addr;
	void	        *stat;
	struct iwx_rx_data	*data;
	int			count;
	int			cur;
	int			write;
	bool			discard_fragments;
    bool poll_pending;
    struct iwx_rx_worker *worker;
    struct iwx_rx_refill *refill;
    uint64_t batches;
    uint64_t direct_packets, join_copy_bytes;
    uint64_t refill_hits, refill_misses, refill_failures;
    int published;
    unsigned rb_size;
    uint64_t service_cookie;
    uint64_t completed;
};

#define IWX_FLAG_USE_ICT	0x01	/* using Interrupt Cause Table */
#define IWX_FLAG_RFKILL		0x02	/* radio kill switch is set */
#define IWX_FLAG_SCANNING	0x04	/* scan in progress */
#define IWX_FLAG_MAC_ACTIVE	0x08	/* MAC context added to firmware */
#define IWX_FLAG_BINDING_ACTIVE	0x10	/* MAC->PHY binding added to firmware */
#define IWX_FLAG_STA_ACTIVE	0x20	/* AP added to firmware station table */
#define IWX_FLAG_TE_ACTIVE	0x40	/* time event is scheduled */
#define IWX_FLAG_HW_ERR		0x80	/* hardware error occurred */
#define IWX_FLAG_SHUTDOWN	0x100	/* shutting down; new tasks forbidden */
#define IWX_FLAG_BGSCAN		0x200	/* background scan in progress */
#define IWX_FLAG_TXFLUSH    0x400   /* Tx queue flushing in progress */
#define IWX_FLAG_SCAN_ABORTING 0x800 /* scan completion is owned by abort */
#define IWX_FLAG_INIT_HW    0x1000  /* iwx_init owns firmware failure and retry */
#define IWX_FLAG_AWDL_DRAIN 0x2000  /* hold new STA payload while firmware drains */

struct iwx_ucode_status {
	uint32_t uc_lmac_error_event_table[2];
	uint32_t uc_umac_error_event_table;
	uint32_t uc_log_event_table;
	unsigned int error_event_table_tlv_status;

	int uc_ok;
	int uc_intr;
};

#define IWX_ERROR_EVENT_TABLE_LMAC1	(1 << 0)
#define IWX_ERROR_EVENT_TABLE_LMAC2	(1 << 1)
#define IWX_ERROR_EVENT_TABLE_UMAC	(1 << 2)

#define IWX_CMD_RESP_MAX PAGE_SIZE

/* lower blocks contain EEPROM image and calibration data */
#define IWX_OTP_LOW_IMAGE_SIZE_FAMILY_7000 	16384
#define IWX_OTP_LOW_IMAGE_SIZE_FAMILY_8000	32768

#define IWX_TE_SESSION_PROTECTION_MAX_TIME_MS 1000
#define IWX_TE_SESSION_PROTECTION_MIN_TIME_MS 400

enum IWX_CMD_MODE {
	IWX_CMD_ASYNC		= (1 << 0),
	IWX_CMD_WANT_RESP	= (1 << 1),
	IWX_CMD_SEND_IN_RFKILL	= (1 << 2),
};
enum iwx_hcmd_dataflag {
	IWX_HCMD_DFL_NOCOPY     = (1 << 0),
	IWX_HCMD_DFL_DUP        = (1 << 1),
};

#define IWX_NUM_PAPD_CH_GROUPS	9
#define IWX_NUM_TXP_CH_GROUPS	9

struct iwx_phy_ctxt {
	uint16_t id;
	uint16_t color;
	uint32_t ref;
	struct ieee80211_channel *channel;
	uint16_t mld_center_freq;
	uint8_t mld_width;
	uint8_t mld_config_valid;
	uint16_t mld_puncture;
};
static_assert(sizeof(iwx_phy_ctxt) == 24, "MLD puncture uses PHY tail padding");

struct iwx_bf_data {
	int bf_enabled;		/* filtering	*/
	int ba_enabled;		/* abort	*/
	int ave_beacon_signal;
	int last_cqm_event;
};

/**
 * struct iwx_self_init_dram - dram data used by self init process
 * @fw: lmac and umac dram data
 * @lmac_cnt: number of lmac sections in fw image
 * @umac_cnt: number of umac sections in fw image
 * @paging: paging dram data
 * @paging_cnt: number of paging sections needed by fw image
 */
struct iwx_self_init_dram {
	struct iwx_dma_info *fw;
	int lmac_cnt;
    int umac_cnt;
	struct iwx_dma_info *paging;
	int paging_cnt;
};


#define IWX_MAX_TID_COUNT 8
#define IWX_INVALID_QUEUE 0xFFFF
#define IWX_MLD_MAX_LINKS 4

struct iwx_tid_data {
    uint16_t seq_number;
    uint16_t next_reclaimed;
    uint16_t qid;
    uint16_t ssn;
};

#define    INFSLP    UINT64_MAX
#ifdef DELAY
#undef DELAY
#define DELAY IODelay
#endif

struct iwl_cfg_trans_params {
    int integrated;
    int device_family;
    int low_latency_xtal;
    int ltr_delay;
    int xtal_latency;
    int bisr_workaround;
};

struct iwl_cfg {
    struct iwl_cfg_trans_params trans;
    const char *name;
    const char *fwname;
    int device_family;
    int tx_with_siso_diversity;
    int uhb_supported;
    uint8_t max_tx_agg_size;
    uint16_t num_rbds;
};

/**
 * struct iwx_reorder_buffer - per ra/tid/queue reorder buffer
 * @head_sn: reorder window head sn
 * @num_stored: number of mpdus stored in the buffer
 * @buf_size: the reorder buffer size as set by the last addba request
 * @session: BAID shared by the hardware queues
 * @slots: MPDU entries owned by this queue
 * @last_amsdu: track last ASMDU SN for duplication detection
 * @last_sub_index: track ASMDU sub frame index for duplication detection
 * @reorder_timer: timer for frames are in the reorder buffer. For AMSDU
 *    it is the time of last received sub-frame
 * @removed: prevent timer re-arming
 * @valid: reordering is valid for this queue
 * @consec_oldsn_drops: consecutive drops due to old SN
 * @consec_oldsn_ampdu_gp2: A-MPDU GP2 timestamp to track
 *    when to apply old SN consecutive drop workaround
 * @consec_oldsn_prev_drop: track whether or not an MPDU
 *    that was single/part of the previous A-MPDU was
 *    dropped due to old SN
 */
struct iwx_reorder_buffer {
    uint16_t head_sn;
    uint16_t num_stored;
    uint16_t buf_size;
    uint16_t last_amsdu;
    uint8_t last_sub_index;
    uint16_t slot_mask;
    struct iwx_rxba_data *session;
    struct iwx_reorder_buf_entry *slots;
    CTimeout *reorder_timer;
    int removed;
    int valid;
    unsigned int consec_oldsn_drops;
    uint32_t consec_oldsn_ampdu_gp2;
    unsigned int consec_oldsn_prev_drop;
#define IWX_AMPDU_CONSEC_DROPS_DELBA    20
};

/**
 * struct iwx_reorder_buf_entry - reorder buffer entry per frame sequence number
 * @frames: list of mbufs stored (A-MSDU subframes share a sequence number)
 * @reorder_time: time the packet was stored in the reorder buffer
 */
struct iwx_reorder_buf_entry {
    struct mbuf_list frames;
    struct timeval reorder_time;
    uint32_t rx_pkt_status;
    int chanidx;
    int is_shortpre;
    uint32_t rate_n_flags;
    uint32_t device_timestamp;
    struct ieee80211_rxinfo rxi;
};

/**
 * struct iwx_rxba_data - BA session data
 * @sta_id: station id
 * @tid: tid of the session
 * @baid: baid of the session
 * @timeout: the timeout set in the addba request
 * @queue_count: number of initialized windows, including Q0
 * @last_rx: last rx timestamp, updated only if timeout passed from last update
 * @session_timer: timer to check if BA session expired, runs at 2 * timeout
 * @sc: softc pointer, needed for timer context
 * @reorder_buf: reorder buffer
 * @rss: additional windows, each with its own timer and allocated slots
 */
struct iwx_rxba_data {
    uint32_t sta_mask;
    uint8_t tid;
    uint8_t baid;
    uint16_t start_sn;
    uint16_t timeout;
    uint16_t queue_count;
    uint32_t epoch;
    uint8_t awdl_dialog;
    struct timeval last_rx;
    CTimeout *session_timer;
    struct iwx_softc *sc;
    struct iwx_reorder_buffer reorder_buf;
    struct iwx_reorder_buf_entry entries[IEEE80211_RX_BA_MAX_WINSZ];
    struct iwx_reorder_buffer rss[IWX_MAX_RX_QUEUES - 1];
};

struct iwx_rxq_sync_state {
    uint32_t cookie, epoch;
    int generation, done;
};

static inline struct iwx_reorder_buffer *
iwx_rx_window(struct iwx_rxba_data *rxba, unsigned queue)
{
    return queue ? &rxba->rss[queue - 1] : &rxba->reorder_buf;
}

/**
 * struct iwx_rxq_dup_data - per station per rx queue data
 * @last_seq: last sequence per tid for duplicate packet detection
 * @last_sub_frame: last subframe packet
 */
struct iwx_rxq_dup_data {
    uint16_t last_seq[IWX_MAX_TID_COUNT + 1];
    uint8_t last_sub_frame[IWX_MAX_TID_COUNT + 1];
};

struct iwx_ba_task_data {
    uint32_t        start_tidmask;
    uint32_t        stop_tidmask;
};

#ifdef AIRPORT_WCL
struct iwx_diagnostic {
    uint64_t uptime;
    const char *event;
    const char *function;
    uint32_t command;
    uint32_t response_length, response_word0, response_word1;
    uint8_t response_flags;
    uint16_t raw_status;
    int8_t tx_protected;
    int line, error, generation, flags, state, next_state, if_flags, mac_reconfig;
    volatile uint32_t sequence;
};
#endif

struct iwx_setkey_arg {
    uint32_t assoc_gen;
	struct ieee80211_node *ni;
	struct ieee80211_key *k;
    struct ieee80211_key expected;
};
#define IWX_SETKEY_NKEYS 4
#define IWX_AWDL_KEY_SLOTS 32

struct iwx_awdl_key {
	struct ieee80211_key key;
	uint8_t addr[IEEE80211_ADDR_LEN];
	uint8_t flags;
	uint8_t valid;
};

#include "iwx_be_config.h"
#include <HAL/ItlFtm.hpp>
#include "IwxTiming.hpp"
#include "AWDLSchedRestart.hpp"
#include "AWDLDroppedSessions.hpp"
#include <HAL/ItlAWDLLegacyPolicy.hpp>
#include <HAL/ItlAWDLHome.hpp>

// Per-peer ownership follows ForbiddenItlwm 11a7a84 (GPL-2.0),
// Copyright (C) 2026 retropineaple and contributors. Firmware IDs are allocated locally.
enum class LegacyTxBa : uint8_t { Idle, Waiting, Enable, Active, Disable, Unavailable };
struct iwx_legacy_ba_request {
    uint32_t revision;
	uint8_t awdl_ba_pending;
	uint8_t awdl_ba_tid;
	uint8_t awdl_ba_start;
	uint16_t awdl_ba_ssn;
	uint16_t awdl_ba_winsize;
	uint8_t awdl_ba_peer[IEEE80211_ADDR_LEN];
	uint8_t awdl_ba_reply[sizeof(struct ieee80211_frame) + 9];
	uint8_t awdl_ba_reply_pending;
	uint8_t awdl_ba_reply_chan;
};
struct iwx_legacy_peer {
	uint8_t legacy_ba_peer[ETHER_ADDR_LEN];
	uint8_t legacy_ba_peer_added, legacy_ba_remove;
	uint16_t legacy_ba_tids;		/* TIDs with an open session */
	int legacy_ba_quarantine;		/* generation in which a command failed; no more attempts in it */
	uint8_t legacy_ba_stage;
	uint32_t legacy_ba_addsta_status, legacy_ba_ba_status;
	uint32_t legacy_ba_sessions, legacy_ba_refused, legacy_ba_removed;
	LegacyTxBa legacy_tx_ba;
	uint8_t legacy_tx_ba_target[IEEE80211_ADDR_LEN];
	uint8_t legacy_tx_ba_token;
	bool legacy_tx_amsdu_agreed;
	uint16_t legacy_tx_amsdu_limit;
	uint16_t legacy_tx_ba_window;
	uint64_t legacy_tx_ba_retry_us;
	uint32_t legacy_tx_ba_aggregates;
    iwx_legacy_ba_request requests[8];
    bool used, paused;
    uint8_t resume_failures;
    uint64_t resume_us;
    ItlAWDL::LegacyProbe probe;
    uint8_t station;
    int generation;
    uint32_t epoch;
    int qid;
    uint16_t sequence;
    int ampdu_param;
    ieee80211_ie_htcap ht;
    ieee80211_ie_vhtcap vht;
    bool tlc_dirty;
    uint32_t caps_revision;
};

// MLD firmware stations are transient. Keep TID 0 and 6 with the peer
// across listener reconfiguration, up to the interface's eight peer schedules.
struct iwx_awdl_sequences {
    struct Entry {
        uint8_t addr[IEEE80211_ADDR_LEN];
        uint16_t next[2];
    } entries[8];
    unsigned cursor;
    uint32_t addr_gen;
    int generation;
};

// Survives firmware restarts. Count a fault once per generation, separately
// for standalone and off-home operation on the affected social channel.
struct iwx_awdl_vsta_fault {
    uint64_t last_us;
    int generation;
    uint8_t channel;
    bool repeated;

    bool note(uint8_t chan, int gen, uint64_t now)
    {
        if (last_us && generation == gen)
            return false;
        repeated = channel == chan && (repeated || (last_us && now - last_us < 120000000ULL));
        last_us = now;
        generation = gen;
        channel = chan;
        return true;
    }
};

struct iwx_awdl_cached_caps {
    uint64_t use_us;
    uint8_t addr[IEEE80211_ADDR_LEN];
    bool he;
    ieee80211_ie_htcap ht;
    ieee80211_ie_vhtcap vht;
};

struct iwx_awdl_secondary_peer {
    uint8_t addr[IEEE80211_ADDR_LEN];
    bool used, added, remove, paused;
    bool reclaim;
    int data_qid, llw_qid, mgmt_qid;
    bool llw_requested;
    uint8_t tlc_configured;
    uint8_t rate_ready;
    uint8_t llw_rate_ready;
    uint64_t retry_us;
    uint64_t last_use_us;
    uint64_t real_us;
};

#define IWX_SAP_BCAST_STA_ID 11
#define IWX_SAP_MCAST_STA_ID 12
#define IWX_SAP_CLIENT_STA_BASE 4
#define IWX_SAP_CLIENT_MAX 4
#define IWX_SAP_KEY_CACHE 8

struct iwx_sap_client {
    bool used;
    bool authorized;
    uint8_t address[IEEE80211_ADDR_LEN];
    uint16_t aid;
    uint8_t sta_id;
    int qid;
    struct ieee80211_node *node;
};

struct iwx_sap_state {
    bool active;
    bool mcast_ready;
    bool awdl_demoted;
    bool phy_owned;
    bool legacy;
    uint8_t channel;
    uint8_t awdl_color;
    uint8_t mac_color;
    uint8_t phy_color;
    uint8_t mac_id;
    uint8_t link_id;
    uint8_t phy_id;
    uint8_t tsf_id;
    uint32_t tsf_bitmap;
    int mgmt_qid;
    int mcast_qid;
    uint16_t client_count;
    uint32_t sequence;
    IONetworkStats stats;
    struct iwx_phy_ctxt phy;
    struct ieee80211com *stack;
    ItlSapConfig config;
    struct iwx_sap_client clients[IWX_SAP_CLIENT_MAX];
    ItlSapKey early_keys[IWX_SAP_KEY_CACHE];
};

// The BSS node can already refer to the next AP while the old binding is still active.
struct iwx_legacy_share {
    uint32_t phy;
    uint32_t mac;
    uint8_t lmac;
    uint8_t chan;
    uint8_t width;
    bool failed;
    bool leaving;
};

enum iwx_awdl_listener_state : uint8_t {
	IWX_AWDL_LISTENER_DOWN = 0,
	IWX_AWDL_LISTENER_SETTING_UP,
	IWX_AWDL_LISTENER_UP_IDLE,
	IWX_AWDL_LISTENER_UP_ACTIVE,
	IWX_AWDL_LISTENER_REFITTING,
};

enum iwx_awdl_discovery_state : uint8_t {
	IWX_AWDL_DISCOVERY_IDLE = 0,
	IWX_AWDL_DISCOVERY_REQUESTED,
	IWX_AWDL_DISCOVERY_CANCELING,
	IWX_AWDL_DISCOVERY_WAIT_END,
};

enum iwx_awdl_roc_state : uint8_t {
	IWX_AWDL_ROC_IDLE = 0,
	IWX_AWDL_ROC_PREPARING,
	IWX_AWDL_ROC_PENDING,
	IWX_AWDL_ROC_RUNNING,
	IWX_AWDL_ROC_CANCELING,
	IWX_AWDL_ROC_START_REJECTED,
};

enum iwx_awdl_roc_kind : uint8_t {
	IWX_AWDL_ROC_NONE = 0,
	IWX_AWDL_ROC_P2P_DISC,
	IWX_AWDL_ROC_CH6_COEX,
	IWX_AWDL_ROC_AUX_TE,
};

#include "ItlIwxHeRecovery.hpp"
static_assert(IWX_RATE_MCS_MOD_TYPE_MSK == 0x700 && IWX_RATE_MCS_HE_MSK == 0x400 &&
    IWX_RATE_MCS_CODE_MSK == 0x1f, "AWDL HE rate encoding");

// STA 10 lifetime, independent of the per-visit airtime budget. A single
// successful TX BA rules out the Legacy-only startup failure (AWDLFix68).
struct iwx_awdl_he_delivery {
    static constexpr uint8_t limit = 96;
    uint8_t legacy_acks;
    bool ba_seen, vht;

    bool pending() const { return legacy_acks == limit; }

    void blockAck()
    {
        ba_seen = true;
        legacy_acks = 0;
    }

    void rate(uint32_t value)
    {
        if (!value || (value & IWX_RATE_MCS_MOD_TYPE_MSK) >= IWX_RATE_MCS_HT_MSK)
            legacy_acks = 0;
    }

    bool singleAck(uint16_t len)
    {
        return !ba_seen && !vht && len >= 600 && !pending() && ++legacy_acks == limit;
    }
};

// One continuous visit to the primary AWDL peer. BA wireless_time includes
// medium overhead that the PHY bitrate alone cannot account for.
struct iwx_awdl_airtime {
    uint64_t start_us, end_us;
    uint64_t bytes, medium_us;

    uint32_t budgetRate(uint64_t now, uint64_t end, uint32_t phyKbps)
    {
        if (now >= end_us || end <= start_us) {
            start_us = now;
            bytes = medium_us = 0;
        }
        end_us = end;
        if (!medium_us || !phyKbps)
            return phyKbps;
        const uint64_t observed = bytes * 8000 / medium_us;
        return observed && observed < phyKbps ? (uint32_t)observed : phyKbps;
    }
};

struct iwx_awdl_ba_sample {
    uint64_t published_us, handed, rate_us;
    int16_t qid;
    uint16_t channel;
    uint32_t depth, last_done, window_holds;
    uint32_t reports, sent, acked, retries, rate, peak, empty;
    uint32_t rx_data, rx_ampdu, rx_baid, rx_rate;
    iwx_awdl_airtime airtime;
    iwx_awdl_he_delivery he;
};

// Count PPDUs, not the MPDUs of a received aggregate. The firmware reports
// a PHY event before its data, including events with no following MPDU.
struct iwx_air_monitor {
    bool active;
    uint8_t channel, band;
    uint16_t width_mhz, center_mhz;
    uint32_t last_gp2;
    uint64_t ndp, missing_mpdu;
    uint64_t width_us[5]; // RATE_MCS widths 20, 40, 80, 160, 320 MHz
    uint64_t vht_mu, vht_member;
    uint8_t membership[8], user_position[16];
    uint64_t ppdus, medium_us, he, eht, mu, trigger, unmatched, ru_valid, tb_valid, with_data;
    bool awaiting_data;
    uint32_t last_rate;

    void record(uint32_t gp2, uint32_t duration, uint32_t rate, bool other, uint8_t flags,
                bool nullData, uint32_t vhtSig = 0)
    {
        if (!duration || (ppdus && gp2 == last_gp2))
            return;
        last_gp2 = gp2;
        last_rate = rate;
        ++ppdus;
        medium_us += duration;
        const unsigned width = (rate & IWX_RATE_MCS_CHAN_WIDTH_MSK) >> IWX_RATE_MCS_CHAN_WIDTH_POS;
        if (width < nitems(width_us))
            width_us[width] += duration;
        unmatched += other;
        missing_mpdu += awaiting_data;
        ndp += nullData;
        awaiting_data = !other && !nullData;
        ru_valid += (flags & 2) != 0;
        tb_valid += (flags & 1) != 0;
        const auto mode = rate & IWX_RATE_MCS_MOD_TYPE_MSK;
        if (mode == IWX_RATE_MCS_VHT_MSK) {
            const unsigned group = (vhtSig >> 4) & 0x3f;
            if (group && group != 63) {
                ++vht_mu;
                const unsigned position = (user_position[group / 4] >> (2 * (group % 4))) & 3;
                if ((membership[group / 8] & (1U << (group % 8))) &&
                    position == ((vhtSig >> 24) & 3))
                    ++vht_member;
            }
        } else if (mode == IWX_RATE_MCS_HE_MSK || mode == IWX_RATE_MCS_EHT_MSK) {
            he += mode == IWX_RATE_MCS_HE_MSK;
            eht += mode == IWX_RATE_MCS_EHT_MSK;
            mu += (rate & IWX_RATE_MCS_HE_TYPE_MSK) == IWX_RATE_MCS_HE_TYPE_MU;
            trigger += (rate & IWX_RATE_MCS_HE_TYPE_MSK) == IWX_RATE_MCS_HE_TYPE_TRIG;
        }
    }
};

#include "iwx_mld_resources.hpp"

struct iwx_softc {
	struct device sc_dev;
	struct ieee80211com sc_ic;
	struct iwx_sap_state sc_sap;
	int (*sc_newstate)(struct ieee80211com *, enum ieee80211_state, int);
	int sc_newstate_pending;

	struct task		init_task; /* NB: not reference-counted */
	struct task		mcc_task;
	/* Keys the firmware programs are queued; net80211 retries on EBUSY. */
	struct iwx_setkey_arg sc_setkey_arg[IWX_SETKEY_NKEYS];
	unsigned sc_setkey_cur, sc_setkey_tail, sc_setkey_nkeys;
	unsigned sc_setkey_epoch;	/* bumped by every queue reset */
	struct task sc_setkey_task;
//	struct refcnt		task_refs;
	struct task newstate_task;
	struct task start_task;
    mbuf_t sc_tx_pending;
    struct ieee80211_node *sc_tx_pending_node;
	struct task mld_link_task;
	struct task sc_scan_task;
	struct task sc_scan_abort_task;
	struct task sc_sae_join_task;
	uint8_t sc_sae_join_bssid[IEEE80211_ADDR_LEN];
	uint32_t sc_sae_join_generation;
	uint32_t sc_sae_join_device_generation;
	uint32_t sc_sae_join_scan_generation;
	uint32_t sc_sae_join_password_generation;
	int sc_sae_join_state;
	int sc_sae_join_force_reauth;
	int sc_sae_join_pending;
	enum ieee80211_state	ns_nstate;
	int			ns_arg;

	/* Task for firmware BlockAck setup/teardown and its arguments. */
	struct task	ba_task;
    
    struct iwx_ba_task_data    ba_rx;
    struct iwx_ba_task_data    ba_tx;
    
    struct iwx_tid_data sc_tid_data[IWX_MAX_TID_COUNT + 1];//per tid data + mgmt. Look at %iwx_tid_data.

    /* Task for ERP/HT prot/slot-time/EDCA updates. */
    struct task        mac_ctxt_task;
    struct task        chan_ctxt_task;

	bus_space_tag_t sc_st;
	bus_space_handle_t sc_sh;
	bus_size_t sc_sz;
	bus_dma_tag_t sc_dmat;
	pci_chipset_tag_t sc_pct;
	pcitag_t sc_pcitag;
	IOInterruptEventSource *sc_ih;
	int sc_msix;
	bool sc_ifattach_done;
	bool sc_taskq_inited;
	bool sc_nvm_ready;

	/* TX/RX rings. */
	struct iwx_tx_ring txq[IWX_MAX_TVQM_QUEUES];
	struct iwx_dma_info sc_rx_status_dma;
	struct iwx_rx_ring rxq;
    struct iwx_rx_ring sc_rx_extra[IWX_MAX_RX_QUEUES - 1];
    IOInterruptEventSource *sc_rx_irqs[IWX_MAX_RX_QUEUES];
    unsigned sc_rx_vectors;
    unsigned sc_rx_queues;
    uint32_t sc_rx_shared_mask;
    uint8_t sc_rss_key[40];
    bool sc_rx_split;
    bool sc_rx_rss_failed;
	ItlQueueMask<IWX_MAX_TVQM_QUEUES> qfullmsk;
    int first_data_qid;

	int sc_sf_state;

	/* ICT table. */
	struct iwx_dma_info	ict_dma;
	int			ict_cur;
    uint32_t sku_id[3];

	int sc_hw_rev;
#define IWX_SILICON_A_STEP	0
#define IWX_SILICON_B_STEP	1
#define IWX_SILICON_C_STEP	2
#define IWX_SILICON_D_STEP	3
    int sc_hw_rf_id;
	int sc_hw_id;
    const struct iwl_cfg_trans_params *sc_cfg_params;
    const struct iwl_cfg *sc_cfg;
	int sc_device_family;
#define IWX_DEVICE_FAMILY_22000	1
#define IWX_DEVICE_FAMILY_AX210	2
#define IWX_DEVICE_FAMILY_BZ	3
#define IWX_DEVICE_FAMILY_SC	4

	struct iwx_dma_info ctxt_info_dma;
	struct iwx_self_init_dram init_dram;
    /* For gen3 */
    struct iwx_dma_info prph_scratch_dma;
    struct iwx_dma_info prph_info_dma;
    struct iwx_dma_info iml_dma;
    struct iwx_pnvm_dma pnvm_dma;
    struct iwx_pnvm_dma reduced_power_dma;
    uint32_t sc_pnvm_status;
    uint32_t sc_pnvm_payload_len;
    int sc_use_mld_api;
    bool sc_rate_v3;
    uint8_t sc_mld_link_active;
    uint8_t sc_mld_phy_active;
    uint8_t sc_mld_mac_associated;
    uint8_t sc_mld_mac_addr[IEEE80211_ADDR_LEN]; /* valid with IWX_FLAG_MAC_ACTIVE */
	uint8_t sc_mld_active_links;
	uint8_t sc_mld_primary_link;
	uint8_t sc_mld_emlsr_active;
	uint8_t sc_mld_pending_links;
	uint8_t sc_mld_pending_primary_link;
	uint8_t sc_mld_pending_emlsr;
	uint8_t sc_mld_pending_soft;
	uint8_t sc_mld_link_update_pending;
	uint8_t sc_mld_link_updates;
	uint8_t sc_mld_disconnect_pending;
	int sc_mld_pending_generation;
    uint16_t sc_mld_txq_tidmask;
    uint32_t sc_mld_local_teardown;
    uint8_t sc_mld_sta_ids[IWX_MLD_MAX_LINKS];
    uint32_t sc_mld_sta_mask;
	uint32_t sc_mld_active_sta_mask;
	/* EMLSR policy, see ItlIwxMld.cpp */
	CTimeout *sc_mld_tpt_timer;
	struct task mld_tpt_task;
	uint8_t sc_mld_emlsr_enabled;
	uint8_t sc_mld_emlsr_blocked;
	uint8_t sc_mld_emlsr_exit_reason;
	uint8_t sc_mld_emlsr_exit_repeat;
	uint8_t sc_mld_retry_ticks;
	uint32_t sc_mld_task_flags;
	uint32_t sc_mld_emlsr_last_exit;
	uint32_t sc_mld_emlsr_prevent_until;
	uint32_t sc_mld_mlo_scan_time;
	uint32_t sc_mld_tpt_tx, sc_mld_tpt_rx;
	uint32_t sc_mld_phy_load[IWX_NUM_PHY_CTX];
	uint32_t sc_mld_phy_load_by_us[IWX_NUM_PHY_CTX];
	uint8_t sc_mld_link_energy[IWX_MLD_MAX_LINKS];

	int sc_fw_chunk_done;
	int sc_init_complete;
#define IWX_INIT_COMPLETE	0x01
#define IWX_CALIB_COMPLETE	0x02
#define IWX_PNVM_COMPLETE    0x04

	struct iwx_ucode_status sc_uc;
	char sc_fwver[32];

	int sc_capaflags;
	uint32_t sc_capa_max_probe_len;
	int sc_capa_n_scan_channels;
    int sc_capa_num_stations;
    uint32_t sc_capa_num_links;
    uint32_t sc_capa_num_beacons;
    uint32_t sc_capa_num_mcast_keys;
	uint8_t sc_ucode_api[howmany(IWX_NUM_UCODE_TLV_API, NBBY)];
	uint8_t sc_enabled_capa[howmany(IWX_NUM_UCODE_TLV_CAPA, NBBY)];
#define IWX_MAX_FW_CMD_VERSIONS	800
	struct iwx_fw_cmd_version cmd_versions[IWX_MAX_FW_CMD_VERSIONS];
	int n_cmd_versions;
    char sc_fw_mcc[3];
    uint16_t sc_fw_mcc_int;
    char sc_mcc_last[3];
    char sc_beacon_hint_mcc[2];    /* country the beacon hints were heard under */
    uint8_t sc_mcc_last_source;
    int sc_mcc_last_valid;
    uint32_t sc_mcc_profile_cap;
    bool sc_mcc_profile_synced;
    char sc_mcc_echo[2];           /* last country a firmware notice was answered for while associated */
    long sc_mcc_echo_sec;
    int sc_mcc_echo_valid;
    uint64_t sc_mcc_poll_us;
    char sc_mcc_request[3];
    uint8_t sc_mcc_source;
    int sc_mcc_request_pending;
    bool sc_mcc_fixed;
    bool sc_mcc_oem_attempted;
#define IWX_IML_MAX_LEN (64 * 1024)
    uint32_t sc_iml_len;
    uint8_t sc_iml[IWX_IML_MAX_LEN];

	int sc_intmask;
	int sc_flags;
	uint32_t sc_scan_generation;
	uint32_t sc_scan_task_generation;
	int sc_scan_task_device_generation;
	uint16_t sc_scan_next_channel;
	uint8_t sc_scan_batch;
	uint64_t sc_awdl_scan_resume_us;
	uint64_t sc_airtime_request_us;
	int sc_airtime_generation;
	uint64_t sc_airtime_discovery_us;
	uint8_t sc_scan_active;
	uint8_t sc_scan_batch_pending;
	uint16_t sc_scan_batch_channels;
	uint8_t sc_scan_zero_mgmt_streak;
	uint8_t sc_flr_pending;
	uint8_t sc_ever_heard_rx;
	uint8_t sc_flr_auto_disarmed;
	uint32_t sc_pcie_flr_count;
	uint32_t sc_flr_last_fw_err;
	uint64_t sc_flr_last_us;
	uint64_t sc_scan_awdl_rx_base;
	uint8_t sc_scan_uid;
	uint32_t sc_scan_rx_mgmt;
	uint32_t sc_scan_rx_bad_channel;
	uint32_t sc_scan_rx_drop[4];   /* crc/overrun, hw decrypt, duplicate, other */
	uint32_t sc_scan_rx_base_badchan, sc_scan_rx_base_mismatch;
	uint8_t sc_scan_batch_sent;
	uint8_t sc_scan_bgscan;
	uint8_t sc_scan_mlo;	/* background scan of the other MLD links only */
	uint8_t sc_scan_mlo_chans[howmany(IEEE80211_CHAN_MAX + 1, NBBY)];

	uint8_t sc_scan_wcl_owned;
	uint8_t sc_scan_wcl_join;
	uint32_t sc_scan_unrestricted_fallback;

	uint32_t sc_fh_init_mask;
	uint32_t sc_hw_init_mask;
	uint32_t sc_fh_mask;
	uint32_t sc_hw_mask;

	int sc_generation;
	/* Which gate refused the last command; 0 means it was handed to the ring. */
	uint8_t sc_cmd_error_stage;
	uint8_t sc_driver_ready;
	uint8_t sc_mcc_notify_pending;
	/* A scan was refused because the LAR domain had not arrived yet. */
	uint8_t sc_scan_lar_deferred;
	uint32_t sc_fw_error_count;
	int sc_hw_err_final;		/* a HW_ERR that must not be restarted from (critical temperature) */
	uint32_t sc_hw_err_restarts[4];	/* uptime seconds of the last restarts after HW_ERR, newest last */
	uint64_t sc_rx_completed, sc_rx_refilled;
	uint32_t sc_rx_last_rbid, sc_rx_last_completion;
	uint32_t sc_rx_frag_count, sc_rx_frag_first_rbid, sc_rx_bad_rbid;
#ifdef AIRPORT_WCL
    volatile uint32_t sc_diagnostic_sequence;
    struct iwx_diagnostic sc_diagnostics[32];
    struct {
        uint64_t sent_us;
        uint32_t command;
        uint16_t unhandled_reply;
    } sc_cmd_trace[IWX_CMD_QUEUE_SIZE_GEN3];
    uint64_t sc_cmd_last_done_us, sc_cmd_last_latency_us;
    uint32_t sc_cmd_last_done;
    int sc_cmd_last_done_slot, sc_cmd_last_done_queued;
#endif

//	struct rwlock ioctl_rwl;

	int sc_cap_off; /* PCIe caps */

	const char *sc_fwname;
    IwxBE::Selection sc_be;
    unsigned sc_fw_api;
	struct iwx_fw_info sc_fw;
	int sc_fw_phy_config;
	struct iwx_tlv_calib_ctrl sc_default_calib[IWX_UCODE_TYPE_MAX];

	struct iwx_nvm_data sc_nvm;
	struct iwx_bf_data sc_bf;

	int sc_tx_timer[IWX_MAX_TVQM_QUEUES];
	struct iwx_tx_trace sc_tx_trace[IWX_TX_TRACE_COUNT];	/* last TX commands, published when the firmware asserts */
	uint32_t sc_tx_trace_next;
	uint8_t sc_tlc_req[96];		/* the last TLC_MNG_CONFIG_CMD as sent */
	uint8_t sc_tlc_req_len, sc_tlc_req_ver;
	int sc_rx_ba_sessions;

	int sc_scan_last_antenna;

	int sc_fixed_ridx;
    
    uint8_t sc_mgmt_last_antenna_idx; /* for MGMT frames using*/

	int sc_staid;
	int sc_nodecolor;

	uint8_t *sc_cmd_resp_pkt[IWX_TFD_QUEUE_SIZE_MAX_GEN3];	
	size_t sc_cmd_resp_len[IWX_TFD_QUEUE_SIZE_MAX_GEN3];
	int sc_nic_locks;

	struct taskq *sc_nswq;

	struct iwx_rx_phy_info sc_last_phy_info;
    int sc_ampdu_ref;
#define IWX_MAX_BAID    32
    struct iwx_rxba_data sc_rxba_data[IWX_MAX_BAID];
    uint32_t sc_rx_sync_cookie;
    // One slot per BAID plus the empty fence before D3.
    struct iwx_rxq_sync_state sc_rx_sync[IWX_MAX_BAID + 1];

	uint32_t sc_time_event_uid;
	bool sc_awdl_v14_scan_active;	/* One-channel passive scan with its own UID. */
	uint32_t sc_awdl_listen_count;
	uint32_t sc_awdl_listen_fail;
	/* Ephemeral AWDL remain-on-channel. */
	enum iwx_awdl_roc_state sc_awdl_roc_state;
	enum iwx_awdl_roc_kind sc_awdl_roc_kind;
	uint8_t sc_mld_roc_cancel_fails;
	uint8_t sc_mld_roc_activity; /* ADD, REMOVE and notifications share the same activity */
	int sc_aux_roc_sta;		/* aux station added for the ROC (ADD_STA v12+) */
	uint32_t sc_aux_roc_sta_err;
	uint32_t sc_aux_roc_fail_streak;	/* reset on setup success or firmware restart */
	uint32_t sc_aux_roc_sta_stage;	/* 1 ADD_STA send, 2 ADD_STA status, 3 txq */
	uint32_t sc_aux_roc_sta_code;	/* errno or ADD_STA status of the last failure */
	int sc_aux_roc_qid;		/* firmware-assigned aux tx queue */
    int sc_awdl_ch6_qid;

	/* P2P Device listen (-itlawdlp2p): objects that exist in the firmware. */
	int sc_p2p_mac;
	int sc_p2p_promisc;	/* IN_PROMISC currently set on the P2P MAC */
	int sc_p2p_ext_disc;	/* is_disc_extended currently set on the P2P MAC */
	int sc_p2p_handle_addr;	/* synthetic handle MAC currently set on the P2P MAC */
	int sc_p2p_bound;
	int sc_p2p_sta;
	int sc_p2p_queue;
	uint8_t sc_p2p_roc_chan;	/* channel of the firmware ROC */
	uint32_t sc_mld_roc_last;	/* uptime in seconds of the last P2P ROC request */

	uint32_t sc_p2p_addr_gen;	/* ic_awdl_addr_gen the P2P MAC was programmed with */
	uint32_t sc_p2p_addr_changes;
	uint32_t sc_p2p_wait;		/* listen attempts refused while waiting */
	uint64_t sc_p2p_req_us;
	uint64_t sc_p2p_start_us;
	/* SESSION_PROTECTION_NOTIF for MAC 1, by (start, status). */
	uint32_t sc_p2p_start_fail;
	uint32_t sc_p2p_end_fail;
	uint32_t sc_p2p_end_fail_short;	/* status 0 end within 90% of the dwell */
	uint32_t sc_p2p_dwell_tu;
	uint32_t sc_p2p_chan_changes;	/* PHY moved to another channel */
	uint32_t sc_p2p_band_changes;	/* ... across bands (unbind, REMOVE, ADD, bind) */
	uint32_t sc_aux_roc_apply_gp2;	/* GP2 when the ROC was requested */
	uint32_t sc_aux_roc_start_gp2;	/* GP2 of the TE START notification */
	uint32_t sc_aux_roc_uid;
	uint64_t sc_aux_roc_uid_deadline_us;
	int sc_aux_roc_cmd_idx;
	uint32_t sc_aux_roc_sent;
	uint32_t sc_aux_roc_resp_err;
	uint32_t sc_aux_roc_started;

	enum iwx_awdl_listener_state sc_listener_state;
	bool sc_listener_stop_pending;
	bool sc_listener_go;
	bool sc_listener_ibss;
	bool sc_listener_ibss_linked_failed;
	bool sc_listener_phy_owned;
	bool sc_listener_vsta;
	uint8_t sc_listener_vsta_failed; /* rejected social channels for this home */
    iwx_awdl_vsta_fault sc_awdl_vsta_faults[2];
    uint32_t sc_awdl_vsta_asserts;
	struct iwx_legacy_share sc_awdl_legacy_share;
	int sc_awdl_legacy_sched_gen;
	uint64_t sc_awdl_legacy_sched_us;
	uint8_t sc_awdl_discovery_context;
	struct task sc_awdl_sta_coex_task;
	bool sc_awdl_sta_data_paused;
	bool sc_awdl_sta_link_want_suspend;
	uint8_t sc_awdl_coex_mode;
	bool sc_awdl_ibss_first;
	uint32_t sc_awdl_sta_link_suspend_cnt;
	uint64_t sc_awdl_last_uc_rx_us;	/* last observed AWDL unicast RX progress */
	uint32_t sc_awdl_coex_rewidth_cnt;	/* width upgrades requested after STA suspension */
	bool sc_awdl_go_low_latency;
	bool sc_awdl_cdb_separate_lmac;
	enum iwx_awdl_discovery_state sc_awdl_discovery_state;
	bool sc_awdl_discovery_ready;
	uint32_t sc_listener_addr_gen;	/* ic_awdl_addr_gen the standing listener was programmed with */
	uint64_t sc_awdl_discovery_deadline_us;

	uint64_t sc_awdl_uc_tx_attempt_us;
	uint32_t sc_awdl_last_uc_rx;
	uint64_t sc_awdl_discovery_request_us, sc_awdl_discovery_start_us;
	uint16_t sc_awdl_discovery_duration_tu, sc_awdl_discovery_start_delay_tu;
	ItlAWDL::ShareState sc_awdl_share;
	uint64_t sc_awdl_widen_since_us;
	uint8_t sc_awdl_rewidth_chan;
	uint8_t sc_listener_candidate;
	uint8_t sc_awdl_rebuild_chan;
	bool sc_awdl_vsta_supported;
	uint32_t sc_awdl_rebuild_addr_gen;
	uint64_t sc_listener_candidate_us;
	uint64_t sc_listener_last_data_us;
	uint16_t sc_chan_nvm_flags[IEEE80211_CHAN_MAX + 1];
	uint8_t sc_listener_failed_chan;
	uint8_t sc_listener_failed_home;
	uint8_t sc_listener_chan;
	uint8_t sc_listener_vsta_home;
	uint32_t sc_listener_bi;	/* beacon interval of the listener link, fixed while it exists */
	/* -itlawdllegacyba: a firmware receive Block Ack session for the AWDL peer on pre-MLD firmware. */
	struct iwx_legacy_peer sc_legacy_peers[32];
	uint32_t sc_legacy_peer_epoch;
	uint8_t sc_listener_width;     /* MHz, 20 or 80 (legacy listener only) */
	ItlFtm::Session sc_ftm;
	CTimeout *sc_ftm_timer;
	struct task sc_awdl_peer_task;
	struct task sc_awdl_listen_task;

	struct iwx_awdl_key sc_awdl_keys[IWX_AWDL_KEY_SLOTS];
	uint32_t sc_awdl_encryption_type;
	uint8_t sc_awdl_low_latency;
	uint8_t sc_awdl_peer_addr[IEEE80211_ADDR_LEN];
	uint8_t sc_awdl_peer_target[IEEE80211_ADDR_LEN];
	uint8_t sc_awdl_peer_ampdu_addr[IEEE80211_ADDR_LEN];
    iwx_awdl_cached_caps sc_awdl_peer_caps[8];
	bool sc_awdl_peer_sta_config_dirty;
	struct ieee80211_ie_htcap sc_awdl_peer_ht;
	struct ieee80211_ie_vhtcap sc_awdl_peer_vht;
	bool sc_awdl_peer_he;
	bool sc_awdl_he_active;     /* IBSS HE MAC/Link/TLC currently active */
	bool sc_awdl_he_disabled;   /* latched after any IBSS HE FW error/assert */
	uint64_t sc_awdl_he_disabled_us; /* when HE was latched off, 0 = never */
	uint32_t sc_awdl_he_reattempts;  /* HE re-arms granted after a quiet period */
	uint32_t sc_awdl_tlc_notif_count;
	uint32_t sc_awdl_tlc_amsdu_size;
	uint32_t sc_awdl_tlc_amsdu_enabled;
	uint32_t sc_awdl_tlc_rate;
	uint32_t sc_awdl_tx_rate_kbps;
	bool sc_awdl_tlc_amsdu_valid;
	uint32_t sc_awdl_tlc_amsdu_notifs; /* notifications that carried the AMSDU flag */
	uint32_t sc_awdl_amsdu_gate_fw;    /* limit taken from a usable FW TLC notification */
	uint32_t sc_awdl_amsdu_gate_host;  /* limit taken from the host 3839B fallback */
	uint32_t sc_awdl_amsdu_gate_notready; /* limit refused: link/peer not ready */
	uint32_t sc_awdl_peer_cache_wipes; /* op-2 peer-cache flushes that dropped the caps */
	uint64_t sc_awdl_mld_tx_ba_notifs;
	uint64_t sc_awdl_mld_tx_ba_frames;
	iwx_he::Recovery sc_awdl_he_recovery;
	uint16_t sc_awdl_tlc_wire_mpdu;
	uint32_t sc_awdl_tlc_enabled_count, sc_awdl_tlc_disabled_count, sc_awdl_tlc_last_size;
	struct iwx_awdl_ba_sample sc_awdl_ba_sample;
	uint64_t sc_awdl_last_tx_fail_us = 0;
	uint32_t sc_awdl_peer_consec_fail = 0;
	int sc_awdl_peer_qid;       /* QoS unicast data, TID 0 */
	int sc_awdl_peer_llw_qid;   /* low-latency unicast data, TID 6 */
	int sc_awdl_peer_llw_error;
	bool sc_awdl_peer_llw_requested;
	uint8_t sc_awdl_peer_llw_target[IEEE80211_ADDR_LEN];
	int sc_awdl_peer_mgmt_qid;  /* management/action frames, TID 15 */
	int sc_awdl_listener_data_qid; /* listener STA: TID 0, or MGMT for the virtual AP */
	int sc_awdl_mcast_qid; /* group data, multicast STA TID 0 */
	int sc_awdl_peer_error;
	bool sc_awdl_peer_paused;
	struct iwx_awdl_secondary_peer sc_awdl_secondary[2];
	uint8_t sc_awdl_peer_added;
	uint8_t sc_awdl_peer_busy;
	uint8_t sc_awdl_peer_tlc_configured;
	bool sc_awdl_peer_rate_ready;
	bool sc_awdl_peer_llw_rate_ready;
	uint8_t sc_awdl_peer_rate_chan;
	uint8_t sc_awdl_peer_rate_width;
	uint64_t sc_awdl_peer_rate_retry_us;
	struct iwx_awdl_sequences sc_awdl_sequences;
    /* One bit per (TID, peer), with the primary peer first in each TID. */
    struct PeerBaRequest : ieee80211_awdl_ba_request {
        IwxMld::StaHandle station;
        bool bound;
    } sc_awdl_ba_requests[IWX_MAX_TID_COUNT * (1 + nitems(sc_awdl_secondary))];
    uint32_t sc_awdl_ba_pending;
    uint32_t sc_awdl_ba_reply_pending;
    ItlAWDL::DroppedSessions sc_awdl_dropped;
    ItlAWDL::LegacyFilter sc_legacy_filter;
    CTimeout *sc_legacy_timer;
    uint32_t sc_awdl_delba_suppressed;
    uint32_t sc_awdl_delba_addr_gen;
    uint64_t sc_awdl_primary_use_us;
    uint64_t sc_awdl_primary_real_us;
    int sc_awdl_ba_error;
	uint8_t sc_awdl_rate_step;     /* data-frame rate ladder on the legacy listener, 0 = 24 Mbit/s OFDM */
	uint16_t sc_awdl_rate_ok, sc_awdl_rate_fail;
	uint8_t sc_listener_tries;
	struct iwx_phy_ctxt sc_listener_phy;
	uint8_t sc_awdl_mc_variant;	/* multicast filter variant active during this listen (0 = station's) */
	uint32_t sc_awdl_mc_roc_count;
	uint32_t sc_aux_roc_ended;
	uint32_t sc_aux_roc_not_sched;
	uint32_t sc_awdl_aux_end_events;	/* AUX ROC windows that reached their END notification */
	uint32_t sc_awdl_aux_end_queued;	/* ... of which the aux queue still held a frame at the bell */
	uint32_t sc_awdl_aux_end_maxqueued;	/* deepest that queue got at END */

	/* phy contexts.  we only use the first one */
	struct iwx_phy_ctxt sc_phyctxt[IWX_NUM_PHY_CTX];


    int sc_pm_support;
	int sc_ltr_enabled;

	int sc_integrated;
	int sc_tx_with_siso_diversity;
	int sc_max_tfd_queue_size;
    int sc_ltr_delay;
    int sc_xtal_latency;
    int sc_low_latency_xtal;
    
    int sc_uhb_supported;
    int sc_eht_supported;
    int sc_uhb_320_supported;

#if NBPFILTER > 0
	caddr_t			sc_drvbpf;

	union {
		struct iwx_rx_radiotap_header th;
		uint8_t	pad[IEEE80211_RADIOTAP_HDRLEN];
	} sc_rxtapu;
#define sc_rxtap	sc_rxtapu.th
	int			sc_rxtap_len;

	union {
		struct iwx_tx_radiotap_header th;
		uint8_t	pad[IEEE80211_RADIOTAP_HDRLEN];
	} sc_txtapu;
#define sc_txtap	sc_txtapu.th
	int			sc_txtap_len;
#endif
    IwxTiming::Session sc_timing;
    CTimeout *sc_timing_timer;
    ItlAWDL::SchedFaultPolicy sc_awdl_sched_faults;
    uint64_t sc_awdl_sched_resume_us;
    uint64_t sc_awdl_handle_after_us;
    uint64_t sc_noise_sample[IEEE80211_CHAN_MAX + 1]; // uptime in us << 8 | -dBm
    uint64_t sc_noise_next_us;
    bool sc_noise_capable;
    bool sc_scan_noise;
    bool sc_monitor_switching;
    iwx_air_monitor sc_monitor;
    int sc_wow_events;
    uint32_t sc_sx_target;
    uint32_t sc_wow_assoc_gen;
    struct iwx_wow_resume *sc_wow_resume;
    uint8_t sc_mld_load_level;
    uint8_t sc_ext_cca_request; // firmware link ID + 1, zero when idle
    uint8_t sc_ext_cca_peer[IEEE80211_ADDR_LEN];
    ItlBtCoex::Activity sc_bt_activity;
    uint64_t sc_bt_primary_mask;
    bool sc_bt_active;
    uint8_t sc_ppag_revision[2], sc_tas_revision[2]; // ACPI, UEFI
    IwxMld::Resources sc_mld_resources;
    IwxMld::Resources::PendingAdds<iwx_tx_ring, nitems(txq)> sc_awdl_pending_adds;
};

static inline uint32_t
iwx_tvqm_queue_size(const struct iwx_softc *sc)
{
    // ForbiddenItlwm limits dynamic AX210 rings to 256 descriptors on macOS.
    // BE uses paged commands for its larger queues.
    return sc->sc_device_family >= IWX_DEVICE_FAMILY_BZ ?
        IWX_MIN_256_BA_QUEUE_SIZE_GEN3 : IWX_DEFAULT_QUEUE_SIZE;
}

inline bool iwx_awdl_listener_is_up(const struct iwx_softc *sc)
{
    return sc->sc_listener_state == IWX_AWDL_LISTENER_UP_IDLE ||
        sc->sc_listener_state == IWX_AWDL_LISTENER_UP_ACTIVE ||
        sc->sc_listener_state == IWX_AWDL_LISTENER_REFITTING;
}

inline bool iwx_awdl_listener_setting_up(const struct iwx_softc *sc)
{
    return sc->sc_listener_state == IWX_AWDL_LISTENER_SETTING_UP;
}

inline bool iwx_awdl_listener_refitting(const struct iwx_softc *sc)
{
    return sc->sc_listener_state == IWX_AWDL_LISTENER_REFITTING;
}

inline bool iwx_awdl_listener_active(const struct iwx_softc *sc)
{
    return sc->sc_listener_state == IWX_AWDL_LISTENER_UP_ACTIVE;
}

inline bool iwx_awdl_roc_pending(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_state == IWX_AWDL_ROC_PENDING;
}

inline bool iwx_awdl_roc_running(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_state == IWX_AWDL_ROC_RUNNING;
}

inline bool iwx_awdl_roc_canceling(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_state == IWX_AWDL_ROC_CANCELING;
}

inline iwx_rx_ring &iwx_rxq(iwx_softc *sc, unsigned queue)
{
    return queue ? sc->sc_rx_extra[queue - 1] : sc->rxq;
}

inline bool iwx_awdl_roc_start_rejected(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_state == IWX_AWDL_ROC_START_REJECTED;
}

inline bool iwx_awdl_roc_busy(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_state != IWX_AWDL_ROC_IDLE;
}

inline bool iwx_awdl_roc_is_ch6(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_kind == IWX_AWDL_ROC_CH6_COEX;
}

inline bool iwx_awdl_roc_preparing(const struct iwx_softc *sc)
{
    return sc->sc_awdl_roc_state == IWX_AWDL_ROC_PREPARING;
}

inline bool iwx_awdl_ch6_roc_preparing(const struct iwx_softc *sc)
{
    return iwx_awdl_roc_is_ch6(sc) && iwx_awdl_roc_preparing(sc);
}

inline bool iwx_awdl_away_from_sta(const struct iwx_softc *sc)
{
    if (iwx_awdl_roc_preparing(sc))
        return false;
    return iwx_awdl_roc_busy(sc) || (iwx_awdl_listener_active(sc) && !sc->sc_listener_go);
}

inline bool iwx_awdl_window_active(const struct iwx_softc *sc)
{
    return iwx_awdl_listener_active(sc) || iwx_awdl_roc_running(sc) ||
        sc->sc_awdl_v14_scan_active;
}

// ROC state is published under the driver's workloop gate.
inline void iwx_awdl_roc_reset(struct iwx_softc *sc)
{
    sc->sc_awdl_roc_state = IWX_AWDL_ROC_IDLE;
    sc->sc_awdl_roc_kind = IWX_AWDL_ROC_NONE;
    if (sc->sc_use_mld_api && sc->sc_mld_resources.roc.serial)
        sc->sc_mld_resources.endRoc(sc->sc_mld_resources.roc);
    sc->sc_mld_roc_cancel_fails = 0;
    sc->sc_aux_roc_uid = 0;
    sc->sc_aux_roc_uid_deadline_us = 0;
}

inline void iwx_awdl_roc_prepare(struct iwx_softc *sc, enum iwx_awdl_roc_kind kind)
{
    sc->sc_awdl_roc_kind = kind;
    sc->sc_awdl_roc_state = IWX_AWDL_ROC_PREPARING;
}

/*
 * HE used to be latched off by the first IBSS HE firmware error and stayed off for the
 * rest of the session. On 2026-12-11 that turned a run at 80 MHz HE (2.7 MB/s) into VHT
 * 20 MHz (0.72 MB/s) after four asserts, with no way back. Re-arm it after a quiet
 * period instead, a bounded number of times: a transient error then costs one fallback
 * rather than the whole session, and a real HE fault still ends up latched after the
 * last attempt.
 */
static constexpr uint64_t kAwdlHeRearmQuietUs = 20ULL * 1000 * 1000;
static constexpr uint32_t kAwdlHeRearmMax = 2;

inline void iwx_awdl_he_disable(struct iwx_softc *sc, uint64_t now)
{
    sc->sc_awdl_he_active = false;
    sc->sc_awdl_he_disabled = true;
    sc->sc_awdl_he_disabled_us = now ? now : 1;
}

inline bool iwx_awdl_he_rearm(struct iwx_softc *sc, uint64_t now)
{
    if (!sc->sc_awdl_he_disabled || sc->sc_awdl_he_reattempts >= kAwdlHeRearmMax)
        return false;
    if (!sc->sc_awdl_he_disabled_us || now - sc->sc_awdl_he_disabled_us < kAwdlHeRearmQuietUs)
        return false;
    sc->sc_awdl_he_reattempts++;
    sc->sc_awdl_he_disabled = false;
    sc->sc_awdl_he_disabled_us = 0;
    return true;
}

struct iwx_node {
	struct ieee80211_node in_ni;
	struct iwx_phy_ctxt *in_phyctxt;
    uint8_t in_macaddr[ETHER_ADDR_LEN];

	uint16_t in_id;
	uint16_t in_color;
    
    uint16_t in_max_mpdu_len;
    uint16_t in_amsdu_size;
    uint8_t in_amsdu_tids;
    int in_amsdu_generation;

    struct iwx_rxq_dup_data dup_data[IWX_MAX_RX_QUEUES];
    struct ieee80211_rxq_state rss[IWX_MAX_RX_QUEUES - 1];
    uint32_t rx_key_epoch;
};

static inline uint64_t
iwx_rx_max_rsc(const struct ieee80211_node *ni, unsigned tid)
{
    const auto *in = reinterpret_cast<const iwx_node *>(ni);
    uint64_t pn = ni->ni_pairwise_key.k_rsc[tid];
    for (const auto &queue : in->rss)
        if (queue.rsc[tid] > pn)
            pn = queue.rsc[tid];
    return pn;
}

static inline void
iwx_rx_seed_rsc(struct ieee80211_node *ni)
{
    auto *in = reinterpret_cast<iwx_node *>(ni);
    ++in->rx_key_epoch;
    for (auto &queue : in->rss) {
        memcpy(queue.rsc, ni->ni_pairwise_key.k_rsc, sizeof(queue.rsc));
        memset(queue.seq, 0xff, sizeof(queue.seq));
    }
}
/* The P2P Device MAC (AWDL) and, before the MLD API, its PHY context and station. */
#define IWX_P2P_MAC_ID   1
#define IWX_P2P_PHY_IDX  1
#define IWX_P2P_STA_ID   3
#define IWX_AWDL_CH6_MAC_ID 3
#define IWX_AWDL_CH6_STA_ID 8
#define IWX_STATION_ID 0

#define IWX_AUX_STA_ID 1
/* -itlawdllistener (MLD API): a standing LISTENER MAC + its own PHY context, link and station. */
#define IWX_LISTENER_MAC_ID   2
#define IWX_LISTENER_LINK_ID  3
#define IWX_LISTENER_STA_ID   9
#define IWX_AWDL_PEER_STA_ID 10
#define IWX_AWDL_BCAST_STA_ID 11
#define IWX_AWDL_MCAST_STA_ID 12
#define IWX_AWDL_SECONDARY_STA_ID 13
#define IWX_MONITOR_STA_ID 2

#define IWX_ICT_SIZE		4096
#define IWX_ICT_COUNT		(IWX_ICT_SIZE / sizeof (uint32_t))
#define IWX_ICT_PADDR_SHIFT	12
