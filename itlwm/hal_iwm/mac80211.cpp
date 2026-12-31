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
/*    $OpenBSD: if_iwm.c,v 1.316 2020/12/07 20:09:24 tobhe Exp $    */

/*
 * Copyright (c) 2014, 2016 genua gmbh <info@genua.de>
 *   Author: Stefan Sperling <stsp@openbsd.org>
 * Copyright (c) 2014 Fixup Software Ltd.
 * Copyright (c) 2017 Stefan Sperling <stsp@openbsd.org>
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
 ***********************************************************************
 *
 * This file is provided under a dual BSD/GPLv2 license.  When using or
 * redistributing this file, you may do so under either license.
 *
 * GPL LICENSE SUMMARY
 *
 * Copyright(c) 2007 - 2013 Intel Corporation. All rights reserved.
 * Copyright(c) 2013 - 2015 Intel Mobile Communications GmbH
 * Copyright(c) 2016 Intel Deutschland GmbH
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
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110,
 * USA
 *
 * The full GNU General Public License is included in this distribution
 * in the file called COPYING.
 *
 * Contact Information:
 *  Intel Linux Wireless <ilw@linux.intel.com>
 * Intel Corporation, 5200 N.E. Elam Young Parkway, Hillsboro, OR 97124-6497
 *
 *
 * BSD LICENSE
 *
 * Copyright(c) 2005 - 2013 Intel Corporation. All rights reserved.
 * Copyright(c) 2013 - 2015 Intel Mobile Communications GmbH
 * Copyright(c) 2016 Intel Deutschland GmbH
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

#include "ItlIwm.hpp"
#include <HAL/ItlChannelPolicy.hpp>
#include <HAL/ItlAWDLBootArg.hpp>
#include <HAL/AWDLChannels.hpp>
#include <HAL/ItlAWDLRegdom.hpp>
#include <HAL/ItlCountryBootArg.hpp>
#include <HAL/ItlLari.hpp>
#include <HAL/ItlAWDLRx.hpp>
#include <HAL/ItlTx.hpp>
#include <net/ethernet.h>
#include <IOKit/IOCommandGate.h>
#include <net80211/ieee80211_priv.h>
#include "rs.h"

#ifdef IWM_DEBUG
int iwm_debug = 1;
#endif

int ItlIwm::
iwm_is_valid_channel(uint16_t ch_id)
{
    if (ch_id <= 14 ||
        (36 <= ch_id && ch_id <= 64 && ch_id % 4 == 0) ||
        (100 <= ch_id && ch_id <= 140 && ch_id % 4 == 0) ||
        (145 <= ch_id && ch_id <= 165 && ch_id % 4 == 1))
        return 1;
    return 0;
}

uint8_t ItlIwm::
iwm_ch_id_to_ch_index(uint16_t ch_id)
{
    if (!iwm_is_valid_channel(ch_id))
        return 0xff;
    
    if (ch_id <= 14)
        return ch_id - 1;
    if (ch_id <= 64)
        return (ch_id + 20) / 4;
    if (ch_id <= 140)
        return (ch_id - 12) / 4;
    return (ch_id - 13) / 4;
}


uint16_t ItlIwm::
iwm_channel_id_to_papd(uint16_t ch_id)
{
    if (!iwm_is_valid_channel(ch_id))
        return 0xff;
    
    if (1 <= ch_id && ch_id <= 14)
        return 0;
    if (36 <= ch_id && ch_id <= 64)
        return 1;
    if (100 <= ch_id && ch_id <= 140)
        return 2;
    return 3;
}

uint16_t ItlIwm::
iwm_channel_id_to_txp(struct iwm_softc *sc, uint16_t ch_id)
{
    struct iwm_phy_db *phy_db = &sc->sc_phy_db;
    struct iwm_phy_db_chg_txp *txp_chg;
    int i;
    uint8_t ch_index = iwm_ch_id_to_ch_index(ch_id);
    
    if (ch_index == 0xff)
        return 0xff;
    
    for (i = 0; i < IWM_NUM_TXP_CH_GROUPS; i++) {
        txp_chg = (struct iwm_phy_db_chg_txp *)phy_db->calib_ch_group_txp[i].data;
        if (!txp_chg)
            return 0xff;
        /*
         * Looking for the first channel group the max channel
         * of which is higher than the requested channel.
         */
        if (le16toh(txp_chg->max_channel_idx) >= ch_index)
            return i;
    }
    return 0xff;
}

int ItlIwm::
iwm_mimo_enabled(struct iwm_softc *sc)
{
   struct ieee80211com *ic = &sc->sc_ic;

   return !sc->sc_nvm.sku_cap_mimo_disable &&
       (ic->ic_userflags & IEEE80211_F_NOMIMO) == 0;
}

void ItlIwm::
iwm_init_channel_map(struct iwm_softc *sc, const uint16_t * const nvm_ch_flags,
                     const uint8_t *nvm_channels, size_t nchan)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_nvm_data *data = &sc->sc_nvm;
    int ch_idx;
    struct ieee80211_channel *channel;
    uint16_t ch_flags;
    int is_5ghz;
    int flags, hw_value;
    
    memset(sc->sc_awdl_channel_flags, 0, sizeof(sc->sc_awdl_channel_flags));
    for (ch_idx = 0; ch_idx < nchan; ch_idx++) {
        ch_flags = le16_to_cpup(nvm_ch_flags + ch_idx);
        
        if (ch_idx >= IWM_NUM_2GHZ_CHANNELS &&
            !data->sku_cap_band_52GHz_enable)
            ch_flags &= ~IWM_NVM_CHANNEL_VALID;
        
        if (!(ch_flags & IWM_NVM_CHANNEL_VALID))
            continue;
        
        if (ch_flags & IWM_NVM_CHANNEL_160MHZ)
            data->vht160_supported = true;
        
        hw_value = nvm_channels[ch_idx];
        sc->sc_awdl_channel_flags[hw_value] = ch_flags;
        channel = &ic->ic_channels[hw_value];
        channel->ic_reg_flags = (ch_flags & IWM_NVM_CHANNEL_INDOOR_ONLY) ?
            IEEE80211_CHAN_INDOOR_ONLY : 0;
        if ((ch_flags & IWM_NVM_CHANNEL_INDOOR_ONLY) && itlAWDLIndoor44(hw_value))
            channel->ic_reg_flags |= IEEE80211_CHAN_AWDL_INDOOR;
        
        is_5ghz = ch_idx >= IWM_NUM_2GHZ_CHANNELS;
        if (!is_5ghz) {
            flags = IEEE80211_CHAN_2GHZ;
            channel->ic_flags
            = IEEE80211_CHAN_CCK
            | IEEE80211_CHAN_OFDM
            | IEEE80211_CHAN_DYN
            | IEEE80211_CHAN_2GHZ;
        } else {
            flags = IEEE80211_CHAN_5GHZ;
            channel->ic_flags =
            IEEE80211_CHAN_A;
        }
        
        if (!(ch_flags & IWM_NVM_CHANNEL_ACTIVE))
            channel->ic_flags |= IEEE80211_CHAN_PASSIVE;
        
        if (data->sku_cap_11n_enable)
            channel->ic_flags |= IEEE80211_CHAN_HT20;

        if (!is_5ghz && (ch_flags & IWM_NVM_CHANNEL_40MHZ)) {
            if (hw_value <= IWM_LAST_2GHZ_HT_PLUS) {
                channel->ic_flags |= IEEE80211_CHAN_HT40U;
            }
            if (hw_value >= IWM_FIRST_2GHZ_HT_MINUS) {
                channel->ic_flags |= IEEE80211_CHAN_HT40D;
            }
        } else if (ch_flags & IWM_NVM_CHANNEL_40MHZ) {
            if ((ch_idx - IWM_NUM_2GHZ_CHANNELS) % 2 == 0) {
                channel->ic_flags |= IEEE80211_CHAN_HT40U;
            } else {
                channel->ic_flags |= IEEE80211_CHAN_HT40D;
            }
        }

        if (data->sku_cap_11ac_enable) {
            if (ch_flags & IWM_NVM_CHANNEL_80MHZ) {
                channel->ic_flags |= IEEE80211_CHAN_VHT80;
            }
            if (ch_flags & IWM_NVM_CHANNEL_160MHZ) {
                channel->ic_flags |= IEEE80211_CHAN_VHT160;
            }
        }

        if (ch_flags & (IWM_NVM_CHANNEL_RADAR | IWM_NVM_CHANNEL_DFS)) {
            channel->ic_flags |= IEEE80211_CHAN_DFS;
        }

        channel->ic_freq = ieee80211_ieee2mhz(hw_value, flags);
    }
}

void ItlIwm::
iwm_setup_ht_rates(struct iwm_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    uint8_t rx_ant;
    
    /* TX is supported with the same MCS as RX. */
    ic->ic_tx_mcs_set = IEEE80211_TX_MCS_SET_DEFINED;
    
    memset(ic->ic_sup_mcs, 0, sizeof(ic->ic_sup_mcs));
    ic->ic_sup_mcs[0] = 0xff;        /* MCS 0-7 */
    
    if (sc->support_ldpc)
        ic->ic_htcaps |= IEEE80211_HTCAP_LDPC;
    
    if (!iwm_mimo_enabled(sc))
        return;
    
    rx_ant = iwm_fw_valid_rx_ant(sc);
    if ((rx_ant & IWM_ANT_AB) == IWM_ANT_AB ||
        (rx_ant & IWM_ANT_BC) == IWM_ANT_BC)
        ic->ic_sup_mcs[1] = 0xff;    /* MCS 8-15 */
}

void ItlIwm::
iwm_init_reorder_buffer(struct iwm_reorder_buffer *reorder_buf,
                        uint16_t ssn, uint16_t buf_size)
{
    reorder_buf->head_sn = ssn;
    reorder_buf->num_stored = 0;
    reorder_buf->buf_size = buf_size;
    reorder_buf->last_amsdu = 0;
    reorder_buf->last_sub_index = 0;
    reorder_buf->removed = 0;
    reorder_buf->valid = 0;
    reorder_buf->consec_oldsn_drops = 0;
    reorder_buf->consec_oldsn_ampdu_gp2 = 0;
    reorder_buf->consec_oldsn_prev_drop = 0;
}

void ItlIwm::
iwm_clear_reorder_buffer(struct iwm_softc *sc, struct iwm_rxba_data *rxba)
{
    int i;
    struct iwm_reorder_buffer *reorder_buf = &rxba->reorder_buf;
    struct iwm_reorder_buf_entry *entry;
    
    for (i = 0; i < reorder_buf->buf_size; i++) {
        entry = &rxba->entries[i];
        ml_purge(&entry->frames);
        timerclear(&entry->reorder_time);
    }
    
    reorder_buf->removed = 1;
    timeout_del(&reorder_buf->reorder_timer);
    timeout_free(&reorder_buf->reorder_timer);
    timerclear(&rxba->last_rx);
    timeout_del(&rxba->session_timer);
    timeout_free(&rxba->session_timer);
    rxba->baid = IWM_RX_REORDER_DATA_INVALID_BAID;
    memset(rxba->peer_addr, 0, sizeof(rxba->peer_addr));
}

void ItlIwm::
iwm_rx_ba_session_expired(void *arg)
{
    struct iwm_rxba_data *rxba = (struct iwm_rxba_data *)arg;
    struct iwm_softc *sc = rxba->sc;
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = iwm_awdl_station(rxba->sta_id) && sc->sc_awdl_node ?
        &sc->sc_awdl_node->in_ni : ic->ic_bss;
    struct timeval now, timeout, expiry;
    int s;
    
    s = splnet();
    if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0 &&
        ic->ic_state == IEEE80211_S_RUN &&
        rxba->baid != IWM_RX_REORDER_DATA_INVALID_BAID) {
        getmicrouptime(&now);
        USEC_TO_TIMEVAL(rxba->timeout, &timeout);
        timeradd(&rxba->last_rx, &timeout, &expiry);
        if (timercmp(&now, &expiry, <)) {
            timeout_add_usec(&rxba->session_timer, rxba->timeout);
        } else {
            ic->ic_stats.is_ht_rx_ba_timeout++;
            ieee80211_delba_request(ic, ni,
                                    IEEE80211_REASON_TIMEOUT, 0, rxba->tid);
        }
    }
    splx(s);
}

void ItlIwm::
iwm_reorder_timer_expired(void *arg)
{
    struct mbuf_list ml = MBUF_LIST_INITIALIZER();
    struct iwm_reorder_buffer *buf = (struct iwm_reorder_buffer *)arg;
    struct iwm_rxba_data *rxba = iwm_rxba_data_from_reorder_buf(buf);
    struct iwm_reorder_buf_entry *entries = &rxba->entries[0];
    struct iwm_softc *sc = rxba->sc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = iwm_awdl_station(rxba->sta_id) && sc->sc_awdl_node ?
        &sc->sc_awdl_node->in_ni : ic->ic_bss;
    int i, s;
    uint16_t sn = 0, index = 0;
    int expired = 0;
    int cont = 0;
    struct timeval now, timeout, expiry;
    
    if (!buf->num_stored || buf->removed)
        return;
    
    s = splnet();
    getmicrouptime(&now);
    const uint64_t reorderTimeoutUs = iwm_awdl_station(rxba->sta_id) ?
        RX_REORDER_BUF_TIMEOUT_AWDL_USEC : RX_REORDER_BUF_TIMEOUT_MQ_USEC;
    USEC_TO_TIMEVAL(reorderTimeoutUs, &timeout);
    
    for (i = 0; i < buf->buf_size ; i++) {
        index = (buf->head_sn + i) % buf->buf_size;
        
        if (ml_empty(&entries[index].frames)) {
            /*
             * If there is a hole and the next frame didn't expire
             * we want to break and not advance SN.
             */
            cont = 0;
            continue;
        }
        timeradd(&entries[index].reorder_time, &timeout, &expiry);
        if (!cont && timercmp(&now, &expiry, <))
            break;
        
        expired = 1;
        /* continue until next hole after this expired frame */
        cont = 1;
        sn = (buf->head_sn + (i + 1)) & 0xfff;
    }
    
    if (expired) {
        /* SN is set to the last expired frame + 1 */
        that->iwm_release_frames(sc, ni, rxba, buf, sn, &ml);
        if_input(&sc->sc_ic.ic_if, &ml);
        ic->ic_stats.is_ht_rx_ba_window_gap_timeout++;
    } else {
        /*
         * If no frame expired and there are stored frames, index is now
         * pointing to the first unexpired frame - modify reorder timeout
         * accordingly.
         */
        timersub(&expiry, &now, &timeout);
        int rem_ms = timeout.tv_sec > 0 ?
            (int)(timeout.tv_sec * 1000 + (timeout.tv_usec + 999) / 1000) :
            (int)((timeout.tv_usec + 999) / 1000);
        timeout_add_msec(&buf->reorder_timer, rem_ms > 0 ? rem_ms : 1);
    }
    
    splx(s);
}

uint8_t ItlIwm::
iwm_num_of_ant(uint8_t mask)
{
    return  !!((mask) & IWM_ANT_A) +
        !!((mask) & IWM_ANT_B) +
        !!((mask) & IWM_ANT_C);
}

void ItlIwm::
iwm_setup_vht_rates(struct iwm_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    uint8_t rx_ant, tx_ant;
    unsigned int max_ampdu_exponent = IEEE80211_VHTCAP_MAX_AMPDU_1024K;
    
    if (ic->ic_userflags & IEEE80211_F_NOVHT)
        return;
    
    /* enable 11ac support */
    ic->ic_flags |= IEEE80211_F_VHTON;
    
    rx_ant = iwm_num_of_ant(iwm_fw_valid_rx_ant(sc));
    tx_ant = iwm_num_of_ant(iwm_fw_valid_tx_ant(sc));
    
    ic->ic_vhtcaps = IEEE80211_VHTCAP_SHORT_GI_80 |
    IEEE80211_VHTCAP_RXSTBC_1 |
    IEEE80211_VHTCAP_SU_BEAMFORMEE_CAPABLE |
    3 << IEEE80211_VHTCAP_BEAMFORMEE_STS_SHIFT |
    max_ampdu_exponent <<
    IEEE80211_VHTCAP_MAX_A_MPDU_LENGTH_EXPONENT_SHIFT |
    IEEE80211_VHTCAP_MU_BEAMFORMEE_CAPABLE;
    
    if (sc->sc_nvm.vht160_supported)
    ic->ic_vhtcaps |= IEEE80211_VHTCAP_SUPP_CHAN_WIDTH_160MHZ |
            IEEE80211_VHTCAP_SHORT_GI_160;
    
    if (sc->support_ldpc)
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_RXLDPC;
    if (!iwm_mimo_enabled(sc)) {
        rx_ant = 1;
        tx_ant = 1;
    }
    
    if (tx_ant > 1)
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_TXSTBC;
    else
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_TX_ANTENNA_PATTERN;
    
    ic->ic_vht_rx_mcs_map =
    htole16(IEEE80211_VHT_MCS_SUPPORT_0_9 << 0 |
            IEEE80211_VHT_MCS_SUPPORT_0_9 << 2 |
            IEEE80211_VHT_MCS_NOT_SUPPORTED << 4 |
            IEEE80211_VHT_MCS_NOT_SUPPORTED << 6 |
            IEEE80211_VHT_MCS_NOT_SUPPORTED << 8 |
            IEEE80211_VHT_MCS_NOT_SUPPORTED << 10 |
            IEEE80211_VHT_MCS_NOT_SUPPORTED << 12 |
            IEEE80211_VHT_MCS_NOT_SUPPORTED << 14);
    if (rx_ant == 1) {
        ic->ic_vhtcaps |= IEEE80211_VHTCAP_RX_ANTENNA_PATTERN;
        /* this works because NOT_SUPPORTED == 3 */
        ic->ic_vht_rx_mcs_map |=
            htole16(IEEE80211_VHT_MCS_NOT_SUPPORTED << 2);
    }
    ic->ic_vht_tx_mcs_map = ic->ic_vht_rx_mcs_map;
    ic->ic_vht_tx_highest = ic->ic_vht_rx_highest = 0;

    memset(ic->ic_vht_sup_mcs, 0, sizeof(ic->ic_vht_sup_mcs));
    ic->ic_vht_sup_mcs[0] = 0x03FF;        /* MCS 0-9 */
    
    if (!iwm_mimo_enabled(sc))
        return;
    
    ic->ic_vht_sup_mcs[1] = 0x03FF;         /* MCS 0-9 */
}

#define IWM_MAX_RX_BA_SESSIONS 16

int ItlIwm::
iwm_sta_rx_agg(struct iwm_softc *sc, struct ieee80211_node *ni, uint8_t tid,
               uint16_t ssn, uint16_t winsize, int timeout_val, int start, int send_response)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_add_sta_cmd cmd;
    struct iwm_node *in = (struct iwm_node *)ni;
    const uint8_t station = in == sc->sc_awdl_node && sc->sc_awdl_agg.station ?
        IWM_AWDL_AGG_STA : in->in_sta_id;
    int err, s;
    uint32_t status;
    size_t cmdsize;
    struct iwm_rxba_data *rxba = NULL;
    uint8_t baid = 0;
    
    s = splnet();
    
    if (start && sc->sc_rx_ba_sessions >= IWM_MAX_RX_BA_SESSIONS) {
        if (send_response)
            ieee80211_addba_req_refuse(ic, ni, tid);
        splx(s);
        return send_response ? 0 : ENOSPC;
    }
    
    memset(&cmd, 0, sizeof(cmd));
    
    cmd.sta_id = station;
    cmd.mac_id_n_color
    = htole32(IWM_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
    cmd.add_modify = IWM_STA_MODE_MODIFY;
    
    if (start) {
        cmd.add_immediate_ba_tid = (uint8_t)tid;
        cmd.add_immediate_ba_ssn = ssn;
        cmd.rx_ba_window = winsize;
    } else {
        cmd.remove_immediate_ba_tid = (uint8_t)tid;
    }
    cmd.modify_mask = start ? IWM_STA_MODIFY_ADD_BA_TID :
    IWM_STA_MODIFY_REMOVE_BA_TID;
    
    status = IWM_ADD_STA_SUCCESS;
    if (isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_STA_TYPE))
        cmdsize = sizeof(cmd);
    else
        cmdsize = sizeof(struct iwm_add_sta_cmd_v7);
    err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, cmdsize, &cmd,
                                  &status);
    if (!err && (status & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS)
        err = EIO;
    if (err) {
        if (start && send_response)
            ieee80211_addba_req_refuse(ic, ni, tid);
        splx(s);
        return err;
    }
    
    if (sc->sc_mqrx_supported) {
        /* Deaggregation is done in hardware. */
        if (start) {
            if (!(status & IWM_ADD_STA_BAID_VALID_MASK)) {
                if (send_response)
                    ieee80211_addba_req_refuse(ic, ni, tid);
                splx(s);
                return EIO;
            }
            baid = (status & IWM_ADD_STA_BAID_MASK) >>
            IWM_ADD_STA_BAID_SHIFT;
            if (baid == IWM_RX_REORDER_DATA_INVALID_BAID ||
                baid >= nitems(sc->sc_rxba_data)) {
                if (send_response)
                    ieee80211_addba_req_refuse(ic, ni, tid);
                splx(s);
                return EIO;
            }
            rxba = &sc->sc_rxba_data[baid];
            if (rxba->baid != IWM_RX_REORDER_DATA_INVALID_BAID) {
                if (send_response)
                    ieee80211_addba_req_refuse(ic, ni, tid);
                splx(s);
                return send_response ? 0 : EBUSY;
            }
            rxba->sta_id = station;
            rxba->tid = tid;
            rxba->baid = baid;
            IEEE80211_ADDR_COPY(rxba->peer_addr, ni->ni_macaddr);
            rxba->timeout = timeout_val;
            getmicrouptime(&rxba->last_rx);
            iwm_init_reorder_buffer(&rxba->reorder_buf, ssn,
                                    winsize);
            timeout_set(&rxba->session_timer, iwm_rx_ba_session_expired, rxba);
            timeout_set(&rxba->reorder_buf.reorder_timer,
                        iwm_reorder_timer_expired, &rxba->reorder_buf);
            if (timeout_val != 0) {
                struct ieee80211_rx_ba *ba;
                timeout_add_usec(&rxba->session_timer,
                                 timeout_val);
                /* XXX disable net80211's BA timeout handler */
                ba = &ni->ni_rx_ba[tid];
                ba->ba_timeout_val = 0;
            }
        } else {
            int i;
            for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
                rxba = &sc->sc_rxba_data[i];
                if (rxba->baid ==
                    IWM_RX_REORDER_DATA_INVALID_BAID)
                    continue;
                if (rxba->sta_id != station || rxba->tid != tid)
                    continue;
                iwm_clear_reorder_buffer(sc, rxba);
                break;
            }
        }
    }
    
    if (start) {
        sc->sc_rx_ba_sessions++;
        if (send_response)
            ieee80211_addba_req_accept(ic, ni, tid);
    } else if (sc->sc_rx_ba_sessions > 0)
        sc->sc_rx_ba_sessions--;
    
    splx(s);
    return 0;
}

int ItlIwm::
iwm_sta_tx_agg(struct iwm_softc *sc, struct ieee80211_node *ni, uint8_t tid, uint8_t qid, uint16_t ssn, int start)
{
    struct iwm_add_sta_cmd cmd;
    struct iwm_node *in = (struct iwm_node *)ni;
    int err = 0;
    uint32_t status;
    size_t cmdsize;

    if (tid >= IWM_MAX_TID_COUNT)
        return EINVAL;
    if (!start) {
        /* Stop admitting frames before waiting for the firmware to drain DMA.
         * The command wait must stay outside the workloop gate. */
        getMainCommandGate()->runAction([](OSObject *, void *arg0, void *arg1,
            void *, void *) -> IOReturn {
            auto sc = static_cast<struct iwm_softc *>(arg0);
            unsigned tid = static_cast<unsigned>(reinterpret_cast<uintptr_t>(arg1));
            sc->agg_tid_disable |= (1 << tid);
            return kIOReturnSuccess;
        }, sc, reinterpret_cast<void *>(static_cast<uintptr_t>(tid)));
        int generation = sc->sc_generation;
        err = iwm_flush_tx_path(sc, 1 << (IWM_FIRST_AGG_TX_QUEUE + tid));
        if (err)
            return err;
        if (generation != sc->sc_generation)
            return ENXIO;
    }

    memset(&cmd, 0, sizeof(cmd));

    cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
    cmd.sta_id = IWM_STATION_ID;
    cmd.add_modify = IWM_STA_MODE_MODIFY;
    cmd.modify_mask = (IWM_STA_MODIFY_QUEUES | IWM_STA_MODIFY_TID_DISABLE_TX);
    cmd.tfd_queue_msk = htole32(sc->agg_queue_mask);
    cmd.tid_disable_tx = htole16(sc->agg_tid_disable);

    if (isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_STA_TYPE))
        cmdsize = sizeof(cmd);
    else
        cmdsize = sizeof(struct iwm_add_sta_cmd_v7);

    status = IWM_ADD_STA_SUCCESS;
    err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, cmdsize, &cmd,
                                  &status);

    XYLogE("%s tx agg %s. err=%d status=%d, mask_status=%d\n", __FUNCTION__, err ? "failed" : "done", err, status, (status & IWM_ADD_STA_STATUS_MASK));
    
    return err || ((status & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS);
}

void ItlIwm::
iwm_set_hw_address_8000(struct iwm_softc *sc, struct iwm_nvm_data *data,
                        const uint16_t *mac_override, const uint16_t *nvm_hw)
{
    const uint8_t *hw_addr;
    
    if (mac_override) {
        static const uint8_t reserved_mac[] = {
            0x02, 0xcc, 0xaa, 0xff, 0xee, 0x00
        };
        
        hw_addr = (const uint8_t *)(mac_override +
                                    IWM_MAC_ADDRESS_OVERRIDE_8000);
        
        /*
         * Store the MAC address from MAO section.
         * No byte swapping is required in MAO section
         */
        memcpy(data->hw_addr, hw_addr, ETHER_ADDR_LEN);
        
        /*
         * Force the use of the OTP MAC address in case of reserved MAC
         * address in the NVM, or if address is given but invalid.
         */
        if (memcmp(reserved_mac, hw_addr, ETHER_ADDR_LEN) != 0 &&
            (memcmp(etherbroadcastaddr, data->hw_addr,
                    sizeof(etherbroadcastaddr)) != 0) &&
            (memcmp(etheranyaddr, data->hw_addr,
                    sizeof(etheranyaddr)) != 0) &&
            !ETHER_IS_MULTICAST(data->hw_addr))
            return;
    }
    
    if (nvm_hw) {
        /* Read the mac address from WFMP registers. */
        uint32_t mac_addr0, mac_addr1;
        
        if (!iwm_nic_lock(sc))
            goto out;
        mac_addr0 = htole32(iwm_read_prph(sc, IWM_WFMP_MAC_ADDR_0));
        mac_addr1 = htole32(iwm_read_prph(sc, IWM_WFMP_MAC_ADDR_1));
        iwm_nic_unlock(sc);
        
        hw_addr = (const uint8_t *)&mac_addr0;
        data->hw_addr[0] = hw_addr[3];
        data->hw_addr[1] = hw_addr[2];
        data->hw_addr[2] = hw_addr[1];
        data->hw_addr[3] = hw_addr[0];
        
        hw_addr = (const uint8_t *)&mac_addr1;
        data->hw_addr[4] = hw_addr[1];
        data->hw_addr[5] = hw_addr[0];
        
        return;
    }
out:
    XYLogE("%s: mac address not found\n", DEVNAME(sc));
    memset(data->hw_addr, 0, sizeof(data->hw_addr));
}

/*
 * RSSI values are reported by the FW as positive values - need to negate
 * to obtain their dBM.  Account for missing antennas by replacing 0
 * values by -256dBm: practically 0 power and a non-feasible 8 bit value.
 */
int ItlIwm::
iwm_get_signal_strength(struct iwm_softc *sc, struct ieee80211_rx_status *rx_status, struct iwm_rx_phy_info *phy_info)
{
    int energy_a, energy_b, energy_c, max_energy;
    uint32_t val;
    
    val = le32toh(phy_info->non_cfg_phy[IWM_RX_INFO_ENERGY_ANT_ABC_IDX]);
    energy_a = (val & IWM_RX_INFO_ENERGY_ANT_A_MSK) >>
    IWM_RX_INFO_ENERGY_ANT_A_POS;
    energy_a = energy_a ? -energy_a : -256;
    energy_b = (val & IWM_RX_INFO_ENERGY_ANT_B_MSK) >>
    IWM_RX_INFO_ENERGY_ANT_B_POS;
    energy_b = energy_b ? -energy_b : -256;
    energy_c = (val & IWM_RX_INFO_ENERGY_ANT_C_MSK) >>
    IWM_RX_INFO_ENERGY_ANT_C_POS;
    energy_c = energy_c ? -energy_c : -256;
    max_energy = MAX(energy_a, energy_b);
    max_energy = MAX(max_energy, energy_c);
    
    rx_status->signal = max_energy;
    rx_status->chains = (le16toh(phy_info->phy_flags) &
                IWM_RX_RES_PHY_FLAGS_ANTENNA)
                    >> IWM_RX_RES_PHY_FLAGS_ANTENNA_POS;
    rx_status->chain_signal[0] = energy_a;
    rx_status->chain_signal[1] = energy_b;
    rx_status->chain_signal[2] = energy_c;
    
    return max_energy;
}

int ItlIwm::
iwm_rxmq_get_signal_strength(struct iwm_softc *sc, struct ieee80211_rx_status *rx_status, uint32_t rate_n_flags,
                             struct iwm_rx_mpdu_desc *desc)
{
    int energy_a, energy_b;
    
    energy_a = desc->v1.energy_a;
    energy_b = desc->v1.energy_b;
    energy_a = energy_a ? -energy_a : -256;
    energy_b = energy_b ? -energy_b : -256;
    rx_status->signal = MAX(energy_a, energy_b);
    rx_status->chains = (rate_n_flags & RATE_MCS_ANT_AB_MSK) >> RATE_MCS_ANT_POS;
    rx_status->chain_signal[0] = energy_a;
    rx_status->chain_signal[1] = energy_b;
    rx_status->chain_signal[2] = S8_MIN;
    
    return rx_status->signal;
}

/*
 * Retrieve the average noise (in dBm) among receivers.
 */
int ItlIwm::
iwm_get_noise(const struct iwm_statistics_rx_non_phy *stats)
{
    int i, total, nbant, noise;
    
    total = nbant = noise = 0;
    for (i = 0; i < 3; i++) {
        noise = letoh32(stats->beacon_silence_rssi[i]) & 0xff;
        if (noise) {
            total += noise;
            nbant++;
        }
    }
    
    /* There should be at least one antenna but check anyway. */
    return (nbant == 0) ? -127 : (total / nbant) - 107;
}

int ItlIwm::
iwm_ccmp_decap(struct iwm_softc *sc, mbuf_t m, struct ieee80211_node *ni,
               struct ieee80211_rxinfo *rxi, struct ieee80211com *selectedIC)
{
    struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
    struct ieee80211_key *k = &ni->ni_pairwise_key;
    struct ieee80211_frame *wh;
    uint64_t pn, *prsc;
    uint8_t *ivp;
    uint8_t tid;
    int hdrlen, hasqos;
    
    wh = mtod(m, struct ieee80211_frame *);
    hdrlen = ieee80211_get_hdrlen(wh);
    ivp = (uint8_t *)wh + hdrlen;
    
    /* Check that ExtIV bit is set. */
    if (!(ivp[3] & IEEE80211_WEP_EXTIV))
        return 1;
    
    hasqos = ieee80211_has_qos(wh);
    tid = hasqos ? ieee80211_get_qos(wh) & IEEE80211_QOS_TID : 0;
    prsc = &k->k_rsc[tid];
    
    /* Extract the 48-bit PN from the CCMP header. */
    pn = (uint64_t)ivp[0]       |
    (uint64_t)ivp[1] <<  8 |
    (uint64_t)ivp[4] << 16 |
    (uint64_t)ivp[5] << 24 |
    (uint64_t)ivp[6] << 32 |
    (uint64_t)ivp[7] << 40;
    if (rxi->rxi_flags & IEEE80211_RXI_HWDEC_SAME_PN) {
        if (pn < *prsc) {
            ic->ic_stats.is_ccmp_replays++;
            return 1;
        }
    } else if (pn <= *prsc) {
        ic->ic_stats.is_ccmp_replays++;
        return 1;
    }
    /* Last seen packet number is updated in ieee80211_inputm(). */
    
    /*
     * Some firmware versions strip the MIC, and some don't. It is not
     * clear which of the capability flags could tell us what to expect.
     * For now, keep things simple and just leave the MIC in place if
     * it is present.
     *
     * The IV will be stripped by ieee80211_inputm().
     */
    return 0;
}

int ItlIwm::
iwm_rx_hwdecrypt(struct iwm_softc *sc, mbuf_t m, uint32_t rx_pkt_status,
                 struct ieee80211_rxinfo *rxi,
                 struct ieee80211com *selectedIC)
{
    struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    struct ieee80211_frame *wh;
    struct ieee80211_node *ni;
    int ret = 0;
    uint8_t type, subtype;
    
    wh = mtod(m, struct ieee80211_frame *);
    if (ic == &sc->sc_ic && iwm_awdl_is_frame(sc, m))
        return 0;
    
    type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    if (type == IEEE80211_FC0_TYPE_CTL)
        return 0;
    
    subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    if (ieee80211_has_qos(wh) && (subtype & IEEE80211_FC0_SUBTYPE_NODATA))
        return 0;
    
    if (IEEE80211_IS_MULTICAST(wh->i_addr1) ||
        !(wh->i_fc[1] & IEEE80211_FC1_PROTECTED))
        return 0;
    
    ni = ieee80211_find_rxnode(ic, wh);
    /* Handle hardware decryption. */
    if ((ni->ni_flags & IEEE80211_NODE_RXPROT) &&
        (ni->ni_pairwise_key.k_cipher == IEEE80211_CIPHER_CCMP ||
         (ni->ni_pairwise_key.k_cipher == IEEE80211_CIPHER_GCMP_256 &&
          (ic->ic_caps & IEEE80211_C_GCMP_256)))) {
        uint32_t expected_sec =
            ni->ni_pairwise_key.k_cipher == IEEE80211_CIPHER_GCMP_256 ?
            IWM_RX_MPDU_RES_STATUS_SEC_EXT_ENC :
            IWM_RX_MPDU_RES_STATUS_SEC_CCM_ENC;
        if ((rx_pkt_status & IWM_RX_MPDU_RES_STATUS_SEC_ENC_MSK) !=
            expected_sec) {
            ic->ic_stats.is_ccmp_dec_errs++;
            ret = 1;
            goto out;
        }
        /* Check whether decryption was successful or not. */
        if ((rx_pkt_status &
             (IWM_RX_MPDU_RES_STATUS_DEC_DONE |
              IWM_RX_MPDU_RES_STATUS_MIC_OK)) !=
            (IWM_RX_MPDU_RES_STATUS_DEC_DONE |
             IWM_RX_MPDU_RES_STATUS_MIC_OK)) {
            ic->ic_stats.is_ccmp_dec_errs++;
            ret = 1;
            goto out;
        }
        rxi->rxi_flags |= IEEE80211_RXI_HWDEC;
    }
out:
    if (ret)
        ifp->netStat->inputErrors++;
    ieee80211_release_node(ic, ni);
    return ret;
}

void ItlIwm::
iwm_rx_frame(struct iwm_softc *sc, mbuf_t m, int chanidx,
             uint32_t rx_pkt_status, int is_shortpre, int rate_n_flags,
             uint32_t device_timestamp, struct ieee80211_rxinfo *rxi,
             struct mbuf_list *ml, struct ieee80211com *selectedIC)
{
    struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
    struct ieee80211_frame *wh;
    struct ieee80211_node *ni;
    struct _ifnet *ifp = IC2IFP(ic);
    
    if (chanidx < 0 || chanidx >= nitems(ic->ic_channels))
        chanidx = ieee80211_chan2ieee(ic, ic->ic_ibss_chan);
    
    wh = mtod(m, struct ieee80211_frame *);
    if (ic == &sc->sc_ic && wh->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION && sc->sc_awdl_agg.station)
        iwm_awdl_agg_rx(sc, wh, mbuf_len(m), chanidx);
    if (ic == &sc->sc_ic && (wh->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION ||
        wh->i_fc[0] == IEEE80211_FC0_SUBTYPE_ACTION_NOACK))
        recordRxTiming(sc->sc_pcitag, ic, m, rxi->rxi_chan, ItlRxTiming::Clock::Gp2,
                       device_timestamp);
    ni = ieee80211_find_rxnode(ic, wh);
    if ((rxi->rxi_flags & IEEE80211_RXI_HWDEC) &&
        iwm_ccmp_decap(sc, m, ni, rxi, ic) != 0) {
        if (ifp->netStat)
            ifp->netStat->inputErrors++;
        mbuf_freem(m);
        ieee80211_release_node(ic, ni);
        return;
    }
    
#if NBPFILTER > 0
    if (sc->sc_drvbpf != NULL) {
        struct iwm_rx_radiotap_header *tap = &sc->sc_rxtap;
        uint16_t chan_flags;
        
        tap->wr_flags = 0;
        if (is_shortpre)
            tap->wr_flags |= IEEE80211_RADIOTAP_F_SHORTPRE;
        tap->wr_chan_freq =
        htole16(ic->ic_channels[chanidx].ic_freq);
        chan_flags = ic->ic_channels[chanidx].ic_flags;
        if (ic->ic_curmode != IEEE80211_MODE_11N)
            chan_flags &= ~IEEE80211_CHAN_HT;
        tap->wr_chan_flags = htole16(chan_flags);
        tap->wr_dbm_antsignal = (int8_t)rxi->rxi_rssi;
        tap->wr_dbm_antnoise = (int8_t)sc->sc_noise;
        tap->wr_tsft = device_timestamp;
        if (rate_n_flags & IWM_RATE_MCS_HT_MSK) {
            uint8_t mcs = (rate_n_flags &
                           (IWM_RATE_HT_MCS_RATE_CODE_MSK |
                            IWM_RATE_HT_MCS_NSS_MSK));
            tap->wr_rate = (0x80 | mcs);
        } else {
            uint8_t rate = (rate_n_flags &
                            IWM_RATE_LEGACY_RATE_MSK);
            switch (rate) {
                    /* CCK rates. */
                case  10: tap->wr_rate =   2; break;
                case  20: tap->wr_rate =   4; break;
                case  55: tap->wr_rate =  11; break;
                case 110: tap->wr_rate =  22; break;
                    /* OFDM rates. */
                case 0xd: tap->wr_rate =  12; break;
                case 0xf: tap->wr_rate =  18; break;
                case 0x5: tap->wr_rate =  24; break;
                case 0x7: tap->wr_rate =  36; break;
                case 0x9: tap->wr_rate =  48; break;
                case 0xb: tap->wr_rate =  72; break;
                case 0x1: tap->wr_rate =  96; break;
                case 0x3: tap->wr_rate = 108; break;
                    /* Unknown rate: should not happen. */
                default:  tap->wr_rate =   0;
            }
        }
        
        bpf_mtap_hdr(sc->sc_drvbpf, tap, sc->sc_rxtap_len,
                     m, BPF_DIRECTION_IN);
    }
#endif
    if (ic == sc->sc_sap.stack) {
        struct mbuf_list sapml = MBUF_LIST_INITIALIZER();
        ieee80211_inputm(IC2IFP(ic), m, ni, rxi, &sapml);
        mbuf_t packet;
        while ((packet = ml_dequeue(&sapml)) != nullptr)
            if (!sc->sc_sap.config.receiveFrame(
                    sc->sc_sap.config.receiveTarget, packet)) {
                if (IC2IFP(ic)->netStat)
                    IC2IFP(ic)->netStat->inputErrors++;
                mbuf_freem(packet);
            }
    } else {
        ieee80211_inputm(IC2IFP(ic), m, ni, rxi, ml);
    }
    ieee80211_release_node(ic, ni);
}

#define IWM_AGG_TX_STATE_(x) case IWM_AGG_TX_STATE_ ## x: return #x
static const char *iwm_get_agg_tx_status(u16 status)
{
    switch (status & IWM_AGG_TX_STATE_STATUS_MSK) {
    IWM_AGG_TX_STATE_(TRANSMITTED);
    IWM_AGG_TX_STATE_(UNDERRUN);
    IWM_AGG_TX_STATE_(BT_PRIO);
    IWM_AGG_TX_STATE_(FEW_BYTES);
    IWM_AGG_TX_STATE_(ABORT);
    IWM_AGG_TX_STATE_(TX_ON_AIR_DROP);
    IWM_AGG_TX_STATE_(LAST_SENT_TRY_CNT);
    IWM_AGG_TX_STATE_(LAST_SENT_BT_KILL);
    IWM_AGG_TX_STATE_(SCD_QUERY);
    IWM_AGG_TX_STATE_(TEST_BAD_CRC32);
    IWM_AGG_TX_STATE_(RESPONSE);
    IWM_AGG_TX_STATE_(DUMP_TX);
    IWM_AGG_TX_STATE_(DELAY_TX);
    }

    return "UNKNOWN";
}

#define IEEE80211_TX_MAX_RATES    4

static int ieee80211_tx_get_rates(struct iwm_softc *sc,
                  struct ieee80211_tx_info *info,
                  int *retry_count)
{
    int count = -1;
    int i;
    int max_report_rates = 1;

    for (i = 0; i < IEEE80211_TX_MAX_RATES; i++) {
        if ((info->flags & IEEE80211_TX_CTL_AMPDU) &&
            !(info->flags & IEEE80211_TX_STAT_AMPDU)) {
            /* just the first aggr frame carry status info */
            info->status.rates[i].idx = -1;
            info->status.rates[i].count = 0;
            break;
        } else if (info->status.rates[i].idx < 0) {
            break;
        } else if (i >= max_report_rates) {
            /* the HW cannot have attempted that rate */
            info->status.rates[i].idx = -1;
            info->status.rates[i].count = 0;
            break;
        }

        count += info->status.rates[i].count;
    }

    if (count < 0)
        count = 0;

    *retry_count = count;
    return i - 1;
}

void ieee80211_tx_status(struct iwm_softc *sc, struct ieee80211_tx_info *info, int tid, uint16_t fc, int ssn)
{
    struct _ifnet *ifp = &sc->sc_ic.ic_ac.ac_if;
    int rates_idx, retry_count;
    
    if (!info)
        return;
    
    rates_idx = ieee80211_tx_get_rates(sc, info, &retry_count);
    
    rs_drv_mac80211_tx_status(sc, sc->sc_ic.ic_bss, info, tid, fc, ssn);
    if (!(info->flags & IEEE80211_TX_CTL_HW_80211_ENCAP) &&
        (info->flags & IEEE80211_TX_STAT_AMPDU_NO_BACK) &&
        (ieee80211_is_data_qos(fc)))
        ifp->netStat->outputErrors++;
}

/* A delayed completion must not wrap through the ring and reclaim new TX. */
static bool
iwm_txq_advance_valid(const struct iwm_tx_ring *ring, int idx)
{
    if (idx < 0 || idx >= IWM_TX_RING_COUNT)
        return false;
    unsigned pending = (ring->cur - ring->tail + IWM_TX_RING_COUNT) % IWM_TX_RING_COUNT;
    unsigned advance = (idx - ring->tail + IWM_TX_RING_COUNT) % IWM_TX_RING_COUNT;
    return advance <= pending;
}

void ItlIwm::
iwm_ampdu_txq_advance(struct iwm_softc *sc, struct iwm_tx_ring *ring, int idx)
{
    if (!getMainWorkLoop()->inGate()) {
        getMainCommandGate()->runAction([](OSObject *, void *arg0, void *arg1,
            void *arg2, void *) -> IOReturn {
            auto sc = static_cast<struct iwm_softc *>(arg0);
            auto that = static_cast<ItlIwm *>(sc->sc_dev.hal);
            that->iwm_ampdu_txq_advance(sc, static_cast<struct iwm_tx_ring *>(arg1), static_cast<int>(reinterpret_cast<intptr_t>(arg2)));
            return kIOReturnSuccess;
        }, sc, ring, reinterpret_cast<void *>(static_cast<intptr_t>(idx)));
        return;
    }
    /* -1 means drain: sample cur after acquiring the gate. */
    if (idx == -1)
        idx = ring->cur;
    if (!iwm_txq_advance_valid(ring, idx))
        return;
    struct iwm_tx_data *txd;

    while (ring->tail != idx) {
        txd = &ring->data[ring->tail];
        if (txd->m != NULL) {
            if (ring->qid < IWM_FIRST_AGG_TX_QUEUE)
                DPRINTF(("%s: missed Tx completion: tail=%d "
                         "idx=%d\n", __func__, ring->tail, idx));
            iwm_reset_sched(sc, ring->qid, ring->tail,
                ring->qid == IWM_AWDL_AGG_QUEUE ? IWM_AWDL_AGG_STA : IWM_STATION_ID);
            iwm_txd_done(sc, txd);
            ring->queued--;
        }
        ring->tail = (ring->tail + 1) % IWM_TX_RING_COUNT;
    }
}

void ItlIwm::
iwm_ampdu_rate_control(struct iwm_softc *sc, struct ieee80211_node *ni,
    struct iwm_tx_ring *ring, uint16_t seq, uint16_t ssn, struct ieee80211_tx_info *tx_info, int tid, uint32_t rate_n_flags)
{
    int idx, end_idx;
    struct iwm_tx_ba *tid_data = &sc->sc_tx_ba[tid];
    int freed = 0;
    bool rs_update = false;

    /* pack lq color from tid_data along the reduced txp */
    tx_info->status.status_driver_data[0] =
        RS_DRV_DATA_PACK(tid_data->lq_color,
                 tx_info->status.status_driver_data[0]);
    tx_info->status.status_driver_data[1] = (void *)(uintptr_t)rate_n_flags;
    /*
    * Update Tx rate statistics for A-MPDUs before firmware's BA window.
    */
    idx = IWM_AGG_SSN_TO_TXQ_IDX(seq);
    end_idx = IWM_AGG_SSN_TO_TXQ_IDX(ssn);
    while (idx != end_idx) {
        struct iwm_tx_data *txdata = &ring->data[idx];
        struct ieee80211_tx_info *info = &txdata->info;

        if (txdata->m != NULL) {
            rs_update = true;
            
            memset(&info->status, 0, sizeof(info->status));
            /* Packet was transmitted successfully, failures come as single
             * frames because before failing a frame the firmware transmits
             * it without aggregation at least once.
             */
            info->flags |= IEEE80211_TX_STAT_ACK;
            
            if (ieee80211_is_data_qos(txdata->fc))
                freed++;
            else
                WARN_ON_ONCE(tid != IWL_MAX_TID_COUNT);
            
            /* this is the first skb we deliver in this batch */
            /* put the rate scaling data there */
            if (freed == 1) {
                info->flags |= IEEE80211_TX_STAT_AMPDU;
                memcpy(&info->status, &tx_info->status,
                       sizeof(tx_info->status));
                iwl_mvm_hwrate_to_tx_status(rate_n_flags, info);
            }
            
            ieee80211_tx_status(sc, info, tid, txdata->fc, ssn);
        }

        idx = (idx + 1) % IWM_TX_RING_COUNT;
    }
    
    /* We got a BA notif with 0 acked or scd_ssn didn't progress which is
     * possible (i.e. first MPDU in the aggregation wasn't acked)
     * Still it's important to update RS about sent vs. acked.
     */
    if (!rs_update) {
        tx_info->band = IEEE80211_IS_CHAN_2GHZ(sc->sc_ic.ic_bss->ni_chan) ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ;
        iwl_mvm_hwrate_to_tx_status(rate_n_flags, tx_info);
        DPRINTFN(3, ("No reclaim. Update rs directly\n"));
        iwl_mvm_rs_tx_status(sc, sc->sc_ic.ic_bss, tid, tx_info, false);
    }
}

void ItlIwm::
iwm_rx_tx_ba_notif(struct iwm_softc *sc, struct iwm_rx_packet *pkt, struct iwm_rx_data *data)
{
    struct ieee80211_tx_ba *ba;
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_ba_notif *ba_notif = (struct iwm_ba_notif *)pkt->data;
    struct iwm_tx_ring *ring;
    uint16_t ssn;
    int qid;
    struct ieee80211_node *ni = ic->ic_bss;
    struct iwm_node *in = (struct iwm_node *)ni;
    struct iwm_tx_ba *tid_data;
    struct ieee80211_tx_info ba_info = {};
    
    if (iwm_rx_packet_payload_len(pkt) < sizeof(*ba_notif)) {
        DPRINTFN(1, ("%s: short BA notif\n", __FUNCTION__));
        return;
    }
    DPRINTFN(3, ("TID = %d, SeqCtl = %d, bitmap = 0x%llx, scd_flow = %d, scd_ssn = %d sent:%d, acked:%d\n",
                 ba_notif->tid, le16_to_cpu(ba_notif->seq_ctl),
                 le64_to_cpu(ba_notif->bitmap), le16_to_cpu(ba_notif->scd_flow), le16_to_cpu(ba_notif->scd_ssn),
                 ba_notif->txed, ba_notif->txed_2_done));
    
    if (le16toh(ba_notif->scd_flow) == IWM_AWDL_AGG_QUEUE) {
        auto &a = sc->sc_awdl_agg;
        if (a.queue && a.generation == sc->sc_generation &&
            ba_notif->sta_id == IWM_AWDL_AGG_STA && ba_notif->tid == a.tid &&
            IEEE80211_ADDR_EQ(ba_notif->sta_addr, a.peer)) {
            ++a.runs;
            a.sent += ba_notif->txed;
            a.acked += ba_notif->txed_2_done;
            uint64_t ns;
            absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
            if (a.state == IwmAwdlTxBa::Active &&
                a.rates.sample(ba_notif->txed, ba_notif->txed_2_done,
                    a.away.ignoreBa(ns / 1000)))
                iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
            iwm_awdl_agg_reclaim(sc, le16toh(ba_notif->scd_ssn), true);
        }
        return;
    }
    if (ic->ic_state != IEEE80211_S_RUN)
        return;
    if (ba_notif->sta_id != IWM_STATION_ID ||
        !IEEE80211_ADDR_EQ(in->in_macaddr, ba_notif->sta_addr)) {
        DPRINTFN(1, ("%s: ignoring BA notif sta_id=%u\n", __FUNCTION__, ba_notif->sta_id));
        return;
    }
    
    qid = le16toh(ba_notif->scd_flow);
    if (qid < IWM_FIRST_AGG_TX_QUEUE || qid > IWM_LAST_AGG_TX_QUEUE) {
        DPRINTFN(1, ("%s: invalid BA qid=%d\n", __FUNCTION__, qid));
        return;
    }
    
    /* Protect against a firmware bug where the queue/TID are off. */
    if (qid != IWM_FIRST_AGG_TX_QUEUE + ba_notif->tid) {
        DPRINTFN(1, ("%s: mismatched BA qid=%d tid=%u\n", __FUNCTION__, qid, ba_notif->tid));
        return;
    }
    
    sc->sc_tx_timer[qid] = 0;
    
    ba = &ni->ni_tx_ba[ba_notif->tid];
    if (ba->ba_state != IEEE80211_BA_AGREED) {
        DPRINTFN(1, ("%s: BA not agreed tid=%u\n", __FUNCTION__, ba_notif->tid));
        return;
    }
    
    ring = &sc->txq[qid];
    
    /*
     * The firmware's new BA window starting sequence number
     * corresponds to the first hole in ban->scd_ssn, implying
     * that all frames between 'seq' and 'ssn' (non-inclusive)
     * have been acked.
     */
    ssn = le16toh(ba_notif->scd_ssn);
    
    /* pack lq color from tid_data along the reduced txp */
    tid_data = &sc->sc_tx_ba[ba_notif->tid];
    
    ba_info.flags = IEEE80211_TX_STAT_AMPDU;
    ba_info.status.ampdu_ack_len = ba_notif->txed_2_done;
    ba_info.status.ampdu_len = ba_notif->txed;
    ba_info.status.tx_time = tid_data->tx_time;
    ba_info.status.status_driver_data[0] =
        (void *)(uintptr_t)ba_notif->reduced_txp;
    
    if (SEQ_LT(ssn, ba->ba_winstart)) {
        DPRINTFN(1, ("%s: stale BA ssn=%u winstart=%u\n", __FUNCTION__, ssn, ba->ba_winstart));
        return;
    }

    /* Skip rate control if our Tx rate is fixed. */
    if (ic->ic_fixed_mcs == -1)
        iwm_ampdu_rate_control(sc, ni, ring,
                               ba->ba_winstart, ssn, &ba_info, ba_notif->tid, tid_data->rate_n_flags);
    
    /*
     * SSN corresponds to the first (perhaps not yet transmitted) frame
     * in firmware's BA window. Firmware is not going to retransmit any
     * frames before its BA window so mark them all as done.
     */
    ieee80211_output_ba_move_window(ic, ni, ba_notif->tid, ssn);
    iwm_ampdu_txq_advance(sc, ring, IWM_AGG_SSN_TO_TXQ_IDX(ssn));
    iwm_clear_oactive(sc, ring);
}

static void
iwm_ampdu_tx_done(struct ieee80211com *ic, struct ieee80211_node *ni,
    int tid, uint16_t ssn, int status)
{
    struct ieee80211_tx_ba *ba = &ni->ni_tx_ba[tid];
    if (ic->ic_state != IEEE80211_S_RUN || ba->ba_state != IEEE80211_BA_AGREED ||
        SEQ_LT(ssn, ba->ba_winstart))
        return;

    // The firmware will no longer retransmit frames before this SSN.
    if (status != IWM_TX_STATUS_SUCCESS && status != IWM_TX_STATUS_DIRECT_DONE)
        ieee80211_tx_compressed_bar(ic, ni, tid, ssn);
    ieee80211_output_ba_move_window(ic, ni, tid, ssn);
}

#define IWL_MVM_TX_RES_GET_TID(_ra_tid) ((_ra_tid) & 0x0f)
#define TX_RES_INIT_RATE_INDEX_MSK 0x0f
#define TX_RES_RATE_TABLE_COLOR_POS 4
#define TX_RES_RATE_TABLE_COLOR_MSK 0x70
#define TX_RES_INV_RATE_INDEX_MSK 0x80
#define TX_RES_RATE_TABLE_COL_GET(_f) (((_f) & TX_RES_RATE_TABLE_COLOR_MSK) >>\
                       TX_RES_RATE_TABLE_COLOR_POS)

static inline struct iwm_agg_tx_status *
iwl_mvm_get_agg_status(struct iwm_softc *sc, void *tx_resp)
{
    return (struct iwm_agg_tx_status *)(((struct iwm_tx_resp *)tx_resp)->status);
}

static inline u32 iwl_mvm_get_scd_ssn(struct iwm_softc *sc,
                      struct iwm_tx_resp *tx_resp)
{
    return le32_to_cpup((__le32 *)iwl_mvm_get_agg_status(sc, tx_resp) +
                tx_resp->frame_count) & 0xfff;
}

void ItlIwm::
iwm_rx_tx_cmd_single(struct iwm_softc *sc, struct iwm_tx_resp *tx_resp,
                     int qid, int idx)
{
    u32 status = le16toh(iwl_mvm_get_agg_status(sc, tx_resp)->status);
    u16 ssn = iwl_mvm_get_scd_ssn(sc, tx_resp);
    int tid = IWL_MVM_TX_RES_GET_TID(tx_resp->ra_tid);
    struct iwm_tx_data *txd;
    struct iwm_tx_ring *ring = &sc->txq[qid];
    u8 skb_freed = 0;
    u8 lq_color;
    
    if (!iwm_txq_advance_valid(ring, idx))
        return;

    while (ring->tail != idx) {
        txd = &ring->data[ring->tail];
        struct ieee80211_tx_info *info = &txd->info;
        bool flushed = false;
        if (txd->m != NULL) {
#ifdef ITL_WFD_IWM
            if (displayRadio && txd->in == displayNode && txd->sta_id == IWM_WFD_STA_ID &&
                wfdCompletion(qid, ring->tail, (status & IWM_TX_STATUS_MSK) == IWM_TX_STATUS_SUCCESS)) {
                iwm_reset_sched(sc, qid, ring->tail, IWM_WFD_STA_ID);
                iwm_txd_done(sc, txd);
                ring->queued--;
                ring->tail = (ring->tail + 1) % IWM_TX_RING_COUNT;
                continue;
            }
#endif
            skb_freed++;

            memset(&info->status, 0, sizeof(info->status));
            info->flags &= ~(IEEE80211_TX_STAT_ACK | IEEE80211_TX_STAT_TX_FILTERED);

            /* inform mac80211 about what happened with the frame */
            switch (status & IWM_TX_STATUS_MSK) {
            case IWM_TX_STATUS_SUCCESS:
            case IWM_TX_STATUS_DIRECT_DONE:
                info->flags |= IEEE80211_TX_STAT_ACK;
                break;
            case IWM_TX_STATUS_FAIL_FIFO_FLUSHED:
            case IWM_TX_STATUS_FAIL_DRAIN_FLOW:
                flushed = true;
                break;
            case IWM_TX_STATUS_FAIL_DEST_PS:
                /* the FW should have stopped the queue and not
                 * return this status
                 */
                WARN_ON(1);
                info->flags |= IEEE80211_TX_STAT_TX_FILTERED;
                break;
            default:
                break;
            }

            /* An AWDL frame says nothing about the station's antennas or rates. */
            const bool awdlFrame = txd->in && txd->in->in_sta_id == IWM_AWDL_STA_ID;
            if (awdlFrame && (status & IWM_TX_STATUS_MSK) == IWM_TX_STATUS_SUCCESS &&
                skb_freed == 1 && (ring->tail + 1) % IWM_TX_RING_COUNT == idx) {
                const auto *tx = reinterpret_cast<const struct iwm_tx_cmd *>(ring->cmd[ring->tail].data);
                const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(tx + 1);
                ieee80211_awdl_report_umi_ack(&sc->sc_ic, wh, txd->m);
            }
            if (!awdlFrame && (status & IWM_TX_STATUS_MSK) != IWM_TX_STATUS_SUCCESS &&
                ieee80211_is_mgmt(txd->fc))
                iwm_toggle_tx_ant(sc, &sc->sc_mgmt_last_antenna_idx);
            
            if (!awdlFrame && (status & IWM_TX_STATUS_MSK) != IWM_TX_STATUS_SUCCESS &&
                sc->sc_ic.ic_state <= IEEE80211_S_RUN)
                iwm_toggle_tx_ant(sc, &sc->sc_tx_ant);
                

            /*
             * If we are freeing multiple frames, mark all the frames
             * but the first one as acked, since they were acknowledged
             * before
             * */
            if (skb_freed > 1)
                info->flags |= IEEE80211_TX_STAT_ACK;

            info->status.rates[0].count = tx_resp->failure_frame + 1;
            iwl_mvm_hwrate_to_tx_status(le32_to_cpu(tx_resp->initial_rate),
                            info);
            info->status.status_driver_data[1] =
            (void *)(uintptr_t)le32_to_cpu(tx_resp->initial_rate);

            /* Single frame failure in an AMPDU queue => send BAR */
            if (info->flags & IEEE80211_TX_CTL_AMPDU &&
                !(info->flags & IEEE80211_TX_STAT_ACK) &&
                !(info->flags & IEEE80211_TX_STAT_TX_FILTERED) && !flushed)
                info->flags |= IEEE80211_TX_STAT_AMPDU_NO_BACK;
            info->flags &= ~IEEE80211_TX_CTL_AMPDU;

            /*
             * TODO: this is not accurate if we are freeing more than one
             * packet.
             */
            info->status.tx_time =
                le16_to_cpu(tx_resp->wireless_media_time);
            BUILD_BUG_ON(ARRAY_SIZE(info->status.status_driver_data) < 1);
            lq_color = TX_RES_RATE_TABLE_COL_GET(tx_resp->tlc_info);
            info->status.status_driver_data[0] =
                RS_DRV_DATA_PACK(lq_color, tx_resp->reduced_tpc);

            struct ieee80211com *txIC = txd->ic ?: &sc->sc_ic;
            if (!awdlFrame && txIC == &sc->sc_ic)
                ieee80211_tx_status(sc, info, tid, txd->fc, ssn);

            const uint8_t sta_id = txd->sta_id ? txd->sta_id :
                (txd->in ? txd->in->in_sta_id : IWM_STATION_ID);
            if (sta_id == IWM_AWDL_STA_ID || (awdlFrame && sta_id == IWM_AUX_STA_ID)) {
                if ((status & IWM_TX_STATUS_MSK) == IWM_TX_STATUS_SUCCESS ||
                    (status & IWM_TX_STATUS_MSK) == IWM_TX_STATUS_DIRECT_DONE) {
                    sc->sc_ic.ic_awdl_tx_ok++;
                    if ((txd->fc & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA) {
                        const auto *tx = reinterpret_cast<const struct iwm_tx_cmd *>(
                            ring->cmd[ring->tail].data);
                        const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(tx + 1);
                        if (!IEEE80211_IS_MULTICAST(wh->i_addr1))
                            sc->sc_ic.ic_awdl_tx_uc_data++;
                    }
                } else {
                    sc->sc_ic.ic_awdl_tx_fail++;
                    sc->sc_ic.ic_awdl_tx_last_status = status;
                }
            }
            iwm_reset_sched(sc, ring->qid, ring->tail, sta_id);
            iwm_txd_done(sc, txd);
            ring->queued--;
        }
        ring->tail = (ring->tail + 1) % IWM_TX_RING_COUNT;
    }
}

void ItlIwm::
iwm_clear_oactive(struct iwm_softc *sc, struct iwm_tx_ring *ring)
{
    if (!getMainWorkLoop()->inGate()) {
        getMainCommandGate()->runAction([](OSObject *, void *arg0, void *arg1,
            void *arg2, void *) -> IOReturn {
            auto sc = static_cast<struct iwm_softc *>(arg0);
            auto that = static_cast<ItlIwm *>(sc->sc_dev.hal);
            that->iwm_clear_oactive(sc, static_cast<struct iwm_tx_ring *>(arg1));
            return kIOReturnSuccess;
        }, sc, ring);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = &ic->ic_if;

    if (ring->queued < IWM_TX_RING_LOMARK) {
        sc->qfullmsk &= ~(1 << ring->qid);
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) ||
            (ic->ic_state == IEEE80211_S_RUN && sc->ns_nstate != IEEE80211_S_RUN))
            return;
        if (sc->qfullmsk == 0 && ifq_is_oactive(&ifp->if_snd)) {
            ifq_clr_oactive(&ifp->if_snd);
            (*ifp->if_start)(ifp);
        }
#ifdef __PRIVATE_SPI__
        ifp->iface->signalOutputThread();
#endif
    }
}

#define TX_RES_INIT_RATE_INDEX_MSK 0x0f
#define TX_RES_RATE_TABLE_COLOR_POS 4
#define TX_RES_RATE_TABLE_COLOR_MSK 0x70
#define TX_RES_INV_RATE_INDEX_MSK 0x80
#define TX_RES_RATE_TABLE_COL_GET(_f) (((_f) & TX_RES_RATE_TABLE_COLOR_MSK) >>\
                       TX_RES_RATE_TABLE_COLOR_POS)

void ItlIwm::
iwm_rx_tx_cmd(struct iwm_softc *sc, struct iwm_rx_packet *pkt,
              struct iwm_rx_data *data)
{
    struct iwm_cmd_header *cmd_hdr = &pkt->hdr;
    int idx = cmd_hdr->idx;
    int qid = cmd_hdr->qid;
    struct iwm_tx_ring *ring;
    struct iwm_tx_data *txd;
    struct iwm_tx_resp *tx_resp = (struct iwm_tx_resp *)pkt->data;
    uint32_t ssn;
    // The payload only: iwm_rx_packet_len also counts the 4-byte command header, which let the checks
    // below pass a response 4 bytes short of what is read (audit HL05, IWM half).
    uint32_t len = iwm_rx_packet_payload_len(pkt);
    struct iwm_tx_ba *tid_data;
    
    bus_dmamap_sync(sc->sc_dmat, data->map, 0, IWM_RBUF_SIZE,
                    BUS_DMASYNC_POSTREAD);
    
    /* Sanity checks. */
    if (sizeof(*tx_resp) > len) {
        DPRINTFN(1, ("%s: short tx_resp len=%u\n", __FUNCTION__, len));
        return;
    }
    const bool awdlAgg = qid == IWM_AWDL_AGG_QUEUE;
    const bool aggregated = awdlAgg || (qid >= IWM_FIRST_AGG_TX_QUEUE && qid <= IWM_LAST_AGG_TX_QUEUE);
    if ((!awdlAgg && qid > IWM_LAST_TX_QUEUE) || !tx_resp->frame_count ||
        (!aggregated && tx_resp->frame_count != 1)) {
        DPRINTFN(1, ("%s: invalid tx_resp qid=%d frames=%d\n", __FUNCTION__, qid,
            tx_resp->frame_count));
        return;
    }
    if (sizeof(*tx_resp) + sizeof(ssn) +
        tx_resp->frame_count * sizeof(struct iwm_agg_tx_status) > len) {
        DPRINTFN(1, ("%s: truncated agg tx_resp len=%u\n", __FUNCTION__, len));
        return;
    }
    
    if (awdlAgg) {
        // Multi-frame responses describe attempts. The BA notification owns reclaim.
        if (tx_resp->frame_count == 1 && IWM_TX_RES_GET_RA(tx_resp->ra_tid) == IWM_AWDL_AGG_STA &&
            IWM_TX_RES_GET_TID(tx_resp->ra_tid) == sc->sc_awdl_agg.tid)
            iwm_awdl_agg_reclaim(sc, iwm_get_scd_ssn(tx_resp));
        return;
    }
    sc->sc_tx_timer[qid] = 0;

    ring = &sc->txq[qid];
    txd = &ring->data[idx];
    
    if (tx_resp->frame_count > 1) {
        for (int i = 0; i < tx_resp->frame_count; i++) {
            struct iwm_agg_tx_status *frame_status = iwl_mvm_get_agg_status(sc, tx_resp);
            u16 fstatus = le16_to_cpu(frame_status[i].status);

            DPRINTFN(3, ("status %s (0x%04x), try-count (%d) qid (%d) seq (0x%x)\n",
                         iwm_get_agg_tx_status(fstatus),
                         fstatus & IWM_AGG_TX_STATE_STATUS_MSK,
                         (fstatus & IWM_AGG_TX_STATE_TRY_CNT_MSK) >>
                         IWM_AGG_TX_STATE_TRY_CNT_POS,
                         qid,
                         le16_to_cpu(frame_status[i].idx)));
        }
        const int tid = qid - IWM_FIRST_AGG_TX_QUEUE;
        tid_data = &sc->sc_tx_ba[tid];
        tid_data->lq_color = TX_RES_RATE_TABLE_COL_GET(tx_resp->tlc_info);
        tid_data->tx_time = le16toh(tx_resp->wireless_media_time);
        tid_data->rate_n_flags = le32toh(tx_resp->initial_rate);
        return;
    }
    
    DPRINTFN(2, ("%s idx=%d qid=%d txd->txmcs=%d txd->txrate=%d, frame_count=%d len=%d\n", __FUNCTION__, idx, qid, txd->txmcs, txd->txrate, ((struct           iwm_tx_resp *)pkt->data)->frame_count, ((struct iwm_tx_resp *)pkt->data)->byte_cnt));

    ssn = iwm_get_scd_ssn(tx_resp);
    const int next = IWM_AGG_SSN_TO_TXQ_IDX(ssn);
    // Reclaim releases the TX node, so account for the last attempt first.
    if (tx_resp->frame_count == 1 && txd->m && txd->in &&
        txd->ic == &sc->sc_ic && txd->sta_id == IWM_STATION_ID &&
        next == (idx + 1) % IWM_TX_RING_COUNT &&
        iwm_txq_advance_valid(ring, next) && next != ring->tail) {
        const int status = le16toh(iwl_mvm_get_agg_status(sc, tx_resp)->status) &
            IWM_TX_STATUS_MSK;
        auto *ni = &txd->in->in_ni;
        if (aggregated)
            iwm_ampdu_tx_done(&sc->sc_ic, ni, qid - IWM_FIRST_AGG_TX_QUEUE, ssn, status);
        ieee80211_m4_tx_done(&sc->sc_ic, ni, ieee80211_m4_tx_cookie(txd->m),
            status == IWM_TX_STATUS_SUCCESS);
    }
    const auto queued = ring->queued;
    iwm_rx_tx_cmd_single(sc, tx_resp, qid, next);
    const bool auxiliary = qid == IWM_DQA_AUX_QUEUE && sc->sc_awdl_roc.busy();
    if (auxiliary && !ring->queued && sc->sc_awdl_roc.phase == iwm_awdl_roc::Draining)
        sc->sc_awdl_roc = {};
    if (ring->queued < queued && (qid == IWM_AWDL_MGMT_QUEUE || qid == IWM_AWDL_DATA_QUEUE || auxiliary) &&
        sc->sc_ic.ic_awdl_tx_reclaim)
        sc->sc_ic.ic_awdl_tx_reclaim(&sc->sc_ic);
    iwm_clear_oactive(sc, ring);
}

void ItlIwm::
iwm_rx_bmiss(struct iwm_softc *sc, struct iwm_rx_packet *pkt,
             struct iwm_rx_data *data)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_missed_beacons_notif *mbn = (struct iwm_missed_beacons_notif *)pkt->data;
    uint32_t missed;
    
    if ((ic->ic_opmode != IEEE80211_M_STA) ||
        (ic->ic_state != IEEE80211_S_RUN))
        return;
    
    //        bus_dmamap_sync(sc->sc_dmat, data->map, sizeof(*pkt),
    //            sizeof(*mbn), BUS_DMASYNC_POSTREAD);
    
    missed = le32toh(mbn->consec_missed_beacons_since_last_rx);
    if (missed > ic->ic_bmissthres && ic->ic_mgt_timer == 0) {
        if (ic->ic_if.if_flags & IFF_DEBUG)
            XYLog("%s: receiving no beacons from %s; checking if "
                  "this AP is still responding to probe requests\n",
                  DEVNAME(sc), ether_sprintf(ic->ic_bss->ni_macaddr));
        /*
         * Rather than go directly to scan state, try to send a
         * directed probe request first. If that fails then the
         * state machine will drop us into scanning after timing
         * out waiting for a probe response.
         */
        ieee80211_beacon_miss(ic);
    }
    
}

static int
iwm_rate2ridx(struct iwm_softc *sc, struct ieee80211_node *ni, int rate)
{
    int ridx = -1, i;
    
    int min_ridx = (IEEE80211_IS_CHAN_5GHZ(ni->ni_chan)) ?
        IWL_FIRST_OFDM_RATE : IWL_FIRST_CCK_RATE;
    
    for (i = 0; i < ieee80211_std_rateset_11g.rs_nrates; i++) {
        if (ieee80211_std_rateset_11g.rs_rates[i] == rate) {
            ridx = i;
            break;
        }
    }
    return ridx == -1 ? min_ridx : ridx;
}

/*
 * Fill in various bit for management frames, and leave them
 * unfilled for data frames (firmware takes care of that).
 * Return the selected TX rate.
 */
const struct iwl_rs_rate_info *ItlIwm::
iwm_tx_fill_cmd(struct iwm_softc *sc, struct iwm_node *in,
                struct ieee80211_frame *wh, struct iwm_tx_cmd *tx, bool awdlAmsdu)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    int type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    int subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    int ridx = -1, rate_flags;
    int min_ridx = iwm_rate2ridx(sc, ni, ieee80211_min_basic_rate(ic));
    
    tx->rts_retry_limit = IWM_RTS_DFAULT_RETRY_LIMIT;
    
    if (type == IEEE80211_FC0_TYPE_CTL &&
        subtype == IEEE80211_FC0_SUBTYPE_BAR)
        tx->data_retry_limit = IWM_BAR_DFAULT_RETRY_LIMIT;
    else
        tx->data_retry_limit = IWM_DEFAULT_TX_RETRY;
    
    if (in->in_sta_id == IWM_AWDL_STA_ID || in->in_sta_id == IWM_WFD_STA_ID) {
        // A-MSDU requires HT. Short packets and discovery keep their OFDM rates.
        if (awdlAmsdu) {
            tx->rate_n_flags = htole32((IWM_ANT_AB << RATE_MCS_ANT_POS) | RATE_MCS_HT_MSK | 15U);
            return nullptr;
        }
        ridx = type == IEEE80211_FC0_TYPE_DATA && !IEEE80211_IS_MULTICAST(wh->i_addr1) ?
            IWL_RATE_24M_INDEX : IWL_RATE_6M_INDEX;
        if (type != IEEE80211_FC0_TYPE_DATA)
            tx->data_retry_limit = IWM_MGMT_DFAULT_RETRY_LIMIT;
    } else if (IEEE80211_IS_MULTICAST(wh->i_addr1) ||
        type != IEEE80211_FC0_TYPE_DATA) {
        /* for non-data, use the lowest supported rate */
        ridx = min_ridx;
        tx->data_retry_limit = IWM_MGMT_DFAULT_RETRY_LIMIT;
    } else if (ic->ic_fixed_mcs != -1) {
        if (ni->ni_flags & IEEE80211_NODE_HT) {
            tx->initial_rate_index = 0;
            tx->tx_flags |= htole32(IWM_TX_CMD_FLG_STA_RATE);
            return 0;
        }
        ridx = sc->sc_fixed_ridx;
    } else if (ic->ic_fixed_rate != -1) {
        ridx = sc->sc_fixed_ridx;
     } else {
        /* Use firmware rateset retry table. */
        tx->initial_rate_index = 0;
        tx->tx_flags |= htole32(IWM_TX_CMD_FLG_STA_RATE);
        if (ni->ni_flags & IEEE80211_NODE_HT) /* VHT implies HT */
            return 0;
        return &iwl_rates[iwm_rate2ridx(sc, ni, ni->ni_txrate)];
    }
    
    if (ridx == -1 || ridx >= IWL_RATE_COUNT_LEGACY)
        ridx = min_ridx;
    
    rate_flags = iwm_get_tx_ant(sc, ni, type, wh);
    XYLog("%s ridx=%d ant=%d\n", __FUNCTION__, ridx, (rate_flags >> RATE_MCS_ANT_POS));
    /* Set CCK flag as needed */
    if ((ridx >= IWL_FIRST_CCK_RATE) && (ridx <= IWL_LAST_CCK_RATE))
        rate_flags |= RATE_MCS_CCK_MSK;
    tx->rate_n_flags = htole32(rate_flags | iwl_mvm_mac80211_idx_to_hwrate(ridx));

    return &iwl_rates[ridx];
}

#define TB0_SIZE 20
#define IWM_TX_CRC_SIZE 4
#define IWM_TX_DELIMITER_SIZE 4

int ItlIwm::
iwm_tx(struct iwm_softc *sc, mbuf_t m, struct ieee80211_node *ni, int ac,
       struct ieee80211com *selectedIC, uint8_t rocChan)
{
    struct ieee80211com *ic = selectedIC ?: &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ni;
    struct iwm_tx_ring *ring;
    struct iwm_tx_data *data;
    struct iwm_tfd *desc;
    struct iwm_device_cmd *cmd;
    struct iwm_tx_cmd *tx;
    struct ieee80211_frame *wh;
    struct ieee80211_key *k = NULL;
    const struct iwl_rs_rate_info *rinfo;
    uint8_t *ivp;
    uint32_t flags;
    u_int hdrlen;
    IOPhysicalSegment *seg;
    IOPhysicalSegment segs[IWM_NUM_OF_TBS - 2];
    int nsegs = 0;
    uint8_t tid, type, subtype;
    int i, hasqos;
    int rtsthres = ic->ic_rtsthreshold;
    int qid;
    const int awdl = ic == &sc->sc_ic && in->in_sta_id == IWM_AWDL_STA_ID;
    const bool wfd = ic == &sc->sc_ic && in->in_sta_id == IWM_WFD_STA_ID;
    const bool sap = ic == sc->sc_sap.stack;
    uint16_t len, tb1_len;
    
    wh = mtod(m, struct ieee80211_frame *);
    type = wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK;
    subtype = wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK;
    const int trafficAC = ieee80211_has_qos(wh) ?
        ieee80211_wcl_ac(ieee80211_get_qos(wh) & IEEE80211_QOS_TID) : EDCA_AC_BE;
    
    if (type == IEEE80211_FC0_TYPE_CTL)
        hdrlen = sizeof(struct ieee80211_frame_min);
    else
        hdrlen = ieee80211_get_hdrlen(wh);
    
    hasqos = ieee80211_has_qos(wh);
    if (type == IEEE80211_FC0_TYPE_DATA)
        tid = IWM_TID_NON_QOS;
    else
        tid = IWM_MAX_TID_COUNT;
    
    /*
     * Map EDCA categories to Tx data queues.
     *
     * We use static data queue assignments even in DQA mode. We do not
     * need to share Tx queues between stations because we only implement
     * client mode; the firmware's station table contains only one entry
     * which represents our access point.
     */
    if (hasqos && !awdl && !sap) {
        uint16_t qos = ieee80211_get_qos(wh);
        int qostid = qos & IEEE80211_QOS_TID;
        ac = ieee80211_up_to_ac(ic, qostid);
    }

    if (sap)
        qid = static_cast<ItlIwm *>(sc->sc_dev.hal)->iwm_sap_queue(sc, wh);
    else if (rocChan)
        qid = IWM_DQA_AUX_QUEUE;
    else if (wfd)
        qid = type == IEEE80211_FC0_TYPE_DATA ? IWM_AWDL_DATA_QUEUE : IWM_AWDL_MGMT_QUEUE;
    else if (awdl && type == IEEE80211_FC0_TYPE_DATA && hasqos &&
        (ieee80211_get_qos(wh) & IEEE80211_QOS_TID) == sc->sc_awdl_agg.tid &&
        sc->sc_awdl_agg.state == IwmAwdlTxBa::Active &&
        IEEE80211_ADDR_EQ(wh->i_addr1, sc->sc_awdl_agg.peer)) {
        qid = IWM_AWDL_AGG_QUEUE;
        tid = sc->sc_awdl_agg.tid;
    } else if (awdl)
        qid = type == IEEE80211_FC0_TYPE_DATA ? sc->sc_awdl_data_qid : sc->sc_awdl_mgmt_qid;
    else if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT))
        qid = IWM_DQA_MIN_MGMT_QUEUE + ac;
    else
        qid = ac;

    if (qid < 0 || qid >= (int)nitems(sc->txq)) {
        mbuf_freem(m);
        return ENXIO;
    }
    
    if (hasqos && !awdl && !sap) {
        struct ieee80211_tx_ba *ba;
        uint16_t qos = ieee80211_get_qos(wh);
        int qostid = qos & IEEE80211_QOS_TID;
        int agg_qid = IWM_FIRST_AGG_TX_QUEUE + qostid;
        
        ba = &ni->ni_tx_ba[qostid];
        if (!IEEE80211_IS_MULTICAST(wh->i_addr1) &&
            type == IEEE80211_FC0_TYPE_DATA &&
            subtype != IEEE80211_FC0_SUBTYPE_NODATA &&
            sc->sc_tx_ba[qostid].wn == in &&
            !(sc->agg_tid_disable & (1 << qostid)) &&
            ba->ba_state == IEEE80211_BA_AGREED) {
            qid = agg_qid;
            tid = qostid;
        }
    }
    
#ifdef AIRPORT_VTD
    if (dmaDetaching || qid < 0 || qid >= nitems(sc->txq)) {
        mbuf_freem(m);
        return ENXIO;
    }
#endif
    ring = &sc->txq[qid];
    if (!ring->desc || ring->data[ring->cur].m ||
        ring->queued >= (awdl ? IWM_TX_RING_HIMARK : IWM_TX_RING_COUNT - 1)) {
        mbuf_freem(m);
        return ENOBUFS;
    }
    desc = &ring->desc[ring->cur];
    memset(desc, 0, sizeof(*desc));
    data = &ring->data[ring->cur];
    
    cmd = &ring->cmd[ring->cur];
    cmd->hdr.code = IWM_TX_CMD;
    cmd->hdr.flags = 0;
    cmd->hdr.qid = ring->qid;
    cmd->hdr.idx = ring->cur;
    
    tx = (struct iwm_tx_cmd *)cmd->data;
    memset(tx, 0, sizeof(*tx));
    
    const bool awdlAmsdu = awdl && hasqos && (ieee80211_get_qos(wh) & IEEE80211_QOS_AMSDU);
    uint32_t rocLifetime = 0;
    if (rocChan) {
        const bool unicast = type == IEEE80211_FC0_TYPE_DATA && !IEEE80211_IS_MULTICAST(wh->i_addr1);
        const int rate = unicast ? IWL_RATE_24M_INDEX : IWL_RATE_6M_INDEX;
        uint8_t antennas = iwm_fw_valid_tx_ant(sc);
        if (rocChan == 6 && !iwm_coex_is_shared_ant_avail(sc))
            antennas &= sc->non_shared_ant;
        if (!antennas) {
            mbuf_freem(m);
            return EBUSY;
        }
        const uint8_t antenna = antennas & -antennas;
        tx->rate_n_flags = htole32((uint32_t(antenna) << RATE_MCS_ANT_POS) |
            iwl_mvm_mac80211_idx_to_hwrate(rate));
        tx->rts_retry_limit = 1;
        tx->data_retry_limit = unicast ? 4 : 1;
        rocLifetime = unicast ? 8000 : 2000;
        rinfo = &iwl_rates[rate];
    } else if (qid == IWM_AWDL_AGG_QUEUE) {
        tx->tx_flags = htole32(IWM_TX_CMD_FLG_STA_RATE | IWM_TX_CMD_FLG_AGG_START);
        tx->rate_n_flags = htole32(sc->sc_awdl_agg.rate);
        tx->rts_retry_limit = IWM_RTS_DFAULT_RETRY_LIMIT;
        tx->data_retry_limit = IWM_DEFAULT_TX_RETRY;
        rinfo = nullptr;
    } else
        rinfo = iwm_tx_fill_cmd(sc, in, wh, tx, awdlAmsdu);
#ifdef ITL_WFD_IWM
    if (wfd && type == IEEE80211_FC0_TYPE_DATA && (wh->i_fc[1] & IEEE80211_FC1_PROTECTED)) {
        int mcs = wfdMcs();
        if (mcs >= 0) {
            tx->tx_flags &= ~htole32(IWM_TX_CMD_FLG_STA_RATE);
            tx->rate_n_flags = (tx->rate_n_flags & htole32(IWM_RATE_MCS_ANT_MSK)) |
                htole32(RATE_MCS_HT_MSK | mcs);
        }
    }
#endif
    
#if NBPFILTER > 0
    if (sc->sc_drvbpf != NULL) {
        struct iwm_tx_radiotap_header *tap = &sc->sc_txtap;
        uint16_t chan_flags;
        
        tap->wt_flags = 0;
        tap->wt_chan_freq = htole16(ni->ni_chan->ic_freq);
        chan_flags = ni->ni_chan->ic_flags;
        if (ic->ic_curmode != IEEE80211_MODE_11N)
            chan_flags &= ~IEEE80211_CHAN_HT;
        tap->wt_chan_flags = htole16(chan_flags);
        if (rinfo != NULL &&
            (ni->ni_flags & IEEE80211_NODE_HT) &&
            !IEEE80211_IS_MULTICAST(wh->i_addr1) &&
            type == IEEE80211_FC0_TYPE_DATA &&
            rinfo->ht_plcp != IWM_RATE_HT_SISO_MCS_INV_PLCP) {
            tap->wt_rate = (0x80 | rinfo->ht_plcp);
        } else if (rinfo != NULL)
            tap->wt_rate = rinfo->rate;
        else
            tap->wt_rate = 0;
        if ((ic->ic_flags & IEEE80211_F_WEPON) &&
            (wh->i_fc[1] & IEEE80211_FC1_PROTECTED))
            tap->wt_flags |= IEEE80211_RADIOTAP_F_WEP;
        
        bpf_mtap_hdr(sc->sc_drvbpf, tap, sc->sc_txtap_len,
                     m, BPF_DIRECTION_OUT);
    }
#endif
    if (awdl && type == IEEE80211_FC0_TYPE_DATA) {
        int crypto_err = ic->ic_awdl_crypto ?
            ic->ic_awdl_crypto(ic, &m, 1) : ENOTSUP;
        if (crypto_err) {
            if (m)
                mbuf_freem(m);
            return crypto_err;
        }
        wh = mtod(m, struct ieee80211_frame *);
    } else if (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) {
        k = wfd ? &ni->ni_pairwise_key : ieee80211_get_txkey(ic, wh, ni);
        if ((!sap && (k->k_flags & IEEE80211_KEY_GROUP)) ||
            (k->k_cipher != IEEE80211_CIPHER_CCMP &&
             (k->k_cipher != IEEE80211_CIPHER_GCMP_256 ||
              !(ic->ic_caps & IEEE80211_C_GCMP_256)))) {
            if ((m = ieee80211_encrypt(ic, m, k)) == NULL)
                return ENOBUFS;
            /* 802.11 header may have moved. */
            wh = mtod(m, struct ieee80211_frame *);
            k = NULL; /* skip hardware crypto below */
        }
    }
    const size_t packetLength = mbuf_pkthdr_len(m);
    const unsigned ivLength = k ? IEEE80211_CCMP_HDRLEN : 0;
    // The scheduler stores the frame and overhead in 12 bits, in units of four bytes.
    const unsigned micLength = k && k->k_cipher == IEEE80211_CIPHER_CCMP ? IEEE80211_CCMP_MICLEN : 0;
    if (packetLength > 0xfff * 4 - IWM_TX_CRC_SIZE - IWM_TX_DELIMITER_SIZE - ivLength - micLength) {
        mbuf_freem(m);
        return EMSGSIZE;
    }
    const uint16_t totlen = uint16_t(packetLength + ivLength);

    flags = 0;
    if (!IEEE80211_IS_MULTICAST(wh->i_addr1))
        flags |= IWM_TX_CMD_FLG_ACK;
    
    if (!awdl && type == IEEE80211_FC0_TYPE_DATA &&
        !IEEE80211_IS_MULTICAST(wh->i_addr1) &&
        (totlen + IEEE80211_CRC_LEN > rtsthres ||
         (ic->ic_flags & IEEE80211_F_USEPROT)))
        flags |= IWM_TX_CMD_FLG_PROT_REQUIRE;

    if (type == IEEE80211_FC0_TYPE_CTL &&
        subtype == IEEE80211_FC0_SUBTYPE_BAR) {
        struct ieee80211_frame_min *mwh;
        uint8_t *barfrm;
        uint16_t ctl;
        mwh = mtod(m, struct ieee80211_frame_min *);
        barfrm = (uint8_t *)&mwh[1];
        ctl = LE_READ_2(barfrm);
        tid = (ctl & IEEE80211_BA_TID_INFO_MASK) >>
            IEEE80211_BA_TID_INFO_SHIFT;
        flags |= (IWM_TX_CMD_FLG_ACK | IWM_TX_CMD_FLG_BAR);
    }
    
    tx->sta_id = qid == IWM_AWDL_AGG_QUEUE ? IWM_AWDL_AGG_STA :
        rocChan ? IWM_AUX_STA_ID : sap ? (type == IEEE80211_FC0_TYPE_MGT ?
        IWM_SAP_BCAST_STA_ID :
        (IEEE80211_IS_MULTICAST(wh->i_addr1) ? IWM_SAP_MCAST_STA_ID :
         in->in_sta_id)) :
        (ic->ic_opmode == IEEE80211_M_MONITOR ? IWM_MONITOR_STA_ID : in->in_sta_id);
    
    if (type == IEEE80211_FC0_TYPE_MGT) {
        if (subtype == IEEE80211_FC0_SUBTYPE_ASSOC_REQ ||
            subtype == IEEE80211_FC0_SUBTYPE_REASSOC_REQ)
            tx->pm_frame_timeout = htole16(3);
        else if (subtype == IEEE80211_FC0_SUBTYPE_ACTION)
            tx->pm_frame_timeout = htole16(0);
        else
            tx->pm_frame_timeout = htole16(2);
    } else {
        tx->pm_frame_timeout = htole16(0);
    }
    
    len = sizeof(struct iwm_tx_cmd) + sizeof(struct iwm_cmd_header) + hdrlen - TB0_SIZE;
    
    tb1_len = awdlAmsdu ? len : _ALIGN(len, 4);
    if (awdlAmsdu) {
        tx->offload_assist = htole16(itlTxOffloadHeader(hdrlen, true));
    } else if (tb1_len != len) {
        flags |= IWM_TX_CMD_FLG_MH_PAD;
        tx->offload_assist |= htole16(IWM_TX_CMD_OFFLD_PAD);
    }
    
    tx->driver_txop = 0;
    
    tx->len = htole16(totlen);
    tx->tid_tspec = tid;
    tx->life_time = htole32(awdl ? IWM_TX_CMD_LIFE_TIME_PROBE_RESP : IWM_TX_CMD_LIFE_TIME_INFINITE);
    if (rocChan)
        tx->life_time = htole32(rocLifetime);
    
    /* Set physical address of "scratch area". */
    tx->dram_lsb_ptr = htole32(data->scratch_paddr);
    tx->dram_msb_ptr = iwm_get_dma_hi_addr(data->scratch_paddr);
    
    const bool is2GHz = rocChan ? rocChan == 6 : sap ? sc->sc_sap.channel <= 14 :
        IEEE80211_IS_CHAN_2GHZ(ni->ni_chan);
    flags |= iwm_coex_tx_prio(sc, wh, ac, is2GHz) << IWM_TX_CMD_FLG_BT_PRIO_POS;

    /* Copy 802.11 header in TX command. */
    memcpy(((uint8_t *)tx) + sizeof(*tx), wh, hdrlen);
    
    if (k != NULL) {
        /* Trim 802.11 header and prepend CCMP/GCMP IV. */
        mbuf_adj(m, hdrlen - IEEE80211_CCMP_HDRLEN);
        ivp = mtod(m, u_int8_t *);
        k->k_tsc++;    /* increment the 48-bit PN */
        ivp[0] = k->k_tsc; /* PN0 */
        ivp[1] = k->k_tsc >> 8; /* PN1 */
        ivp[2] = 0;        /* Rsvd */
        ivp[3] = k->k_id << 6 | IEEE80211_WEP_EXTIV;
        ivp[4] = k->k_tsc >> 16; /* PN2 */
        ivp[5] = k->k_tsc >> 24; /* PN3 */
        ivp[6] = k->k_tsc >> 32; /* PN4 */
        ivp[7] = k->k_tsc >> 40; /* PN5 */
        
        if (k->k_cipher == IEEE80211_CIPHER_GCMP_256) {
            tx->sec_ctl = IWM_TX_CMD_SEC_GCMP |
                IWM_TX_CMD_SEC_KEY_FROM_TABLE;
            tx->key[0] = k->k_id;
        } else {
            tx->sec_ctl = IWM_TX_CMD_SEC_CCM;
            memcpy(tx->key, k->k_key, MIN(sizeof(tx->key), k->k_len));
        }
    } else {
        /* Trim 802.11 header. */
        mbuf_adj(m, hdrlen);
        tx->sec_ctl = 0;
    }
    
    if (!hasqos)
        flags |= IWM_TX_CMD_FLG_SEQ_CTL;
    
    tx->tx_flags |= htole32(flags);
    if (rocChan && !iwm_awdl_roc_ready(sc, rocChan, rocLifetime)) {
        mbuf_freem(m);
        return EAGAIN;
    }
    
    nsegs = bus_dmamap_packet(data->map, m, &segs[0], IWM_NUM_OF_TBS - 2, false);
    //    XYLog("map frame dm_nsegs=%d\n", data->map->dm_nsegs);
    if (nsegs == 0) {
        XYLogE("%s: can't map mbuf (error %d)\n", DEVNAME(sc), data->map->dm_nsegs);
        mbuf_freem(m);
        return ENOMEM;
    }
    data->m = m;
    data->in = in;
    data->ic = ic;
    data->sta_id = tx->sta_id;
    data->txmcs = ni->ni_txmcs;
    data->txrate = ni->ni_txrate;
    data->totlen = totlen;
    memcpy(&data->fc, &wh->i_fc[0], sizeof(uint16_t));
    data->info.band = IEEE80211_IS_CHAN_2GHZ(ni->ni_chan) ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ;
    
    DPRINTFN(3, ("sending data: 嘤嘤嘤 qid=%d idx=%d len=%d nsegs=%d txflags=0x%08x rate_n_flags=0x%08x rateidx=%u txmcs=%d ni_txrate=%d\n",
                 ring->qid, ring->cur, totlen, nsegs, le32toh(tx->tx_flags),
                 le32toh(tx->rate_n_flags), tx->initial_rate_index,
                 data->txmcs,
                 data->txrate));
    
    /* Fill TX descriptor. */
    desc->num_tbs = 2 + nsegs;
    
    desc->tbs[0].lo = htole32(data->cmd_paddr);
    desc->tbs[0].hi_n_len = htole16(iwm_get_dma_hi_addr(data->cmd_paddr) |
                                    (TB0_SIZE << 4));
    desc->tbs[1].lo = htole32(data->cmd_paddr + TB0_SIZE);
    desc->tbs[1].hi_n_len = htole16(iwm_get_dma_hi_addr(data->cmd_paddr) |
                                    (tb1_len << 4));
    
    /* Other DMA segments are for data payload. */
    for (i = 0; i < nsegs; i++) {
        seg = &segs[i];
        desc->tbs[i+2].lo = htole32(seg->location);
        desc->tbs[i+2].hi_n_len =
        htole16(iwm_get_dma_hi_addr(seg->location)
                | ((seg->length) << 4));
//        XYLog("DMA segments index=%d location=0x%llx length=%llu", i, seg->location, seg->length);
    }
//    XYLog("----------end sending data------\n");
    
    //        bus_dmamap_sync(sc->sc_dmat, data->map, 0, data->map->dm_mapsize,
    //            BUS_DMASYNC_PREWRITE);
    //        bus_dmamap_sync(sc->sc_dmat, ring->cmd_dma.map,
    //            (char *)(void *)cmd - (char *)(void *)ring->cmd_dma.vaddr,
    //            sizeof (*cmd), BUS_DMASYNC_PREWRITE);
    //        bus_dmamap_sync(sc->sc_dmat, ring->desc_dma.map,
    //            (char *)(void *)desc - (char *)(void *)ring->desc_dma.vaddr,
    //            sizeof (*desc), BUS_DMASYNC_PREWRITE);
    
    iwm_update_sched(sc, ring->qid, ring->cur, tx->sta_id, le16toh(tx->len));
    
    /* Kick TX ring. */
    ring->cur = (ring->cur + 1) % IWM_TX_RING_COUNT;
    IWM_WRITE(sc, IWM_HBUS_TARG_WRPTR, ring->qid << 8 | ring->cur);
    
    // AWDL drains on its own reclaim callback. Never throttle the STA queue for it.
    ++ring->queued;
    // Dedicated display queues have their own backpressure and completion path.
    if (wfd)
        return 0;
    if (!awdl && ring->queued > IWM_TX_RING_HIMARK)
        sc->qfullmsk |= 1 << ring->qid;
    
    if (ic->ic_if.if_flags & IFF_UP)
        sc->sc_tx_timer[ring->qid] = 15;
    
    if (!awdl && !rocChan && !sap && type == IEEE80211_FC0_TYPE_DATA && !(subtype & IEEE80211_FC0_SUBTYPE_NODATA))
        ++ic->ic_wcl_tx_packets[trafficAC];
    return 0;
}

void ItlIwm::
iwm_update_sched(struct iwm_softc *sc, int qid, int cur, uint8_t sta_id, uint16_t len)
{
    DPRINTFN(3, ("%s qid=%d cur=%d sta=%d len=%d\n", __FUNCTION__, qid, cur, sta_id, len));

    struct iwm_agn_scd_bc_tbl *scd_bc_tbl;
    uint8_t sec_ctl = 0;
    uint16_t bc_ent;
    struct iwm_tx_ring *txq = &sc->txq[qid];
    iwm_tx_cmd *tx = (struct iwm_tx_cmd *)txq->cmd[cur].data;
    sec_ctl = tx->sec_ctl;

    scd_bc_tbl = (struct iwm_agn_scd_bc_tbl *)sc->sched_dma.vaddr;
    len += (IWM_TX_CRC_SIZE + IWM_TX_DELIMITER_SIZE);

    switch (sec_ctl & IWM_TX_CMD_SEC_MSK) {
    case IWM_TX_CMD_SEC_CCM:
        len += IEEE80211_CCMP_MICLEN;
        break;
    case IWM_TX_CMD_SEC_TKIP:
        len += IEEE80211_TKIP_ICVLEN;
        break;
    case IWM_TX_CMD_SEC_WEP:
        len += IEEE80211_WEP_HDRLEN + IEEE80211_WEP_ICVLEN;
        break;
    }

    len = howmany(len, 4);
    bc_ent = htole16(len | (sta_id << 12));
    scd_bc_tbl[qid].tfd_offset[cur] = bc_ent;
    if (cur < IWM_TFD_QUEUE_SIZE_BC_DUP) {
        scd_bc_tbl[qid].tfd_offset[IWM_TFD_QUEUE_SIZE_MAX + cur] = bc_ent;
    }
}

void ItlIwm::
iwm_reset_sched(struct iwm_softc *sc, int qid, int idx, uint8_t sta_id)
{
    DPRINTFN(3, ("%s qid=%d idx=%d\n", __FUNCTION__, qid, idx));
    
    struct iwm_agn_scd_bc_tbl *scd_bc_tbl;
    uint16_t val;
    
    scd_bc_tbl = (struct iwm_agn_scd_bc_tbl *)sc->sched_dma.vaddr;
    
    val = htole16(1 | (sta_id << 12));
    
    /* Update TX scheduler. */
    scd_bc_tbl[qid].tfd_offset[idx] = val;
    if (idx < IWM_TFD_QUEUE_SIZE_BC_DUP)
        scd_bc_tbl[qid].tfd_offset[IWM_TFD_QUEUE_SIZE_MAX + idx] = val;
}

int ItlIwm::
iwm_flush_tx_path(struct iwm_softc *sc, int tfd_queue_msk)
{
    struct iwm_tx_path_flush_cmd_v1 flush_cmd = {
        .queues_ctl = htole32(tfd_queue_msk),
        .flush_ctl = htole16(IWM_DUMP_TX_FIFO_FLUSH),
    };
    int err;
    
    err = iwm_send_cmd_pdu(sc, IWM_TXPATH_FLUSH, 0,
                           sizeof(flush_cmd), &flush_cmd);
    if (err)
        XYLogE("%s: Flushing tx queue failed: %d\n", DEVNAME(sc), err);
    return err;
}

static uint8_t iwm_mvm_mac80211_ac_to_ucode_ac(enum ieee80211_edca_ac ac)
{
   static const uint8_t mac80211_ac_to_ucode_ac[] = {
       IWM_AC_BE,
       IWM_AC_BK,
       IWM_AC_VI,
       IWM_AC_VO,
   };

   return mac80211_ac_to_ucode_ac[ac];
}

void ItlIwm::
iwm_mac_ctxt_cmd_common(struct iwm_softc *sc, struct iwm_node *in,
                        struct iwm_mac_ctx_cmd *cmd, uint32_t action)
{
#define IWM_EXP2(x)    ((1 << (x)) - 1)    /* CWmin = 2^ECWmin - 1 */
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    int cck_ack_rates, ofdm_ack_rates;
    int i;
    
    cmd->id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(in->in_id,
                                                        in->in_color));
    cmd->action = htole32(action);
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR)
        cmd->mac_type = htole32(IWM_FW_MAC_TYPE_LISTENER);
    else if (ic->ic_opmode == IEEE80211_M_STA)
        cmd->mac_type = htole32(IWM_FW_MAC_TYPE_BSS_STA);
    else
        panic("unsupported operating mode %d\n", ic->ic_opmode);
    cmd->tsf_id = htole32(IWM_TSF_ID_A);
    
    IEEE80211_ADDR_COPY(cmd->node_addr, ic->ic_myaddr);
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        IEEE80211_ADDR_COPY(cmd->bssid_addr, etherbroadcastaddr);
        return;
    }
    
    IEEE80211_ADDR_COPY(cmd->bssid_addr, in->in_macaddr);
    iwm_ack_rates(sc, in, &cck_ack_rates, &ofdm_ack_rates);
    cmd->cck_rates = htole32(cck_ack_rates);
    cmd->ofdm_rates = htole32(ofdm_ack_rates);
    
    cmd->cck_short_preamble
    = htole32((ic->ic_flags & IEEE80211_F_SHPREAMBLE)
              ? IWM_MAC_FLG_SHORT_PREAMBLE : 0);
    cmd->short_slot
    = htole32((ic->ic_flags & IEEE80211_F_SHSLOT)
              ? IWM_MAC_FLG_SHORT_SLOT : 0);
    
    for (i = 0; i < EDCA_NUM_AC; i++) {
        struct ieee80211_edca_ac_params *ac = &ic->ic_edca_ac[i];
        int txf = iwm_ac_to_tx_fifo[i];
        uint8_t ucode_ac = iwm_mvm_mac80211_ac_to_ucode_ac((enum ieee80211_edca_ac)i);
        
        cmd->ac[ucode_ac].cw_min = htole16(IWM_EXP2(ac->ac_ecwmin));
        cmd->ac[ucode_ac].cw_max = htole16(IWM_EXP2(ac->ac_ecwmax));
        cmd->ac[ucode_ac].aifsn = ac->ac_aifsn;
        cmd->ac[ucode_ac].fifos_mask = (1 << txf);
        cmd->ac[ucode_ac].edca_txop = htole16(ac->ac_txoplimit * 32);
    }
    if (ni->ni_flags & IEEE80211_NODE_QOS)
        cmd->qos_flags |= htole32(IWM_MAC_QOS_FLG_UPDATE_EDCA);
    
    if (ni->ni_flags & IEEE80211_NODE_HT) {
        enum ieee80211_htprot htprot =
        (enum ieee80211_htprot)(ni->ni_htop1 & IEEE80211_HTOP1_PROT_MASK);
        
        /* The fw does not distinguish between ht and fat */
        uint32_t ht_flag = IWM_MAC_PROT_FLG_HT_PROT | IWM_MAC_PROT_FLG_FAT_PROT;
        
        /*
         * See section 9.23.3.1 of IEEE 80211-2012.
         * Nongreenfield HT STAs Present is not supported.
         */
        switch (htprot) {
            case IEEE80211_HTPROT_NONE:
                break;
            case IEEE80211_HTPROT_NONMEMBER:
            case IEEE80211_HTPROT_NONHT_MIXED:
                cmd->protection_flags = htole32(ht_flag);
                break;
            case IEEE80211_HTPROT_20MHZ:
                /* Protect when channel wider than 20MHz */
                if (ni->ni_chw > IEEE80211_CHAN_WIDTH_20)
                    cmd->protection_flags = htole32(ht_flag);
                break;
            default:
                XYLogE("Illegal protection mode %d\n", htprot);
                break;
        }
        
        cmd->qos_flags |= htole32(IWM_MAC_QOS_FLG_TGN);
    }
    if (ic->ic_flags & IEEE80211_F_USEPROT)
        cmd->protection_flags |= htole32(IWM_MAC_PROT_FLG_TGG_PROTECT);
    
    cmd->filter_flags = htole32(IWM_MAC_FILTER_ACCEPT_GRP);
#undef IWM_EXP2
}

void ItlIwm::
iwm_mac_ctxt_cmd_fill_sta(struct iwm_softc *sc, struct iwm_node *in,
                          struct iwm_mac_data_sta *sta, int assoc)
{
    struct ieee80211_node *ni = &in->in_ni;
    uint64_t dtim_off;
    uint64_t tsf;
    
    dtim_off = (uint64_t)ni->ni_dtimcount * ni->ni_intval * IEEE80211_DUR_TU;
    memcpy(&tsf, ni->ni_tstamp, sizeof(tsf));
    tsf = letoh64(tsf);
    
    sta->is_assoc = htole32(assoc);
    sta->dtim_time = htole32((uint32_t)(ni->ni_rstamp + dtim_off));
    sta->dtim_tsf = htole64(tsf + dtim_off);
    sta->bi = htole32(ni->ni_intval);
    sta->bi_reciprocal = htole32(iwm_reciprocal(ni->ni_intval));
    sta->dtim_interval = htole32(ni->ni_intval * ni->ni_dtimperiod);
    sta->dtim_reciprocal = htole32(iwm_reciprocal(sta->dtim_interval));
    sta->listen_interval = htole32(10);
    sta->assoc_id = htole32(ni->ni_associd);
    sta->assoc_beacon_arrive_time = htole32(ni->ni_rstamp);
}

int ItlIwm::
iwm_mac_ctxt_cmd(struct iwm_softc *sc, struct iwm_node *in, uint32_t action,
                 int assoc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = &in->in_ni;
    struct iwm_mac_ctx_cmd cmd;
    int active = (sc->sc_flags & IWM_FLAG_MAC_ACTIVE);
    
    if (action == IWM_FW_CTXT_ACTION_ADD && active) {
        XYLog("MAC already added");
        return 0;
    }
    if (action == IWM_FW_CTXT_ACTION_REMOVE && !active) {
        XYLog("MAC already removed");
        return 0;
    }
    
    memset(&cmd, 0, sizeof(cmd));
    
    iwm_mac_ctxt_cmd_common(sc, in, &cmd, action);
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        cmd.filter_flags |= htole32(IWM_MAC_FILTER_IN_PROMISC |
                                    IWM_MAC_FILTER_IN_CONTROL_AND_MGMT |
                                    IWM_MAC_FILTER_ACCEPT_GRP |
                                    IWM_MAC_FILTER_IN_BEACON |
                                    IWM_MAC_FILTER_IN_PROBE_REQUEST |
                                    IWM_MAC_FILTER_IN_CRC32);
    } else if (!assoc || !ni->ni_associd || !ni->ni_dtimperiod)
    /*
     * Allow beacons to pass through as long as we are not
     * associated or we do not have dtim period information.
     */
        cmd.filter_flags |= htole32(IWM_MAC_FILTER_IN_BEACON);
    else
        iwm_mac_ctxt_cmd_fill_sta(sc, in, &cmd.sta, assoc);
    
    return iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
}

int ItlIwm::
iwm_update_quotas(struct iwm_softc *sc, struct iwm_node *in, int running)
{
    struct iwm_time_quota_cmd_v1 cmd;
    int i, idx, num_active_macs, quota, quota_rem;
    int colors[IWM_MAX_BINDINGS] = { -1, -1, -1, -1, };
    int n_ifs[IWM_MAX_BINDINGS] = {0, };
    uint16_t id;
    
    memset(&cmd, 0, sizeof(cmd));
    
    /* currently, PHY ID == binding ID */
    if (in && in->in_phyctxt) {
        id = in->in_phyctxt->id;
        KASSERT(id < IWM_MAX_BINDINGS, "id < IWM_MAX_BINDINGS");
        colors[id] = in->in_phyctxt->color;
        if (running)
            n_ifs[id] = 1;
    }
    if (sc->sc_awdl_binding_up && !sc->sc_awdl_shared && sc->sc_awdl_node &&
        sc->sc_awdl_node->in_phyctxt) {
        id = sc->sc_awdl_node->in_phyctxt->id;
        KASSERT(id < IWM_MAX_BINDINGS, "AWDL PHY id < IWM_MAX_BINDINGS");
        colors[id] = sc->sc_awdl_node->in_phyctxt->color;
        if (sc->sc_awdl_listener_up)
            n_ifs[id] = 1;
    }
#ifdef ITL_WFD_IWM
    if (displayNode && displayNode->in_phyctxt) {
        id = displayNode->in_phyctxt->id;
        colors[id] = displayNode->in_phyctxt->color;
        n_ifs[id] = 1;
    }
#endif
    if (sc->sc_sap.phy) {
        id = sc->sc_sap.phy->id;
        colors[id] = sc->sc_sap.phy->color;
        n_ifs[id] = sc->sc_sap.active ? 1 : 0;
    }

    /*
     * The FW's scheduling session consists of
     * IWM_MAX_QUOTA fragments. Divide these fragments
     * equally between all the bindings that require quota
     */
    num_active_macs = 0;
    for (i = 0; i < IWM_MAX_BINDINGS; i++) {
        cmd.quotas[i].id_and_color = htole32(IWM_FW_CTXT_INVALID);
        num_active_macs += n_ifs[i];
    }
    
    quota = 0;
    quota_rem = 0;
    if (num_active_macs) {
        quota = IWM_MAX_QUOTA / num_active_macs;
        quota_rem = IWM_MAX_QUOTA % num_active_macs;
    }

    // Linux iwl_mvm_update_quotas: one low-latency binding gets 64%.
    // Do not change a shared binding, dynamic firmware quotas or SoftAP.
    int preferred = -1;
    if (running && num_active_macs == 2 && !sc->sc_sap.phy &&
        sc->sc_awdl_listener_up && sc->sc_awdl_binding_up && !sc->sc_awdl_shared &&
        !isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA) &&
        ieee80211_awdl_priority(&sc->sc_ic)) {
        preferred = sc->sc_awdl_node->in_phyctxt->id;
        quota_rem = 0;
    }
    
    for (idx = 0, i = 0; i < IWM_MAX_BINDINGS; i++) {
        if (colors[i] < 0)
            continue;
        
        cmd.quotas[idx].id_and_color =
        htole32(IWM_FW_CMD_ID_AND_COLOR(i, colors[i]));
        
        if (n_ifs[i] <= 0) {
            cmd.quotas[idx].quota = htole32(0);
            cmd.quotas[idx].max_duration = htole32(0);
        } else if (preferred >= 0) {
            const unsigned awdl = IWM_MAX_QUOTA * 64 / 100;
            cmd.quotas[idx].quota = htole32(i == preferred ? awdl : IWM_MAX_QUOTA - awdl);
        } else {
            cmd.quotas[idx].quota = htole32(quota * n_ifs[i]);
            cmd.quotas[idx].max_duration = htole32(0);
        }
        idx++;
    }
    
    /* Give the remainder of the session to the first binding */
    cmd.quotas[0].quota = htole32(le32toh(cmd.quotas[0].quota) + quota_rem);
    
    if (isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_QUOTA_LOW_LATENCY)) {
        struct iwm_time_quota_cmd cmd_v2;
        
        memset(&cmd_v2, 0, sizeof(cmd_v2));
        for (i = 0; i < IWM_MAX_BINDINGS; i++) {
            cmd_v2.quotas[i].id_and_color =
            cmd.quotas[i].id_and_color;
            cmd_v2.quotas[i].quota = cmd.quotas[i].quota;
            cmd_v2.quotas[i].max_duration =
            cmd.quotas[i].max_duration;
        }
        if (sc->sc_awdl_low_latency && sc->sc_awdl_listener_up &&
            sc->sc_awdl_node && sc->sc_awdl_node->in_phyctxt) {
            const uint32_t awdl_binding = htole32(IWM_FW_CMD_ID_AND_COLOR(
                sc->sc_awdl_node->in_phyctxt->id,
                sc->sc_awdl_node->in_phyctxt->color));
            for (i = 0; i < IWM_MAX_BINDINGS; i++) {
                if (cmd_v2.quotas[i].id_and_color == awdl_binding) {
                    cmd_v2.quotas[i].low_latency =
                        htole32(IWM_QUOTA_LOW_LATENCY_TX | IWM_QUOTA_LOW_LATENCY_RX);
                    break;
                }
            }
        }
        return iwm_send_cmd_pdu(sc, IWM_TIME_QUOTA_CMD, 0,
                                sizeof(cmd_v2), &cmd_v2);
    }
    
    return iwm_send_cmd_pdu(sc, IWM_TIME_QUOTA_CMD, 0, sizeof(cmd), &cmd);
}

static const uint8_t iwm_awdl_default_bssid[ETHER_ADDR_LEN] =
    { 0x00, 0x25, 0x00, 0xff, 0x94, 0x73 };

static bool
iwm_awdl_radio_ready(const struct iwm_softc *sc)
{
    const auto &ic = sc->sc_ic;
    if (!(ic.ic_if.if_flags & IFF_RUNNING) || ic.ic_state != sc->ns_nstate ||
        (sc->sc_flags & (IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN | IWM_FLAG_SHUTDOWN |
                         IWM_FLAG_HW_ERR | IWM_FLAG_RFKILL)))
        return false;
#ifdef AIRPORT_WCL
    // WCL keeps the managed join set until leave. RUN is gated by the port below.
    if (ic.ic_wcl_scan_requested ||
        (ic.ic_wcl_join_requested && ic.ic_state != IEEE80211_S_RUN))
        return false;
#endif
    if (ic.ic_state == IEEE80211_S_RUN)
        return !(ic.ic_flags & IEEE80211_F_RSNON) || ic.ic_bss->ni_port_valid;
    return ic.ic_state == IEEE80211_S_INIT || ic.ic_state == IEEE80211_S_SCAN;
}

bool ItlIwm::
iwm_awdl_is_frame(struct iwm_softc *sc, mbuf_t m)
{
    struct ieee80211com *ic = &sc->sc_ic;
    if (!sc->sc_awdl_listener_up || !ic->ic_awdl_addr_gen ||
        mbuf_len(m) < sizeof(struct ieee80211_frame_min))
        return false;
    const struct ieee80211_frame *wh =
        mtod(m, const struct ieee80211_frame *);
    if (IEEE80211_ADDR_EQ(wh->i_addr1, ic->ic_awdl_addr))
        return true;
    return itlAWDLClassifyGroupRx(ic, wh, mbuf_len(m), 0) != ItlAWDLGroupRx::None;
}

// On a permitted associated channel the station owns the PHY and binding.
// Keep its MAC identity across roaming, when ic_bss can already name the next AP.
static bool iwm_awdl_share_home(const struct iwm_softc *sc, uint8_t home)
{
    const auto &ic = sc->sc_ic;
    const auto *bss = reinterpret_cast<const iwm_node *>(ic.ic_bss);
    const int required = IWM_FLAG_STA_ACTIVE | IWM_FLAG_BINDING_ACTIVE;
    if (!home || !ItlAWDL::fixedScheduleChannel(home) || ic.ic_state != IEEE80211_S_RUN ||
        ic.ic_opmode != IEEE80211_M_STA || !bss || !bss->in_ni.ni_associd ||
        (sc->sc_flags & required) != required || bss->in_phyctxt != &sc->sc_phyctxt[IWM_STA_PHY] ||
        bss->in_phyctxt->channel != &ic.ic_channels[home] || bss->in_ni.ni_chan != bss->in_phyctxt->channel)
        return false;
    const uint16_t flags = sc->sc_awdl_channel_flags[home];
    ItlChannelPolicy::ChannelInput input{home};
    input.valid = (flags & IWM_NVM_CHANNEL_VALID) && isset(ic.ic_chan_active, home);
    input.radar = (flags & (IWM_NVM_CHANNEL_RADAR | IWM_NVM_CHANNEL_DFS)) ||
        (ic.ic_channels[home].ic_flags & IEEE80211_CHAN_DFS);
    input.noAdhoc = ic.ic_channels[home].ic_flags & IEEE80211_CHAN_NOADHOC;
    input.domainAllowed = ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, home) &&
        !(home >= 149 && ItlAWDLRegdom::unii3Prohibited(sc->sc_fw_mcc));
    return ItlChannelPolicy::evaluate(input, {ItlChannelPolicy::Role::AWDL_Legacy,
        true, home, true}).allowed;
}

bool ItlIwm::
iwm_awdl_listener_allowed(struct iwm_softc *sc, uint8_t chan)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    const struct ieee80211_channel *station = ic->ic_state == IEEE80211_S_RUN &&
        ni && ni->ni_chan != IEEE80211_CHAN_ANYC ? ni->ni_chan : NULL;
    if (!ItlAWDL::socialBit(chan) || !ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, chan))
        return false;
    auto group160 = [](unsigned c) -> unsigned {
        return c >= 36 && c <= 64 ? 1U :
            c >= 100 && c <= 128 ? 2U :
            c >= 149 && c <= 177 ? 3U : 0U;
    };
    const unsigned station_chan = station ? ieee80211_chan2ieee(ic, station) : 0;
    const unsigned station_group =
        station && (ni->ni_chw == IEEE80211_CHAN_WIDTH_160 ||
                    ni->ni_chw == IEEE80211_CHAN_WIDTH_80P80) ?
        group160(station_chan) : 0;

    const auto *c = &ic->ic_channels[chan];
    const uint16_t flags = sc->sc_awdl_channel_flags[chan];
    ItlChannelPolicy::ChannelInput input{chan};
    input.valid = (flags & IWM_NVM_CHANNEL_VALID) && c->ic_flags && isset(ic->ic_chan_active, chan);
    input.radar = (flags & (IWM_NVM_CHANNEL_RADAR | IWM_NVM_CHANNEL_DFS)) ||
        (c->ic_flags & IEEE80211_CHAN_DFS);
    input.noAdhoc = c->ic_flags & IEEE80211_CHAN_NOADHOC;
    input.indoor = c->ic_reg_flags & IEEE80211_CHAN_INDOOR_ONLY;
    input.indoorPermission = c->ic_reg_flags & IEEE80211_CHAN_AWDL_INDOOR;
    input.apOnly = c->ic_reg_flags & IEEE80211_CHAN_ALLOW_20MHZ_ACTIVITY;
    input.hint = isset(ic->ic_beacon_hint, chan);
    input.passive = c->ic_flags & IEEE80211_CHAN_PASSIVE;
    return ItlChannelPolicy::evaluate(input, {ItlChannelPolicy::Role::AWDL_Legacy,
        true, station_chan}).allowed &&
        (!station_group || chan == station_chan || group160(chan) != station_group);
}

#include "ItlIwmAWDLRoc.inc"

bool ItlIwm::
iwm_awdl_standalone80(struct iwm_softc *sc, uint8_t primary)
{
    auto &ic = sc->sc_ic;
    if (ic.ic_state == IEEE80211_S_RUN || (primary != 44 && primary != 149) ||
        !sc->txq[IWM_AWDL_AGG_QUEUE].desc || !iwm_mimo_enabled(sc) ||
        (iwm_fw_valid_rx_ant(sc) & IWM_ANT_AB) != IWM_ANT_AB ||
        (iwm_fw_valid_tx_ant(sc) & IWM_ANT_AB) != IWM_ANT_AB)
        return false;
    const int first = primary == 44 ? 36 : 149;
    ItlChannelPolicy::RadioContext radio{ItlChannelPolicy::Role::AWDL_Legacy};
    radio.first = first;
    radio.width = 80;
    for (int c = first; c <= first + 12; c += 4) {
        const auto flags = sc->sc_awdl_channel_flags[c];
        const auto &ch = ic.ic_channels[c];
        auto &m = radio.members[(c - first) / 4];
        m.number = c;
        m.valid = (flags & IWM_NVM_CHANNEL_VALID) && isset(ic.ic_chan_active, c);
        m.width80 = (flags & IWM_NVM_CHANNEL_80MHZ) && (ch.ic_flags & IEEE80211_CHAN_VHT80);
        m.radar = (flags & (IWM_NVM_CHANNEL_RADAR | IWM_NVM_CHANNEL_DFS)) ||
            (ch.ic_flags & IEEE80211_CHAN_DFS);
        m.noAdhoc = ch.ic_flags & IEEE80211_CHAN_NOADHOC;
        m.passive = ch.ic_flags & IEEE80211_CHAN_PASSIVE;
        m.hint = isset(ic.ic_beacon_hint, c);
        m.domainAllowed = ItlAWDLRegdom::awdlChannelAllowed(sc->sc_fw_mcc, c);
    }
    return ItlChannelPolicy::evaluate({primary}, radio).maxWidthMhz == 80;
}

int ItlIwm::
iwm_awdl_phy_context_set(struct iwm_softc *sc, struct ieee80211_channel *chan)
{
    const auto *node = sc->sc_awdl_node;
    const uint8_t chains = node && node->in_ni.ni_chan == chan &&
        node->in_ni.ni_chw == IEEE80211_CHAN_WIDTH_80 ? 2 : 1;
    return iwm_phy_ctxt_update(sc, &sc->sc_phyctxt[IWM_AWDL_PHY], chan, chains, chains, 0);
}

int ItlIwm::
iwm_awdl_mac_context_cmd(struct iwm_softc *sc, uint32_t action)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = sc->sc_awdl_node;
    struct iwm_mac_ctx_cmd cmd = {};
    const uint8_t *addr;

    if (!in || !in->in_phyctxt)
        return EINVAL;

    iwm_mac_ctxt_cmd_common(sc, in, &cmd, action);
    cmd.mac_type = htole32(IWM_FW_MAC_TYPE_LISTENER);
    cmd.tsf_id = htole32(IWM_TSF_ID_B);
    addr = ic->ic_awdl_addr_gen ? ic->ic_awdl_addr : ic->ic_myaddr;
    IEEE80211_ADDR_COPY(cmd.node_addr, addr);
    IEEE80211_ADDR_COPY(cmd.bssid_addr,
        ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : iwm_awdl_default_bssid);
    if (sc->sc_awdl_shared) {
        cmd.cck_rates = htole32(IEEE80211_IS_CHAN_2GHZ(in->in_phyctxt->channel) ? 0x0f : 0);
        cmd.ofdm_rates = htole32(0x15);
        cmd.filter_flags = htole32(IWM_MAC_FILTER_IN_CONTROL_AND_MGMT | IWM_MAC_FILTER_ACCEPT_GRP);
        return iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
    }
    if (in->in_phyctxt->channel && !IEEE80211_IS_CHAN_2GHZ(in->in_phyctxt->channel)) {
        const uint8_t be = iwm_mvm_mac80211_ac_to_ucode_ac(EDCA_AC_BE);
        cmd.ac[be].cw_min = htole16(7);
        cmd.ac[be].cw_max = htole16(63);
        cmd.ac[be].aifsn = 2;
        cmd.ac[be].edca_txop = htole16(4096);
        cmd.qos_flags |= htole32(IWM_MAC_QOS_FLG_UPDATE_EDCA);
    }
    cmd.filter_flags = htole32(IWM_MAC_FILTER_IN_CONTROL_AND_MGMT | IWM_MAC_FILTER_ACCEPT_GRP |
        IWM_MAC_FILTER_DIS_DECRYPT | IWM_MAC_FILTER_DIS_GRP_DECRYPT |
        IWM_MAC_FILTER_IN_BEACON | IWM_MAC_FILTER_IN_PROBE_REQUEST);
    if (!sc->sc_awdl_peer_valid)
        cmd.filter_flags |= htole32(IWM_MAC_FILTER_IN_PROMISC);
    return iwm_send_cmd_pdu(sc, IWM_MAC_CONTEXT_CMD, 0, sizeof(cmd), &cmd);
}

int ItlIwm::
iwm_awdl_binding_cmd(struct iwm_softc *sc, uint32_t action)
{
    struct iwm_node *in = sc->sc_awdl_node;
    struct iwm_binding_cmd cmd = {};
    uint32_t status = 0;
    size_t len;
    int err;

    if (!in || !in->in_phyctxt)
        return EINVAL;
    cmd.id_and_color = htole32(IWM_FW_CMD_ID_AND_COLOR(
        in->in_phyctxt->id, in->in_phyctxt->color));
    cmd.action = htole32(action);
    cmd.phy = cmd.id_and_color;
    for (auto &mac : cmd.macs)
        mac = htole32(IWM_FW_CTXT_INVALID);
    const uint32_t listener = htole32(IWM_FW_CMD_ID_AND_COLOR(IWM_AWDL_MAC_ID, 0));
    if (sc->sc_awdl_shared) {
        if (!(sc->sc_flags & IWM_FLAG_BINDING_ACTIVE))
            return ENXIO;
        cmd.action = htole32(IWM_FW_CTXT_ACTION_MODIFY);
        cmd.macs[0] = htole32(sc->sc_awdl_sta_mac);
        if (action == IWM_FW_CTXT_ACTION_ADD)
            cmd.macs[1] = listener;
    } else {
        cmd.macs[0] = listener;
    }
    if (IEEE80211_IS_CHAN_2GHZ(in->in_phyctxt->channel) ||
        !isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_CDB_SUPPORT))
        cmd.lmac_id = htole32(IWM_LMAC_24G_INDEX);
    else
        cmd.lmac_id = htole32(IWM_LMAC_5G_INDEX);
    len = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_BINDING_CDB_SUPPORT) ?
        sizeof(cmd) : sizeof(struct iwm_binding_cmd_v1);
    err = iwm_send_cmd_pdu_status(sc, IWM_BINDING_CONTEXT_CMD, len, &cmd, &status);
    if (!err && status)
        err = EIO;
    return err;
}

#include "ItlIwmAWDLAgg.inc"

int ItlIwm::
iwm_awdl_add_sta(struct iwm_softc *sc)
{
    struct iwm_node *in = sc->sc_awdl_node;
    struct iwm_add_sta_cmd cmd = {};
    size_t cmdsize;
    uint32_t status = IWM_ADD_STA_SUCCESS;
    int err;

    if (!in || !in->in_phyctxt)
        return EINVAL;
    const int generation = sc->sc_generation;
    if (sc->sc_awdl_peer_valid && sc->sc_awdl_vht.rate && iwm_awdl_agg_home(sc)) {
        err = iwm_awdl_agg_station(sc, true);
        if (err)
            return err;
    }
    cmd.sta_id = IWM_AWDL_STA_ID;
    cmd.station_type = IWM_STA_GENERAL_PURPOSE;
    cmd.mac_id_n_color = htole32(IWM_FW_CMD_ID_AND_COLOR(in->in_id, in->in_color));
    if (sc->sc_awdl_peer_valid && !sc->sc_awdl_agg.station)
        IEEE80211_ADDR_COPY(cmd.addr, sc->sc_awdl_peer_addr);
    else
        memset(cmd.addr, 0xff, sizeof(cmd.addr));
    cmd.tid_disable_tx = htole16(0xffff);
    const bool mimo2 = sc->sc_awdl_peer_mimo2 && IEEE80211_IS_CHAN_5GHZ(in->in_ni.ni_chan);
    cmd.station_flags = htole32(IWM_STA_FLG_FAT_EN_20MHZ |
                                (mimo2 ? IWM_STA_FLG_MIMO_EN_MIMO2 : IWM_STA_FLG_MIMO_EN_SISO));
    cmd.station_flags_msk = htole32(IWM_STA_FLG_FAT_EN_MSK |
                                    IWM_STA_FLG_MIMO_EN_MSK);
    cmd.tfd_queue_msk = htole32((1U << IWM_AWDL_MGMT_QUEUE) |
                                (1U << IWM_AWDL_DATA_QUEUE));
    cmdsize = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_STA_TYPE) ?
        sizeof(cmd) : sizeof(struct iwm_add_sta_cmd_v7);
    err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA, cmdsize, &cmd, &status);
    if (!err && (status & IWM_ADD_STA_STATUS_MASK) != IWM_ADD_STA_SUCCESS)
        err = EIO;
    if (generation != sc->sc_generation)
        return ENXIO;
    // Until TID0 is negotiated, ordinary data must not advance its BA sequence.
    if (!err)
        sc->sc_ic.ic_awdl_tx_qos = mimo2 && (!sc->sc_awdl_agg.station || sc->sc_awdl_agg.tid != 0);
    else if (sc->sc_awdl_agg.station) {
        const int cleanup = iwm_awdl_agg_station(sc, false);
        if (cleanup && generation == sc->sc_generation)
            IWM_RESTART(sc, "awdl-peer-cleanup", cleanup, IWM_AWDL_AGG_STA);
    }
    return err;
}

int ItlIwm::
iwm_awdl_remove_sta(struct iwm_softc *sc)
{
    if (sc->sc_awdl_agg.station) {
        const int err = iwm_awdl_agg_station(sc, false);
        if (err)
            return err;
    }
    struct iwm_rm_sta_cmd cmd = {};
    cmd.sta_id = IWM_AWDL_STA_ID;
    return iwm_send_cmd_pdu(sc, IWM_REMOVE_STA, 0, sizeof(cmd), &cmd);
}

int ItlIwm::
iwm_awdl_peer_apply(struct iwm_softc *sc, const uint8_t *peer, int valid, bool mimo2, iwm_awdl_vht vht)
{
    struct iwm_node *in = sc->sc_awdl_node;
    const int generation = sc->sc_generation;
    const int was_active = sc->sc_awdl_listener_active;
    const int old_valid = sc->sc_awdl_peer_valid;
    const bool old_mimo2 = sc->sc_awdl_peer_mimo2;
    const auto oldVht = sc->sc_awdl_vht;
    uint8_t old_peer[ETHER_ADDR_LEN];
    const uint32_t queue_mask = (1U << IWM_AWDL_MGMT_QUEUE) |
        (1U << IWM_AWDL_DATA_QUEUE);
    int err;

    if (valid && !peer)
        return EINVAL;
    if (valid == old_valid && mimo2 == old_mimo2 && vht.rate == oldVht.rate && vht.flags == oldVht.flags &&
        (!valid || IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr)))
        return 0;
    IEEE80211_ADDR_COPY(old_peer, sc->sc_awdl_peer_addr);

    auto set_peer = [sc](const uint8_t *addr, int is_valid, bool dualStream, iwm_awdl_vht caps) {
        if (!is_valid || !IEEE80211_ADDR_EQ(addr, sc->sc_awdl_peer_addr)) {
            auto &a = sc->sc_awdl_agg;
            a.rxSeen = 0;
            a.rxFrames = a.rxGaps = a.rxLate = 0;
        }
        sc->sc_awdl_vht = caps;
        sc->sc_awdl_peer_mimo2 = dualStream;
        sc->sc_awdl_peer_valid = is_valid;
        if (is_valid) {
            IEEE80211_ADDR_COPY(sc->sc_awdl_peer_addr, addr);
            if (sc->sc_awdl_node)
                IEEE80211_ADDR_COPY(sc->sc_awdl_node->in_ni.ni_macaddr, addr);
        } else {
            memset(sc->sc_awdl_peer_addr, 0, sizeof(sc->sc_awdl_peer_addr));
            if (sc->sc_awdl_node)
                memset(sc->sc_awdl_node->in_ni.ni_macaddr, 0xff,
                       sizeof(sc->sc_awdl_node->in_ni.ni_macaddr));
        }
    };
    auto queue_config = [this, sc, generation](int enable) {
        const int qids[] = { IWM_AWDL_MGMT_QUEUE, IWM_AWDL_DATA_QUEUE };
        const int tids[] = { IWM_MAX_TID_COUNT, IWM_TID_NON_QOS };
        int err = 0;
        if (!iwm_nic_lock(sc))
            return EBUSY;
        for (int i = 0; i < nitems(qids); i++) {
            int *stored_qid = i == 0 ? &sc->sc_awdl_mgmt_qid :
                &sc->sc_awdl_data_qid;
            if (enable) {
                err = iwm_enable_txq(sc, IWM_AWDL_STA_ID, qids[i],
                    iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, tids[i], 0);
                if (generation != sc->sc_generation) {
                    err = ENXIO;
                    break;
                }
                if (err)
                    break;
                *stored_qid = qids[i];
            } else if (*stored_qid >= 0) {
                struct iwm_scd_txq_cfg_cmd cmd = {};
                cmd.scd_queue = *stored_qid;
                cmd.enable = IWM_SCD_CFG_DISABLE_QUEUE;
                cmd.sta_id = IWM_AWDL_STA_ID;
                cmd.tid = tids[i];
                err = iwm_send_cmd_pdu(sc, IWM_SCD_QUEUE_CFG, 0,
                    sizeof(cmd), &cmd);
                if (generation != sc->sc_generation) {
                    err = ENXIO;
                    break;
                }
                if (err)
                    break;
                iwm_reset_tx_ring(sc, &sc->txq[*stored_qid]);
                *stored_qid = -1;
            }
        }
        iwm_nic_unlock(sc);
        return err;
    };
    auto restore_old = [&]() {
        set_peer(old_peer, old_valid, old_mimo2, oldVht);
        int restore_err = iwm_awdl_add_sta(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (restore_err)
            return restore_err;
        sc->sc_awdl_sta_up = 1;
        restore_err = queue_config(1);
        if (restore_err || generation != sc->sc_generation)
            return restore_err ? restore_err : ENXIO;
        return iwm_awdl_mac_context_cmd(sc, IWM_FW_CTXT_ACTION_MODIFY);
    };

    if (sc->sc_awdl_agg.station)
        iwm_awdl_agg_action(sc, true);
    set_peer(peer, valid, mimo2, vht);
    if (!sc->sc_awdl_listener_up || !sc->sc_awdl_sta_up || !in)
        return 0;

    sc->sc_awdl_listener_active = 0;
    sc->sc_awdl_ba_pending = sc->sc_awdl_ba_replies = 0;
    sc->sc_awdl_ba_stop_tids = 0;
    err = iwm_flush_tx_path(sc, queue_mask);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto restore_active;

    for (int i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        if (rxba->baid == IWM_RX_REORDER_DATA_INVALID_BAID ||
            !iwm_awdl_station(rxba->sta_id))
            continue;
        err = iwm_sta_rx_agg(sc, &in->in_ni, rxba->tid, 0, 0, 0, 0, 0);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto restore_active;
    }

    err = queue_config(0);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err) {
        iwm_awdl_listener_reset(sc);
        return err;
    }
    err = iwm_awdl_remove_sta(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err) {
        if (oldVht.rate && iwm_awdl_agg_home(sc)) {
            // The peer may already be gone while the listener is still a group station.
            set_peer(old_peer, old_valid, old_mimo2, oldVht);
            const int cleanup = iwm_awdl_listener_reset(sc);
            if (cleanup && generation == sc->sc_generation)
                IWM_RESTART(sc, "awdl-peer-remove", cleanup, IWM_AWDL_AGG_STA);
            return err;
        }
        const int restoreError = queue_config(1);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (restoreError) {
            iwm_awdl_listener_reset(sc);
            return err;
        }
        goto restore_active;
    }
    sc->sc_awdl_sta_up = 0;

    err = iwm_awdl_add_sta(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err == EWOULDBLOCK || err == ETIMEDOUT || err == EINTR) {
        IWM_RESTART(sc, "awdl-peer-add-unknown", err, IWM_AWDL_AGG_STA);
        return err;
    }
    if (!err) {
        sc->sc_awdl_sta_up = 1;
        err = queue_config(1);
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err)
        err = iwm_awdl_mac_context_cmd(sc, IWM_FW_CTXT_ACTION_MODIFY);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (!err) {
        sc->sc_awdl_listener_active = was_active;
        return 0;
    }

    {
        const int resetError = queue_config(0);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (resetError) {
            iwm_awdl_listener_reset(sc);
            return err;
        }
    }
    if (sc->sc_awdl_sta_up) {
        int remove_err = iwm_awdl_remove_sta(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (remove_err) {
            iwm_awdl_listener_reset(sc);
            return err;
        }
        sc->sc_awdl_sta_up = 0;
    }
    {
        const int restoreError = restore_old();
        if (generation != sc->sc_generation)
            return ENXIO;
        if (restoreError) {
            iwm_awdl_listener_reset(sc);
            return err;
        }
    }
restore_active:
    set_peer(old_peer, old_valid, old_mimo2, oldVht);
    sc->sc_awdl_listener_active = was_active;
    return err;
}

void ItlIwm::
iwm_awdl_peer_commit(struct iwm_softc *sc)
{
    auto &update = sc->sc_awdl_update;
    if (sc->sc_awdl_agg.busy || update.applying || sc->sc_awdl_setting_up || sc->sc_awdl_stopping)
        return;
    const int generation = sc->sc_generation;
    while (update.pending) {
        const auto target = update;
        update.pending = false;
        update.applying = true;
        int err = iwm_awdl_peer_apply(sc, target.peer, target.valid, target.mimo2, target.vht);
        if (generation != sc->sc_generation)
            return;
        update.applying = false;
        if (err)
            XYLogE("%s peer cache update failed: %d\n", DEVNAME(sc), err);
        if (sc->sc_awdl_stopping) {
            iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
            return;
        }
    }
    if (sc->sc_newstate_pending)
        iwm_add_task(sc, sc->sc_nswq, &sc->newstate_task);
}

void ItlIwm::
iwm_awdl_peer_cache(struct ieee80211com *ic, uint32_t op, const uint8_t *peer, int ampduParam)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    static const uint8_t zero[ETHER_ADDR_LEN] = {};
    int valid;

    if (!peer || (op != 0 && op != 2 && op != 6))
        return;
    auto &update = sc->sc_awdl_update;
    if (op == 2) {
        if (update.pending ? !IEEE80211_ADDR_EQ(peer, update.peer) :
            (!sc->sc_awdl_peer_valid || !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr)))
            return;
        valid = 0;
    } else {
        if (IEEE80211_IS_MULTICAST(peer) || IEEE80211_ADDR_EQ(peer, zero))
            return;
        valid = 1;
    }
    bool mimo2 = false;
    // The common peer-cache handler passes -1 unless the HT IE is complete.
    if (valid && ampduParam >= 0 && that->iwm_mimo_enabled(sc) &&
        (iwm_fw_valid_tx_ant(sc) & IWM_ANT_AB) == IWM_ANT_AB) {
        const auto *ht = reinterpret_cast<const ieee80211_ie_htcap *>(peer + 8);
        mimo2 = (ht->hc_mcsset[1] & 0x80) &&
            (letoh16(ht->hc_cap) & IEEE80211_HTCAP_SMPS_MASK) ==
                (IEEE80211_HTCAP_SMPS_DIS << IEEE80211_HTCAP_SMPS_SHIFT);
    }
    // ADD_STA and SCD commands drop the gate. Preserve the latest requested
    // peer across those waits without retaining the caller's cache buffer.
    update.vht = mimo2 ? iwm_awdl_agg_caps(sc, peer, ampduParam) : iwm_awdl_vht{};
    IEEE80211_ADDR_COPY(update.peer, peer);
    update.valid = valid;
    update.mimo2 = mimo2 && ic->ic_awdl_tx_amsdu_limit;
    update.pending = true;
    that->iwm_awdl_peer_commit(sc);
}

static struct iwm_rxba_data *
iwm_awdl_find_rxba(struct iwm_softc *sc, uint8_t tid)
{
    for (int i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        if (rxba->baid != IWM_RX_REORDER_DATA_INVALID_BAID &&
            iwm_awdl_station(rxba->sta_id) && rxba->tid == tid)
            return rxba;
    }
    return NULL;
}

int ItlIwm::
iwm_awdl_rx_ba(struct ieee80211com *ic, const uint8_t *peer, uint8_t tid,
    uint16_t ssn, uint16_t winsize, int start, const uint8_t *reply, uint8_t chan)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    struct iwm_node *in = sc->sc_awdl_node;

    if (!sc->sc_awdl_listener_up || !sc->sc_awdl_listener_active ||
        !sc->sc_awdl_sta_up || !sc->sc_mqrx_supported || !in ||
        tid >= IWM_MAX_TID_COUNT || chan != sc->sc_awdl_listener_chan ||
        !sc->sc_awdl_peer_valid ||
        !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr))
        return ENOTSUP;

    /*
     * This runs inside the receive path, and a firmware session is a command that sleeps for its answer, which
     * arrives through that same path: the work goes to a task and net80211 is told that the ADDBA response will
     * follow (EAGAIN), as iwx does.
     */
    const uint8_t bit = 1U << tid;
    auto &request = sc->sc_awdl_ba_requests[tid];
    if (start) {
        if (!reply)
            return EINVAL;
        const auto *session = iwm_awdl_find_rxba(sc, tid);
        const size_t token = sizeof(ieee80211_frame) + 2;
        const bool same = request.chan == chan && request.ssn == ssn && request.winsize == winsize &&
            request.reply[token] == reply[token] && IEEE80211_ADDR_EQ(request.peer, peer);
        // A retry of the same dialog must not add a second firmware session.
        if (same && (sc->sc_awdl_ba_pending & bit))
            return EAGAIN;
        if (same && !(sc->sc_awdl_ba_stop_tids & bit) &&
            ((sc->sc_awdl_ba_replies & bit) ||
             (session && IEEE80211_ADDR_EQ(session->peer_addr, peer)))) {
            sc->sc_awdl_ba_replies |= bit;
            return EAGAIN;
        }
        if (session || (sc->sc_awdl_ba_pending & bit))
            sc->sc_awdl_ba_stop_tids |= bit;
        sc->sc_awdl_ba_replies &= ~bit;
        ++request.revision;
        IEEE80211_ADDR_COPY(request.peer, peer);
        request.ssn = ssn;
        request.winsize = winsize;
        request.chan = chan;
        memcpy(request.reply, reply, sizeof(request.reply));
        sc->sc_awdl_ba_pending |= bit;
        that->iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
        return EAGAIN;
    }
    ++request.revision;
    sc->sc_awdl_ba_pending &= ~bit;
    sc->sc_awdl_ba_replies &= ~bit;
    sc->sc_awdl_ba_stop_tids |= bit;
    that->iwm_add_task(sc, systq, &sc->sc_awdl_ba_task);
    return 0;
}


/* Every AWDL receive session goes, in the firmware if it can still be asked, and on the host in any case. */
void ItlIwm::
iwm_awdl_ba_clear(struct iwm_softc *sc)
{
    struct iwm_node *in = sc->sc_awdl_node;
    const int generation = sc->sc_generation;
    for (int i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        if (rxba->baid == IWM_RX_REORDER_DATA_INVALID_BAID || !iwm_awdl_station(rxba->sta_id))
            continue;
        if (in && !(sc->sc_flags & (IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR)))
            iwm_sta_rx_agg(sc, &in->in_ni, rxba->tid, 0, 0, 0, 0, 0);
        if (generation != sc->sc_generation)
            return;
        if (rxba->baid != IWM_RX_REORDER_DATA_INVALID_BAID) {
            iwm_clear_reorder_buffer(sc, rxba);
            if (sc->sc_rx_ba_sessions > 0)
                sc->sc_rx_ba_sessions--;
        }
    }
}

void ItlIwm::
iwm_awdl_ba_task(void *arg)
{
    struct iwm_softc *sc = (struct iwm_softc *)arg;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_awdl_ba_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    if (sc->sc_awdl_update.applying)
        return;
    const int taskGeneration = sc->sc_generation;
    that->iwm_awdl_agg_task(sc);
    if (taskGeneration != sc->sc_generation)
        return;
    if (sc->sc_awdl_stopping) {
        that->iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
        return;
    }
    that->iwm_awdl_peer_commit(sc);
    if (taskGeneration != sc->sc_generation)
        return;
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = sc->sc_awdl_node;
    const int generation = sc->sc_generation;
    int s = splnet();

    const uint16_t stops = sc->sc_awdl_ba_stop_tids;
    sc->sc_awdl_ba_stop_tids = 0;
    if ((sc->sc_flags & (IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR)) || !in ||
        !sc->sc_awdl_listener_up || !sc->sc_awdl_sta_up) {
        sc->sc_awdl_ba_pending = sc->sc_awdl_ba_replies = 0;
        splx(s);
        return;
    }
    // RX BA commands drop the gate too. Do not detach their station before
    // the BAID has been recorded and can be removed by normal teardown.
    sc->sc_awdl_update.applying = true;
    for (uint8_t tid = 0; tid < IWM_MAX_TID_COUNT; tid++) {
        if (!(stops & (1U << tid)))
            continue;
        if (iwm_awdl_find_rxba(sc, tid)) {
            int stopErr = that->iwm_sta_rx_agg(sc, &in->in_ni, tid, 0, 0, 0, 0, 0);
            if (generation != sc->sc_generation) {
                splx(s);
                return;
            }
            if (stopErr)
                XYLogE("%s: awdl ba_rx_stop tid=%u err=%d\n", __FUNCTION__, tid, stopErr);
        }
    }
    for (int tid = IWM_MAX_TID_COUNT - 1; tid >= 0; --tid) {
        const uint8_t bit = 1U << tid;
        if (!(sc->sc_awdl_ba_pending & bit) || (sc->sc_awdl_ba_stop_tids & bit))
            continue;
        auto request = sc->sc_awdl_ba_requests[tid];
        int err = ENOTSUP;
        if (!iwm_awdl_find_rxba(sc, tid) && sc->sc_awdl_listener_active && sc->sc_awdl_peer_valid &&
            IEEE80211_ADDR_EQ(request.peer, sc->sc_awdl_peer_addr) && request.chan == sc->sc_awdl_listener_chan) {
            err = that->iwm_sta_rx_agg(sc, &in->in_ni, tid, request.ssn, request.winsize, 0, 1, 0);
            if (generation != sc->sc_generation)
                break;
            if (!err) {
                struct iwm_rxba_data *rxba = iwm_awdl_find_rxba(sc, tid);
                if (rxba) {
                    IEEE80211_ADDR_COPY(rxba->peer_addr, request.peer);
                } else {
                    int rbErr = that->iwm_sta_rx_agg(sc, &in->in_ni, tid, 0, 0, 0, 0, 0);
                    if (generation != sc->sc_generation)
                        break;
                    if (rbErr)
                        XYLogE("%s: awdl ba_rx rollback tid=%u err=%d\n", __FUNCTION__, tid, rbErr);
                    err = EIO;
                }
            }
        }
        if (!(sc->sc_awdl_ba_pending & bit) || request.revision != sc->sc_awdl_ba_requests[tid].revision)
            continue;
        sc->sc_awdl_ba_pending &= ~bit;
        if (err) {
            request.reply[sizeof(struct ieee80211_frame) + 3] = IEEE80211_STATUS_REFUSED & 0xff;
            request.reply[sizeof(struct ieee80211_frame) + 4] = IEEE80211_STATUS_REFUSED >> 8;
            request.reply[sizeof(struct ieee80211_frame) + 5] &= ~IEEE80211_ADDBA_AMSDU;
        }
        sc->sc_awdl_ba_requests[tid] = request;
        sc->sc_awdl_ba_replies |= bit;
    }
    splx(s);
    if (generation != sc->sc_generation)
        return;
    sc->sc_awdl_update.applying = false;
    if (sc->sc_awdl_stopping) {
        that->iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
        return;
    }
    that->iwm_awdl_peer_commit(sc);
    if (generation == sc->sc_generation)
        iwm_awdl_service_ba(ic);
}

// Installing an RX agreement and submitting its response are separate operations.
// The shared AWDL TX timer retries only the response in a usable peer window.
bool ItlIwm::
iwm_awdl_service_ba(struct ieee80211com *ic)
{
    auto *sc = static_cast<iwm_softc *>(IC2IFP(ic)->if_softc);
    auto &a = sc->sc_awdl_agg;
    // Service the initial exchange even if the sender is waiting for a reply
    // and no further data packet is available to trigger negotiation.
    if (a.state == IwmAwdlTxBa::Waiting && a.attempts < 4 && !a.busy &&
        a.generation == sc->sc_generation && iwm_awdl_agg_home(sc) &&
        iwm_awdl_tx_ready(ic, sc->sc_awdl_listener_chan))
        static_cast<ItlIwm *>(sc->sc_dev.hal)->iwm_awdl_agg_action(sc, false);
    for (unsigned tid = 0; sc->sc_awdl_ba_replies && tid < IWM_MAX_TID_COUNT; ++tid) {
        const uint8_t bit = 1U << tid;
        if (!(sc->sc_awdl_ba_replies & bit))
            continue;
        const auto &r = sc->sc_awdl_ba_requests[tid];
        if (!sc->sc_awdl_peer_valid || !IEEE80211_ADDR_EQ(r.peer, sc->sc_awdl_peer_addr) ||
            r.chan != sc->sc_awdl_listener_chan || sc->sc_awdl_addr_gen != ic->ic_awdl_addr_gen) {
            sc->sc_awdl_ba_replies &= ~bit;
            continue;
        }
        if (!iwm_awdl_tx_ready(ic, r.chan) ||
            (ic->ic_awdl_ba_tx_ready && !ic->ic_awdl_ba_tx_ready(ic, r.peer, r.chan)))
            continue;
        const int err = iwm_awdl_tx(ic, r.chan, r.reply, sizeof(r.reply));
        if (err == ENOBUFS || err == EBUSY || err == EAGAIN)
            continue;
        sc->sc_awdl_ba_replies &= ~bit;
        if (!err)
            ic->ic_awdl_ba_resp_sent++;
        else
            ic->ic_awdl_ba_resp_err++;
    }
    return sc->sc_awdl_ba_pending || sc->sc_awdl_ba_replies;
}

int ItlIwm::
iwm_awdl_listener_reset(struct iwm_softc *sc)
{
    iwm_awdl_coalescing(sc, false);
    sc->sc_awdl_agg.refillFrames = 0;
    struct ieee80211com *ic = &sc->sc_ic;
    const int generation = sc->sc_generation;
    const bool can_send = !(sc->sc_flags & (IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR)) &&
        sc->sc_awdl_generation == generation;
    int cleanup_err = 0;
    bool queues_safe = true;
    if (can_send && sc->sc_awdl_agg.busy)
        return EBUSY;
    if (!can_send) {
        sc->sc_awdl_agg = {};
        sc->sc_awdl_update = {};
    }

    if (can_send && sc->sc_awdl_roc.busy()) {
        const int err = iwm_awdl_roc_stop(sc);
        if (err || generation != sc->sc_generation)
            return err ? err : ENXIO;
    }
    if (!can_send)
        sc->sc_awdl_roc = {};

    ic->ic_awdl_tx_qos = 0;
    sc->sc_awdl_listener_active = 0;
    sc->sc_awdl_listener_up = 0;
    sc->sc_awdl_ba_pending = sc->sc_awdl_ba_replies = 0;
    sc->sc_awdl_ba_stop_tids = 0;
    if (can_send && sc->sc_awdl_sta_up) {
        iwm_awdl_ba_clear(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
    }
    if (can_send && sc->sc_awdl_sta_up) {
        const uint32_t mask = (1U << IWM_AWDL_MGMT_QUEUE) |
            (1U << IWM_AWDL_DATA_QUEUE);
        cleanup_err = iwm_flush_tx_path(sc, mask);
        if (generation != sc->sc_generation)
            return ENXIO;
        queues_safe = cleanup_err == 0;
    }
    if (can_send && queues_safe &&
        (sc->sc_awdl_mgmt_qid >= 0 || sc->sc_awdl_data_qid >= 0)) {
        if (!iwm_nic_lock(sc)) {
            cleanup_err = cleanup_err ? cleanup_err : EBUSY;
            queues_safe = false;
        } else {
            auto disable = [this, sc, generation, &cleanup_err](int *qid, int tid) {
                if (*qid < 0 || generation != sc->sc_generation)
                    return;
                struct iwm_scd_txq_cfg_cmd cmd = {};
                cmd.scd_queue = *qid;
                cmd.enable = IWM_SCD_CFG_DISABLE_QUEUE;
                cmd.sta_id = IWM_AWDL_STA_ID;
                cmd.tid = tid;
                int err = this->iwm_send_cmd_pdu(sc, IWM_SCD_QUEUE_CFG, 0,
                    sizeof(cmd), &cmd);
                if (generation != sc->sc_generation)
                    return;
                if (err) {
                    if (!cleanup_err)
                        cleanup_err = err;
                } else {
                    iwm_reset_tx_ring(sc, &sc->txq[*qid]);
                    *qid = -1;
                }
            };
            disable(&sc->sc_awdl_data_qid, IWM_TID_NON_QOS);
            disable(&sc->sc_awdl_mgmt_qid, IWM_MAX_TID_COUNT);
            if (generation != sc->sc_generation)
                return ENXIO;
            iwm_nic_unlock(sc);
            queues_safe = sc->sc_awdl_mgmt_qid < 0 &&
                sc->sc_awdl_data_qid < 0;
        }
    }
    if (can_send && queues_safe && sc->sc_awdl_sta_up) {
        int err = iwm_awdl_remove_sta(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            if (!cleanup_err)
                cleanup_err = err;
        } else {
            sc->sc_awdl_sta_up = 0;
        }
    }
    if (can_send && !sc->sc_awdl_sta_up && sc->sc_awdl_binding_up) {
        int err = iwm_awdl_binding_cmd(sc, IWM_FW_CTXT_ACTION_REMOVE);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            if (!cleanup_err)
                cleanup_err = err;
        } else {
            sc->sc_awdl_binding_up = 0;
            if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) {
                err = iwm_power_update_device(sc);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (!err && ic->ic_state == IEEE80211_S_RUN)
                    err = iwm_power_mac_update_mode(sc, (struct iwm_node *)ic->ic_bss);
                if (generation != sc->sc_generation)
                    return ENXIO;
                if (err && !cleanup_err)
                    cleanup_err = err;
            }
        }
    }
    if (can_send && !sc->sc_awdl_binding_up && sc->sc_awdl_mac_up) {
        int err = iwm_awdl_mac_context_cmd(sc, IWM_FW_CTXT_ACTION_REMOVE);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            if (!cleanup_err)
                cleanup_err = err;
        } else {
            sc->sc_awdl_mac_up = 0;
        }
    }
    if (can_send && !sc->sc_awdl_mac_up &&
        sc->sc_awdl_context_up && sc->sc_awdl_node) {
        int err = iwm_awdl_phy_context_set(sc, &ic->ic_channels[1]);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            if (!cleanup_err)
                cleanup_err = err;
        } else {
            sc->sc_awdl_context_up = 0;
        }
    }

    ic->ic_awdl_listener_chan = 0;
    ic->ic_awdl_listen_chan = 0;
    ic->ic_awdl_shared_phy = false;
    ic->ic_awdl_aux_map = 0;
    ic->ic_awdl_second_chan = 0;
    ic->ic_awdl_listener_tx_chan = ic->ic_awdl_target_5g_chan = 0;
    ic->ic_awdl_listener_width = 0;
    ic->ic_awdl_roc_qid = -1;
    sc->sc_awdl_listener_chan = 0;
    sc->sc_awdl_listener_retry_at = 0;

    if (!can_send || !sc->sc_awdl_binding_up) {
        sc->sc_awdl_shared = false;
        sc->sc_awdl_sta_mac = 0;
    }
    if (!can_send) {
        sc->sc_awdl_sta_up = 0;
        sc->sc_awdl_binding_up = 0;
        sc->sc_awdl_mac_up = 0;
        sc->sc_awdl_context_up = 0;
        sc->sc_awdl_mgmt_qid = -1;
        sc->sc_awdl_data_qid = -1;
        sc->sc_awdl_generation = 0;
        return 0;
    }

    const bool resources_remain = sc->sc_awdl_sta_up ||
        sc->sc_awdl_binding_up || sc->sc_awdl_mac_up ||
        sc->sc_awdl_context_up || sc->sc_awdl_mgmt_qid >= 0 ||
        sc->sc_awdl_data_qid >= 0;
    if (resources_remain) {
        ic->ic_awdl_listener_stage = 6;
        ic->ic_awdl_listener_code = cleanup_err ? cleanup_err : EBUSY;
        return ic->ic_awdl_listener_code;
    }

    sc->sc_awdl_generation = 0;
    if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA) &&
        ic->ic_state == IEEE80211_S_RUN) {
        int err = iwm_update_quotas(sc, (struct iwm_node *)ic->ic_bss, 1);
        if (err && !cleanup_err)
            cleanup_err = err;
    }
    if (cleanup_err) {
        ic->ic_awdl_listener_stage = 7;
        ic->ic_awdl_listener_code = cleanup_err;
    }
    return generation == sc->sc_generation ? cleanup_err : ENXIO;
}


int ItlIwm::
iwm_awdl_listener_setup(struct iwm_softc *sc, uint8_t chan)
{
#ifdef ITL_WFD_IWM
    if (displayRadio && (wfdReserved(&sc->sc_ic) || wfdYield()))
        return EBUSY;
#endif
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *bss = (struct iwm_node *)ic->ic_bss;
    struct iwm_phy_ctxt *phy = &sc->sc_phyctxt[IWM_AWDL_PHY];
    int generation = sc->sc_generation;
    int err = 0, stage = 0;

    if (sc->sc_awdl_context_up || sc->sc_awdl_mac_up ||
        sc->sc_awdl_binding_up || sc->sc_awdl_sta_up ||
        sc->sc_awdl_mgmt_qid >= 0 || sc->sc_awdl_data_qid >= 0) {
        err = iwm_awdl_listener_reset(sc);
        if (err)
            return err;
        bss = reinterpret_cast<iwm_node *>(ic->ic_bss);
    }
    if (!iwm_awdl_radio_ready(sc) || !chan || !ic->ic_awdl_addr_gen)
        return EAGAIN;
    const bool shared = iwm_awdl_share_home(sc, chan);
    if (shared)
        phy = bss->in_phyctxt;
    else if (!iwm_awdl_listener_allowed(sc, chan) ||
        (ic->ic_state == IEEE80211_S_RUN && (!bss || !bss->in_phyctxt || phy == bss->in_phyctxt)))
        return ENOTSUP;

    if (!sc->sc_awdl_node) {
        sc->sc_awdl_node = (struct iwm_node *)iwm_node_alloc(ic);
        if (!sc->sc_awdl_node)
            return ENOMEM;
        sc->sc_awdl_node->in_ni.ni_ic = ic;
        sc->sc_awdl_node->in_ni.ni_refcnt = 1;
    }
    struct iwm_node *in = sc->sc_awdl_node;
    in->in_ni.ni_ic = ic;
    in->in_ni.ni_flags = 0;
    in->in_ni.ni_chan = &ic->ic_channels[chan];
    in->in_ni.ni_chw = shared ? bss->in_ni.ni_chw :
        (iwm_awdl_standalone80(sc, chan) ? IEEE80211_CHAN_WIDTH_80 : IEEE80211_CHAN_WIDTH_20);
    in->in_ni.ni_txrate = 12;
    in->in_ni.ni_txmcs = -1;
    in->in_phyctxt = phy;
    in->in_id = IWM_AWDL_MAC_ID;
    in->in_color = 0;
    in->in_sta_id = IWM_AWDL_STA_ID;
    in->in_tfd_queue_msk = (1U << IWM_AWDL_MGMT_QUEUE) |
        (1U << IWM_AWDL_DATA_QUEUE);
    IEEE80211_ADDR_COPY(in->in_macaddr,
        ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : iwm_awdl_default_bssid);
    if (sc->sc_awdl_peer_valid)
        IEEE80211_ADDR_COPY(in->in_ni.ni_macaddr, sc->sc_awdl_peer_addr);
    else
        memset(in->in_ni.ni_macaddr, 0xff, sizeof(in->in_ni.ni_macaddr));
    IEEE80211_ADDR_COPY(in->in_ni.ni_bssid,
        ic->ic_awdl_bssid_valid ? ic->ic_awdl_bssid : iwm_awdl_default_bssid);

    if (generation != sc->sc_generation)
        return ENXIO;
    sc->sc_awdl_generation = generation;
    sc->sc_awdl_shared = shared;
    sc->sc_awdl_sta_mac = shared ? IWM_FW_CMD_ID_AND_COLOR(bss->in_id, bss->in_color) : 0;
    int addrGen;
    if (!shared) {
        stage = 1;
        err = iwm_awdl_phy_context_set(sc, &ic->ic_channels[chan]);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;
        sc->sc_awdl_context_up = 1;
    }

    stage = 2;
    addrGen = ic->ic_awdl_addr_gen;
    err = iwm_awdl_mac_context_cmd(sc, IWM_FW_CTXT_ACTION_ADD);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    sc->sc_awdl_mac_up = 1;

    stage = 3;
    err = iwm_awdl_binding_cmd(sc, IWM_FW_CTXT_ACTION_ADD);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    sc->sc_awdl_binding_up = 1;

    stage = 4;
    err = iwm_awdl_add_sta(sc);
    if (generation != sc->sc_generation)
        return ENXIO;
    if (err)
        goto fail;
    sc->sc_awdl_sta_up = 1;

    stage = 5;
    if (!iwm_nic_lock(sc)) {
        err = EBUSY;
        goto fail;
    }
    err = iwm_enable_txq(sc, IWM_AWDL_STA_ID, IWM_AWDL_MGMT_QUEUE,
        iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, IWM_MAX_TID_COUNT, 0);
    if (!err) {
        if (generation != sc->sc_generation)
            return ENXIO;
        sc->sc_awdl_mgmt_qid = IWM_AWDL_MGMT_QUEUE;
        err = iwm_enable_txq(sc, IWM_AWDL_STA_ID, IWM_AWDL_DATA_QUEUE,
            iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, IWM_TID_NON_QOS, 0);
        if (!err && generation == sc->sc_generation)
            sc->sc_awdl_data_qid = IWM_AWDL_DATA_QUEUE;
    }
    if (generation != sc->sc_generation)
        return ENXIO;
    iwm_nic_unlock(sc);
    if (err)
        goto fail;

    if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) {
        /* Legacy LISTENER needs power save disabled before assigning its quota. */
        stage = 8;
        err = iwm_power_update_device(sc);
        if (!err && generation == sc->sc_generation && (sc->sc_flags & IWM_FLAG_MAC_ACTIVE))
            err = iwm_power_mac_update_mode(sc, bss);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err)
            goto fail;

        stage = 9;
        sc->sc_awdl_listener_up = 1;
        const bool running = ic->ic_state == IEEE80211_S_RUN;
        err = iwm_update_quotas(sc, running ? bss : nullptr, running);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            sc->sc_awdl_listener_up = 0;
            goto fail;
        }
    }
    if (shared && (!iwm_awdl_share_home(sc, chan) || ic->ic_bss != &bss->in_ni)) {
        err = EAGAIN;
        goto fail;
    }
    sc->sc_awdl_listener_chan = chan;
    sc->sc_awdl_addr_gen = addrGen;
    sc->sc_awdl_listener_up = 1;
    ic->ic_awdl_listener_chan = chan;
    ic->ic_awdl_shared_phy = shared;
    ic->ic_awdl_listener_width = in->in_ni.ni_chw;
    ic->ic_awdl_listener_stage = 0;
    ic->ic_awdl_listener_code = 0;
    return 0;

fail:
    if (generation != sc->sc_generation)
        return ENXIO;
    ic->ic_awdl_listener_stage = (uint8_t)stage;
    ic->ic_awdl_listener_code = err;
    // A timed-out ADD or binding MODIFY may have reached firmware.
    if (err == EWOULDBLOCK || err == ETIMEDOUT || err == EINTR) {
        IWM_RESTART(sc, "awdl-setup-unknown", err, stage);
        return err;
    }
    const int cleanup = iwm_awdl_listener_reset(sc);
    if (cleanup && generation == sc->sc_generation)
        IWM_RESTART(sc, "awdl-setup-rollback", cleanup, stage);
    return err;
}

void ItlIwm::
iwm_awdl_stop(struct ieee80211com *ic)
{
    auto *sc = static_cast<struct iwm_softc *>(IC2IFP(ic)->if_softc);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (sc->sc_awdl_agg.station && that->getMainWorkLoop()->inGate())
        that->iwm_awdl_agg_action(sc, true);
    sc->sc_awdl_listener_active = 0;
    ic->ic_awdl_listen_chan = 0;
    if ((!sc->sc_awdl_listener_up && !sc->sc_awdl_setting_up) || sc->sc_awdl_stopping)
        return;
    sc->sc_awdl_stopping = true;
    iwm_awdl_coalescing(sc, false);
    sc->sc_awdl_agg.refillFrames = 0;
    if (!sc->sc_awdl_setting_up)
        that->iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
}

void ItlIwm::
iwm_awdl_stop_task(void *arg)
{
    auto *sc = static_cast<struct iwm_softc *>(arg);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_awdl_stop_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    const int generation = sc->sc_generation;
    if (!sc->sc_awdl_stopping || (sc->sc_flags & (IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR)))
        return;
    if (sc->sc_awdl_agg.busy || sc->sc_awdl_update.applying)
        return; // The owner of the sleeping peer command requeues stop.
    const int err = that->iwm_awdl_listener_reset(sc);
    if (generation != sc->sc_generation)
        return;
    if (err == EBUSY && (sc->sc_awdl_roc.phase == iwm_awdl_roc::Submitted ||
        sc->sc_awdl_roc.phase == iwm_awdl_roc::Canceling))
        return; // A sleeping ROC command requeues stop when it returns.
    sc->sc_awdl_stopping = false;
    if (err)
        IWM_RESTART(sc, "awdl-stop-failed", err, 0);
    else {
        sc->sc_awdl_listener_tries = 0;
        that->iwm_awdl_peer_commit(sc);
    }
}

int ItlIwm::
iwm_awdl_listen(struct ieee80211com *ic, uint8_t chan, uint16_t dwell_tu)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
#ifdef ITL_WFD_IWM
    if (that->wfdReserved(ic))
        return EBUSY;
#endif
    if (sc->sc_awdl_stopping || sc->sc_awdl_setting_up ||
        (sc->sc_flags & (IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN |
                         IWM_FLAG_SHUTDOWN | IWM_FLAG_HW_ERR | IWM_FLAG_RFKILL)))
        return EBUSY;
    if (!iwm_awdl_radio_ready(sc))
        return EBUSY;
    const auto *bss = ic->ic_bss;
    const uint8_t home = ic->ic_state == IEEE80211_S_RUN && bss && bss->ni_chan &&
        bss->ni_chan != IEEE80211_CHAN_ANYC ? ieee80211_chan2number(ic, bss->ni_chan) : 0;
    ic->ic_awdl_listener_station = home;
    const bool shared = iwm_awdl_share_home(sc, home);
    const uint8_t current = sc->sc_awdl_listener_chan;
    uint8_t target = home, data = 0;
    if (!shared) {
        uint8_t local = 0;
        for (uint8_t c : ItlAWDL::kSocialChannels)
            if (that->iwm_awdl_listener_allowed(sc, c))
                local |= ItlAWDL::socialBit(c);
        const uint8_t common = ItlAWDL::commonSocialMap(local, ic->ic_awdl_peer_social_map);
        if (!common)
            return EAGAIN;
        const auto &slots = ic->ic_awdl_peer_channel_slots;
        data = ItlAWDL::peer5GHz(common, slots, current, home,
            ic->ic_awdl_peer_5g_visits, ic->ic_awdl_pick_5g, ic->ic_awdl_live_5g);
        ic->ic_awdl_second_chan = !sc->sc_awdl_peer_valid && !ic->ic_awdl_airdrop_active ?
            ItlAWDL::alternate5GHz(current, home, common) : 0;
        const bool visit = ic->ic_awdl_dual_plan && ic->ic_awdl_second_chan &&
            (chan == current || chan == ic->ic_awdl_second_chan) && (common & ItlAWDL::socialBit(chan));
        target = visit ? chan : ItlAWDL::legacyListener(common, slots, current, data, chan == 6,
            ic->ic_awdl_peer_5g_visits);
    }

    if (sc->sc_ftm.commandPending()) return EBUSY;
    ItlFtm::RadioScope radio(sc->sc_ftm);
    const int ftmGeneration = sc->sc_generation;
    if (sc->sc_ftm.active && sc->sc_ftm.request.peers[0].channel != target)
        that->cancelFtm(sc->sc_ftm.request.cookie);
    if (ftmGeneration != sc->sc_generation)
        return ENXIO;
    const auto width = shared ? bss->ni_chw :
        (that->iwm_awdl_standalone80(sc, target) ? IEEE80211_CHAN_WIDTH_80 : IEEE80211_CHAN_WIDTH_20);
    const bool peerWide = sc->sc_awdl_peer_valid && sc->sc_awdl_vht.rate &&
        width == IEEE80211_CHAN_WIDTH_80;
    // Recreate both RX and TX agreements before publishing a new AWDL address.
    const bool newAddress = sc->sc_awdl_listener_up && sc->sc_awdl_addr_gen != ic->ic_awdl_addr_gen;
    if (sc->sc_awdl_update.applying)
        return EBUSY;
    if (!sc->sc_awdl_listener_up || target != current || shared != sc->sc_awdl_shared ||
        newAddress || width != ic->ic_awdl_listener_width || peerWide != sc->sc_awdl_agg.station) {
        if (sc->sc_awdl_agg.busy || (sc->sc_awdl_listener_up && !newAddress &&
            (sc->sc_awdl_ba_pending || sc->sc_awdl_ba_stop_tids ||
             sc->txq[IWM_AWDL_MGMT_QUEUE].queued || sc->txq[IWM_AWDL_DATA_QUEUE].queued ||
             sc->txq[IWM_AWDL_AGG_QUEUE].queued)))
            return EBUSY;
        if (mach_absolute_time() < sc->sc_awdl_listener_retry_at)
            return EAGAIN;
        sc->sc_awdl_listener_tries++;
        ic->ic_awdl_listener_tries = sc->sc_awdl_listener_tries;
        const int generation = sc->sc_generation;
        sc->sc_awdl_setting_up = true;
        int err = sc->sc_awdl_listener_up ? that->iwm_awdl_listener_reset(sc) : 0;
        if (!err && !sc->sc_awdl_stopping && iwm_awdl_radio_ready(sc))
            err = that->iwm_awdl_listener_setup(sc, target);
        if (generation != sc->sc_generation)
            return ENXIO;
        sc->sc_awdl_setting_up = false;
        that->iwm_awdl_peer_commit(sc);
        if (generation != sc->sc_generation)
            return ENXIO;
        if (sc->ns_nstate != ic->ic_state)
            that->iwm_add_task(sc, sc->sc_nswq, &sc->newstate_task);
        if (sc->sc_awdl_stopping) {
            that->iwm_add_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
            return err ? err : EBUSY;
        }
        if (err) {
            uint64_t delay;
            nanoseconds_to_absolutetime(1000000000ULL, &delay);
            sc->sc_awdl_listener_retry_at = mach_absolute_time() + delay;
            return err;
        }
        sc->sc_awdl_listener_retry_at = 0;
    }
    if (!sc->sc_awdl_listener_up || sc->sc_awdl_shared != shared)
        return EAGAIN;
    ic->ic_awdl_listener_tx_chan = !shared && sc->sc_awdl_listener_chan == 6 ? 6 : 0;
    ic->ic_awdl_target_5g_chan = ic->ic_awdl_listener_tx_chan ? data : 0;
    if (shared) {
        if (!iwm_awdl_share_home(sc, home))
            return EAGAIN;
        ic->ic_awdl_second_chan = 0;
        ic->ic_awdl_aux_map = 0;
        for (uint8_t c : ItlAWDL::kSocialChannels)
            if (!sc->sc_sap.stack && c != home && that->iwm_awdl_roc_allowed(sc, c))
                ic->ic_awdl_aux_map |= ItlAWDL::socialBit(c);
        if (current != home && chan != home)
            return EAGAIN; // Recompute the first visit against the new shared binding.
        if (sc->sc_awdl_roc.busy() && (chan == home || sc->sc_awdl_addr_gen != ic->ic_awdl_addr_gen)) {
            const int err = that->iwm_awdl_roc_stop(sc);
            if (err || ftmGeneration != sc->sc_generation)
                return err ? err : ENXIO;
        }
    } else if (chan != sc->sc_awdl_listener_chan) {
        return EAGAIN;
    }
    if (!iwm_awdl_radio_ready(sc))
        return EBUSY;
    if (shared && chan != home) {
        if (sc->sc_awdl_agg.busy || sc->txq[IWM_AWDL_AGG_QUEUE].queued)
            return EBUSY;
        if (!(ic->ic_awdl_aux_map & ItlAWDL::socialBit(chan)) || sc->sc_ftm.active)
            return EAGAIN;
        const int err = that->iwm_awdl_roc_start(sc, chan, dwell_tu);
        if (err || ftmGeneration != sc->sc_generation)
            return err ? err : ENXIO;
    }
    if (sc->sc_awdl_stopping || !sc->sc_awdl_listener_up ||
        sc->sc_awdl_addr_gen != ic->ic_awdl_addr_gen)
        return EAGAIN;
    sc->sc_awdl_listener_active = 1;
    ic->ic_awdl_listen_chan = chan;
    return 0;
}

int ItlIwm::
iwm_awdl_tx_ready(struct ieee80211com *ic, uint8_t chan)
{
    auto *sc = static_cast<iwm_softc *>(IC2IFP(ic)->if_softc);
    if (!sc->sc_awdl_listener_active || !sc->sc_awdl_listener_up || sc->sc_awdl_setting_up ||
        sc->sc_awdl_stopping || !iwm_awdl_radio_ready(sc) || chan != ic->ic_awdl_listen_chan ||
        sc->sc_awdl_addr_gen != ic->ic_awdl_addr_gen)
        return 0;
    if (chan == sc->sc_awdl_listener_chan)
        return !sc->sc_awdl_roc.busy() && (!sc->sc_awdl_shared || iwm_awdl_share_home(sc, chan));
    return sc->sc_awdl_shared && static_cast<ItlIwm *>(sc->sc_dev.hal)->iwm_awdl_roc_ready(sc, chan);
}


static constexpr size_t kIwmAwdlMaxMPDU = 3839;

static size_t
iwm_awdl_tx_amsdu_limit(struct ieee80211com *ic, const uint8_t *peer, uint8_t tid)
{
    auto *sc = static_cast<struct iwm_softc *>(IC2IFP(ic)->if_softc);
    if (tid != 0 || !ic->ic_awdl_tx_qos || !sc->sc_awdl_listener_active ||
        ic->ic_awdl_listen_chan != sc->sc_awdl_listener_chan ||
        !IEEE80211_ADDR_EQ(peer, sc->sc_awdl_peer_addr))
        return 0;
    if (sc->sc_awdl_agg.state == IwmAwdlTxBa::Active && !sc->sc_awdl_agg.amsdu)
        return 0;
    const size_t crypto = sc->sc_awdl_encryption_type ? IEEE80211_CCMP_HDRLEN + IEEE80211_CCMP_MICLEN : 0;
    return kIwmAwdlMaxMPDU - IEEE80211_CRC_LEN - crypto;
}

int ItlIwm::
iwm_awdl_tx(struct ieee80211com *ic, uint8_t chan, const uint8_t *frame, size_t len)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    struct iwm_node *in = sc->sc_awdl_node;
    mbuf_t m = NULL;
    int err;

    if (!iwm_awdl_tx_ready(ic, chan) || !in || !frame || len < sizeof(struct ieee80211_frame)) {
        ic->ic_awdl_tx_busy++;
        return EBUSY;
    }
    if (ieee80211_awdl_management_only(ic, chan) &&
        (frame[0] & IEEE80211_FC0_TYPE_MASK) == IEEE80211_FC0_TYPE_DATA)
        return EINPROGRESS;
    if (chan != sc->sc_awdl_listener_chan)
        return that->iwm_awdl_roc_tx(sc, chan, frame, len);
    const auto *wh = reinterpret_cast<const struct ieee80211_frame *>(frame);
    auto &a = sc->sc_awdl_agg;
    bool aggregate = false;
    const bool qosData = wh->i_fc[0] == (IEEE80211_FC0_TYPE_DATA | IEEE80211_FC0_SUBTYPE_QOS) &&
        len >= sizeof(ieee80211_qosframe) && !(ieee80211_get_qos(wh) & IEEE80211_QOS_TID);
    if (a.station && a.generation == sc->sc_generation && iwm_awdl_agg_home(sc) &&
        (qosData || wh->i_fc[0] == IEEE80211_FC0_TYPE_DATA) &&
        IEEE80211_ADDR_EQ(wh->i_addr1, a.peer)) {
        that->iwm_awdl_agg_action(sc, false);
        aggregate = qosData && a.state == IwmAwdlTxBa::Active;
        if (aggregate && a.away.blocked())
            return ENOBUFS;
        if (aggregate && (!iwm_awdl_headroom(sc) || (a.refilling && !a.refillFrames)))
            return ENOBUFS;
    }
    const bool amsdu = ieee80211_has_qos(wh) && len >= ieee80211_get_hdrlen(wh) &&
        (ieee80211_get_qos(wh) & IEEE80211_QOS_AMSDU);
    if (amsdu) {
        const uint8_t tid = ieee80211_get_qos(wh) & IEEE80211_QOS_TID;
        if (len > iwm_awdl_tx_amsdu_limit(ic, wh->i_addr1, tid))
            return ENOTSUP;
        unsigned chunks = 1;
        if (mbuf_allocpacket(MBUF_DONTWAIT, len, &chunks, &m) != 0 || !m ||
            mbuf_next(m) || mbuf_maxlen(m) < len) {
            if (m)
                mbuf_freem(m);
            return ENOMEM;
        }
    } else {
        if (len > MCLBYTES)
            return EINVAL;
        if (mbuf_gethdr(MBUF_DONTWAIT, MBUF_TYPE_DATA, &m) != 0 || !m)
            return ENOMEM;
        if (len > mbuf_get_mhlen() &&
            (mbuf_mclget(MBUF_DONTWAIT, MBUF_TYPE_DATA, &m) != 0 ||
             !(mbuf_flags(m) & MBUF_EXT))) {
            mbuf_freem(m);
            return ENOMEM;
        }
    }
    memcpy(mbuf_data(m), frame, len);
    if (aggregate) {
        auto *q = mtod(m, struct ieee80211_qosframe *);
        q->i_qos[0] = (q->i_qos[0] & IEEE80211_QOS_AMSDU) | a.tid;
        LE_WRITE_2(q->i_seq, a.sequence << 4);
    }
    mbuf_setlen(m, len);
    mbuf_pkthdr_setlen(m, len);
    in->in_ni.ni_chan = &ic->ic_channels[chan];
    ieee80211_ref_node(&in->in_ni);
    err = that->iwm_tx(sc, m, &in->in_ni, EDCA_AC_BE);
    if (err) {
        ieee80211_release_node(ic, &in->in_ni);
        ic->ic_awdl_tx_err++;
        return err;
    }
    if (aggregate)
        a.sequence = (a.sequence + 1) & 0xfff;
    if (aggregate && a.refilling)
        --a.refillFrames;
    ic->ic_awdl_tx_sent++;
    return 0;
}

int ItlIwm::
iwm_awdl_key(struct ieee80211com *ic, const uint8_t *addr, uint8_t kid,
    const uint8_t *keydata, uint8_t keylen, uint32_t flags, uint64_t rsc, int remove)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    struct iwm_awdl_key *slot = NULL;

    if (!addr || kid >= IEEE80211_GROUP_NKID || kid > 3)
        return EINVAL;
    for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
        struct iwm_awdl_key *entry = &sc->sc_awdl_keys[i];
        if (entry->valid && entry->key.k_id == kid &&
            IEEE80211_ADDR_EQ(entry->addr, addr) &&
            (entry->flags & IEEE80211_AWDL_KEY_GROUP) == (flags & IEEE80211_AWDL_KEY_GROUP) &&
            (entry->flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX)) ==
                (flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX))) {
            slot = entry;
            break;
        }
        if (!slot && !entry->valid)
            slot = entry;
    }
    if (remove) {
        for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
            struct iwm_awdl_key *entry = &sc->sc_awdl_keys[i];
            if (!entry->valid || entry->key.k_id != kid ||
                !IEEE80211_ADDR_EQ(entry->addr, addr) ||
                (entry->flags & IEEE80211_AWDL_KEY_GROUP) !=
                    (flags & IEEE80211_AWDL_KEY_GROUP))
                continue;
            uint32_t directions = flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX);
            if (directions && !(entry->flags & directions))
                continue;
            ieee80211_ccmp_delete_key(ic, &entry->key);
            explicit_bzero(entry, sizeof(*entry));
        }
        return 0;
    }
    if (!keydata || keylen != 16 ||
        !(flags & (IEEE80211_AWDL_KEY_TX | IEEE80211_AWDL_KEY_RX)))
        return EINVAL;
    if (!slot || (slot->valid &&
        (!IEEE80211_ADDR_EQ(slot->addr, addr) || slot->key.k_id != kid)))
        return ENOSPC;
    if (slot->valid)
        ieee80211_ccmp_delete_key(ic, &slot->key);
    explicit_bzero(slot, sizeof(*slot));
    slot->key.k_id = kid;
    slot->key.k_cipher = IEEE80211_CIPHER_CCMP;
    slot->key.k_flags = IEEE80211_KEY_SWCRYPTO;
    if (flags & IEEE80211_AWDL_KEY_GROUP)
        slot->key.k_flags |= IEEE80211_KEY_GROUP;
    slot->key.k_len = keylen;
    memcpy(slot->key.k_key, keydata, keylen);
    slot->key.k_tsc = 0;
    for (int tid = 0; tid < IEEE80211_NUM_TID; tid++)
        slot->key.k_rsc[tid] = rsc;
    int err = ieee80211_ccmp_set_key(ic, &slot->key);
    if (err) {
        explicit_bzero(slot, sizeof(*slot));
        return err;
    }
    IEEE80211_ADDR_COPY(slot->addr, addr);
    slot->flags = flags;
    slot->valid = 1;
    return 0;
}

int ItlIwm::
iwm_awdl_crypto(struct ieee80211com *ic, mbuf_t *mp, int tx)
{
    if (!mp || !*mp || mbuf_pkthdr_len(*mp) < sizeof(struct ieee80211_frame))
        return EINVAL;
    struct ieee80211_frame *wh = mtod(*mp, struct ieee80211_frame *);
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    if ((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) != IEEE80211_FC0_TYPE_DATA)
        return 0;
    const bool protected_frame = (wh->i_fc[1] & IEEE80211_FC1_PROTECTED) != 0;
    if (sc->sc_awdl_encryption_type == 0 && !protected_frame)
        return 0;
    if (!tx && !protected_frame)
        return 0;
    if (sc->sc_awdl_encryption_type != 5)
        return ENOTSUP;
    const bool group = IEEE80211_IS_MULTICAST(wh->i_addr1);
    uint8_t kid = 0;
    if (!tx) {
        const int hdrlen = ieee80211_get_hdrlen(wh);
        if (mbuf_pkthdr_len(*mp) < hdrlen + IEEE80211_CCMP_HDRLEN)
            return EINVAL;
        const uint8_t *iv = (const uint8_t *)wh + hdrlen;
        kid = iv[3] >> 6;
    }
    struct iwm_awdl_key *match = NULL;
    for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
        struct iwm_awdl_key *entry = &sc->sc_awdl_keys[i];
        if (!entry->valid ||
            (entry->flags & IEEE80211_AWDL_KEY_GROUP) !=
                (group ? IEEE80211_AWDL_KEY_GROUP : 0) ||
            !(entry->flags & (tx ? IEEE80211_AWDL_KEY_TX : IEEE80211_AWDL_KEY_RX)) ||
            (!tx && entry->key.k_id != kid))
            continue;
        const uint8_t *peer = tx ? wh->i_addr1 : wh->i_addr2;
        static const uint8_t zero[IEEE80211_ADDR_LEN] = {};
        if (IEEE80211_ADDR_EQ(entry->addr, peer) ||
            IEEE80211_ADDR_EQ(entry->addr, wh->i_addr3) ||
            (group && IEEE80211_ADDR_EQ(entry->addr, zero))) {
            match = entry;
            if (IEEE80211_ADDR_EQ(entry->addr, peer))
                break;
        }
    }
    if (!match)
        return ENOENT;
    if (tx) {
        if (protected_frame)
            return EALREADY;
        wh->i_fc[1] |= IEEE80211_FC1_PROTECTED;
        *mp = ieee80211_ccmp_encrypt(ic, *mp, &match->key);
    } else {
        *mp = ieee80211_ccmp_decrypt(ic, *mp, &match->key);
    }
    return *mp ? 0 : EIO;
}

int ItlIwm::
iwm_awdl_set_encryption(struct ieee80211com *ic, uint32_t type)
{
    if (type != 0 && type != 5)
        return ENOTSUP;
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    sc->sc_awdl_encryption_type = type;
    return 0;
}

int ItlIwm::
iwm_awdl_set_low_latency(struct ieee80211com *ic, int active)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    const int previous = sc->sc_awdl_low_latency;
    sc->sc_awdl_low_latency = active != 0;
    if (!sc->sc_awdl_listener_up ||
        isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA))
        return 0;
    const bool running = ic->ic_state == IEEE80211_S_RUN;
    int err = that->iwm_update_quotas(sc, running ? (struct iwm_node *)ic->ic_bss : nullptr, running);
    if (err)
        sc->sc_awdl_low_latency = previous;
    return err;
}

void ItlIwm::
iwm_awdl_clear_keys(struct iwm_softc *sc)
{
    for (int i = 0; i < nitems(sc->sc_awdl_keys); i++) {
        struct iwm_awdl_key *entry = &sc->sc_awdl_keys[i];
        if (entry->valid)
            ieee80211_ccmp_delete_key(&sc->sc_ic, &entry->key);
        explicit_bzero(entry, sizeof(*entry));
    }
    sc->sc_awdl_encryption_type = 0;
}


int ItlIwm::
iwm_auth(struct iwm_softc *sc)
{
#ifdef ITL_WFD_IWM
    if (displayRadio && wfdYield())
        return EBUSY;
#endif
    sc->sc_noise = 0;
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    uint32_t duration;
    int generation = sc->sc_generation, err;
    
    splassert(IPL_NET);
    
    memset(in->dup_data.last_seq, 0xff, sizeof(in->dup_data.last_seq));
    memset(in->dup_data.last_sub_frame, 0, sizeof(in->dup_data.last_sub_frame));
    
    in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20_NOHT;
    in->in_ni.ni_flags &= ~(IEEE80211_NODE_HT |
                            IEEE80211_NODE_QOS |
                            IEEE80211_NODE_HT_SGI20 |
                            IEEE80211_NODE_HT_SGI40 |
                            IEEE80211_NODE_VHT |
                            IEEE80211_NODE_VHT_SGI80 |
                            IEEE80211_NODE_VHT_SGI160);
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        err = iwm_phy_ctxt_update(sc, &sc->sc_phyctxt[IWM_STA_PHY],
                                  ic->ic_ibss_chan, 1, 1, 0);
        if (err)
            return err;
    } else {
        err = iwm_phy_ctxt_update(sc, &sc->sc_phyctxt[IWM_STA_PHY],
                                  in->in_ni.ni_chan, 1, 1, 0);
        if (err)
            return err;
    }
    in->in_phyctxt = &sc->sc_phyctxt[IWM_STA_PHY];
    IEEE80211_ADDR_COPY(in->in_macaddr, in->in_ni.ni_macaddr);
    
    err = iwm_mac_ctxt_cmd(sc, in, IWM_FW_CTXT_ACTION_ADD, 0);
    if (err) {
        XYLogE("%s: could not add MAC context (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    sc->sc_flags |= IWM_FLAG_MAC_ACTIVE;
    
    err = iwm_binding_cmd(sc, in, IWM_FW_CTXT_ACTION_ADD);
    if (err) {
        XYLogE("%s: could not add binding (error %d)\n",
              DEVNAME(sc), err);
        goto rm_mac_ctxt;
    }
    sc->sc_flags |= IWM_FLAG_BINDING_ACTIVE;
    
    err = iwm_add_sta_cmd(sc, in, 0, 0);
    if (err) {
        XYLogE("%s: could not add sta (error %d)\n",
              DEVNAME(sc), err);
        goto rm_binding;
    }
    
    iwm_toggle_tx_ant(sc, &sc->sc_tx_ant);
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR)
        return 0;
    
    /*
     * Prevent the FW from wandering off channel during association
     * by "protecting" the session with a time event.
     */
    if (in->in_ni.ni_intval)
        duration = in->in_ni.ni_intval * 2;
    else
        duration = IEEE80211_DUR_TU;
    iwm_protect_session(sc, in, duration, in->in_ni.ni_intval / 2);
    
    rs_drv_alloc_sta(sc, &in->in_ni);
    
    iwl_mvm_rs_rate_init(sc, ic->ic_bss,
                         IEEE80211_IS_CHAN_2GHZ(ic->ic_bss->ni_chan) ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ,
                         false);
    
    return 0;
    
rm_binding:
    if (generation == sc->sc_generation) {
        iwm_binding_cmd(sc, in, IWM_FW_CTXT_ACTION_REMOVE);
        sc->sc_flags &= ~IWM_FLAG_BINDING_ACTIVE;
    }
rm_mac_ctxt:
    if (generation == sc->sc_generation) {
        iwm_mac_ctxt_cmd(sc, in, IWM_FW_CTXT_ACTION_REMOVE, 0);
        sc->sc_flags &= ~IWM_FLAG_MAC_ACTIVE;
    }
    return err;
}

int ItlIwm::
iwm_deauth(struct iwm_softc *sc)
{
#ifdef ITL_WFD_IWM
    if (displayRadio && wfdYield())
        return EBUSY;
#endif
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    int ac, tfd_queue_msk, err;
    
    splassert(IPL_NET);
    
    iwm_unprotect_session(sc, in);
    
    if (sc->sc_flags & IWM_FLAG_STA_ACTIVE) {
        err = iwm_rm_sta_cmd(sc, in);
        if (err) {
            XYLogE("%s: could not remove STA (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
        int activeBa = 0;
        for (const auto &rxba : sc->sc_rxba_data)
            if (rxba.baid != IWM_RX_REORDER_DATA_INVALID_BAID)
                activeBa++;
        sc->sc_rx_ba_sessions = activeBa;
        for (auto &txba : sc->sc_tx_ba)
            txba.wn = NULL;
        sc->ba_rx.start_tidmask = 0;
        sc->ba_rx.stop_tidmask = 0;
        sc->ba_tx.start_tidmask = 0;
        sc->ba_tx.stop_tidmask = 0;
    }
    
    tfd_queue_msk = 0;
    for (ac = 0; ac < EDCA_NUM_AC; ac++) {
        int qid = ac;
        if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT))
            qid += IWM_DQA_MIN_MGMT_QUEUE;
        tfd_queue_msk |= htole32(1 << qid);
    }
    
    err = iwm_flush_tx_path(sc, tfd_queue_msk);
    if (err) {
        XYLogE("%s: could not flush Tx path (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    
    if (sc->sc_flags & IWM_FLAG_BINDING_ACTIVE) {
        err = iwm_binding_cmd(sc, in, IWM_FW_CTXT_ACTION_REMOVE);
        if (err) {
            XYLogE("%s: could not remove binding (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
        sc->sc_flags &= ~IWM_FLAG_BINDING_ACTIVE;
    }
    
    if (sc->sc_flags & IWM_FLAG_MAC_ACTIVE) {
        err = iwm_mac_ctxt_cmd(sc, in, IWM_FW_CTXT_ACTION_REMOVE, 0);
        if (err) {
            XYLogE("%s: could not remove MAC context (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
        sc->sc_flags &= ~IWM_FLAG_MAC_ACTIVE;
    }
    
    in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20_NOHT;
    in->in_ni.ni_flags &= ~(IEEE80211_NODE_HT |
                            IEEE80211_NODE_QOS |
                            IEEE80211_NODE_HT_SGI20 |
                            IEEE80211_NODE_HT_SGI40 |
                            IEEE80211_NODE_VHT |
                            IEEE80211_NODE_VHT_SGI80 |
                            IEEE80211_NODE_VHT_SGI160);
    /* Move unused PHY context to a default channel. */
    err = iwm_phy_ctxt_update(sc, &sc->sc_phyctxt[IWM_STA_PHY],
                              &ic->ic_channels[1], 1, 1, 0);
    if (err)
        return err;
    rs_drv_free_sta(sc, &in->in_ni);
    
    return 0;
}

int ItlIwm::
iwm_run(struct iwm_softc *sc)
{
#ifdef ITL_WFD_IWM
    if (displayRadio && wfdYield())
        return EBUSY;
#endif
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    int err;
    int chains = iwm_mimo_enabled(sc) ? 2 : 1;
    
    splassert(IPL_NET);
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        /* Add a MAC context and a sniffing STA. */
        err = iwm_auth(sc);
        if (err)
            return err;
    }
    
    if (in->in_ni.ni_chw == IEEE80211_CHAN_WIDTH_80P80) {
        /* Fallback to 20mhz VHT */
        in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20;
    }
    
    if (in->in_ni.ni_flags & IEEE80211_NODE_VHT) {
        if (in->in_ni.ni_chw == IEEE80211_CHAN_WIDTH_20) {
            ic->ic_vht_sup_mcs[0] = 0x01FF;        /* MCS 0-8 */
            if (iwm_mimo_enabled(sc))
                ic->ic_vht_sup_mcs[1] = 0x01FF;         /* MCS 0-8 */
        } else {
            ic->ic_vht_sup_mcs[0] = 0x03FF;        /* MCS 0-9 */
            if (iwm_mimo_enabled(sc))
                ic->ic_vht_sup_mcs[1] = 0x03FF;         /* MCS 0-9 */
        }
    }
    
    /* Configure Rx chains for MIMO. */
    if ((ic->ic_opmode == IEEE80211_M_MONITOR ||
         (in->in_ni.ni_flags & IEEE80211_NODE_HT) ||
         (in->in_ni.ni_flags & IEEE80211_NODE_VHT))) {
        err = iwm_phy_ctxt_update(sc, &sc->sc_phyctxt[IWM_STA_PHY], in->in_ni.ni_chan,
                               chains, chains, 0);
        if (err) {
            XYLogE("%s: failed to update PHY\n",
                  DEVNAME(sc));
            return err;
        }
    }
    
    if (ic->ic_opmode == IEEE80211_M_STA) {
        err = iwm_bt_station(sc, &in->in_ni);
        if (err)
            return err;
    }
    /* Update STA again, for HT-related settings such as MIMO. */
     err = iwm_add_sta_cmd(sc, in, 1, 0);
     if (err) {
         XYLogE("%s: could not update STA (error %d)\n",
             DEVNAME(sc), err);
         return err;
     }
    
    /* We have now been assigned an associd by the AP. */
    err = iwm_mac_ctxt_cmd(sc, in, IWM_FW_CTXT_ACTION_MODIFY, 1);
    if (err) {
        XYLogE("%s: failed to update MAC\n", DEVNAME(sc));
        return err;
    }
    
    err = iwm_sf_config(sc, IWM_SF_FULL_ON);
    if (err) {
        XYLogE("%s: could not set sf full on (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    
    err = iwm_allow_mcast(sc);
    if (err) {
        XYLogE("%s: could not allow mcast (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    
    err = iwm_power_update_device(sc);
    if (err) {
        XYLogE("%s: could not send power command (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
#ifdef notyet
    /*
     * Disabled for now. Default beacon filter settings
     * prevent net80211 from getting ERP and HT protection
     * updates from beacons.
     */
    err = iwm_enable_beacon_filter(sc, in);
    if (err) {
        XYLog("%s: could not enable beacon filter\n",
              DEVNAME(sc));
        return err;
    }
#endif
    err = iwm_power_mac_update_mode(sc, in);
    if (err) {
        XYLogE("%s: could not update MAC power (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    
    if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) {
        err = iwm_update_quotas(sc, in, 1);
        if (err) {
            XYLogE("%s: could not update quotas (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
    }
    
    ieee80211_amrr_node_init(&sc->sc_amrr, &in->in_amn);
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        iwm_led_blink_start(sc);
        return 0;
    }
    
    /* Start at lowest available bit-rate, AMRR will raise. */
    in->in_ni.ni_txrate = 0;
    in->in_ni.ni_txmcs = 0;
    
    iwl_mvm_rs_rate_init(sc, ic->ic_bss,
                         IEEE80211_IS_CHAN_2GHZ(ic->ic_bss->ni_chan) ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ,
                         true);
    
    timeout_add_msec(&sc->sc_calib_to, 500);
    iwm_led_enable(sc);
    
    iwm_toggle_tx_ant(sc, &sc->sc_mgmt_last_antenna_idx);
    
    return 0;
}

int ItlIwm::
iwm_run_stop(struct iwm_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    int err, i, tid;
    
    splassert(IPL_NET);
    err = iwm_bt_station(sc, nullptr);
    if (err)
        return err;


    if (sc->sc_awdl_listener_up || sc->sc_awdl_context_up ||
        sc->sc_awdl_mac_up || sc->sc_awdl_binding_up || sc->sc_awdl_sta_up ||
        sc->sc_awdl_mgmt_qid >= 0 || sc->sc_awdl_data_qid >= 0) {
        err = iwm_awdl_listener_reset(sc);
        if (err)
            return err;
    }
    sc->sc_awdl_listener_tries = 0;
    
    /*
     * Stop Tx/Rx BA sessions now. We cannot rely on the BA task
     * for this when moving out of RUN state since it runs in a
     * separate thread.
     * Note that in->in_ni (struct ieee80211_node) already represents
     * our new access point in case we are roaming between APs.
     * This means we cannot rely on struct ieee802111_node to tell
     * us which BA sessions exist.
     */
    for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        if (rxba->baid == IWM_RX_REORDER_DATA_INVALID_BAID)
            continue;
        struct ieee80211_node *ba_ni = iwm_awdl_station(rxba->sta_id) && sc->sc_awdl_node ?
            &sc->sc_awdl_node->in_ni : &in->in_ni;
        err = iwm_sta_rx_agg(sc, ba_ni, rxba->tid, 0, 0, 0, 0, 0);
        if (err)
            return err;
    }
    for (tid = 0; tid < IWM_MAX_TID_COUNT; tid++) {
        int qid = IWM_FIRST_AGG_TX_QUEUE + tid;
        struct iwm_tx_ring *ring = &sc->txq[qid];
        if ((sc->agg_queue_mask & (1 << qid)) == 0)
            continue;
        err = iwm_sta_tx_agg(sc, &in->in_ni, tid, 0, 0, 0);
        if (err)
            return err;
        iwm_ampdu_txq_advance(sc, ring, -1);
        iwm_clear_oactive(sc, ring);
    }
    ieee80211_ba_del(&in->in_ni);
    sc->ba_tx.start_tidmask = 0;
    sc->ba_tx.stop_tidmask = 0;
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR)
        iwm_led_blink_stop(sc);
    
    err = iwm_sf_config(sc, IWM_SF_INIT_OFF);
    if (err)
        return err;
    
    iwm_disable_beacon_filter(sc);
    
    if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DYNAMIC_QUOTA)) {
        err = iwm_update_quotas(sc, in, 0);
        if (err) {
            XYLogE("%s: could not update quotas (error %d)\n",
                  DEVNAME(sc), err);
            return err;
        }
    }
    
    /* Mark station as disassociated. */
    err = iwm_mac_ctxt_cmd(sc, in, IWM_FW_CTXT_ACTION_MODIFY, 0);
    if (err) {
        XYLogE("%s: failed to update MAC\n", DEVNAME(sc));
        return err;
    }
    
    /* Reset Tx chains in case MIMO was enabled. */
    if ((in->in_ni.ni_flags & IEEE80211_NODE_HT) &&
        iwm_mimo_enabled(sc)) {
        err = iwm_phy_ctxt_update(sc, &sc->sc_phyctxt[IWM_STA_PHY], in->in_ni.ni_chan, 1, 1, 0);
        if (err) {
            XYLogE("%s: failed to update PHY\n", DEVNAME(sc));
            return err;
        }
    }
    
    return 0;
}

struct ieee80211_node *ItlIwm::
iwm_node_alloc(struct ieee80211com *ic)
{
    return (struct ieee80211_node *)malloc(sizeof (struct iwm_node), M_DEVBUF, M_NOWAIT | M_ZERO);
}

int ItlIwm::
iwm_set_key_v1(struct ieee80211com *ic, struct ieee80211_node *ni,
    struct ieee80211_key *k)
{
   struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
   struct iwm_add_sta_key_cmd_v1 cmd;

   memset(&cmd, 0, sizeof(cmd));

   cmd.common.key_flags = htole16(IWM_STA_KEY_FLG_CCM |
       IWM_STA_KEY_FLG_WEP_KEY_MAP |
       ((k->k_id << IWM_STA_KEY_FLG_KEYID_POS) &
       IWM_STA_KEY_FLG_KEYID_MSK));
   if (k->k_flags & IEEE80211_KEY_GROUP)
       cmd.common.key_flags |= htole16(IWM_STA_KEY_MULTICAST);

   memcpy(cmd.common.key, k->k_key, MIN(sizeof(cmd.common.key), k->k_len));
   cmd.common.key_offset = 0;
   cmd.common.sta_id = IWM_STATION_ID;

   uint32_t status = IWM_ADD_STA_SUCCESS;
   int err = iwm_send_cmd_pdu_status(sc, IWM_ADD_STA_KEY,
       sizeof(cmd), &cmd, &status);
   return err == EBUSY ? EAGAIN : (err ? err :
       (status == IWM_ADD_STA_SUCCESS ? 0 : EIO));
}

int ItlIwm::
iwm_set_key(struct ieee80211com *ic, struct ieee80211_node *ni,
    struct ieee80211_key *k)
{
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    struct iwm_add_sta_key_cmd cmd;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if ((k->k_flags & IEEE80211_KEY_GROUP) ||
        (k->k_cipher != IEEE80211_CIPHER_CCMP &&
         k->k_cipher != IEEE80211_CIPHER_GCMP_256) ||
        (k->k_cipher == IEEE80211_CIPHER_GCMP_256 &&
         !(ic->ic_caps & IEEE80211_C_GCMP_256)))  {
        /* Fallback to software crypto for other ciphers. */
        return (ieee80211_set_key(ic, ni, k));
    }
    
    if (!isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_TKIP_MIC_KEYS) &&
        k->k_cipher == IEEE80211_CIPHER_GCMP_256)
        return ieee80211_set_key(ic, ni, k);
    if (!isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_TKIP_MIC_KEYS))
        return that->iwm_set_key_v1(ic, ni, k);
    
    memset(&cmd, 0, sizeof(cmd));
    
    cmd.common.key_flags = htole16(
                                   (k->k_cipher == IEEE80211_CIPHER_GCMP_256 ?
                                    IWM_STA_KEY_FLG_GCMP : IWM_STA_KEY_FLG_CCM) |
                                   IWM_STA_KEY_FLG_WEP_KEY_MAP |
                                   ((k->k_id << IWM_STA_KEY_FLG_KEYID_POS) &
                                    IWM_STA_KEY_FLG_KEYID_MSK));
    if (k->k_flags & IEEE80211_KEY_GROUP)
        cmd.common.key_flags |= htole16(IWM_STA_KEY_MULTICAST);
    if (k->k_cipher == IEEE80211_CIPHER_GCMP_256)
        cmd.common.key_flags |= htole16(IWM_STA_KEY_FLG_KEY_32BYTES);
    if (ni != NULL && (ni->ni_flags & IEEE80211_NODE_MFP))
        cmd.common.key_flags |= htole16(IWM_STA_KEY_MFP);
    
    memcpy(cmd.common.key, k->k_key, MIN(sizeof(cmd.common.key), k->k_len));
    cmd.common.key_offset = 0;
    cmd.common.sta_id = IWM_STATION_ID;
    
    cmd.transmit_seq_cnt = htole64(k->k_tsc);
    
    uint32_t status = IWM_ADD_STA_SUCCESS;
    int err = that->iwm_send_cmd_pdu_status(sc, IWM_ADD_STA_KEY,
        sizeof(cmd), &cmd, &status);
    return err == EBUSY ? EAGAIN : (err ? err :
        (status == IWM_ADD_STA_SUCCESS ? 0 : EIO));
}

void ItlIwm::
iwm_delete_key_v1(struct ieee80211com *ic, struct ieee80211_node *ni,
    struct ieee80211_key *k)
{
   struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
   struct iwm_add_sta_key_cmd_v1 cmd;

   memset(&cmd, 0, sizeof(cmd));

   cmd.common.key_flags = htole16(IWM_STA_KEY_NOT_VALID |
       IWM_STA_KEY_FLG_NO_ENC | IWM_STA_KEY_FLG_WEP_KEY_MAP |
       ((k->k_id << IWM_STA_KEY_FLG_KEYID_POS) &
       IWM_STA_KEY_FLG_KEYID_MSK));
   memcpy(cmd.common.key, k->k_key, MIN(sizeof(cmd.common.key), k->k_len));
   cmd.common.key_offset = 0;
   cmd.common.sta_id = IWM_STATION_ID;

   int err = iwm_send_cmd_pdu(sc, IWM_ADD_STA_KEY, IWM_CMD_ASYNC, sizeof(cmd), &cmd);
   if (err)
       XYLogE("%s: IWM_ADD_STA_KEY delete failed err=%d\n", __FUNCTION__, err);
}

void ItlIwm::
iwm_delete_key(struct ieee80211com *ic, struct ieee80211_node *ni,
    struct ieee80211_key *k)
{
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    struct iwm_add_sta_key_cmd cmd;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if ((k->k_flags & IEEE80211_KEY_GROUP) ||
        (k->k_cipher != IEEE80211_CIPHER_CCMP &&
         k->k_cipher != IEEE80211_CIPHER_GCMP_256) ||
        (k->k_cipher == IEEE80211_CIPHER_GCMP_256 &&
         !(ic->ic_caps & IEEE80211_C_GCMP_256))) {
        /* Fallback to software crypto for other ciphers. */
        ieee80211_delete_key(ic, ni, k);
        return;
    }
    
    if ((sc->sc_flags & IWM_FLAG_STA_ACTIVE) == 0)
        return;
    
    if (!isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_TKIP_MIC_KEYS) &&
        k->k_cipher == IEEE80211_CIPHER_GCMP_256) {
        ieee80211_delete_key(ic, ni, k);
        return;
    }
    if (!isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_TKIP_MIC_KEYS))
        return that->iwm_delete_key_v1(ic, ni, k);
    
    memset(&cmd, 0, sizeof(cmd));
    
    cmd.common.key_flags = htole16(IWM_STA_KEY_NOT_VALID |
                                   IWM_STA_KEY_FLG_NO_ENC | IWM_STA_KEY_FLG_WEP_KEY_MAP |
                                   ((k->k_id << IWM_STA_KEY_FLG_KEYID_POS) &
                                    IWM_STA_KEY_FLG_KEYID_MSK));
    memcpy(cmd.common.key, k->k_key, MIN(sizeof(cmd.common.key), k->k_len));
    cmd.common.key_offset = 0;
    cmd.common.sta_id = IWM_STATION_ID;
    
    int err = that->iwm_send_cmd_pdu(sc, IWM_ADD_STA_KEY, IWM_CMD_ASYNC, sizeof(cmd), &cmd);
    if (err)
        XYLogE("%s: IWM_ADD_STA_KEY delete failed err=%d\n", __FUNCTION__, err);
}

static void iwm_restart_timeout(void *);

void ItlIwm::
iwm_calib_timeout(void *arg)
{
    struct iwm_softc *sc = (struct iwm_softc *)arg;
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    struct ieee80211_node *ni = &in->in_ni;
    int s;
    
    s = splnet();
    if ((ic->ic_fixed_rate == -1 || ic->ic_fixed_mcs == -1) &&
        (ni->ni_flags & IEEE80211_NODE_HT) == 0 &&
        ic->ic_opmode == IEEE80211_M_STA && ic->ic_bss) {
        int old_txrate = ni->ni_txrate;
        ieee80211_amrr_choose(&sc->sc_amrr, &in->in_ni, &in->in_amn);
        /*
         * If AMRR has chosen a new TX rate we must update
         * the firwmare's LQ rate table.
         * ni_txrate may change again before the task runs so
         * cache the chosen rate in the iwm_node structure.
         */
        if (ni->ni_txrate != old_txrate) {
            XYLogE("iwm_calib_timeout in->ni_txrate=%d\n", in->in_ni.ni_txrate);
            if (iwl_mvm_send_lq_cmd(sc, &sc->lq_sta.rs_drv.lq) != 0)
                XYLogE("%s: iwl_mvm_send_lq_cmd failed\n", __FUNCTION__);
        }
    }
    
    splx(s);
    
    timeout_add_msec(&sc->sc_calib_to, 500);
}

/* Allow multicast from our BSSID. */
int ItlIwm::
iwm_allow_mcast(struct iwm_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    struct iwm_mcast_filter_cmd *cmd;
    size_t size;
    int err;
    
    size = roundup(sizeof(*cmd), 4);
    cmd = (struct iwm_mcast_filter_cmd*)malloc(size, M_DEVBUF, M_NOWAIT | M_ZERO);
    if (cmd == NULL)
        return ENOMEM;
    cmd->filter_own = 1;
    cmd->port_id = 0;
    cmd->count = 0;
    cmd->pass_all = 1;
    IEEE80211_ADDR_COPY(cmd->bssid, in->in_macaddr);
    
    err = iwm_send_cmd_pdu(sc, IWM_MCAST_FILTER_CMD,
                           0, size, cmd);
    ::free(cmd);
    return err;
}

/*
 * This function is called by upper layer when an ADDBA request is received
 * from another STA and before the ADDBA response is sent.
 */
int ItlIwm::
iwm_ampdu_rx_start(struct ieee80211com *ic, struct ieee80211_node *ni,
                   uint8_t tid)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (sc->sc_rx_ba_sessions >= IWM_MAX_RX_BA_SESSIONS ||
        tid > IWM_MAX_TID_COUNT)
        return ENOSPC;
    
    if (ic->ic_state != IEEE80211_S_RUN)
        return ENOSPC;

    if (sc->ba_rx.start_tidmask & (1 << tid))
        return EBUSY;
    
    sc->ba_rx.start_tidmask |= (1 << tid);
    that->iwm_add_task(sc, systq, &sc->ba_task);
    
    return EBUSY;
}

/*
 * This function is called by upper layer on teardown of an HT-immediate
 * Block Ack agreement (eg. upon receipt of a DELBA frame).
 */
void ItlIwm::
iwm_ampdu_rx_stop(struct ieee80211com *ic, struct ieee80211_node *ni,
                  uint8_t tid)
{
    struct iwm_softc *sc = (struct iwm_softc *)IC2IFP(ic)->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (tid > IWM_MAX_TID_COUNT || sc->ba_rx.stop_tidmask & (1 << tid))
        return;
    
    if (ic->ic_state != IEEE80211_S_RUN)
        return;

    sc->ba_rx.stop_tidmask |= (1 << tid);
    that->iwm_add_task(sc, systq, &sc->ba_task);
}

int ItlIwm::
iwm_ampdu_tx_start(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t tid)
{
    struct ieee80211_tx_ba *ba = &ni->ni_tx_ba[tid];
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    /* We only implement Tx aggregation with DQA-capable firmware. */
    if (!isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT))
        return ENOTSUP;
    
    /* Ensure we can map this TID to an aggregation queue. */
    if (tid >= IWM_MAX_TID_COUNT)
        return EINVAL;
    
    /* We only support a fixed Tx aggregation window size, for now. */
    if (ba->ba_winsize != IWM_FRAME_LIMIT)
        return ENOTSUP;
    
    /* Is firmware already using Tx aggregation on this queue? */
    if (sc->sc_tx_ba[tid].wn != NULL)
        return ENOSPC;
    
    /* Are we already processing an ADDBA request? */
    if (sc->ba_tx.start_tidmask & (1 << tid))
        return EBUSY;
    
    sc->ba_tx.start_tidmask |= (1 << tid);
    that->iwm_add_task(sc, systq, &sc->ba_task);
    return EBUSY;
}

void ItlIwm::
iwm_ampdu_tx_stop(struct ieee80211com *ic, struct ieee80211_node *ni, uint8_t tid)
{
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);

    XYLog("%s\n", __FUNCTION__);

    if (tid > IWM_MAX_TID_COUNT || sc->ba_tx.stop_tidmask & (1 << tid))
        return;
    
    /* Is firmware currently using Tx aggregation on this queue? */
    if (sc->sc_tx_ba[tid].wn == NULL)
        return;
    
    sc->ba_tx.stop_tidmask |= (1 << tid);
    that->iwm_add_task(sc, systq, &sc->ba_task);
}

void ItlIwm::
iwm_update_chw(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWM_FLAG_STA_ACTIVE))
        that->iwm_add_task(sc, systq, &sc->chan_ctxt_task);
}

/*
 * This function is called by upper layer when HT protection settings in
 * beacons have changed.
 */
void ItlIwm::
iwm_updateprot(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWM_FLAG_STA_ACTIVE))
        that->iwm_add_task(sc, systq, &sc->mac_ctxt_task);
}

void ItlIwm::
iwm_updateslot(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWM_FLAG_STA_ACTIVE))
        that->iwm_add_task(sc, systq, &sc->mac_ctxt_task);
}

void ItlIwm::
iwm_updateedca(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWM_FLAG_STA_ACTIVE))
        that->iwm_add_task(sc, systq, &sc->mac_ctxt_task);
}

void ItlIwm::
iwm_updatedtim(struct ieee80211com *ic)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)ic->ic_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    
    if (ic->ic_state == IEEE80211_S_RUN && (sc->sc_flags & IWM_FLAG_STA_ACTIVE))
        that->iwm_add_task(sc, systq, &sc->mac_ctxt_task);
}

int ItlIwm::iwm_media_change(struct _ifnet *ifp)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc*)ifp->if_softc;
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    uint8_t rate, ridx;
    int err;
    
    err = ieee80211_media_change(ifp);
    if (err != ENETRESET)
        return err;
    
    if (ic->ic_fixed_mcs != -1) {
        if (ni->ni_flags & IEEE80211_NODE_VHT)
            sc->sc_fixed_ridx = iwm_mcs2ridx[ic->ic_fixed_mcs];
        else if (ni->ni_flags & IEEE80211_NODE_HT)
            sc->sc_fixed_ridx = iwm_mcs2ridx[ic->ic_fixed_mcs % 8];
    } else if (ic->ic_fixed_rate != -1) {
        rate = ic->ic_sup_rates[ic->ic_curmode].
        rs_rates[ic->ic_fixed_rate] & IEEE80211_RATE_VAL;
        /* Map 802.11 rate to HW rate index. */
        for (ridx = 0; ridx <= ieee80211_std_rateset_11g.rs_nrates; ridx++)
            if (ieee80211_std_rateset_11g.rs_rates[ridx] == rate)
                break;
        sc->sc_fixed_ridx = ridx;
    }
    
    if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) ==
        (IFF_UP | IFF_RUNNING)) {
        iwm_stop(ifp);
        err = iwm_init(ifp);
    }
    return err;
}

void ItlIwm::
iwm_newstate_task(void *psc)
{
    struct iwm_softc *sc = (struct iwm_softc *)psc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_newstate_task(a);
                return kIOReturnSuccess;
            }, psc);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    enum ieee80211_state nstate = sc->ns_nstate;
    enum ieee80211_state ostate = ic->ic_state;
    IWM_DIAG(sc, "newstate", 0, (uint32_t)((ostate << 8) | nstate));
    int arg = sc->ns_arg;
    const int generation = sc->sc_generation;
    int err = 0, s = splnet();
    
    if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
        /* iwm_stop() is waiting for us. */
        //            refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }
    // The owner of a sleeping firmware command requeues this transition.
    if (sc->sc_awdl_update.applying || sc->sc_awdl_agg.busy ||
        sc->sc_awdl_roc.phase == iwm_awdl_roc::Submitted ||
        sc->sc_awdl_roc.phase == iwm_awdl_roc::Canceling) {
        sc->sc_newstate_pending = 1;
        splx(s);
        return;
    }
    sc->sc_newstate_pending = 0;
    if (sc->sc_awdl_setting_up) {
        splx(s);
        return;
    }
    if (ostate != IEEE80211_S_RUN && nstate != IEEE80211_S_RUN &&
        (sc->sc_awdl_context_up || sc->sc_awdl_mac_up || sc->sc_awdl_binding_up ||
         sc->sc_awdl_sta_up || sc->sc_awdl_mgmt_qid >= 0 || sc->sc_awdl_data_qid >= 0)) {
        err = that->iwm_awdl_listener_reset(sc);
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
            splx(s);
            return;
        }
        if (err)
            goto out;
        sc->sc_awdl_listener_tries = 0;
    }
    
    if (ostate == IEEE80211_S_SCAN) {
        if (nstate == ostate) {
            if (sc->sc_flags & IWM_FLAG_SCANNING) {
                //                    refcnt_rele_wake(&sc->task_refs);
                splx(s);
                return;
            }
            /* Firmware is no longer scanning. Do another scan. */
            goto next_scan;
        } else
            that->iwm_led_blink_stop(sc);
    }
    
    if (nstate <= ostate) {
        switch (ostate) {
            case IEEE80211_S_RUN:
                err = that->iwm_run_stop(sc);
                if (err)
                    goto out;
                /* FALLTHROUGH */
            case IEEE80211_S_ASSOC:
            case IEEE80211_S_AUTH:
                if (nstate <= IEEE80211_S_AUTH) {
                    err = that->iwm_deauth(sc);
                    if (err)
                        goto out;
                }
                /* FALLTHROUGH */
            case IEEE80211_S_SCAN:
            case IEEE80211_S_INIT:
                break;
        }
        
        /* Die now if iwm_stop() was called while we were sleeping. */
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
            //                refcnt_rele_wake(&sc->task_refs);
            splx(s);
            return;
        }
    }
    
    switch (nstate) {
        case IEEE80211_S_INIT:
            break;
            
        case IEEE80211_S_SCAN:
        next_scan:
            err = that->iwm_scan(sc);
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
                splx(s);
                return;
            }
            if (err)
                break;
            //            refcnt_rele_wake(&sc->task_refs);
            splx(s);
            return;
            
        case IEEE80211_S_AUTH:
            err = that->iwm_auth(sc);
            break;
            
        case IEEE80211_S_ASSOC:
            break;
            
        case IEEE80211_S_RUN:
            err = that->iwm_run(sc);
            break;
    }
    
out:
    if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0 && generation == sc->sc_generation) {
        if (err)
            IWM_RESTART(sc, "newstate-failed", err, (uint32_t)((ostate << 8) | nstate));
        else
            sc->sc_newstate(ic, nstate, arg);
    }
    //        refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

int ItlIwm::
iwm_newstate(struct ieee80211com *ic, enum ieee80211_state nstate, int arg)
{
    XYLog("%s\n", __FUNCTION__);
    struct _ifnet *ifp = IC2IFP(ic);
    struct iwm_softc *sc = (struct iwm_softc*)ifp->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    struct ieee80211_node *ni = ic->ic_bss;
    
    /*
     * Prevent attemps to transition towards the same state, unless
     * we are scanning in which case a SCAN -> SCAN transition
     * triggers another scan iteration. And AUTH -> AUTH is needed
     * to support band-steering.
     */
    if (sc->ns_nstate == nstate && nstate != IEEE80211_S_SCAN &&
        nstate != IEEE80211_S_AUTH)
        return 0;
    
    if (nstate != IEEE80211_S_RUN)
        ieee80211_beacon_miss_reset(ic);

    if (ic->ic_state == IEEE80211_S_RUN) {
        if (nstate == IEEE80211_S_SCAN) {
             /*
              * During RUN->SCAN we don't call sc_newstate() so
              * we must stop A-MPDU Tx ourselves in this case.
              */
             ieee80211_stop_ampdu_tx(ic, ni, -1);
             ieee80211_ba_del(ni);
         }
        timeout_del(&sc->sc_calib_to);
        that->iwm_del_task(sc, systq, &sc->ba_task);
        that->iwm_del_task(sc, systq, &sc->mac_ctxt_task);
        that->iwm_del_task(sc, systq, &sc->chan_ctxt_task);
    }
    
#ifdef AIRPORT_WCL
    if (nstate == IEEE80211_S_SCAN && ic->ic_state == IEEE80211_S_SCAN &&
        (sc->sc_flags & IWM_FLAG_SCANNING)) {
        if (ic->ic_wcl_join_requested && !ic->ic_wcl_scan_requested) {
            ic->ic_wcl_scan_restart = true;
            return 0;
        }
        if (ieee80211_wcl_queue_foreground_scan(ic))
            return 0;
    }
#endif
    sc->ns_nstate = nstate;
    sc->ns_arg = arg;
    
    that->iwm_add_task(sc, sc->sc_nswq, &sc->newstate_task);
    
    return 0;
}

void ItlIwm::
iwm_endscan(struct iwm_softc *sc)
{
    struct ieee80211com *ic = &sc->sc_ic;

    if ((sc->sc_flags & (IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN)) == 0)
        return;

    iwm_record_diagnostic(sc, "scan-end", __FUNCTION__, __LINE__, 0, (uint32_t)sc->sc_flags,
        ic->ic_bss ? (uint32_t)ic->ic_bss->ni_rssi : 0, ic->ic_bgscan_fail);
    sc->sc_flags &= ~(IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN);
#ifdef AIRPORT_WCL
    const bool joinRestart = ic->ic_wcl_join_requested &&
        !ic->ic_wcl_scan_requested && ic->ic_wcl_scan_restart;
    if (joinRestart || ieee80211_wcl_take_scan_restart(ic)) {
        ic->ic_wcl_scan_restart = false;
        iwm_newstate(ic, IEEE80211_S_SCAN, -1);
        return;
    }
    ic->ic_wcl_scan_restart = false;
    uint64_t nowNs;
    absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
    ic->ic_awdl_scan_end_us = ic->ic_state == IEEE80211_S_SCAN && !sc->sc_awdl_listener_up ?
        nowNs / 1000 : 0;
#endif
    ieee80211_end_scan(&ic->ic_if);
}

/*
 * Aging and idle timeouts for the different possible scenarios
 * in default configuration
 */
static const uint32_t
iwm_sf_full_timeout_def[IWM_SF_NUM_SCENARIO][IWM_SF_NUM_TIMEOUT_TYPES] = {
    {
        htole32(IWM_SF_SINGLE_UNICAST_AGING_TIMER_DEF),
        htole32(IWM_SF_SINGLE_UNICAST_IDLE_TIMER_DEF)
    },
    {
        htole32(IWM_SF_AGG_UNICAST_AGING_TIMER_DEF),
        htole32(IWM_SF_AGG_UNICAST_IDLE_TIMER_DEF)
    },
    {
        htole32(IWM_SF_MCAST_AGING_TIMER_DEF),
        htole32(IWM_SF_MCAST_IDLE_TIMER_DEF)
    },
    {
        htole32(IWM_SF_BA_AGING_TIMER_DEF),
        htole32(IWM_SF_BA_IDLE_TIMER_DEF)
    },
    {
        htole32(IWM_SF_TX_RE_AGING_TIMER_DEF),
        htole32(IWM_SF_TX_RE_IDLE_TIMER_DEF)
    },
};

/*
 * Aging and idle timeouts for the different possible scenarios
 * in single BSS MAC configuration.
 */
static const uint32_t
iwm_sf_full_timeout[IWM_SF_NUM_SCENARIO][IWM_SF_NUM_TIMEOUT_TYPES] = {
    {
        htole32(IWM_SF_SINGLE_UNICAST_AGING_TIMER),
        htole32(IWM_SF_SINGLE_UNICAST_IDLE_TIMER)
    },
    {
        htole32(IWM_SF_AGG_UNICAST_AGING_TIMER),
        htole32(IWM_SF_AGG_UNICAST_IDLE_TIMER)
    },
    {
        htole32(IWM_SF_MCAST_AGING_TIMER),
        htole32(IWM_SF_MCAST_IDLE_TIMER)
    },
    {
        htole32(IWM_SF_BA_AGING_TIMER),
        htole32(IWM_SF_BA_IDLE_TIMER)
    },
    {
        htole32(IWM_SF_TX_RE_AGING_TIMER),
        htole32(IWM_SF_TX_RE_IDLE_TIMER)
    },
};

void ItlIwm::
iwm_fill_sf_command(struct iwm_softc *sc, struct iwm_sf_cfg_cmd *sf_cmd,
                    struct ieee80211_node *ni)
{
    int i, j, watermark;
    
    sf_cmd->watermark[IWM_SF_LONG_DELAY_ON] = htole32(IWM_SF_W_MARK_SCAN);
    
    /*
     * If we are in association flow - check antenna configuration
     * capabilities of the AP station, and choose the watermark accordingly.
     */
    if (ni) {
        if (ni->ni_flags & IEEE80211_NODE_HT) {
            if (ni->ni_rxmcs[1] != 0)
                watermark = IWM_SF_W_MARK_MIMO2;
            else
                watermark = IWM_SF_W_MARK_SISO;
        } else {
            watermark = IWM_SF_W_MARK_LEGACY;
        }
        /* default watermark value for unassociated mode. */
    } else {
        watermark = IWM_SF_W_MARK_MIMO2;
    }
    sf_cmd->watermark[IWM_SF_FULL_ON] = htole32(watermark);
    
    for (i = 0; i < IWM_SF_NUM_SCENARIO; i++) {
        for (j = 0; j < IWM_SF_NUM_TIMEOUT_TYPES; j++) {
            sf_cmd->long_delay_timeouts[i][j] =
            htole32(IWM_SF_LONG_DELAY_AGING_TIMER);
        }
    }
    
    if (ni) {
        memcpy(sf_cmd->full_on_timeouts, iwm_sf_full_timeout,
               sizeof(iwm_sf_full_timeout));
    } else {
        memcpy(sf_cmd->full_on_timeouts, iwm_sf_full_timeout_def,
               sizeof(iwm_sf_full_timeout_def));
    }
    
}

int ItlIwm::
iwm_sf_config(struct iwm_softc *sc, int new_state)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_sf_cfg_cmd sf_cmd = {
        .state = htole32(new_state),
    };
    int err = 0;
    
#if 0    /* only used for models with sdio interface, in iwlwifi */
    if (sc->sc_device_family == IWM_DEVICE_FAMILY_8000)
        sf_cmd.state |= htole32(IWM_SF_CFG_DUMMY_NOTIF_OFF);
#endif
    
    switch (new_state) {
        case IWM_SF_UNINIT:
        case IWM_SF_INIT_OFF:
            iwm_fill_sf_command(sc, &sf_cmd, NULL);
            break;
        case IWM_SF_FULL_ON:
            iwm_fill_sf_command(sc, &sf_cmd, ic->ic_bss);
            break;
        default:
            return EINVAL;
    }
    
    err = iwm_send_cmd_pdu(sc, IWM_REPLY_SF_CFG_CMD, IWM_CMD_ASYNC,
                           sizeof(sf_cmd), &sf_cmd);
    return err;
}

int ItlIwm::
iwm_init_hw(struct iwm_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    const int generation = sc->sc_generation;
    int err, i, ac, qid;
    
    err = iwm_preinit(sc);
    if (err)
        return err;
    
    err = iwm_start_hw(sc);
    if (err) {
        XYLog("%s: could not initialize hardware\n", DEVNAME(sc));
        return err;
    }
    
    err = iwm_run_init_mvm_ucode(sc, 0);
    if (err)
        return err;
    
    /* Should stop and start HW since INIT image just loaded. */
    iwm_stop_device(sc);
    err = iwm_start_hw(sc);
    if (err) {
        XYLog("%s: could not initialize hardware\n", DEVNAME(sc));
        return err;
    }
    
    /* Restart, this time with the regular firmware */
    err = iwm_load_ucode_wait_alive(sc, IWM_UCODE_TYPE_REGULAR);
    if (err) {
        XYLog("%s: could not load firmware\n", DEVNAME(sc));
        goto err;
    }
    
    if (!iwm_nic_lock(sc))
        return EBUSY;
    
    err = iwm_send_tx_ant_cfg(sc, iwm_fw_valid_tx_ant(sc));
    if (err) {
        XYLogF("%s: could not init tx ant config (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }
    
    err = iwm_send_phy_db_data(sc);
    if (err) {
        XYLogF("%s: could not init phy db (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }
    
    err = iwm_send_phy_cfg_cmd(sc);
    if (err) {
        XYLogF("%s: could not send phy config (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }
    
    sc->sc_bt_activity = {};
    sc->sc_bt_primary_mask = 0;
    err = iwm_send_bt_init_conf(sc);
    if (err) {
        XYLogF("%s: could not init bt coex (error %d)\n",
              DEVNAME(sc), err);
        return err;
    }
    
    if (isset(sc->sc_enabled_capa,
              IWM_UCODE_TLV_CAPA_SOC_LATENCY_SUPPORT)) {
        err = iwm_send_soc_conf(sc);
        if (err)
            return err;
    }
    
    if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT)) {
        err = iwm_send_dqa_cmd(sc);
        if (err)
            return err;
    }
    
    /* Add auxiliary station for scanning */
    err = iwm_add_aux_sta(sc);
    if (err) {
        XYLogF("%s: could not add aux station (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }
    
    for (i = 0; i < IWM_NUM_PHY_CTX; i++) {
        /*
         * The channel used here isn't relevant as it's
         * going to be overwritten in the other flows.
         * For now use the first channel we have.
         */
        sc->sc_phyctxt[i].id = i;
        sc->sc_phyctxt[i].channel = &ic->ic_channels[1];
        err = iwm_phy_ctxt_cmd(sc, &sc->sc_phyctxt[i], 1, 1,
                               IWM_FW_CTXT_ACTION_ADD, 0);
        if (err) {
            XYLogF("%s: could not add phy context %d (error %d)\n",
                  DEVNAME(sc), i, err);
            goto err;
        }
    }
    
    /* Initialize tx backoffs to the minimum. */
    if (sc->sc_device_family == IWM_DEVICE_FAMILY_7000)
        iwm_tt_tx_backoff(sc, 0);
    
    
    err = iwm_config_ltr(sc);
    if (err) {
        XYLogF("%s: PCIe LTR configuration failed (error %d)\n",
              DEVNAME(sc), err);
    }
    
    if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_CT_KILL_BY_FW)) {
        err = iwm_send_temp_report_ths_cmd(sc);
        if (err)
            goto err;
    }
    
    err = iwm_power_update_device(sc);
    if (err) {
        XYLogF("%s: could not send power command (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }
    
    if (sc->sc_mcc_fixed) {
        const bool legacyChannels = sc->sc_device_family == IWM_DEVICE_FAMILY_7000;
        iwm_init_channel_map(sc, sc->sc_nvm.channel_flags,
            legacyChannels ? iwm_nvm_channels : iwm_nvm_channels_8000,
            legacyChannels ? nitems(iwm_nvm_channels) : nitems(iwm_nvm_channels_8000));
        ieee80211_channel_init(IC2IFP(ic));
        ieee80211_setmode(ic, IEEE80211_MODE_AUTO);
        memcpy(sc->sc_fw_mcc, "ZZ", sizeof(sc->sc_fw_mcc));
        sc->sc_fw_mcc_int = htole16(0x5a5a);
        sc->sc_mcc_fixed = false;
    }

    {
        const auto tables = ItlLari::read(sc->sc_pcitag);
        // Intel backported geographic SAR to the 7260/7265 and 7265D.
        // The 8000 series has incomplete support even when the command is listed.
        const bool ack = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_TX_POWER_ACK);
        const bool geo = sc->sc_device_family == IWM_DEVICE_FAMILY_9000 ||
            (sc->sc_device_family == IWM_DEVICE_FAMILY_7000 &&
                (ack ? (sc->sc_hw_rev & IWM_CSR_HW_REV_TYPE_MSK) == IWM_CSR_HW_REV_TYPE_7265D :
                    sc->sc_hw_rev != IWM_CSR_HW_REV_TYPE_3160));
        unsigned chainVersion = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_REDUCE_TX_POWER) ?
            5 : ack ? 4 : 3;
        unsigned geoVersion = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_SAR_TABLE_VER) ? 2 : 1;
        err = ItlLari::configurePower(tables.power, chainVersion, geo ? geoVersion : 0,
            [&](bool geographic, const void *buffer, uint16_t length) {
                const int ret = iwm_send_cmd_pdu(sc, geographic ?
                    IWM_WIDE_ID(IWM_PHY_OPS_GROUP, IWM_PER_CHAIN_LIMIT_OFFSET_CMD) :
                    IWM_REDUCE_TX_POWER_CMD, 0, length, buffer);
                return generation == sc->sc_generation ? ret : ENXIO;
            });
        if (generation != sc->sc_generation)
            return ENXIO;
        sc->sc_pcitag->setProperty("AirportItlwm-SarError", err, 32);
        if (err)
            goto err;
        if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_LAR_SUPPORT) &&
            isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_CHINA_22_REG_SUPPORT)) {
            // AC 9000 API 46 uses LARI v1 and omits its command version from TLV 48.
            uint32_t config = htole32(tables.config(sc->sc_device_family == IWM_DEVICE_FAMILY_9000, true));
            const int lariError = config ? iwm_send_cmd_pdu(sc,
                IWM_WIDE_ID(IWM_REGULATORY_AND_NVM_GROUP, IWM_LARI_CONFIG_CHANGE),
                0, sizeof(config), &config) : 0;
            if (generation != sc->sc_generation)
                return ENXIO;
            sc->sc_pcitag->setProperty("AirportItlwm-LariError", lariError, 32);
        }
    }
    if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_LAR_SUPPORT)) {
        err = iwm_send_update_mcc_cmd(sc, "ZZ");
        if (err) {
            XYLogF("%s: could not init LAR (error %d)\n",
                  DEVNAME(sc), err);
            goto err;
        }
        char overrideMcc[3];
        if (itlReadCountryOverride(overrideMcc)) {
            err = iwm_send_update_mcc_cmd(sc, overrideMcc, true);
            if (generation != sc->sc_generation) {
                err = ENXIO;
                goto err;
            }
            if (err) {
                XYLogF("%s: firmware did not accept itlwm_cc=%s (error %d)\n",
                    DEVNAME(sc), overrideMcc, err);
            }
        }
    }
    
    if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_UMAC_SCAN)) {
        err = iwm_config_umac_scan(sc);
        if (err) {
            XYLogF("%s: could not configure scan (error %d)\n",
                  DEVNAME(sc), err);
            goto err;
        }
    }
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        if (isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT))
            qid = IWM_DQA_INJECT_MONITOR_QUEUE;
        else
            qid = IWM_AUX_QUEUE;
        err = iwm_enable_txq(sc, IWM_MONITOR_STA_ID, qid,
                             iwm_ac_to_tx_fifo[EDCA_AC_BE], 0, IWM_MAX_TID_COUNT, 0);
        if (err) {
            XYLog("%s: could not enable monitor inject Tx queue "
                  "(error %d)\n", DEVNAME(sc), err);
            goto err;
        }
    } else {
        for (ac = 0; ac < EDCA_NUM_AC; ac++) {
            if (isset(sc->sc_enabled_capa,
                      IWM_UCODE_TLV_CAPA_DQA_SUPPORT))
                qid = ac + IWM_DQA_MIN_MGMT_QUEUE;
            else
                qid = ac;
            err = iwm_enable_txq(sc, IWM_STATION_ID, qid,
                                 iwm_ac_to_tx_fifo[ac], 0, IWM_TID_NON_QOS, 0);
            if (err) {
                XYLog("%s: could not enable Tx queue %d "
                      "(error %d)\n", DEVNAME(sc), ac, err);
                goto err;
            }
        }
    }
    
    err = iwm_disable_beacon_filter(sc);
    if (err) {
        XYLogF("%s: could not disable beacon filter (error %d)\n",
              DEVNAME(sc), err);
        goto err;
    }
    
err:
    if (generation == sc->sc_generation)
        iwm_nic_unlock(sc);
    return err;
}

int ItlIwm::
iwm_init(struct _ifnet *ifp)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc*)ifp->if_softc;
    struct ieee80211com *ic = &sc->sc_ic;
    int err, generation;
    
    //    rw_assert_wrlock(&sc->ioctl_rwl);
    sc->agg_tid_disable = 0xffff;
    sc->agg_queue_mask = 0;
    memset(sc->sc_tx_ba, 0, sizeof(sc->sc_tx_ba));
    
    generation = ++sc->sc_generation;
    
    KASSERT(sc->task_refs.refs == 0, "sc->task_refs.refs == 0");
    //        refcnt_init(&sc->task_refs);
    
#ifdef AIRPORT_WCL
    if (ic->ic_event_handler)
        ic->ic_event_handler(ic, IEEE80211_EVT_DRIVER_RESET_BEGIN, NULL);
#endif
    err = iwm_init_hw(sc);
    if (generation != sc->sc_generation)
        return ECANCELED;
    if (err || !(ifp->if_flags & IFF_UP)) {
        iwm_stop_device(sc);
        return err ? err : ECANCELED;
    }
    
    if (sc->sc_nvm.sku_cap_11n_enable)
        iwm_setup_ht_rates(sc);
    
    if (sc->sc_nvm.sku_cap_11ac_enable)
        iwm_setup_vht_rates(sc);
    
    ifq_clr_oactive(&ifp->if_snd);
    ifq_flush(&ifp->if_snd);
    ifp->if_flags |= IFF_RUNNING;
    
    if (ic->ic_opmode == IEEE80211_M_MONITOR) {
        ic->ic_bss->ni_chan = ic->ic_ibss_chan;
        ieee80211_new_state(ic, IEEE80211_S_RUN, -1);
        return 0;
    }
    
    ieee80211_begin_scan(ifp);
    
    /*
     * ieee80211_begin_scan() ends up scheduling iwm_newstate_task().
     * Wait until the transition to SCAN state has completed.
     */
    while (ic->ic_state != IEEE80211_S_SCAN) {
        err = tsleep_nsec(&ic->ic_state, PCATCH, "iwminit",
                          SEC_TO_NSEC(1));
        if (generation != sc->sc_generation)
            return ENXIO;
        if (err) {
            IWM_DIAG(sc, "init-wait-failed", err, 0);
            iwm_stop(ifp);
            return err;
        }
    }
#ifdef AIRPORT_WCL
    if (ic->ic_event_handler)
        ic->ic_event_handler(ic, IEEE80211_EVT_DRIVER_READY, NULL);
#endif
    
    return 0;
}

IOReturn ItlIwm::
_iwm_start_task(OSObject *target, void *arg0, void *arg1, void *arg2, void *arg3)
{
    struct _ifnet *ifp = (struct _ifnet *)arg0;
    struct iwm_softc *sc = (struct iwm_softc*)ifp->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni;
    struct ether_header *eh;
    mbuf_t m;
    int ac = EDCA_AC_BE; /* XXX */
    
    if (!(ifp->if_flags & IFF_RUNNING) || ifq_is_oactive(&ifp->if_snd) ||
        (sc->sc_flags & IWM_FLAG_SHUTDOWN) ||
        (ic->ic_state == IEEE80211_S_RUN && sc->ns_nstate != IEEE80211_S_RUN)) {
        return kIOReturnOutputDropped;
    }
    
    for (;;) {
        /* need to send management frames even if we're not RUNning */
        m = mq_dequeue(&ic->ic_mgtq);
        if (m) {
            ni = (struct ieee80211_node *)mbuf_pkthdr_rcvif(m);
            goto sendit;
        }

        /* why isn't this done per-queue? */
        if (sc->qfullmsk != 0) {
            ifq_set_oactive(&ifp->if_snd);
            break;
        }
        
        if (
#ifndef AIRPORT
            ic->ic_state != IEEE80211_S_RUN ||
#endif
            (ic->ic_xflags & IEEE80211_F_TX_MGMT_ONLY))
            break;
        
        m = ifq_dequeue(&ifp->if_snd);
        if (!m) {
            break;
        }
        if (mbuf_len(m) < sizeof (*eh) &&
            mbuf_pullup(&m, sizeof (*eh)) != 0) {
            XYLogE("%s %d OUTPUT_ERROR\n", __FUNCTION__, __LINE__);
            ifp->netStat->outputErrors++;
            continue;
        }
#if NBPFILTER > 0
        if (ifp->if_bpf != NULL)
            bpf_mtap(ifp->if_bpf, m, BPF_DIRECTION_OUT);
#endif
        if ((m = ieee80211_encap(ifp, m, &ni)) == NULL) {
            XYLogE("%s %d ieee80211_encap OUTPUT_ERROR\n", __FUNCTION__, __LINE__);
            ifp->netStat->outputErrors++;
            continue;
        }
//        XYLog("%s if_snd->send\n", __FUNCTION__);
        
    sendit:
#if NBPFILTER > 0
        if (ic->ic_rawbpf != NULL)
            bpf_mtap(ic->ic_rawbpf, m, BPF_DIRECTION_OUT);
#endif
        const uint64_t m4 = ieee80211_m4_tx_cookie(m);
        if (that->iwm_tx(sc, m, ni, ac) != 0) {
            ieee80211_m4_tx_drop(ic, ni, m4);
            XYLogE("%s %d iwm_tx OUTPUT_ERROR\n", __FUNCTION__, __LINE__);
            ieee80211_release_node(ic, ni);
            ifp->netStat->outputErrors++;
            continue;
        }
        ifp->netStat->outputPackets++;
        
        if (ifp->if_flags & IFF_UP)
            ifp->if_timer = 1;
    }
    
    return kIOReturnSuccess;
}

void ItlIwm::
iwm_start(struct _ifnet *ifp)
{
    struct iwm_softc *sc = (struct iwm_softc*)ifp->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
//        if (that->outputThreadSignal) {
//            semaphore_signal(that->outputThreadSignal);
//        }
    that->getMainCommandGate()->runAction(_iwm_start_task, &that->com.sc_ic.ic_ac.ac_if);
//    _iwm_start_task(that, &that->com.sc_ic.ic_ac.ac_if, NULL, NULL, NULL);
}

void ItlIwm::
iwm_stop(struct _ifnet *ifp)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc*)ifp->if_softc;
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    int i, s = splnet();
    
    //    rw_assert_wrlock(&sc->ioctl_rwl);
    
    IWM_DIAG(sc, "device-stop", 0, (uint32_t)ifp->if_flags);
    sc->sc_flags |= IWM_FLAG_SHUTDOWN; /* Disallow new tasks. */
    timeout_del(&sc->sc_ftm_timer);
    sc->sc_ftm.poisoned = true;
    sc->sc_ftm.finish(ItlFtm::End::Restart);
    sc->sc_ftm = {};

    /* Cancel scheduled tasks and let any stale tasks finish up. */
    task_del(systq, &sc->init_task);
    if (sc->sc_restart_to)
        timeout_del(&sc->sc_restart_to);
    sc->sc_restart_deferred = false;
    iwm_del_task(sc, sc->sc_nswq, &sc->newstate_task);
    iwm_del_task(sc, systq, &sc->ba_task);
    iwm_del_task(sc, systq, &sc->sc_awdl_ba_task);
    iwm_del_task(sc, sc->sc_nswq, &sc->sc_awdl_stop_task);
    iwm_del_task(sc, sc->sc_nswq, &sc->sc_scan_abort_task);
    sc->sc_awdl_stopping = false;
    sc->sc_awdl_setting_up = false;
    sc->sc_newstate_pending = 0;
    iwm_del_task(sc, systq, &sc->mac_ctxt_task);
    iwm_del_task(sc, systq, &sc->chan_ctxt_task);
    //    KASSERT(sc->task_refs.refs >= 1, "sc->task_refs.refs >= 1");
    //    refcnt_finalize(&sc->task_refs, "iwmstop");
    
    iwm_stop_device(sc);
    if (sc->sc_sap.stack || sc->sc_sap.active)
        iwm_sap_reset_soft_state(sc, true);
    iwm_awdl_listener_reset(sc);
    iwm_awdl_clear_keys(sc);
    sc->sc_awdl_listener_tries = 0;
    if (sc->sc_awdl_node) {
        ::free(sc->sc_awdl_node);
        sc->sc_awdl_node = NULL;
        sc->sc_awdl_peer_valid = 0;
        sc->sc_awdl_peer_mimo2 = false;
        sc->sc_awdl_vht = {};
        memset(sc->sc_awdl_peer_addr, 0, sizeof(sc->sc_awdl_peer_addr));
    }
    
    /* Reset soft state. */
    
    sc->sc_generation++;
    for (i = 0; i < nitems(sc->sc_cmd_resp_pkt); i++) {
        ::free(sc->sc_cmd_resp_pkt[i]);
        sc->sc_cmd_resp_pkt[i] = NULL;
        sc->sc_cmd_resp_len[i] = 0;
    }
    ifp->if_flags &= ~IFF_RUNNING;
    __atomic_store_n(&ic->ic_awdl_priority, false, __ATOMIC_RELEASE);
#ifdef AIRPORT_WCL
    // Firmware scan was cancelled by stop_device; no completion will clear these.
    // Clear software busy state before advertising the stop or starting a new scan.
    ic->ic_flags &= ~(IEEE80211_F_BGSCAN | IEEE80211_F_ASCAN);
    ic->ic_wcl_scan_requested = false;
    ic->ic_wcl_scan_active = ic->ic_wcl_scan_restart = false;
    ic->ic_wcl_scan_ssid_length = 0;
    if (ic->ic_event_handler)
        ic->ic_event_handler(ic, IEEE80211_EVT_DRIVER_STOPPED, NULL);
#else
    if (ic->ic_wfd_source && ic->ic_wcl_scan_requested) {
        ic->ic_flags &= ~IEEE80211_F_BGSCAN;
        ic->ic_wcl_scan_requested = false;
        ic->ic_wcl_scan_ssid_length = 0;
    }
#endif
    ifq_flush(&ifp->if_snd);
    ifq_clr_oactive(&ifp->if_snd);
    
    in->in_phyctxt = NULL;
    in->in_ni.ni_chw = IEEE80211_CHAN_WIDTH_20_NOHT;
    IEEE80211_ADDR_COPY(in->in_macaddr, etheranyaddr);
    
    sc->sc_flags &= ~(IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN);
    sc->sc_flags &= ~IWM_FLAG_MAC_ACTIVE;
    sc->sc_flags &= ~IWM_FLAG_BINDING_ACTIVE;
    sc->sc_flags &= ~IWM_FLAG_STA_ACTIVE;
    sc->sc_flags &= ~IWM_FLAG_TE_ACTIVE;
    sc->sc_flags &= ~IWM_FLAG_HW_ERR;

    sc->sc_rx_ba_sessions = 0;
    sc->ba_rx.start_tidmask = 0;
    sc->ba_rx.stop_tidmask = 0;
    sc->agg_tid_disable = 0xffff;
    sc->agg_queue_mask = 0;
    for (i = 0; i < nitems(sc->sc_tx_ba); i++)
        sc->sc_tx_ba[i].wn = NULL;
    sc->ba_tx.start_tidmask = 0;
    sc->ba_tx.stop_tidmask = 0;
    
    sc->sc_newstate(ic, IEEE80211_S_INIT, -1);
    sc->ns_nstate = IEEE80211_S_INIT;
    
    timeout_del(&sc->sc_calib_to); /* XXX refcount? */
    for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        iwm_clear_reorder_buffer(sc, rxba);
    }
    iwm_led_blink_stop(sc);
    memset(sc->sc_tx_timer, 0, sizeof(sc->sc_tx_timer));
    ifp->if_timer = 0;
    sc->sc_flags &= ~IWM_FLAG_SHUTDOWN;
    
    splx(s);
}

void ItlIwm::
iwm_watchdog(struct _ifnet *ifp)
{
    struct iwm_softc *sc = (struct iwm_softc *)ifp->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    int i;
    
    ifp->if_timer = 0;

    /*
     * We maintain a separate timer for each Tx queue because
     * Tx aggregation queues can get "stuck" while other queues
     * keep working. The Linux driver uses a similar workaround.
     */
    for (i = 0; i < nitems(sc->sc_tx_timer); i++) {
        if (sc->sc_tx_timer[i] > 0) {
            if (--sc->sc_tx_timer[i] == 0) {
                XYLogE("%s: device timeout\n", DEVNAME(sc));
#ifdef IWM_DEBUG
                that->iwm_nic_error(sc);
#endif
                if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0) {
                    IWM_RESTART(sc, "tx-timeout", 0, i);
                }
                XYLogE("%s %d OUTPUT_ERROR\n", __FUNCTION__, __LINE__);
                ifp->netStat->outputErrors++;
                return;
            }
            ifp->if_timer = 1;
        }
    }
    
    ieee80211_watchdog(ifp);
    if (sc->sc_sap.active && sc->sc_sap.stack)
        ieee80211_watchdog(&sc->sc_sap.stack->ic_if);
}

int ItlIwm::
iwm_ioctl(struct _ifnet *ifp, u_long cmd, caddr_t data)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)ifp->if_softc;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    int s, err = 0, generation = sc->sc_generation;
    
    /*
     * Prevent processes from entering this function while another
     * process is tsleep'ing in it.
     */
    //    err = rw_enter(&sc->ioctl_rwl, RW_WRITE | RW_INTR);
    if (err == 0 && generation != sc->sc_generation) {
        //        rw_exit(&sc->ioctl_rwl);
        return ENXIO;
    }
    if (err)
        return err;
    s = splnet();
    
    switch (cmd) {
        case SIOCSIFADDR:
            ifp->if_flags |= IFF_UP;
            /* FALLTHROUGH */
        case SIOCSIFFLAGS:
            if (ifp->if_flags & IFF_UP) {
                if (!(ifp->if_flags & IFF_RUNNING)) {
                    err = that->iwm_init(ifp);
                }
            } else {
                if (ifp->if_flags & IFF_RUNNING) {
                    IWM_DIAG(sc, "ioctl-stop", 0, uint32_t(cmd));
                    that->iwm_stop(ifp);
                }
            }
            break;
            
        default:
            err = ieee80211_ioctl(ifp, cmd, data);
    }
    
    if (err == ENETRESET) {
        err = 0;
        if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) ==
            (IFF_UP | IFF_RUNNING)) {
            IWM_DIAG(sc, "ioctl-reset", 0, uint32_t(cmd));
            that->iwm_stop(ifp);
            err = that->iwm_init(ifp);
        }
    }
    
    splx(s);
    //    rw_exit(&sc->ioctl_rwl);
    
    return err;
}

#ifdef IWM_DEBUG
/*
 * Note: This structure is read from the device with IO accesses,
 * and the reading already does the endian conversion. As it is
 * read with uint32_t-sized accesses, any members with a different size
 * need to be ordered correctly though!
 */
struct iwm_error_event_table {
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
struct iwm_umac_error_event_table {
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

void ItlIwm::
iwm_nic_umac_error(struct iwm_softc *sc)
{
    struct iwm_umac_error_event_table table;
    uint32_t base;
    
    base = sc->sc_uc.uc_umac_error_event_table;
    
    if (base < 0x800000) {
        XYLogE("%s: Invalid error log pointer 0x%08x\n",
              DEVNAME(sc), base);
        return;
    }
    
    if (iwm_read_mem(sc, base, &table, sizeof(table)/sizeof(uint32_t))) {
        XYLogE("%s: reading errlog failed\n", DEVNAME(sc));
        return;
    }
    
    if (ERROR_START_OFFSET <= table.valid * ERROR_ELEM_SIZE) {
        XYLogE("%s: Start UMAC Error Log Dump:\n", DEVNAME(sc));
        XYLogE("%s: Status: 0x%x, count: %d\n", DEVNAME(sc),
              sc->sc_flags, table.valid);
    }
    
    XYLogE("%s: 0x%08X | %s\n", DEVNAME(sc), table.error_id,
          iwm_desc_lookup(table.error_id));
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
}

#define IWM_FW_SYSASSERT_CPU_MASK 0xf0000000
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

const char *ItlIwm::
iwm_desc_lookup(uint32_t num)
{
    int i;
    
    for (i = 0; i < nitems(advanced_lookup) - 1; i++)
        if (advanced_lookup[i].num ==
            (num & ~IWM_FW_SYSASSERT_CPU_MASK))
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
void ItlIwm::
iwm_nic_error(struct iwm_softc *sc)
{
    struct iwm_error_event_table table;
    uint32_t base;
    
    XYLogE("%s: dumping device error log\n", DEVNAME(sc));
    base = sc->sc_uc.uc_error_event_table;
    if (base < 0x800000) {
        XYLogE("%s: Invalid error log pointer 0x%08x\n",
              DEVNAME(sc), base);
        return;
    }
    
    if (iwm_read_mem(sc, base, &table, sizeof(table)/sizeof(uint32_t))) {
        XYLogE("%s: reading errlog failed\n", DEVNAME(sc));
        return;
    }
    
    if (!table.valid) {
        XYLogE("%s: errlog not found, skipping\n", DEVNAME(sc));
        return;
    }
    
    if (ERROR_START_OFFSET <= table.valid * ERROR_ELEM_SIZE) {
        XYLogE("%s: Start Error Log Dump:\n", DEVNAME(sc));
        XYLogE("%s: Status: 0x%x, count: %d\n", DEVNAME(sc),
              sc->sc_flags, table.valid);
    }
    
    XYLogE("%s: 0x%08X | %-28s\n", DEVNAME(sc), table.error_id,
          iwm_desc_lookup(table.error_id));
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
    
    if (sc->sc_uc.uc_umac_error_event_table)
        iwm_nic_umac_error(sc);
}
#endif

#define ADVANCE_RXQ(sc) (sc->rxq.cur = (sc->rxq.cur + 1) % count);

void ItlIwm::
iwm_notif_intr(struct iwm_softc *sc)
{
    struct mbuf_list ml = MBUF_LIST_INITIALIZER();
    uint32_t wreg;
    uint16_t hw;
    int count;
    
    //        bus_dmamap_sync(sc->sc_dmat, sc->rxq.stat_dma.map,
    //            0, sc->rxq.stat_dma.size, BUS_DMASYNC_POSTREAD);
    
    if (sc->sc_mqrx_supported) {
        count = IWM_RX_MQ_RING_COUNT;
        wreg = IWM_RFH_Q0_FRBDCB_WIDX_TRG;
    } else {
        count = IWM_RX_RING_COUNT;
        wreg = IWM_FH_RSCSR_CHNL0_WPTR;
    }
    
    hw = le16toh(sc->rxq.stat->closed_rb_num) & 0xfff;
    hw &= (count - 1);
    while (sc->rxq.cur != hw) {
        struct iwm_rx_data *data = &sc->rxq.data[sc->rxq.cur];
        iwm_rx_pkt(sc, data, &ml);
        ADVANCE_RXQ(sc);
    }
    if_input(&sc->sc_ic.ic_if, &ml);
    /*
     * Tell the firmware what we have processed.
     * Seems like the hardware gets upset unless we align the write by 8??
     */
    hw = (hw == 0) ? count - 1 : hw - 1;
    IWM_WRITE(sc, wreg, hw & ~7);
}

int ItlIwm::
iwm_intr(OSObject *arg, IOInterruptEventSource* sender, int count)
{
    ItlIwm *that = (ItlIwm*)arg;
    struct iwm_softc *sc = &that->com;
    int handled = 0;
    int rv = 0;
    uint32_t r1, r2;
    
    if (sc->sc_flags & IWM_FLAG_USE_ICT) {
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
            sc->ict_cur = (sc->ict_cur+1) % IWM_ICT_COUNT;
            tmp = htole32(ict[sc->ict_cur]);
        }
        
        /* this is where the fun begins.  don't ask */
        if (r1 == 0xffffffff)
            r1 = 0;
        
        /*
         * Workaround for hardware bug where bits are falsely cleared
         * when using interrupt coalescing.  Bit 15 should be set if
         * bits 18 and 19 are set.
         */
        if (r1 & 0xc0000)
            r1 |= 0x8000;
        
        r1 = (0xff & r1) | ((0xff00 & r1) << 16);
    } else {
        r1 = IWM_READ(sc, IWM_CSR_INT);
        r2 = IWM_READ(sc, IWM_CSR_FH_INT_STATUS);
    }
    if (r1 == 0 && r2 == 0) {
        goto out_ena;
    }
    if (r1 == 0xffffffff || (r1 & 0xfffffff0) == 0xa5a5a5a0)
        goto out;
    
    IWM_WRITE(sc, IWM_CSR_INT, r1 | ~sc->sc_intmask);
    
    /* ignored */
    handled |= (r1 & (IWM_CSR_INT_BIT_ALIVE /*| IWM_CSR_INT_BIT_SCD*/));
    
    if (r1 & IWM_CSR_INT_BIT_RF_KILL) {
        handled |= IWM_CSR_INT_BIT_RF_KILL;
        XYLog("%s RF_KILL has been toggled\n", __FUNCTION__);
        that->iwm_check_rfkill(sc);
        IWM_RESTART(sc, "rfkill", 0, r1);
        rv = 1;
        goto out_ena;
    }
    
    if (r1 & IWM_CSR_INT_BIT_SW_ERR) {
#ifdef IWM_DEBUG
        int i;
        
        that->iwm_nic_error(sc);
        
        /* Dump driver status (TX and RX rings) while we're here. */
        XYLog("driver status:\n");
        for (i = 0; i < IWM_MAX_QUEUES; i++) {
            struct iwm_tx_ring *ring = &sc->txq[i];
            XYLog("  tx ring %2d: qid=%-2d cur=%-3d "
                  "queued=%-3d\n",
                  i, ring->qid, ring->cur, ring->queued);
        }
        XYLog("  rx ring: cur=%d\n", sc->rxq.cur);
        XYLog("  802.11 state %s\n",
              ieee80211_state_name[sc->sc_ic.ic_state]);
#endif
        
        XYLogE("%s: fatal firmware error\n", DEVNAME(sc));
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0)
            IWM_RESTART(sc, "fw-error", 0, r1);
        rv = 1;
        goto out;
        
    }
    
    if (r1 & IWM_CSR_INT_BIT_HW_ERR) {
        handled |= IWM_CSR_INT_BIT_HW_ERR;
        XYLogE("%s: hardware error, stopping device \n", DEVNAME(sc));
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0) {
            sc->sc_flags |= IWM_FLAG_HW_ERR;
            IWM_RESTART(sc, "hw-error", 0, r1);
        }
        rv = 1;
        goto out;
    }
    
    /* firmware chunk loaded */
    if (r1 & IWM_CSR_INT_BIT_FH_TX) {
        IWM_WRITE(sc, IWM_CSR_FH_INT_STATUS, IWM_CSR_FH_INT_TX_MASK);
        handled |= IWM_CSR_INT_BIT_FH_TX;
        
        sc->sc_fw_chunk_done = 1;
        that->wakeupOn(&sc->sc_fw);
    }
    
    if (r1 & (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_SW_RX |
              IWM_CSR_INT_BIT_RX_PERIODIC)) {
        if (r1 & (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_SW_RX)) {
            handled |= (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_SW_RX);
            IWM_WRITE(sc, IWM_CSR_FH_INT_STATUS, IWM_CSR_FH_INT_RX_MASK);
        }
        if (r1 & IWM_CSR_INT_BIT_RX_PERIODIC) {
            handled |= IWM_CSR_INT_BIT_RX_PERIODIC;
            IWM_WRITE(sc, IWM_CSR_INT, IWM_CSR_INT_BIT_RX_PERIODIC);
        }
        
        /* Disable periodic interrupt; we use it as just a one-shot. */
        IWM_WRITE_1(sc, IWM_CSR_INT_PERIODIC_REG, IWM_CSR_INT_PERIODIC_DIS);
        
        /*
         * Enable periodic interrupt in 8 msec only if we received
         * real RX interrupt (instead of just periodic int), to catch
         * any dangling Rx interrupt.  If it was just the periodic
         * interrupt, there was no dangling Rx activity, and no need
         * to extend the periodic interrupt; one-shot is enough.
         */
        if (r1 & (IWM_CSR_INT_BIT_FH_RX | IWM_CSR_INT_BIT_SW_RX))
            IWM_WRITE_1(sc, IWM_CSR_INT_PERIODIC_REG,
                        IWM_CSR_INT_PERIODIC_ENA);
        
        that->iwm_notif_intr(sc);
    }
    
    rv = 1;
    
out_ena:
    that->iwm_restore_interrupts(sc);
out:
    return rv;
}

int ItlIwm::
iwm_intr_msix(OSObject *object, IOInterruptEventSource* sender, int count)
{
    ItlIwm *that = (ItlIwm*)object;
    struct iwm_softc *sc = &that->com;
    uint32_t inta_fh, inta_hw;
    int vector = 0;
    
    inta_fh = IWM_READ(sc, IWM_CSR_MSIX_FH_INT_CAUSES_AD);
    inta_hw = IWM_READ(sc, IWM_CSR_MSIX_HW_INT_CAUSES_AD);
    IWM_WRITE(sc, IWM_CSR_MSIX_FH_INT_CAUSES_AD, inta_fh);
    IWM_WRITE(sc, IWM_CSR_MSIX_HW_INT_CAUSES_AD, inta_hw);
    inta_fh &= sc->sc_fh_mask;
    inta_hw &= sc->sc_hw_mask;
    
    if (inta_fh & IWM_MSIX_FH_INT_CAUSES_Q0 ||
        inta_fh & IWM_MSIX_FH_INT_CAUSES_Q1) {
        that->iwm_notif_intr(sc);
    }
    
    /* firmware chunk loaded */
    if (inta_fh & IWM_MSIX_FH_INT_CAUSES_D2S_CH0_NUM) {
        sc->sc_fw_chunk_done = 1;
        that->wakeupOn(&sc->sc_fw);
    }
    
    if ((inta_fh & IWM_MSIX_FH_INT_CAUSES_FH_ERR) ||
        (inta_hw & IWM_MSIX_HW_INT_CAUSES_REG_SW_ERR) ||
        (inta_hw & IWM_MSIX_HW_INT_CAUSES_REG_SW_ERR_V2)) {
#ifdef IWM_DEBUG
        int i;
        
        that->iwm_nic_error(sc);
        
        /* Dump driver status (TX and RX rings) while we're here. */
        XYLog("driver status:\n");
        for (i = 0; i < IWM_MAX_QUEUES; i++) {
            struct iwm_tx_ring *ring = &sc->txq[i];
            XYLog("  tx ring %2d: qid=%-2d cur=%-3d "
                  "queued=%-3d\n",
                  i, ring->qid, ring->cur, ring->queued);
        }
        XYLog("  rx ring: cur=%d\n", sc->rxq.cur);
        XYLog("  802.11 state %s\n",
              ieee80211_state_name[sc->sc_ic.ic_state]);
#endif
        
        XYLogE("%s: fatal firmware error\n", DEVNAME(sc));
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0)
            IWM_RESTART(sc, "fw-error", 0, inta_hw);
        return 1;
    }
    
    if (inta_hw & IWM_MSIX_HW_INT_CAUSES_REG_RF_KILL) {
        that->iwm_check_rfkill(sc);
        IWM_RESTART(sc, "rfkill", 0, inta_hw);
    }
    
    if (inta_hw & IWM_MSIX_HW_INT_CAUSES_REG_HW_ERR) {
        XYLogE("%s: hardware error, stopping device \n", DEVNAME(sc));
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0) {
            sc->sc_flags |= IWM_FLAG_HW_ERR;
            IWM_RESTART(sc, "hw-error", 0, inta_hw);
        }
        return 1;
    }
    
    /*
     * Before sending the interrupt the HW disables it to prevent
     * a nested interrupt. This is done by writing 1 to the corresponding
     * bit in the mask register. After handling the interrupt, it should be
     * re-enabled by clearing this bit. This register is defined as
     * write 1 clear (W1C) register, meaning that it's being clear
     * by writing 1 to the bit.
     */
    IWM_WRITE(sc, IWM_CSR_MSIX_AUTOMASK_ST_AD, 1 << vector);
    return 1;
}

typedef void *iwm_match_t;

#define PCI_VENDOR_INTEL 0x8086
#define    PCI_PRODUCT_INTEL_WL_7260_1    0x08b1        /* Dual Band Wireless AC 7260 */
#define    PCI_PRODUCT_INTEL_WL_7260_2    0x08b2        /* Dual Band Wireless AC 7260 */
#define    PCI_PRODUCT_INTEL_WL_3160_1    0x08b3        /* Dual Band Wireless AC 3160 */
#define    PCI_PRODUCT_INTEL_WL_3160_2    0x08b4        /* Dual Band Wireless AC 3160 */
#define    PCI_PRODUCT_INTEL_WL_7265_1    0x095a        /* Dual Band Wireless AC 7265 */
#define    PCI_PRODUCT_INTEL_WL_7265_2    0x095b        /* Dual Band Wireless AC 7265 */
#define    PCI_PRODUCT_INTEL_WL_3165_1    0x3165        /* Dual Band Wireless AC 3165 */
#define    PCI_PRODUCT_INTEL_WL_3165_2    0x3166        /* Dual Band Wireless AC 3165 */
#define    PCI_PRODUCT_INTEL_WL_8260_1    0x24f3        /* Dual Band Wireless AC 8260 */
#define    PCI_PRODUCT_INTEL_WL_8260_2    0x24f4        /* Dual Band Wireless AC 8260 */
#define    PCI_PRODUCT_INTEL_WL_4165_1    0x24f5        /* Dual Band Wireless AC 4165 */
#define    PCI_PRODUCT_INTEL_WL_4165_2    0x24f6        /* Dual Band Wireless AC 4165 */
#define    PCI_PRODUCT_INTEL_WL_3168_1    0x24fb        /* Dual Band Wireless-AC 3168 */
#define    PCI_PRODUCT_INTEL_WL_8265_1    0x24fd        /* Dual Band Wireless-AC 8265 */
#define    PCI_PRODUCT_INTEL_WL_9260_1    0x2526
#define    PCI_PRODUCT_INTEL_WL_9560_1    0x9df0        /* Dual Band Wireless AC 9560 */
#define    PCI_PRODUCT_INTEL_WL_9560_2    0xa370        /* Dual Band Wireless AC 9560 */
#define    PCI_PRODUCT_INTEL_WL_9560_3    0x31DC        /* Dual Band Wireless AC 9560 */
#define    PCI_PRODUCT_INTEL_WL_9560_4    0x30DC        /* Dual Band Wireless AC 9560 */
#define    PCI_PRODUCT_INTEL_WL_9260_2    0x271C        /* Dual Band Wireless AC 9260-1 */
#define    PCI_PRODUCT_INTEL_WL_9162      0x271B        /* Dual Band Wireless AC 9162 */
#define    PCI_PRODUCT_INTEL_WL_9462_1    0x42a4        /* Dual Band Wireless AC 9462 */
#define    PCI_PRODUCT_INTEL_WL_9462_2    0x00a0        /* Dual Band Wireless AC 9462 */
#define    PCI_PRODUCT_INTEL_WL_9462_3    0x00a4        /* Dual Band Wireless AC 9462 */
#define    PCI_PRODUCT_INTEL_WL_9462_4    0x02a0        /* Dual Band Wireless AC 9462 */
//#define    PCI_PRODUCT_INTEL_WL_9462_5    0x02a4        /* Dual Band Wireless AC 9462 */
#define    PCI_PRODUCT_INTEL_WL_9462_6    0x40a4        /* Dual Band Wireless AC 9462 */
#define    PCI_PRODUCT_INTEL_WL_9461_1    0x0060        /* Dual Band Wireless AC 9461 */
#define    PCI_PRODUCT_INTEL_WL_9461_2    0x0064        /* Dual Band Wireless AC 9461 */
#define    PCI_PRODUCT_INTEL_WL_9461_3    0x0260        /* Dual Band Wireless AC 9461 */
#define    PCI_PRODUCT_INTEL_WL_9461_4    0x0264        /* Dual Band Wireless AC 9461 */

static const struct pci_matchid iwm_devices[] = {
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_3160_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_3160_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_3165_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_3165_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_3168_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_7260_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_7260_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_7265_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_7265_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_8260_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_8260_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_4165_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_4165_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_8265_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9260_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9260_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9162 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9560_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9560_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9560_3 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9560_4 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9462_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9462_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9462_3 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9462_4 },
    //{ PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9462_5 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9462_6 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9461_1 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9461_2 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9461_3 },
    { PCI_VENDOR_INTEL, PCI_PRODUCT_INTEL_WL_9461_4 }
};

int ItlIwm::
iwm_match(struct IOPCIDevice *device)
{
    int devId = device->configRead16(kIOPCIConfigDeviceID);
    XYLog("%s devId=0x%04X\n", __FUNCTION__, devId);
    return pci_matchbyid(PCI_VENDOR_INTEL, devId, iwm_devices,
                         nitems(iwm_devices));
}

int ItlIwm::
iwm_preinit(struct iwm_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = IC2IFP(ic);
    int err;
    
    err = iwm_prepare_card_hw(sc);
    if (err) {
        XYLog("%s: could not initialize hardware\n", DEVNAME(sc));
        return err;
    }
    
    if (sc->sc_nvm_ready) {
        /* Update MAC in case the upper layers changed it. */
        IEEE80211_ADDR_COPY(sc->sc_ic.ic_myaddr,
                            ((struct arpcom *)ifp)->ac_enaddr);
        return 0;
    }
    
    static constexpr int kPreinitMaxAttempts = 3;
    for (int attempt = 1; attempt <= kPreinitMaxAttempts; attempt++) {
        if (attempt > 1) {
            err = iwm_prepare_card_hw(sc);
            if (err) {
                if (attempt < kPreinitMaxAttempts) {
                    IOSleep(50);
                    continue;
                }
                return err;
            }
        }
        err = iwm_start_hw(sc);
        if (err) {
            XYLog("%s: could not initialize hardware\n", DEVNAME(sc));
            if (attempt < kPreinitMaxAttempts) {
                iwm_stop_device(sc);
                IOSleep(50);
                continue;
            }
            return err;
        }
        
        err = iwm_run_init_mvm_ucode(sc, 1);
        iwm_stop_device(sc);
        if (err && attempt < kPreinitMaxAttempts && err != EPERM && err != ENOTSUP) {
            XYLogF("%s: preinit firmware init failed (attempt %d/%d err=%d), retrying\n",
                   DEVNAME(sc), attempt, kPreinitMaxAttempts, err);
            IOSleep(50);
            continue;
        }
        if (err)
            return err;
        break;
    }
    
    /* Print version info and MAC address on first successful fw load. */
    XYLogF("%s: hw rev 0x%x, fw ver %s, address %s\n",
          DEVNAME(sc), sc->sc_hw_rev & IWM_CSR_HW_REV_TYPE_MSK,
          sc->sc_fwver, ether_sprintf(sc->sc_nvm.hw_addr));
    
    if (sc->sc_nvm.sku_cap_11n_enable)
        iwm_setup_ht_rates(sc);
    
    if (sc->sc_nvm.sku_cap_11ac_enable) {
        iwm_setup_vht_rates(sc);
    }
    
    /* not all hardware can do 5GHz band */
    if (!sc->sc_nvm.sku_cap_band_52GHz_enable)
        memset(&ic->ic_sup_rates[IEEE80211_MODE_11A], 0,
               sizeof(ic->ic_sup_rates[IEEE80211_MODE_11A]));
    
    // ifattach ran before NVM populated the channel table. Build the active
    // channel mask before the first scan and allocate the HAL BSS only once.
    ieee80211_channel_init(ifp);
    (void)ieee80211_setmode(ic, static_cast<enum ieee80211_phymode>(ic->ic_curmode));
    
    /* Configure MAC address. */
    err = if_setlladdr(ifp, ic->ic_myaddr);
    if (err)
        XYLogF("%s: could not set MAC address (error %d)\n",
              DEVNAME(sc), err);
    
    ieee80211_media_init(ifp);
    
    iwm_rs_free(sc);
    iwm_rs_alloc(sc);
    
    sc->sc_nvm_ready = true;
    return 0;
}

void ItlIwm::
iwm_attach_hook(struct device *self)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)self;
    
    KASSERT(!cold, "!cold");
    
    iwm_preinit(sc);
}

bool ItlIwm::
intrFilter(OSObject *object, IOFilterInterruptEventSource *src)
{
    ItlIwm *that = (ItlIwm*)object;
    IWM_WRITE(&that->com, IWM_CSR_INT_MASK, 0);
    return true;
}

bool ItlIwm::
iwm_attach(struct iwm_softc *sc, struct pci_attach_args *pa)
{
    XYLog("%s\n", __FUNCTION__);
    pcireg_t reg, memtype;
    struct ieee80211com *ic = &sc->sc_ic;
    struct _ifnet *ifp = &ic->ic_if;
    int err;
    sc->sc_awdl_mgmt_qid = -1;
    sc->sc_awdl_data_qid = -1;
    sc->sc_awdl_low_latency = 0;
    int txq_i, i, j;
    
    sc->sc_pct = pa->pa_pc;
    sc->sc_pcitag = pa->pa_tag;
    sc->sc_dmat = pa->pa_dmat;
    
    //    rw_init(&sc->ioctl_rwl, "iwmioctl");
    
    err = pci_get_capability(sc->sc_pct, sc->sc_pcitag,
                             PCI_CAP_PCIEXPRESS, &sc->sc_cap_off, NULL);
    if (err == 0) {
        XYLogF("%s: PCIe capability structure not found!\n",
              DEVNAME(sc));
        return false;
    }
    
    /* Clear device-specific "PCI retry timeout" register (41h). */
    reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag, 0x40);
    pci_conf_write(sc->sc_pct, sc->sc_pcitag, 0x40, reg & ~0xff00);
    
    /* Enable bus-mastering and hardware bug workaround. */
    reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag, PCI_COMMAND_STATUS_REG);
    reg |= PCI_COMMAND_MASTER_ENABLE;
    /* if !MSI */
    if (reg & PCI_COMMAND_INTERRUPT_DISABLE) {
        reg &= ~PCI_COMMAND_INTERRUPT_DISABLE;
    }
    pci_conf_write(sc->sc_pct, sc->sc_pcitag, PCI_COMMAND_STATUS_REG, reg);
    
    memtype = pci_mapreg_type(pa->pa_pc, pa->pa_tag, PCI_MAPREG_START);
    err = pci_mapreg_map(pa, PCI_MAPREG_START, memtype, 0,
                         &sc->sc_st, &sc->sc_sh, NULL, &sc->sc_sz, 0);
    if (err) {
        XYLogF("%s: can't map mem space\n", DEVNAME(sc));
        return false;
    }
    
    if (pci_intr_map_msi(pa, &sc->ih)) {
        XYLogF("%s: can't map interrupt\n", DEVNAME(sc));
        return false;
    }
    
    if (!sc->sc_msix) {
        /* Hardware bug workaround. */
        reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag,
            PCI_COMMAND_STATUS_REG);
        if (reg & PCI_COMMAND_INTERRUPT_DISABLE)
            reg &= ~PCI_COMMAND_INTERRUPT_DISABLE;
        pci_conf_write(sc->sc_pct, sc->sc_pcitag,
            PCI_COMMAND_STATUS_REG, reg);
    }
    
    int msiIntrIndex = -1;
    for (int index = 0; ; index++)
    {
        int interruptType;
        int ret = pa->pa_tag->getInterruptType(index, &interruptType);
        if (ret != kIOReturnSuccess)
            break;
        if (interruptType & kIOInterruptTypePCIMessaged)
        {
            msiIntrIndex = index;
            break;
        }
    }
    if (msiIntrIndex == -1) {
        iwm_record_attach_failure("msi-vector", ENXIO);
        XYLogF("%s: can't find MSI interrupt controller\n", DEVNAME(sc));
        return false;
    }

    if (sc->sc_msix)
        sc->sc_ih =
        IOFilterInterruptEventSource::filterInterruptEventSource(this,
                                                                 (IOInterruptEventSource::Action)&ItlIwm::iwm_intr_msix,
                                                                 &ItlIwm::intrFilter
                                                                 ,pa->pa_tag, msiIntrIndex);
    else
        sc->sc_ih = IOFilterInterruptEventSource::filterInterruptEventSource(this,
                                                                             (IOInterruptEventSource::Action)&ItlIwm::iwm_intr, &ItlIwm::intrFilter
                                                                             , pa->pa_tag, msiIntrIndex);
    const IOReturn interruptError = sc->sc_ih ?
        pa->workloop->addEventSource(sc->sc_ih) : kIOReturnNoMemory;
    if (interruptError != kIOReturnSuccess) {
        iwm_record_attach_failure("msi-event-source", interruptError);
        XYLogF("%s: can't establish interrupt\n", DEVNAME(sc));
        return false;
    }
    sc->sc_ih->enable();
    
    sc->sc_hw_rev = IWM_READ(sc, IWM_CSR_HW_REV);
    int pa_id = pa->pa_tag->configRead16(kIOPCIConfigDeviceID);
    switch (pa_id) {
        case PCI_PRODUCT_INTEL_WL_3160_1:
        case PCI_PRODUCT_INTEL_WL_3160_2:
            sc->sc_fwname = "iwm-3160-17";
            sc->host_interrupt_operation_mode = 1;
            sc->sc_device_family = IWM_DEVICE_FAMILY_7000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ;
            sc->sc_nvm_max_section_size = 16384;
            sc->nvm_type = IWM_NVM;
            sc->support_ldpc = 0;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_3165_1:
        case PCI_PRODUCT_INTEL_WL_3165_2:
            sc->sc_fwname = "iwm-7265D-29";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_7000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ;
            sc->sc_nvm_max_section_size = 16384;
            sc->nvm_type = IWM_NVM;
            sc->support_ldpc = 0;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_3168_1:
            sc->sc_fwname = "iwm-3168-29";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_7000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ;
            sc->sc_nvm_max_section_size = 16384;
            sc->nvm_type = IWM_NVM_SDP;
            sc->support_ldpc = 0;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_7260_1:
        case PCI_PRODUCT_INTEL_WL_7260_2:
            sc->sc_fwname = "iwm-7260-17";
            sc->host_interrupt_operation_mode = 1;
            sc->sc_device_family = IWM_DEVICE_FAMILY_7000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ;
            sc->sc_nvm_max_section_size = 16384;
            sc->nvm_type = IWM_NVM;
            sc->support_ldpc = 0;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_7265_1:
        case PCI_PRODUCT_INTEL_WL_7265_2:
            sc->sc_fwname = (sc->sc_hw_rev & IWM_CSR_HW_REV_TYPE_MSK) ==
                IWM_CSR_HW_REV_TYPE_7265D ? "iwm-7265D-29" : "iwm-7265-17";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_7000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ;
            sc->sc_nvm_max_section_size = 16384;
            sc->nvm_type = IWM_NVM;
            sc->support_ldpc = 1;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_8260_1:
        case PCI_PRODUCT_INTEL_WL_8260_2:
        case PCI_PRODUCT_INTEL_WL_4165_1:
        case PCI_PRODUCT_INTEL_WL_4165_2:
            sc->sc_fwname = "iwm-8000C-36";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_8000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ_8000;
            sc->sc_nvm_max_section_size = 32768;
            sc->nvm_type = IWM_NVM_EXT;
            sc->support_ldpc = 1;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_8265_1:
            sc->sc_fwname = "iwm-8265-36";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_8000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ_8000;
            sc->sc_nvm_max_section_size = 32768;
            sc->nvm_type = IWM_NVM_EXT;
            sc->support_ldpc = 1;
            sc->non_shared_ant = IWM_ANT_A;
            break;
        case PCI_PRODUCT_INTEL_WL_9260_1:
        case PCI_PRODUCT_INTEL_WL_9260_2:
        case PCI_PRODUCT_INTEL_WL_9162:
            sc->sc_fwname = "iwm-9260-46";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_9000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ_8000;
            sc->sc_nvm_max_section_size = 32768;
            sc->sc_mqrx_supported = 1;
            sc->support_ldpc = 1;
            sc->non_shared_ant = IWM_ANT_B;
            break;
        case PCI_PRODUCT_INTEL_WL_9560_1:
        case PCI_PRODUCT_INTEL_WL_9560_2:
        case PCI_PRODUCT_INTEL_WL_9560_3:
        case PCI_PRODUCT_INTEL_WL_9560_4:
        case PCI_PRODUCT_INTEL_WL_9462_1:
        case PCI_PRODUCT_INTEL_WL_9462_2:
        case PCI_PRODUCT_INTEL_WL_9462_3:
        case PCI_PRODUCT_INTEL_WL_9462_4:
        //case PCI_PRODUCT_INTEL_WL_9462_5:
        case PCI_PRODUCT_INTEL_WL_9462_6:
        case PCI_PRODUCT_INTEL_WL_9461_1:
        case PCI_PRODUCT_INTEL_WL_9461_2:
        case PCI_PRODUCT_INTEL_WL_9461_3:
        case PCI_PRODUCT_INTEL_WL_9461_4:
            sc->sc_fwname = "iwm-9000-46";
            sc->host_interrupt_operation_mode = 0;
            sc->sc_device_family = IWM_DEVICE_FAMILY_9000;
            sc->sc_fwdmasegsz = IWM_FWDMASEGSZ_8000;
            sc->sc_nvm_max_section_size = 32768;
            sc->sc_mqrx_supported = 1;
            sc->sc_integrated = 1;
            sc->support_ldpc = 1;
            sc->sc_xtal_latency = 650;
            sc->non_shared_ant = IWM_ANT_B;
            break;
        default:
            XYLogF("%s: unknown adapter type\n", DEVNAME(sc));
            return false;
    }
    
    /*
     * In the 8000 HW family the format of the 4 bytes of CSR_HW_REV have
     * changed, and now the revision step also includes bit 0-1 (no more
     * "dash" value). To keep hw_rev backwards compatible - we'll store it
     * in the old format.
     */
    if (sc->sc_device_family >= IWM_DEVICE_FAMILY_8000) {
        uint32_t hw_step;
        
        sc->sc_hw_rev = (sc->sc_hw_rev & 0xfff0) |
        (IWM_CSR_HW_REV_STEP(sc->sc_hw_rev << 2) << 2);
        
        if (iwm_prepare_card_hw(sc) != 0) {
            XYLog("%s: could not initialize hardware\n",
                  DEVNAME(sc));
            return false;
        }
        
        /*
         * In order to recognize C step the driver should read the
         * chip version id located at the AUX bus MISC address.
         */
        IWM_SETBITS(sc, IWM_CSR_GP_CNTRL,
                    IWM_CSR_GP_CNTRL_REG_FLAG_INIT_DONE);
        DELAY(2);
        
        err = iwm_poll_bit(sc, IWM_CSR_GP_CNTRL,
                           IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
                           IWM_CSR_GP_CNTRL_REG_FLAG_MAC_CLOCK_READY,
                           25000);
        if (!err) {
            XYLogF("%s: Failed to wake up the nic\n", DEVNAME(sc));
            return false;
        }
        
        if (iwm_nic_lock(sc)) {
            hw_step = iwm_read_prph(sc, IWM_WFPM_CTRL_REG);
            hw_step |= IWM_ENABLE_WFPM;
            iwm_write_prph(sc, IWM_WFPM_CTRL_REG, hw_step);
            hw_step = iwm_read_prph(sc, IWM_AUX_MISC_REG);
            hw_step = (hw_step >> IWM_HW_STEP_LOCATION_BITS) & 0xF;
            if (hw_step == 0x3)
                sc->sc_hw_rev = (sc->sc_hw_rev & 0xFFFFFFF3) |
                (IWM_SILICON_C_STEP << 2);
            iwm_nic_unlock(sc);
        } else {
            XYLogF("%s: Failed to lock the nic\n", DEVNAME(sc));
            return false;
        }
    }
    
    XYLog("alloc contig\n");
    
    /*
     * Allocate DMA memory for firmware transfers.
     * Must be aligned on a 16-byte boundary.
     */
    err = iwm_dma_contig_alloc(sc->sc_dmat, &sc->fw_dma,
        sc->sc_fwdmasegsz, 16);
    if (err) {
        XYLog("%s: could not allocate memory for firmware\n",
            DEVNAME(sc));
        return false;
    }

    /* Allocate "Keep Warm" page, used internally by the card. */
    err = iwm_dma_contig_alloc(sc->sc_dmat, &sc->kw_dma, 4096, 4096);
    if (err) {
        XYLog("%s: could not allocate keep warm page\n", DEVNAME(sc));
        goto fail1;
    }

    /* Allocate interrupt cause table (ICT).*/
    err = iwm_dma_contig_alloc(sc->sc_dmat, &sc->ict_dma,
        IWM_ICT_SIZE, 1<<IWM_ICT_PADDR_SHIFT);
    if (err) {
        XYLog("%s: could not allocate ICT table\n", DEVNAME(sc));
        goto fail2;
    }

    /* TX scheduler rings must be aligned on a 1KB boundary. */
    err = iwm_dma_contig_alloc(sc->sc_dmat, &sc->sched_dma,
        nitems(sc->txq) * sizeof(struct iwm_agn_scd_bc_tbl), 1024);
    if (err) {
        XYLog("%s: could not allocate TX scheduler rings\n",
            DEVNAME(sc));
        goto fail3;
    }

    for (txq_i = 0; txq_i < nitems(sc->txq); txq_i++) {
        err = iwm_alloc_tx_ring(sc, &sc->txq[txq_i], txq_i);
        if (err) {
            XYLog("%s: could not allocate TX ring %d\n",
                DEVNAME(sc), txq_i);
            goto fail4;
        }
    }

    err = iwm_alloc_rx_ring(sc, &sc->rxq);
    if (err) {
        XYLog("%s: could not allocate RX ring\n", DEVNAME(sc));
        goto fail4;
    }
    
    taskq_init();
    sc->sc_taskq_inited = true;
    sc->sc_nswq = taskq_create("iwmns", 1, IPL_NET, 0);
    if (sc->sc_nswq == NULL)
        goto fail4;
    
    XYLog("config ieee80211\n");
    
    /* Clear pending interrupts. */
    IWM_WRITE(sc, IWM_CSR_INT, 0xffffffff);
    
    ic->ic_phytype = IEEE80211_T_OFDM;    /* not only, but not used */
    ic->ic_opmode = IEEE80211_M_STA;    /* default to BSS mode */
    ic->ic_state = IEEE80211_S_INIT;
    
    /* Set device capabilities. */
    ic->ic_caps =
    IEEE80211_C_WEP |        /* WEP */
    IEEE80211_C_RSN |        /* WPA/RSN */
    IEEE80211_C_SCANALL |    /* device scans all channels at once */
    IEEE80211_C_SCANALLBAND |    /* device scans all bands at once */
    IEEE80211_C_MONITOR |    /* monitor mode supported */
    IEEE80211_C_SHSLOT |    /* short slot time supported */
    IEEE80211_C_SHPREAMBLE;    /* short preamble supported */
    
    ic->ic_htcaps = IEEE80211_HTCAP_SGI20;
    ic->ic_htcaps |=
    (IEEE80211_HTCAP_SMPS_DIS << IEEE80211_HTCAP_SMPS_SHIFT);
    ic->ic_htcaps |= (IEEE80211_HTCAP_CBW20_40 | IEEE80211_HTCAP_SGI40);
    ic->ic_htxcaps = 0;
    ic->ic_txbfcaps = 0;
    ic->ic_aselcaps = 0;
    ic->ic_ampdu_params = (IEEE80211_AMPDU_PARAM_SS_4 | 0x3 /* 64k */);
    ic->ic_caps |= (IEEE80211_C_QOS | IEEE80211_C_TX_AMPDU | IEEE80211_C_AMSDU_IN_AMPDU);
    ic->ic_caps |= IEEE80211_C_SUPPORTS_VHT_EXT_NSS_BW;
#if 0
    ic->ic_caps |= IEEE80211_C_TX_AMPDU_SETUP_IN_RS;
#endif
    
    ic->ic_sup_rates[IEEE80211_MODE_11A] = ieee80211_std_rateset_11a;
    ic->ic_sup_rates[IEEE80211_MODE_11B] = ieee80211_std_rateset_11b;
    ic->ic_sup_rates[IEEE80211_MODE_11G] = ieee80211_std_rateset_11g;
    
    for (i = 0; i < nitems(sc->sc_phyctxt); i++) {
        sc->sc_phyctxt[i].id = i;
    }
    
    sc->sc_amrr.amrr_min_success_threshold =  1;
    sc->sc_amrr.amrr_max_success_threshold = 15;
    
    /* IBSS channel undefined for now. */
    ic->ic_ibss_chan = &ic->ic_channels[1];
    
    ic->ic_max_rssi = IWM_MAX_DBM - IWM_MIN_DBM;
    
    ifp->if_softc = sc;
    ifp->if_flags = IFF_BROADCAST | IFF_SIMPLEX | IFF_MULTICAST | IFF_DEBUG;
    ifp->if_ioctl = iwm_ioctl;
    ifp->if_start = iwm_start;
    ifp->if_watchdog = iwm_watchdog;
    memcpy(ifp->if_xname, DEVNAME(sc), IFNAMSIZ);
    
    if_attach(ifp);
    ieee80211_ifattach(ifp, getController());
    sc->sc_ifattach_done = true;
    
#if NBPFILTER > 0
    iwm_radiotap_attach(sc);
#endif
    timeout_set(&sc->sc_ftm_timer, iwm_ftm_timeout, sc);
    timeout_set(&sc->sc_calib_to, iwm_calib_timeout, sc);
    timeout_set(&sc->sc_led_blink_to, iwm_led_blink_timeout, sc);
    timeout_set(&sc->sc_restart_to, iwm_restart_timeout, sc);
    for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        rxba->baid = IWM_RX_REORDER_DATA_INVALID_BAID;
        rxba->sc = sc;
        timeout_set(&rxba->session_timer, iwm_rx_ba_session_expired,
                    rxba);
        timeout_set(&rxba->reorder_buf.reorder_timer,
                    iwm_reorder_timer_expired, &rxba->reorder_buf);
        for (j = 0; j < nitems(rxba->entries); j++)
            ml_init(&rxba->entries[j].frames);
    }
    task_set(&sc->init_task, iwm_init_task, sc, "init_task");
    task_set(&sc->newstate_task, iwm_newstate_task, sc, "newstate_task");
    task_set(&sc->ba_task, iwm_ba_task, sc, "ba_task");
    task_set(&sc->sc_awdl_ba_task, iwm_awdl_ba_task, sc, "awdl_ba_task");
    task_set(&sc->sc_awdl_stop_task, iwm_awdl_stop_task, sc, "awdl_stop_task");
    task_set(&sc->sc_scan_abort_task, iwm_scan_abort_task, sc, "iwm_scan_abort_task");
    task_set(&sc->mac_ctxt_task, iwm_mac_ctxt_task, sc, "mac_ctxt_task");
    task_set(&sc->chan_ctxt_task, iwm_chan_ctxt_task, sc, "chan_ctxt_task");
    
    ic->ic_node_alloc = iwm_node_alloc;
    ic->ic_bgscan_start = iwm_bgscan;
    ic->ic_scan_abort = iwm_wcl_scan_abort;
    ic->ic_sta_radio_ready = [](struct ieee80211com *ic) -> int {
        const auto *sc = static_cast<iwm_softc *>(ic->ic_softc);
        return sc->ns_nstate == IEEE80211_S_RUN &&
            !(sc->sc_flags & (IWM_FLAG_SCANNING | IWM_FLAG_BGSCAN | IWM_FLAG_SHUTDOWN |
                IWM_FLAG_HW_ERR | IWM_FLAG_RFKILL)) &&
            !(sc->sc_awdl_listener_active && ic->ic_bss &&
                sc->sc_awdl_listener_chan != ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan));
    };
    ic->ic_set_key = iwm_set_key;
    enableEapolWorker(sc->sc_nswq);
    ic->ic_delete_key = iwm_delete_key;
    
    /* Override 802.11 state transition machine. */
    sc->sc_newstate = ic->ic_newstate;
    ic->ic_newstate = iwm_newstate;
    ic->ic_updateprot = iwm_updateprot;
    ic->ic_updateslot = iwm_updateslot;
    ic->ic_updateedca = iwm_updateedca;
    ic->ic_updatedtim = iwm_updatedtim;
    ic->ic_ampdu_rx_start = iwm_ampdu_rx_start;
    ic->ic_ampdu_rx_stop = iwm_ampdu_rx_stop;
    ic->ic_ampdu_tx_start = iwm_ampdu_tx_start;
    ic->ic_ampdu_tx_stop = iwm_ampdu_tx_stop;
    ic->ic_update_chw = iwm_update_chw;

    err = iwm_preinit(sc);
    if (err) {
        iwm_record_attach_failure("preinit", err);
        goto fail5;
    }

    if (itlAWDLEnabled() && (sc->sc_capaflags & IWM_UCODE_TLV_FLAGS_P2P) &&
        isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_DQA_SUPPORT)) {
        ic->ic_awdl_standalone_roc = 1;
        ic->ic_awdl_listen_home = 1;
        ic->ic_awdl_listen = iwm_awdl_listen;
        ic->ic_awdl_stop = iwm_awdl_stop;
        ic->ic_awdl_tx = iwm_awdl_tx;
        ic->ic_awdl_tx_ready = iwm_awdl_tx_ready;
        ic->ic_awdl_sync_busy = [](ieee80211com *ic, uint8_t chan) {
            auto *sc = static_cast<iwm_softc *>(IC2IFP(ic)->if_softc);
            const int qid = sc->sc_awdl_shared && chan != sc->sc_awdl_listener_chan ?
                IWM_DQA_AUX_QUEUE : IWM_AWDL_MGMT_QUEUE;
            return sc->txq[qid].queued != 0;
        };
        if (pa_id == PCI_PRODUCT_INTEL_WL_9560_1 || pa_id == PCI_PRODUCT_INTEL_WL_9560_2 ||
            pa_id == PCI_PRODUCT_INTEL_WL_9560_3 || pa_id == PCI_PRODUCT_INTEL_WL_9560_4)
            ic->ic_awdl_tx_amsdu_limit = iwm_awdl_tx_amsdu_limit;
        ic->ic_awdl_llw_tx = iwm_awdl_tx;
        ic->ic_awdl_peer_cache = iwm_awdl_peer_cache;
        ic->ic_awdl_rx_ba = sc->sc_mqrx_supported ? iwm_awdl_rx_ba : NULL;
        ic->ic_awdl_service_ba = sc->sc_mqrx_supported ? iwm_awdl_service_ba : nullptr;
        ic->ic_awdl_key = iwm_awdl_key;
        ic->ic_awdl_crypto = iwm_awdl_crypto;
        ic->ic_awdl_set_encryption = iwm_awdl_set_encryption;
        ic->ic_awdl_set_low_latency = iwm_awdl_set_low_latency;
    }
    
    XYLogF("attach succeed.\n");
    
    return true;
    
fail5:
    for (i = 0; i < nitems(sc->sc_rxba_data); i++) {
        struct iwm_rxba_data *rxba = &sc->sc_rxba_data[i];
        iwm_clear_reorder_buffer(sc, rxba);
    }
fail4:    while (--txq_i >= 0)
    iwm_free_tx_ring(sc, &sc->txq[txq_i]);
    iwm_free_rx_ring(sc, &sc->rxq);
    iwm_dma_contig_free(&sc->sched_dma);
fail3:    if (sc->ict_dma.vaddr != NULL)
    iwm_dma_contig_free(&sc->ict_dma);
    
fail2:    iwm_dma_contig_free(&sc->kw_dma);
fail1:    iwm_dma_contig_free(&sc->fw_dma);
    XYLogF("attach failed.\n");
    return false;
}

#if NBPFILTER > 0
void ItlIwm::
iwm_radiotap_attach(struct iwm_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    bpfattach(&sc->sc_drvbpf, &sc->sc_ic.ic_if, DLT_IEEE802_11_RADIO,
              sizeof (struct ieee80211_frame) + IEEE80211_RADIOTAP_HDRLEN);
    
    sc->sc_rxtap_len = sizeof sc->sc_rxtapu;
    sc->sc_rxtap.wr_ihdr.it_len = htole16(sc->sc_rxtap_len);
    sc->sc_rxtap.wr_ihdr.it_present = htole32(IWM_RX_RADIOTAP_PRESENT);
    
    sc->sc_txtap_len = sizeof sc->sc_txtapu;
    sc->sc_txtap.wt_ihdr.it_len = htole16(sc->sc_txtap_len);
    sc->sc_txtap.wt_ihdr.it_present = htole32(IWM_TX_RADIOTAP_PRESENT);
}
#endif

void
iwm_record_diagnostic(struct iwm_softc *sc, const char *event, const char *function, int line, int error,
    uint32_t detail, uint32_t detail2, uint32_t detail3)
{
    uint32_t sequence = __sync_add_and_fetch(&sc->sc_diagnostic_sequence, 1);
    struct iwm_diagnostic *record = &sc->sc_diagnostics[(sequence - 1) % IWM_DIAG_SLOTS];
    __atomic_store_n(&record->sequence, 0, __ATOMIC_RELEASE);
    clock_get_uptime(&record->uptime);
    record->event = event;
    record->function = function;
    record->line = line;
    record->error = error;
    record->generation = sc->sc_generation;
    record->flags = sc->sc_flags;
    record->state = sc->sc_ic.ic_state;
    record->next_state = sc->ns_nstate;
    record->if_flags = sc->sc_ic.ic_if.if_flags;
    record->ic_flags = sc->sc_ic.ic_flags;
    record->detail = detail;
    record->detail2 = detail2;
    record->detail3 = detail3;
    __atomic_store_n(&record->sequence, sequence, __ATOMIC_RELEASE);
}

static void
iwm_restart_timeout(void *arg)
{
    struct iwm_softc *sc = static_cast<struct iwm_softc *>(arg);
    if (sc->sc_flags & IWM_FLAG_SHUTDOWN)
        return;
    sc->sc_restart_deferred = false;
    uint64_t now_ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
    sc->sc_last_restart_ns = now_ns;
    /* sc_restart_reason still holds the last event that was rate-limited. */
    task_add(systq, &sc->init_task);
}

void
iwm_schedule_restart(struct iwm_softc *sc, const char *event, const char *function, int line, int error,
    uint32_t detail)
{
    // Only soft recovery is rate limited. Never lose a restart when arming the timer fails.
    const bool fatal = !strcmp(event, "fw-error") || !strcmp(event, "hw-error") ||
        !strcmp(event, "rfkill") || !strcmp(event, "tx-timeout") || !strcmp(event, "ct-kill");
    uint64_t now_ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &now_ns);
    const uint64_t elapsed = now_ns - sc->sc_last_restart_ns;
    sc->sc_restart_reason = event;
    if (sc->sc_restart_to)
        timeout_del(&sc->sc_restart_to);
    sc->sc_restart_deferred = false;
    if (!fatal && sc->sc_restart_to && sc->sc_last_restart_ns && elapsed < NSEC_PER_SEC) {
        const uint64_t remain = NSEC_PER_SEC - elapsed;
        const int ms = (int)((remain + NSEC_PER_MSEC - 1) / NSEC_PER_MSEC);
        if (timeout_add_msec(&sc->sc_restart_to, ms)) {
            sc->sc_restart_suppressed++;
            sc->sc_restart_deferred = true;
            iwm_publish_diagnostics(sc);
            return;
        }
    }
    sc->sc_last_restart_ns = now_ns;
    iwm_record_diagnostic(sc, event, function, line, error, detail);
    // kprintf never reaches the unified log; IOLog does, and restarts are rare.
    IOLog("itlwm: %s: restart requested: %s (%s:%d) error=%d detail=0x%x\n", DEVNAME(sc), event, function, line, error, detail);
    task_add(systq, &sc->init_task);
}

// Properties are set from a task, never from the interrupt that produced the entries.
void
iwm_publish_diagnostics(struct iwm_softc *sc)
{
    if (!sc->sc_pcitag)
        return;
    for (unsigned int i = 0; i < IWM_DIAG_SLOTS; i++) {
        const struct iwm_diagnostic *slot = &sc->sc_diagnostics[i];
        uint32_t sequence = __atomic_load_n(&slot->sequence, __ATOMIC_ACQUIRE);
        if (!sequence)
            continue;
        struct iwm_diagnostic record = *slot;
        __sync_synchronize();
        if (sequence != __atomic_load_n(&slot->sequence, __ATOMIC_ACQUIRE))
            continue;
        char key[48], value[320];
        uint64_t nanos;
        absolutetime_to_nanoseconds(record.uptime, &nanos);
        snprintf(key, sizeof(key), "AirportItlwm-Diagnostic%02u", i);
        snprintf(value, sizeof(value),
            "seq=%u uptime_us=%llu event=%s source=%s:%d error=%d gen=%d flags=0x%x state=%d next=%d ifflags=0x%x icflags=0x%x detail=0x%08x detail2=0x%08x detail3=0x%08x",
            sequence, nanos / 1000, record.event, record.function, record.line, record.error, record.generation,
            record.flags, record.state, record.next_state, record.if_flags, record.ic_flags, record.detail,
            record.detail2, record.detail3);
        sc->sc_pcitag->setProperty(key, value);
    }
    sc->sc_pcitag->setProperty("AirportItlwm-DiagnosticSequence",
        __atomic_load_n(&sc->sc_diagnostic_sequence, __ATOMIC_ACQUIRE), 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RestartCount", sc->sc_restart_count, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RestartSuppressed", sc->sc_restart_suppressed, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-RestartDeferred", sc->sc_restart_deferred ? 1 : 0, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-EnableCalls", sc->sc_enable_calls, 32);
    sc->sc_pcitag->setProperty("AirportItlwm-DisableCalls", sc->sc_disable_calls, 32);
    if (sc->sc_last_ifup_clear)
        sc->sc_pcitag->setProperty("AirportItlwm-LastIfUpClear", sc->sc_last_ifup_clear);
}

// The firmware keeps its own record of why it stopped. Read it before iwm_stop() powers the device down (a task, device
// still up): LMAC and UMAC tables, valid word, error id, the interrupt link and the first error-specific word.
void ItlIwm::
iwm_capture_firmware_error(struct iwm_softc *sc)
{
    uint32_t table[10];
    uint32_t lmac = sc->sc_uc.uc_error_event_table, umac = sc->sc_uc.uc_umac_error_event_table;

    if (lmac >= 0x800000 && !iwm_read_mem(sc, lmac, table, sizeof(table) / sizeof(table[0])))
        iwm_record_diagnostic(sc, "lmac-error-table", __FUNCTION__, __LINE__, table[0], table[1], table[7], table[5]);
    if (umac >= 0x800000 && !iwm_read_mem(sc, umac, table, 9))
        iwm_record_diagnostic(sc, "umac-error-table", __FUNCTION__, __LINE__, table[0], table[1], table[6], table[4]);
}

void ItlIwm::
iwm_init_task(void *arg1)
{
    XYLog("%s\n", __FUNCTION__);
    struct iwm_softc *sc = (struct iwm_softc *)arg1;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_init_task(a);
                return kIOReturnSuccess;
            }, arg1);
        return;
    }
    struct _ifnet *ifp = &sc->sc_ic.ic_if;
    int s = splnet();
    int generation = sc->sc_generation;
    int fatal = (sc->sc_flags & (IWM_FLAG_HW_ERR | IWM_FLAG_RFKILL));

    //    rw_enter_write(&sc->ioctl_rwl);
    if (generation != sc->sc_generation) {
        //        rw_exit(&sc->ioctl_rwl);
        splx(s);
        return;
    }

    // The reason is whoever scheduled this task last; the entry carries it in its source field.
    const char *reason = sc->sc_restart_reason ? sc->sc_restart_reason : "unknown";
    sc->sc_restart_reason = NULL;
    sc->sc_restart_count++;
    iwm_record_diagnostic(sc, "init-task", reason, __LINE__, fatal, sc->sc_restart_count);
    if (!(sc->sc_flags & IWM_FLAG_SHUTDOWN) && (ifp->if_flags & IFF_RUNNING) &&
        (!strcmp(reason, "fw-error") || !strcmp(reason, "hw-error") || !strcmp(reason, "tx-timeout")))
        that->iwm_capture_firmware_error(sc);
    sc->sc_pcitag->setProperty("AirportItlwm-LastRestartReason", reason);
    iwm_publish_diagnostics(sc);

    if (ifp->if_flags & IFF_RUNNING)
        that->iwm_stop(ifp);
    else
        sc->sc_flags &= ~IWM_FLAG_HW_ERR;
    
    if (!fatal && (ifp->if_flags & (IFF_UP | IFF_RUNNING)) == IFF_UP) {
#ifdef AIRPORT_WCL
        int error = that->iwm_init(ifp);
        // One bounded retry for the observed cold-boot firmware DMA timeout.
        // Respect a concurrent power-off/RF kill instead of bringing it back up.
        if ((error == ETIMEDOUT || error == EWOULDBLOCK || error == EIO) && (ifp->if_flags & IFF_UP) &&
            !(sc->sc_flags & (IWM_FLAG_SHUTDOWN | IWM_FLAG_RFKILL | IWM_FLAG_HW_ERR))) {
            XYLogE("WCL: retrying firmware initialization after timeout\n");
            error = that->iwm_init(ifp);
        }
        if (error && error != ECANCELED && !(ifp->if_flags & IFF_RUNNING)) {
            sc->sc_ic.ic_wcl_mac_reconfig = false;
            sc->sc_last_ifup_clear = "iwm_init_task:init-failed";
            ifp->if_flags &= ~IFF_UP;
            XYLogE("WCL: initialization failed %d; activation can be retried\n", error);
            if (sc->sc_ic.ic_event_handler)
                sc->sc_ic.ic_event_handler(&sc->sc_ic, IEEE80211_EVT_DRIVER_STOPPED, NULL);
        }
#else
        that->iwm_init(ifp);
#endif
    }

    iwm_publish_diagnostics(sc);
    if (ifp->if_flags & IFF_RUNNING) {
        /* The deferred or immediate recovery reached a running interface. */
        if (sc->sc_restart_to)
            timeout_del(&sc->sc_restart_to);
        sc->sc_restart_deferred = false;
    }
    //    rw_exit(&sc->ioctl_rwl);
    splx(s);
}

void ItlIwm::
iwm_mac_ctxt_task(void *arg)
{
    struct iwm_softc *sc = (struct iwm_softc *)arg;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_mac_ctxt_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    int err, s = splnet();
    
    if (sc->sc_flags & IWM_FLAG_SHUTDOWN ||
        ic->ic_state != IEEE80211_S_RUN ||
        in->in_phyctxt == NULL) {
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }
    
    err = that->iwm_mac_ctxt_cmd(sc, in, IWM_FW_CTXT_ACTION_MODIFY, 1);
    if (err)
        printf("%s: failed to update MAC\n", DEVNAME(sc));
    
    that->iwm_unprotect_session(sc, in);
    
    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

void ItlIwm::
iwm_chan_ctxt_task(void *arg)
{
    struct iwm_softc *sc = (struct iwm_softc *)arg;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_chan_ctxt_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    struct iwm_node *in = (struct iwm_node *)ic->ic_bss;
    int err, s = splnet();
    
    if (sc->sc_flags & IWM_FLAG_SHUTDOWN ||
        ic->ic_state != IEEE80211_S_RUN ||
        in->in_phyctxt == NULL) {
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }
    
    int chains = that->iwm_mimo_enabled(sc) ? 2 : 1;
    err = that->iwm_phy_ctxt_update(sc, in->in_phyctxt, in->in_ni.ni_chan,
                                 chains, chains, 0);
    if (err) {
        XYLogE("%s: failed to update PHY\n",
              __FUNCTION__);
        //        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }

    if (that->iwm_bt_station(sc, &in->in_ni)) {
        splx(s);
        return;
    }
    rs_drv_rate_update(sc, &in->in_ni, IEEE80211_IS_CHAN_2GHZ(in->in_ni.ni_chan) ? NL80211_BAND_2GHZ : NL80211_BAND_5GHZ, true);
    iwl_mvm_send_lq_cmd(sc, &sc->lq_sta.rs_drv.lq);
    
    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

void ItlIwm::
iwm_ba_task(void *arg)
{
    struct iwm_softc *sc = (struct iwm_softc *)arg;
    ItlIwm *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    if (!that->getMainWorkLoop()->inGate()) {
        that->getMainCommandGate()->runAction(
            [](OSObject *, void *a, void *, void *, void *) -> IOReturn {
                iwm_ba_task(a);
                return kIOReturnSuccess;
            }, arg);
        return;
    }
    struct ieee80211com *ic = &sc->sc_ic;
    struct ieee80211_node *ni = ic->ic_bss;
    int s = splnet();
    int tid, err = 0;
    const int generation = sc->sc_generation;
    
    if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) ||
        generation != sc->sc_generation ||
        ic->ic_state != IEEE80211_S_RUN) {
//        refcnt_rele_wake(&sc->task_refs);
        splx(s);
        return;
    }
    
    for (tid = 0; tid < IWM_MAX_TID_COUNT; tid++) {
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation)
            break;
        if (sc->ba_rx.start_tidmask & (1 << tid)) {
            struct ieee80211_rx_ba *ba = &ni->ni_rx_ba[tid];
            int tidErr = that->iwm_sta_rx_agg(sc, ni, tid, ba->ba_winstart,
                           ba->ba_winsize, ba->ba_timeout_val, 1, 1);
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation)
                break;
            if (tidErr)
                XYLogE("%s ba_rx_start tid=%d err=%d\n", __FUNCTION__, tid, tidErr);
            sc->ba_rx.start_tidmask &= ~(1 << tid);
        } else if (sc->ba_rx.stop_tidmask & (1 << tid)) {
            int tidErr = that->iwm_sta_rx_agg(sc, ni, tid, 0, 0, 0, 0, 1);
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation)
                break;
            if (tidErr)
                XYLogE("%s ba_rx_stop tid=%d err=%d\n", __FUNCTION__, tid, tidErr);
            sc->ba_rx.stop_tidmask &= ~(1 << tid);
        }
    }
    
    for (tid = 0; tid < IWM_MAX_TID_COUNT; tid++) {
        if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation)
            break;
        struct ieee80211_tx_ba *ba = &ni->ni_tx_ba[tid];
        int qid = IWM_FIRST_AGG_TX_QUEUE + tid;
        struct iwm_tx_ring *ring = &sc->txq[qid];
        struct iwm_tx_ba *tx_ba;
        uint16_t ssn = ba->ba_winstart;
        if (sc->ba_tx.start_tidmask & (1 << tid)) {
            uint8_t fifo = iwm_ac_to_tx_fifo[tid_to_mac80211_ac[tid]];

            XYLog("%s tx_start ssn=%d, tid=%d scd_queue=%d\n", __FUNCTION__, ssn, tid, qid);

            if (!that->iwm_nic_lock(sc))
                goto out;
            if (that->iwm_enable_txq(sc, IWM_STATION_ID, qid, fifo, ssn, tid, 1))
                goto out;
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
                that->iwm_nic_unlock(sc);
                break;
            }
            /*
             * If iwm_enable_txq() employed the SCD hardware bug
             * workaround we must skip the frame with seqnum SSN.
             */
            if (IWM_AGG_SSN_TO_TXQ_IDX(ring->cur) !=
                IWM_AGG_SSN_TO_TXQ_IDX(ssn)) {
                ssn = (ssn + 1) & 0xfff;
                ieee80211_output_ba_move_window(ic, ni, tid, ssn);
                ni->ni_qos_txseqs[tid] = ssn;
            }
            if (that->iwm_add_sta_cmd(sc, (struct iwm_node *)ni, 1, IWM_STA_MODIFY_QUEUES))
                goto out;
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
                that->iwm_nic_unlock(sc);
                break;
            }

            sc->agg_tid_disable &= ~(1 << tid);
            sc->agg_queue_mask |= (1 << qid);
            sc->sc_tx_ba[tid].wn = (iwm_node *)ni;
            ba->ba_bitmap = 0;
            if (!that->iwm_sta_tx_agg(sc, ni, tid, 0, ssn, 1)) {
                if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation) {
                    that->iwm_nic_unlock(sc);
                    break;
                }
                ieee80211_addba_resp_accept(ic, ni, tid);

                XYLog("Tx aggregation enabled on ra = %s tid = %d\n",
                         ether_sprintf(ni->ni_macaddr), tid);

                iwl_mvm_rs_set_agg_limit(sc, LINK_QUAL_AGG_FRAME_LIMIT_DEF);
            } else {
            out:
                sc->agg_tid_disable |= (1 << tid);
                sc->agg_queue_mask &= ~(1 << qid);
                sc->sc_tx_ba[tid].wn = NULL;
                if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) == 0 &&
                    generation == sc->sc_generation)
                    ieee80211_addba_resp_refuse(ic, ni, tid,
                                                IEEE80211_STATUS_UNSPECIFIED);
            }
            that->iwm_nic_unlock(sc);
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation)
                break;
            sc->ba_tx.start_tidmask &= ~(1 << tid);
        } else if (sc->ba_tx.stop_tidmask & (1 << tid)) {
            err = that->iwm_sta_tx_agg(sc, ni, tid, 0, 0, 0);
            if ((sc->sc_flags & IWM_FLAG_SHUTDOWN) || generation != sc->sc_generation)
                break;
            if (err) {
                /* DMA ownership is unknown: let reset stop the hardware first. */
                IWM_RESTART(sc, "ba-stop-failed", err, tid);
                break;
            }
            that->iwm_ampdu_txq_advance(sc, ring, -1);
            that->iwm_clear_oactive(sc, ring);
            /* In DQA-mode the queue isn't removed on agg termination */
            tx_ba = &sc->sc_tx_ba[tid];
            tx_ba->wn = NULL;
            tx_ba->lq_color = 0;
            tx_ba->rate_n_flags = 0;
            tx_ba->tpt_meas_start = 0;
            tx_ba->tx_count = 0;
            tx_ba->tx_count_last = 0;
            tx_ba->tx_time = 0;
            ba->ba_bitmap = 0;
            sc->ba_tx.stop_tidmask &= ~(1 << tid);
        }
    }
    
    //    refcnt_rele_wake(&sc->task_refs);
    splx(s);
}

int ItlIwm::
iwm_resume(struct iwm_softc *sc)
{
    XYLog("%s\n", __FUNCTION__);
    pcireg_t reg;
    
    /* Clear device-specific "PCI retry timeout" register (41h). */
    reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag, 0x40);
    pci_conf_write(sc->sc_pct, sc->sc_pcitag, 0x40, reg & ~0xff00);
    
    if (!sc->sc_msix) {
        /* Hardware bug workaround. */
        reg = pci_conf_read(sc->sc_pct, sc->sc_pcitag,
                            PCI_COMMAND_STATUS_REG);
        if (reg & PCI_COMMAND_INTERRUPT_DISABLE)
            reg &= ~PCI_COMMAND_INTERRUPT_DISABLE;
        pci_conf_write(sc->sc_pct, sc->sc_pcitag,
                       PCI_COMMAND_STATUS_REG, reg);
    }

    iwm_enable_rfkill_int(sc);
    iwm_check_rfkill(sc);

    return iwm_prepare_card_hw(sc);
}

void ItlIwm::
iwm_add_task(struct iwm_softc *sc, struct taskq *taskq, struct task *task)
{
    int s = splnet();
    
    if (sc->sc_flags & IWM_FLAG_SHUTDOWN) {
        splx(s);
        return;
    }
    
    //    refcnt_take(&sc->task_refs);
    if (!task_add(taskq, task)) {
        //        refcnt_rele_wake(&sc->task_refs);
    }
    splx(s);
}

void ItlIwm::
iwm_del_task(struct iwm_softc *sc, struct taskq *taskq, struct task *task)
{
    if (task_del(taskq, task)) {
        //        refcnt_rele(&sc->task_refs);
    }
}

int ItlIwm::
iwm_activate(struct iwm_softc *sc, int act)
{
    struct _ifnet *ifp = &sc->sc_ic.ic_if;

    switch (act) {
        case DVACT_QUIESCE:
            if (ifp->if_flags & IFF_RUNNING)
                iwm_stop(ifp);
            break;
        case DVACT_RESUME:
            return iwm_resume(sc);
        case DVACT_WAKEUP:
            if ((ifp->if_flags & (IFF_UP | IFF_RUNNING)) != IFF_UP)
                break;
            if (sc->sc_flags & IWM_FLAG_SHUTDOWN)
                return EBUSY;
            IWM_RESTART(sc, "enable", 0, 0);
            break;
    }
    return 0;
}

ItlFtm::Capabilities ItlIwm::ftmCapabilities()
{
    auto *sc = &com;
    ItlFtm::Capabilities caps = {};
    caps.initiator = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_FTM_CALIBRATED);
    caps.requestVersion = iwm_lookup_cmd_ver(sc, ItlFtm::LocationGroup, ItlFtm::RangeRequest);
    caps.responseVersion = IWM_FW_CMD_VER_UNKNOWN;
    for (int i = 0; i < sc->n_cmd_versions; ++i) {
        const auto &entry = sc->cmd_versions[i];
        if (entry.group != ItlFtm::LocationGroup) continue;
        if (entry.cmd == ItlFtm::RangeResponse && entry.notif_ver != IWM_FW_CMD_VER_UNKNOWN)
            caps.responseVersion = entry.notif_ver;
    }
    // Older MVM firmware predates the command-version TLV. Linux uses API bits 49 and 54 for these layouts.
    if (caps.requestVersion == IWM_FW_CMD_VER_UNKNOWN)
        caps.requestVersion = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_FTM_NEW_RANGE_REQ) ? 7 : 5;
    caps.rttAccuracy = isset(sc->sc_ucode_api, IWM_UCODE_TLV_API_FTM_RTT_ACCURACY);
    caps.secureLtf = isset(sc->sc_enabled_capa, IWM_UCODE_TLV_CAPA_SECURE_LTF_SUPPORT);
    if (caps.responseVersion == IWM_FW_CMD_VER_UNKNOWN)
        caps.responseVersion = caps.requestVersion == 5 ? 5 :
            caps.rttAccuracy ? 7 : 6;
    return caps;
}

int ItlIwm::setFtmKey(const ItlFtm::PeerKey &key)
{
    if (!getMainWorkLoop()->inGate())
        return getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
            return static_cast<ItlIwm *>(owner)->setFtmKey(*static_cast<const ItlFtm::PeerKey *>(arg));
        }, const_cast<ItlFtm::PeerKey *>(&key));
    return com.sc_ftm.setKey(key, ftmCapabilities(), com.sc_generation);
}

int ItlIwm::startFtm(const ItlFtm::Request &request, ItlFtm::Completion completion, void *context)
{
    if (!getMainWorkLoop()->inGate()) {
        struct Call { const ItlFtm::Request &request; ItlFtm::Completion completion; void *context; } call{request, completion, context};
        return getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
            auto &call = *static_cast<Call *>(arg);
            return static_cast<ItlIwm *>(owner)->startFtm(call.request, call.completion, call.context);
        }, &call);
    }
    auto *sc = &com;
    auto *ic = &sc->sc_ic;
    if (sc->sc_awdl_setting_up || sc->sc_awdl_stopping || !iwm_awdl_radio_ready(sc))
        return EBUSY;
    if (!request.count || request.count > ItlFtm::MaxPeers)
        return EINVAL;
    const bool awdl = sc->sc_awdl_listener_active;
    uint8_t channel;
    auto radioRequest = request;
    if (awdl) {
        channel = sc->sc_awdl_listener_chan;
        if (!channel || channel != ic->ic_awdl_listen_chan)
            return EBUSY;
    } else {
        if (ic->ic_state != IEEE80211_S_RUN || !ic->ic_bss || !ic->ic_bss->ni_chan ||
            ic->ic_bss->ni_chan == IEEE80211_CHAN_ANYC)
            return EBUSY;
        channel = ieee80211_chan2ieee(ic, ic->ic_bss->ni_chan);
        memcpy(radioRequest.bssid, ic->ic_bss->ni_bssid, 6);
    }
    const auto *source = awdl && ic->ic_awdl_addr_gen ? ic->ic_awdl_addr : ic->ic_myaddr;
    if (!request.useRadioSource && memcmp(source, request.source, 6)) return EINVAL;
    for (unsigned i = 0; i < request.count; ++i) {
        const auto &peer = request.peers[i];
        if (peer.protection != ItlFtm::Protection::None && ic->ic_state == IEEE80211_S_RUN &&
            !memcmp(peer.address, ic->ic_bss->ni_bssid, 6)) return ENOTSUP;
        if (peer.channel != channel || !isset(ic->ic_chan_active, channel)) return EBUSY;
        if (peer.band != (IEEE80211_IS_CHAN_2GHZ(&ic->ic_channels[channel]) ? 1 : 0)) return EINVAL;
    }
    struct timeval tv;
    getmicrouptime(&tv);
    const uint64_t now = uint64_t(tv.tv_sec) * 1000000 + tv.tv_usec;
    if (request.useRadioSource)
        memcpy(radioRequest.source, source, 6);
    ItlFtm::Command command;
    size_t length;
    auto &session = sc->sc_ftm;
    int error = session.begin(radioRequest, ftmCapabilities(), sc->sc_generation, now,
        completion, context, command, length);
    if (error) return error;
    const int generation = sc->sc_generation;
    const uint8_t token = session.token;
    uint32_t status = 0;
    error = iwm_send_cmd_pdu_status(sc, IWM_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeRequest),
        length, &command, &status);
    ItlFtm::erase(&command, sizeof(command));
    if (generation != sc->sc_generation) return ENXIO;
    ItlFtm::End deferred;
    if (const int result = session.submitted(generation, token, error, status, deferred))
        return result;
    if (deferred != ItlFtm::End::None)
        return abortFtm(request.cookie, deferred);
    struct timeval elapsed;
    getmicrouptime(&elapsed);
    const uint64_t afterCommand = uint64_t(elapsed.tv_sec) * 1000000 + elapsed.tv_usec;
    if (session.matches(generation, token) && session.ending == ItlFtm::End::None) {
        if (!timeout_add_msec(&sc->sc_ftm_timer, session.remainingMs(afterCommand))) {
            abortFtm(request.cookie, ItlFtm::End::Failed);
            return ENOMEM;
        }
    }
    return 0;
}

int ItlIwm::cancelFtm(uint64_t cookie)
{
    return abortFtm(cookie, ItlFtm::End::Cancelled);
}

int ItlIwm::abortFtm(uint64_t cookie, ItlFtm::End end)
{
    if (!getMainWorkLoop()->inGate())
        return getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *reason, void *, void *) -> IOReturn {
            return static_cast<ItlIwm *>(owner)->abortFtm(*static_cast<uint64_t *>(arg), *static_cast<ItlFtm::End *>(reason));
        }, &cookie, &end);
    auto *sc = &com;
    auto &session = sc->sc_ftm;
    if (!session.startAbort(cookie, end)) return ENOENT;
    if (session.submitting) return 0;
    const int generation = sc->sc_generation;
    const uint8_t token = session.token;
    const uint8_t command[4] = {token, 0, 0, 0};
    timeout_del(&sc->sc_ftm_timer);
    const int error = iwm_send_cmd_pdu(sc, IWM_WIDE_ID(ItlFtm::LocationGroup, ItlFtm::RangeAbort),
        0, sizeof(command), command);
    if (generation != sc->sc_generation) return ENXIO;
    session.aborted(generation, token, error);
    return error;
}

void ItlIwm::iwm_ftm_timeout(void *arg)
{
    auto *sc = static_cast<iwm_softc *>(arg);
    auto *that = static_cast<ItlIwm *>(sc->sc_dev.hal);
    that->getMainCommandGate()->runAction([](OSObject *owner, void *arg, void *, void *, void *) -> IOReturn {
        auto *sc = static_cast<iwm_softc *>(arg);
        auto &session = sc->sc_ftm;
        struct timeval tv;
        getmicrouptime(&tv);
        const uint64_t now = uint64_t(tv.tv_sec) * 1000000 + tv.tv_usec;
        if (!session.expired(sc->sc_generation, now))
            return kIOReturnSuccess;
        static_cast<ItlIwm *>(owner)->abortFtm(session.request.cookie, ItlFtm::End::Timeout);
        return kIOReturnSuccess;
    }, sc);
}

void ItlIwm::iwm_ftm_response(struct iwm_softc *sc, struct iwm_rx_packet *packet)
{
    auto &session = sc->sc_ftm;
    ItlFtm::Event event;
    if (session.receive(packet->data, iwm_rx_packet_payload_len(packet), sc->sc_generation, event)) return;
    if (event.end != ItlFtm::End::None)
        timeout_del(&sc->sc_ftm_timer);
    session.deliver(event);
}
