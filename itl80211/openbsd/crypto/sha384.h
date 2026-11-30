/*
 * SHA-384 HMAC helpers for IEEE 802.11 Suite-B-192.
 */

#ifndef _SHA384_HELPERS_H_
#define _SHA384_HELPERS_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "cleanse.h"
#include "sha2.h"

static inline void
sha384_hmac_vector(const uint8_t *key, size_t key_len, size_t num_elem,
    const uint8_t *const *addr, const size_t *len,
    uint8_t digest[SHA384_DIGEST_LENGTH])
{
	SHA2_CTX ctx;
	uint8_t k0[SHA384_BLOCK_LENGTH] = {0};
	uint8_t ipad[SHA384_BLOCK_LENGTH];
	uint8_t opad[SHA384_BLOCK_LENGTH];
	uint8_t inner[SHA384_DIGEST_LENGTH];

	if (key_len > sizeof(k0)) {
		SHA384Init(&ctx);
		SHA384Update(&ctx, key, key_len);
		SHA384Final(k0, &ctx);
	} else {
		memcpy(k0, key, key_len);
	}
	for (size_t i = 0; i < sizeof(k0); i++) {
		ipad[i] = k0[i] ^ 0x36;
		opad[i] = k0[i] ^ 0x5c;
	}

	SHA384Init(&ctx);
	SHA384Update(&ctx, ipad, sizeof(ipad));
	for (size_t i = 0; i < num_elem; i++)
		SHA384Update(&ctx, addr[i], len[i]);
	SHA384Final(inner, &ctx);

	SHA384Init(&ctx);
	SHA384Update(&ctx, opad, sizeof(opad));
	SHA384Update(&ctx, inner, sizeof(inner));
	SHA384Final(digest, &ctx);

	crypto_cleanse(k0, sizeof(k0));
	crypto_cleanse(ipad, sizeof(ipad));
	crypto_cleanse(opad, sizeof(opad));
	crypto_cleanse(inner, sizeof(inner));
	crypto_cleanse(&ctx, sizeof(ctx));
}

static inline void
sha384_prf(const uint8_t *key, size_t key_len, const uint8_t *label,
    size_t label_len, const uint8_t *data, size_t data_len, uint8_t *out,
    size_t out_len)
{
	uint8_t digest[SHA384_DIGEST_LENGTH];
	uint8_t counter_le[2];
	uint8_t length_le[2];
	const uint8_t *addr[4];
	size_t len[4];
	size_t off = 0;
	uint16_t counter = 1;

	counter_le[0] = (uint16_t)(out_len * 8);
	counter_le[1] = (uint16_t)(out_len * 8) >> 8;
	length_le[0] = counter_le[0];
	length_le[1] = counter_le[1];
	addr[0] = counter_le;
	len[0] = sizeof(counter_le);
	addr[1] = label;
	len[1] = label_len;
	addr[2] = data;
	len[2] = data_len;
	addr[3] = length_le;
	len[3] = sizeof(length_le);

	while (off < out_len) {
		size_t take = out_len - off < sizeof(digest) ?
		    out_len - off : sizeof(digest);

		counter_le[0] = counter;
		counter_le[1] = counter >> 8;
		sha384_hmac_vector(key, key_len, 4, addr, len, digest);
		memcpy(out + off, digest, take);
		off += take;
		counter++;
	}
	crypto_cleanse(digest, sizeof(digest));
}

static inline void
sha384_suite_b_pmkid(const uint8_t *kck, size_t kck_len, const uint8_t *aa,
    const uint8_t *spa, uint8_t pmkid[16])
{
	static const uint8_t name[8] = {
		'P', 'M', 'K', ' ', 'N', 'a', 'm', 'e'
	};
	const uint8_t *addr[3] = {name, aa, spa};
	const size_t len[3] = {sizeof(name), 6, 6};
	uint8_t digest[SHA384_DIGEST_LENGTH];

	sha384_hmac_vector(kck, kck_len, 3, addr, len, digest);
	memcpy(pmkid, digest, 16);
	crypto_cleanse(digest, sizeof(digest));
}

#endif
