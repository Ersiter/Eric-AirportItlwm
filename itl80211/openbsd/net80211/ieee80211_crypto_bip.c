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
/*	$OpenBSD: ieee80211_crypto_bip.c,v 1.10 2018/11/09 14:14:31 claudio Exp $	*/

/*-
 * Copyright (c) 2008 Damien Bergamini <damien.bergamini@free.fr>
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

/*
 * This code implements the Broadcast/Multicast Integrity Protocol (BIP)
 * defined in IEEE P802.11w/D7.0 section 8.3.4.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/mbuf.h>
#include <sys/malloc.h>
#include <sys/kernel.h>
#include <sys/socket.h>
#include <sys/endian.h>

#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_media.h>

#include <netinet/in.h>
#include <netinet/if_ether.h>

#include <net80211/ieee80211_var.h>
#include <net80211/ieee80211_crypto.h>
#include <net80211/ieee80211_priv.h>

#include <crypto/aes.h>
#include <crypto/cmac.h>
#include <crypto/bip_gmac.h>

/* BIP software crypto context */
struct ieee80211_bip_ctx {
	enum ieee80211_cipher cipher;
	union {
		AES_CMAC_CTX cmac;
		AES_CTX aes;
	} u;
};

/*
 * Initialize software crypto context.  This function can be overridden
 * by drivers doing hardware crypto.
 */
int
ieee80211_bip_set_key(struct ieee80211com *ic, struct ieee80211_key *k)
{
	struct ieee80211_bip_ctx *ctx;

	ctx = (struct ieee80211_bip_ctx *)malloc(sizeof(*ctx), 0, 0);
	if (ctx == NULL)
		return ENOMEM;
	ctx->cipher = k->k_cipher;
	if (k->k_cipher == IEEE80211_CIPHER_BIP)
		AES_CMAC_SetKey(&ctx->u.cmac, k->k_key);
	else if (k->k_cipher == IEEE80211_CIPHER_BIP_GMAC_128)
		AES_Setkey(&ctx->u.aes, k->k_key, 16);
	else if (k->k_cipher == IEEE80211_CIPHER_BIP_GMAC_256)
		AES_Setkey(&ctx->u.aes, k->k_key, 32);
	else {
		free(ctx);
		return EINVAL;
	}
	k->k_priv = ctx;
	return 0;
}

void
ieee80211_bip_delete_key(struct ieee80211com *ic, struct ieee80211_key *k)
{
	if (k->k_priv != NULL) {
		explicit_bzero(k->k_priv, sizeof(struct ieee80211_bip_ctx));
		free(k->k_priv);
	}
	k->k_priv = NULL;
}

/* pseudo-header used for BIP MIC computation */
struct ieee80211_bip_frame {
	u_int8_t	i_fc[2];
	u_int8_t	i_addr1[IEEE80211_ADDR_LEN];
	u_int8_t	i_addr2[IEEE80211_ADDR_LEN];
	u_int8_t	i_addr3[IEEE80211_ADDR_LEN];
} __packed;

static void
ieee80211_bip_gmac_data(u_int8_t *dst, const struct ieee80211_frame *wh,
    const u_int8_t *src, size_t len)
{
	memcpy(dst, src, len);
	bip_gmac_mask_beacon(dst, len,
	    (wh->i_fc[0] & IEEE80211_FC0_SUBTYPE_MASK) ==
	    IEEE80211_FC0_SUBTYPE_BEACON);
}

mbuf_t
ieee80211_bip_encap(struct ieee80211com *ic, mbuf_t m0,
    struct ieee80211_key *k)
{
	struct ieee80211_bip_ctx *ctx = (struct ieee80211_bip_ctx *)k->k_priv;
	struct ieee80211_bip_frame aad;
	struct ieee80211_frame *wh;
	u_int8_t *mmie, mic[AES_CMAC_DIGEST_LENGTH];
	mbuf_t m;
    mbuf_t temp;

