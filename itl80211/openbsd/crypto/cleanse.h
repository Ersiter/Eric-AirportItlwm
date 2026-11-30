/*
 * Portable, non-elidable cleanup for cryptographic scratch buffers.
 */

#ifndef _CRYPTO_CLEANSE_H_
#define _CRYPTO_CLEANSE_H_

#include <stddef.h>
#include <stdint.h>

static inline void
crypto_cleanse(void *ptr, size_t len)
{
	volatile uint8_t *p = (volatile uint8_t *)ptr;

	while (len-- != 0)
		*p++ = 0;
}

#endif
