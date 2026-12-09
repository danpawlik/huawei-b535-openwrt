/* SPDX-License-Identifier: GPL-2.0-only
 * 4SMB scatter matches the bank encoder. The second BCH codeword is
 * logical[1040:2048] followed by the 32-byte logical spare (or 0xFF if
 * spare is NULL). Raw placement:
 *   logical[0:1040]     -> raw[0:1040]
 *   logical[1040:2034]  -> raw[1054:2048]
 *   logical[2034:2048]  -> raw[2050:2064]
 *   spare[0:2]          -> raw[2048:2050]  (marker columns, must be 0xFF)
 *   spare[2:32]         -> raw[2078:2108]
 *   parity              -> raw[1040:1054] and raw[2064:2078]
 * Bytes spare[2:4] and spare[20:32] must be 0xFF. A 0x00 marker is refused.
 */
#include <linux/errno.h>
#include <linux/string.h>
#ifndef __KERNEL__
#include <stdlib.h>
#include <linux/slab.h>
#endif
#include "native-record-spare32.h"

static int spare32_ok(const unsigned char *spare)
{
	unsigned i;
	if (!spare)
		return 0;
	if (spare[0] != 0xff || spare[1] != 0xff)
		return -EINVAL;
	for (i = 2; i < 4; i++)
		if (spare[i] != 0xff)
			return -EINVAL;
	for (i = 20; i < 32; i++)
		if (spare[i] != 0xff)
			return -EINVAL;
	return 0;
}

static void spare32_place(unsigned char raw[2112], const unsigned char *spare)
{
	unsigned i;
	const unsigned char *s = spare;
	unsigned char ff[32];
	if (!s) {
		memset(ff, 0xff, 32);
		s = ff;
	}
	raw[2048] = s[0];
	raw[2049] = s[1];
	for (i = 2; i < 32; i++)
		raw[2076 + i] = s[i];
}

int b535_native_record_encode_spare32_buf(struct b535_private_bch_control *bch,
	const unsigned char logical[2048], const unsigned char *spare32,
	unsigned char raw[2112], unsigned char data[1040])
{
	unsigned char mask[14] = {0}, ecc[14], ff[32];
	unsigned i, n = 0, step;
	int rc;
	const unsigned char *spare;
	if (!bch || !logical || !raw || !data || bch->m != 14 || bch->t != 8 ||
	    bch->ecc_bits != 112 || bch->ecc_bytes != 14 || !bch->swap_bits)
		return -EINVAL;
	rc = spare32_ok(spare32);
	if (rc)
		return rc;
	if (spare32) {
		spare = spare32;
	} else {
		memset(ff, 0xff, 32);
		spare = ff;
	}
	memset(raw, 255, 2112);
	for (i = 0; i < 1040; i++)
		raw[i] = logical[n++];
	for (i = 1054; i < 2048; i++)
		raw[i] = logical[n++];
	for (i = 2050; i < 2064; i++)
		raw[i] = logical[n++];
	if (n != 2048)
		return -EINVAL;
	spare32_place(raw, spare32);
	memset(data, 255, 1040);
	b535_private_bch_encode(bch, data, 1040, mask);
	for (i = 0; i < 14; i++)
		mask[i] ^= 255;
	for (step = 0; step < 2; step++) {
		memset(data, 255, 1040);
		if (step == 0) {
			memcpy(data, logical, 1040);
		} else {
			memcpy(data, logical + 1040, 1008);
			memcpy(data + 1008, spare, 32);
		}
		memset(ecc, 0, sizeof(ecc));
		b535_private_bch_encode(bch, data, 1040, ecc);
		for (i = 0; i < 14; i++)
			raw[(step ? 2064 : 1040) + i] = ecc[i] ^ mask[i];
	}
	return 0;
}

int b535_native_record_encode_spare32(struct b535_private_bch_control *bch,
	const unsigned char logical[2048], const unsigned char *spare32,
	unsigned char raw[2112])
{
	unsigned char *data;
	int rc;
	if (!raw)
		return -EINVAL;
	data = kmalloc(1040, GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	rc = b535_native_record_encode_spare32_buf(bch, logical, spare32, raw, data);
	kfree(data);
	return rc;
}