	wh = mtod(m0, struct ieee80211_frame *);
	if (ctx->cipher != IEEE80211_CIPHER_BIP) {
		u_int8_t nonce[BIP_GMAC_NONCE_LEN];
		u_int8_t *gm_data = NULL;
		size_t mmie_len = ieee80211_cipher_mmie_len(k->k_cipher);
		size_t body_len = mbuf_len(m0) - sizeof(*wh);
		u_int8_t aad_gmac[BIP_GMAC_AAD_LEN];
		u_int8_t fc[2];

		if (mmie_len != BIP_GMAC_MMIE_LEN)
			goto nospace;
		/* Clear the output-path Protected-bit hint for group MMPDUs. */
		wh->i_fc[1] &= ~IEEE80211_FC1_PROTECTED;
		fc[0] = wh->i_fc[0];
		fc[1] = wh->i_fc[1] & ~(IEEE80211_FC1_RETRY |
		    IEEE80211_FC1_PWR_MGT | IEEE80211_FC1_MORE_DATA);
		bip_gmac_aad(aad_gmac, fc, wh->i_addr1, wh->i_addr2, wh->i_addr3);
		gm_data = (u_int8_t *)malloc(body_len + mmie_len, 0, M_NOWAIT);
		if (gm_data == NULL)
			goto nospace;
		ieee80211_bip_gmac_data(gm_data, wh, (u_int8_t *)&wh[1],
		    body_len);
		mmie = gm_data + body_len;
		bip_gmac_write_mmie(mmie, k->k_id, k->k_tsc);
		bip_gmac_nonce(nonce, wh->i_addr2, mmie + 4);
		if (ieee80211_gmac(k->k_key, k->k_len, nonce, sizeof(nonce),
		    aad_gmac, sizeof(aad_gmac), gm_data, body_len + mmie_len,
		    mmie + 10) != 0) {
			explicit_bzero(gm_data, body_len + mmie_len);
			free(gm_data);
			mbuf_freem(m0);
			return NULL;
		}
		if (mbuf_trailingspace(m0) < mmie_len) {
			temp = NULL;
			if (mbuf_mclget(MBUF_DONTWAIT, mbuf_type(m0), &temp) != 0 ||
			    temp == NULL)
				goto gmac_nospace;
			mbuf_setnext(m0, temp);
			m = temp;
			mbuf_setlen(m, 0);
		} else {
			m = m0;
		}
		memcpy(mtod(m, u_int8_t *) + mbuf_len(m), mmie, mmie_len);
		explicit_bzero(gm_data, body_len + mmie_len);
		free(gm_data);
		mbuf_setlen(m, mbuf_len(m) + mmie_len);
		mbuf_pkthdr_setlen(m0, mbuf_pkthdr_len(m0) + mmie_len);
		k->k_tsc++;
		return m0;

gmac_nospace:
		explicit_bzero(gm_data, body_len + mmie_len);
		free(gm_data);
		goto nospace;
	}
	_KASSERT((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) ==
	    IEEE80211_FC0_TYPE_MGT);
	/* clear Protected bit from group management frames */
	wh->i_fc[1] &= ~IEEE80211_FC1_PROTECTED;

	/* construct AAD (additional authenticated data) */
	aad.i_fc[0] = wh->i_fc[0];
	aad.i_fc[1] = wh->i_fc[1] & ~(IEEE80211_FC1_RETRY |
	    IEEE80211_FC1_PWR_MGT | IEEE80211_FC1_MORE_DATA);
	/* XXX 11n may require clearing the Order bit too */
	IEEE80211_ADDR_COPY(aad.i_addr1, wh->i_addr1);
	IEEE80211_ADDR_COPY(aad.i_addr2, wh->i_addr2);
	IEEE80211_ADDR_COPY(aad.i_addr3, wh->i_addr3);

	AES_CMAC_Init(&ctx->u.cmac);
	AES_CMAC_Update(&ctx->u.cmac, (u_int8_t *)&aad, sizeof aad);
	AES_CMAC_Update(&ctx->u.cmac, (u_int8_t *)&wh[1],
	    mbuf_len(m0) - sizeof(*wh));

