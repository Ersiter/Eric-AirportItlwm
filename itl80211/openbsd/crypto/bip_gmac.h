/*
 * BIP-GMAC frame preprocessing shared with host tests.
 */

#ifndef _BIP_GMAC_HELPERS_H_
#define _BIP_GMAC_HELPERS_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BIP_GMAC_AAD_LEN	20
#define BIP_GMAC_NONCE_LEN	12
#define BIP_GMAC_MMIE_MIC_LEN	16
#define BIP_GMAC_MMIE_LEN	26

static inline void
bip_gmac_aad(uint8_t aad[BIP_GMAC_AAD_LEN], const uint8_t fc[2],
    const uint8_t addr1[6], const uint8_t addr2[6],
    const uint8_t addr3[6])
{
	memcpy(aad, fc, 2);
	memcpy(aad + 2, addr1, 6);
	memcpy(aad + 8, addr2, 6);
	memcpy(aad + 14, addr3, 6);
}

static inline void
bip_gmac_nonce(uint8_t nonce[BIP_GMAC_NONCE_LEN],
    const uint8_t transmitter[6],
    const uint8_t ipn[6])
{
	memcpy(nonce, transmitter, 6);
	for (size_t i = 0; i < 6; i++)
		nonce[6 + i] = ipn[5 - i];
}

static inline void
bip_gmac_write_mmie(uint8_t mmie[BIP_GMAC_MMIE_LEN], uint16_t key_id,
    uint64_t ipn)
{
	mmie[0] = 76;	/* MMIE element ID */
	mmie[1] = BIP_GMAC_MMIE_LEN - 2;
	mmie[2] = key_id;
	mmie[3] = key_id >> 8;
	for (size_t i = 0; i < 6; i++)
		mmie[4 + i] = ipn >> (i * 8);
	memset(mmie + 10, 0, BIP_GMAC_MMIE_MIC_LEN);
}

static inline int
bip_gmac_read_mmie(const uint8_t *mmie, size_t len, uint8_t ipn[6],
    uint8_t mic[BIP_GMAC_MMIE_MIC_LEN])
{
	if (len < BIP_GMAC_MMIE_LEN ||
	    mmie[0] != 76 || mmie[1] != BIP_GMAC_MMIE_LEN - 2)
		return -1;
	memcpy(ipn, mmie + 4, 6);
	memcpy(mic, mmie + 10, BIP_GMAC_MMIE_MIC_LEN);
	return 0;
}

static inline void
bip_gmac_mask_beacon(uint8_t *data, size_t len, int beacon)
{
	if (beacon && len >= 8)
		memset(data, 0, 8);
}

#endif
