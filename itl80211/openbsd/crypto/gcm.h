/*
 * AES-GCM primitives shared by 802.11 GCMP and GMAC.
 */

#ifndef _AES_GCM_H_
#define _AES_GCM_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "aes.h"
#include "cleanse.h"

static inline void
aes_gcm_inc32(uint8_t block[16])
{
	uint32_t v = ((uint32_t)block[12] << 24) |
	    ((uint32_t)block[13] << 16) |
	    ((uint32_t)block[14] << 8) | block[15];

	v++;
	block[12] = v >> 24;
	block[13] = v >> 16;
	block[14] = v >> 8;
	block[15] = v;
}

static inline void
aes_gcm_xor(uint8_t *dst, const uint8_t *src)
{
	for (int i = 0; i < 16; i++)
		dst[i] ^= src[i];
}

static inline void
aes_gcm_shift_right(uint8_t v[16])
{
	uint8_t carry = 0;

	for (int i = 0; i < 16; i++) {
		uint8_t next = v[i] & 1;
		v[i] = (v[i] >> 1) | (carry << 7);
		carry = next;
	}
}

static inline void
aes_gcm_gf_mult(const uint8_t x[16], const uint8_t y[16], uint8_t z[16])
{
	uint8_t v[16];

	memset(z, 0, 16);
	memcpy(v, y, sizeof(v));
	for (int i = 0; i < 16; i++) {
		for (int j = 0; j < 8; j++) {
			if (x[i] & (0x80 >> j))
				aes_gcm_xor(z, v);
			if (v[15] & 1) {
				aes_gcm_shift_right(v);
				v[0] ^= 0xe1;
			} else {
				aes_gcm_shift_right(v);
			}
		}
	}
}

static inline void
aes_gcm_ghash(const uint8_t h[16], const uint8_t *x, size_t len,
    uint8_t y[16])
{
	uint8_t block[16];
	size_t off = 0;

	while (off < len) {
		size_t take = len - off < sizeof(block) ? len - off : sizeof(block);

		memset(block, 0, sizeof(block));
		memcpy(block, x + off, take);
		aes_gcm_xor(y, block);
		aes_gcm_gf_mult(y, h, block);
		memcpy(y, block, sizeof(block));
		off += take;
	}
}

static inline void
aes_gcm_ghash2(const uint8_t h[16], const uint8_t *a, size_t a_len,
    const uint8_t *b, size_t b_len, uint8_t y[16])
{
	uint8_t block[16] = {0};
	size_t total = a_len + b_len;
	size_t off = 0;

	while (off < total) {
		size_t take = total - off < sizeof(block) ? total - off : sizeof(block);

		memset(block, 0, sizeof(block));
		for (size_t i = 0; i < take; i++) {
			size_t pos = off + i;

			block[i] = pos < a_len ? a[pos] : b[pos - a_len];
		}
		aes_gcm_xor(y, block);
		aes_gcm_gf_mult(y, h, block);
		memcpy(y, block, sizeof(block));
		off += take;
	}
}

static inline void
aes_gcm_gctr(AES_CTX *aes, const uint8_t icb[16], const uint8_t *in,
    size_t len, uint8_t *out)
{
	uint8_t counter[16];
	uint8_t stream[16];
	size_t off = 0;

	memcpy(counter, icb, sizeof(counter));
	while (off < len) {
		size_t take = len - off < sizeof(stream) ? len - off : sizeof(stream);

		AES_Encrypt(aes, counter, stream);
		for (size_t i = 0; i < take; i++)
			out[off + i] = in[off + i] ^ stream[i];
		aes_gcm_inc32(counter);
		off += take;
	}
	crypto_cleanse(counter, sizeof(counter));
	crypto_cleanse(stream, sizeof(stream));
}

static inline void
aes_gcm_tag(AES_CTX *aes, const uint8_t j0[16], const uint8_t *aad,
    size_t aad_len, const uint8_t *crypt, size_t crypt_len, uint8_t tag[16])
{
	uint8_t h[16] = {0};
	uint8_t s[16] = {0};
	uint8_t lengths[16] = {0};
	const uint8_t zero[16] = {0};
	uint64_t aad_bits = (uint64_t)aad_len * 8;
	uint64_t crypt_bits = (uint64_t)crypt_len * 8;

	AES_Encrypt(aes, zero, h);
	aes_gcm_ghash(h, aad, aad_len, s);
	aes_gcm_ghash(h, crypt, crypt_len, s);
	for (int i = 0; i < 8; i++) {
		lengths[i] = aad_bits >> (56 - i * 8);
		lengths[8 + i] = crypt_bits >> (56 - i * 8);
	}
	aes_gcm_ghash(h, lengths, sizeof(lengths), s);
	aes_gcm_gctr(aes, j0, s, sizeof(s), tag);
	crypto_cleanse(h, sizeof(h));
	crypto_cleanse(s, sizeof(s));
	crypto_cleanse(lengths, sizeof(lengths));
}

static inline void
aes_gcm_encrypt(AES_CTX *aes, const uint8_t j0[16], const uint8_t *aad,
    size_t aad_len, const uint8_t *plain, size_t plain_len, uint8_t *crypt,
    uint8_t tag[16])
{
	uint8_t counter[16];

	memcpy(counter, j0, sizeof(counter));
	aes_gcm_inc32(counter);
	aes_gcm_gctr(aes, counter, plain, plain_len, crypt);
	aes_gcm_tag(aes, j0, aad, aad_len, crypt, plain_len, tag);
	crypto_cleanse(counter, sizeof(counter));
}

static inline void
aes_gmac_tag(AES_CTX *aes, const uint8_t j0[16], const uint8_t *aad,
    size_t aad_len, const uint8_t *data, size_t data_len, uint8_t tag[16])
{
	uint8_t h[16] = {0};
	uint8_t s[16] = {0};
	uint8_t lengths[16] = {0};
	const uint8_t zero[16] = {0};
	uint64_t aad_bits = (uint64_t)(aad_len + data_len) * 8;

	AES_Encrypt(aes, zero, h);
	aes_gcm_ghash2(h, aad, aad_len, data, data_len, s);
	for (int i = 0; i < 8; i++)
		lengths[i] = aad_bits >> (56 - i * 8);
	aes_gcm_ghash(h, lengths, sizeof(lengths), s);
	aes_gcm_gctr(aes, j0, s, sizeof(s), tag);
	crypto_cleanse(h, sizeof(h));
	crypto_cleanse(s, sizeof(s));
	crypto_cleanse(lengths, sizeof(lengths));
}

static inline int
aes_gcm_equal(const uint8_t a[16], const uint8_t b[16])
{
	volatile uint8_t diff = 0;

	for (int i = 0; i < 16; i++)
		diff |= a[i] ^ b[i];
	return diff != 0;
}

static inline int
aes_gcm_decrypt(AES_CTX *aes, const uint8_t j0[16], const uint8_t *aad,
    size_t aad_len, const uint8_t *crypt, size_t crypt_len,
    const uint8_t tag[16], uint8_t *plain)
{
	uint8_t counter[16];
	uint8_t expected[16];
	int mismatch;

	memcpy(counter, j0, sizeof(counter));
	aes_gcm_inc32(counter);
	aes_gcm_gctr(aes, counter, crypt, crypt_len, plain);
	aes_gcm_tag(aes, j0, aad, aad_len, crypt, crypt_len, expected);
	mismatch = aes_gcm_equal(expected, tag);
	crypto_cleanse(counter, sizeof(counter));
	crypto_cleanse(expected, sizeof(expected));
	return mismatch;
}

#endif