	m = m0;
	/* reserve trailing space for MMIE */
	if (mbuf_trailingspace(m) < IEEE80211_MMIE_LEN) {
        temp = NULL;
        mbuf_mclget(MBUF_DONTWAIT, mbuf_type(m), &temp);
		if (temp == NULL)
			goto nospace;
        mbuf_setnext(m, temp);
		m = temp;
        mbuf_setlen(m, 0);
	}

	/* construct Management MIC IE */
	mmie = mtod(m, u_int8_t *) + mbuf_len(m);
	mmie[0] = IEEE80211_ELEMID_MMIE;
	mmie[1] = 16;
	LE_WRITE_2(&mmie[2], k->k_id);
	LE_WRITE_6(&mmie[4], k->k_tsc);
	memset(&mmie[10], 0, 8);	/* MMIE MIC field set to 0 */

	AES_CMAC_Update(&ctx->u.cmac, mmie, IEEE80211_MMIE_LEN);
	AES_CMAC_Final(mic, &ctx->u.cmac);
	/* truncate AES-128-CMAC to 64-bit */
	memcpy(&mmie[10], mic, 8);

    mbuf_setlen(m, mbuf_len(m) + IEEE80211_MMIE_LEN);
    mbuf_pkthdr_setlen(m0, mbuf_pkthdr_len(m0) + IEEE80211_MMIE_LEN);

	k->k_tsc++;

	return m0;
 nospace:
	ic->ic_stats.is_tx_nombuf++;
	mbuf_freem(m0);
	return NULL;
}

mbuf_t
ieee80211_bip_decap(struct ieee80211com *ic, mbuf_t m0,
    struct ieee80211_key *k)
{
	struct ieee80211_bip_ctx *ctx = (struct ieee80211_bip_ctx *)k->k_priv;
	struct ieee80211_frame *wh;
	struct ieee80211_bip_frame aad;
	u_int8_t *mmie, mic0[8], mic[AES_CMAC_DIGEST_LENGTH];
	u_int64_t ipn;

	wh = mtod(m0, struct ieee80211_frame *);
	if (ctx->cipher != IEEE80211_CIPHER_BIP) {
		u_int8_t aad_gmac[BIP_GMAC_AAD_LEN];
		u_int8_t nonce[BIP_GMAC_NONCE_LEN];
		u_int8_t mic[BIP_GMAC_MMIE_MIC_LEN];
		u_int8_t mic0[BIP_GMAC_MMIE_MIC_LEN];
		u_int8_t ipn_bytes[6];
		u_int8_t *gm_data = NULL;
		u_int8_t fc[2];
		size_t mmie_len = ieee80211_cipher_mmie_len(k->k_cipher);
		size_t auth_len;
		u_int64_t ipn;

		if (mbuf_len(m0) < sizeof(*wh) + mmie_len)
			goto drop;
		mmie = mtod(m0, u_int8_t *) + mbuf_len(m0) - mmie_len;
		if (bip_gmac_read_mmie(mmie, mmie_len, ipn_bytes, mic0) != 0)
			goto drop;
		ipn = LE_READ_6(ipn_bytes);
		if (ipn <= k->k_mgmt_rsc)
			goto replay;
		memset(mmie + 10, 0, BIP_GMAC_MMIE_MIC_LEN);
		auth_len = mbuf_len(m0) - sizeof(*wh);
		gm_data = (u_int8_t *)malloc(auth_len, 0, M_NOWAIT);
		if (gm_data == NULL) {
			ic->ic_stats.is_rx_nombuf++;
			goto drop;
		}
		ieee80211_bip_gmac_data(gm_data, wh, (u_int8_t *)&wh[1],
		    auth_len);
		fc[0] = wh->i_fc[0];
		fc[1] = wh->i_fc[1] & ~(IEEE80211_FC1_RETRY |
		    IEEE80211_FC1_PWR_MGT | IEEE80211_FC1_MORE_DATA);
		bip_gmac_aad(aad_gmac, fc, wh->i_addr1, wh->i_addr2, wh->i_addr3);
		bip_gmac_nonce(nonce, wh->i_addr2, ipn_bytes);
		if (ieee80211_gmac(k->k_key, k->k_len, nonce, sizeof(nonce),
		    aad_gmac, sizeof(aad_gmac), gm_data, auth_len, mic) != 0 ||
		    timingsafe_bcmp(mic, mic0, sizeof(mic)) != 0)
			goto mic_error;
		explicit_bzero(gm_data, auth_len);
		free(gm_data);
		k->k_mgmt_rsc = ipn;
		mbuf_adj(m0, -mmie_len);
		return m0;
replay:
		ic->ic_stats.is_cmac_replays++;
drop:
		mbuf_freem(m0);
		return NULL;
mic_error:
		if (gm_data != NULL) {
			explicit_bzero(gm_data, auth_len);
			free(gm_data);
		}
		ic->ic_stats.is_cmac_icv_errs++;
		mbuf_freem(m0);
		return NULL;
	}
	_KASSERT((wh->i_fc[0] & IEEE80211_FC0_TYPE_MASK) ==
	    IEEE80211_FC0_TYPE_MGT);

	/*
	 * It is assumed that management frames are contiguous and that
	 * the mbuf length has already been checked to contain at least
	 * a header and a MMIE (checked in ieee80211_decrypt()).
	 */
	_KASSERT(m0->m_len >= sizeof(*wh) + IEEE80211_MMIE_LEN);
	mmie = mtod(m0, u_int8_t *) + mbuf_len(m0) - IEEE80211_MMIE_LEN;

	ipn = LE_READ_6(&mmie[4]);
	if (ipn <= k->k_mgmt_rsc) {
		/* replayed frame, discard */
		ic->ic_stats.is_cmac_replays++;
		mbuf_freem(m0);
		return NULL;
	}

	/* save and mask MMIE MIC field to 0 */
	memcpy(mic0, &mmie[10], 8);
	memset(&mmie[10], 0, 8);

	/* construct AAD (additional authenticated data) */
	aad.i_fc[0] = wh->i_fc[0];
	aad.i_fc[1] = wh->i_fc[1] & ~(IEEE80211_FC1_RETRY |
	    IEEE80211_FC1_PWR_MGT | IEEE80211_FC1_MORE_DATA);
	/* XXX 11n may require clearing the Order bit too */
	IEEE80211_ADDR_COPY(aad.i_addr1, wh->i_addr1);
	IEEE80211_ADDR_COPY(aad.i_addr2, wh->i_addr2);
	IEEE80211_ADDR_COPY(aad.i_addr3, wh->i_addr3);

	/* compute MIC */
	AES_CMAC_Init(&ctx->u.cmac);
	AES_CMAC_Update(&ctx->u.cmac, (u_int8_t *)&aad, sizeof aad);
	AES_CMAC_Update(&ctx->u.cmac, (u_int8_t *)&wh[1],
	    mbuf_len(m0) - sizeof(*wh));
	AES_CMAC_Final(mic, &ctx->u.cmac);

	/* check that MIC matches the one in MMIE */
	if (timingsafe_bcmp(mic, mic0, 8) != 0) {
		ic->ic_stats.is_cmac_icv_errs++;
		mbuf_freem(m0);
		return NULL;
	}
	/*
	 * There is no need to trim the MMIE from the mbuf since it is
	 * an information element and will be ignored by upper layers.
	 * We do it anyway as it is cheap to do it here and because it
	 * may be confused with fixed fields by upper layers.
	 */
	mbuf_adj(m0, -IEEE80211_MMIE_LEN);

	/* update last seen packet number (MIC is validated) */
	k->k_mgmt_rsc = ipn;

	return m0;
}
