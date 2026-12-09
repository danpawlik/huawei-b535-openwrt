/* SPDX-License-Identifier: GPL-2.0-only
 * Host/kernel-shaped witness encoder. Does not issue NAND commands.
 * spare == NULL keeps the bank layout: the second codeword is padded 0xFF.
 * spare32 is included in the second 1040-byte codeword as
 * logical[1040:2048] || spare32. Bad-block columns must stay 0xFF.
 */
#ifndef B535_NATIVE_RECORD_SPARE32_H
#define B535_NATIVE_RECORD_SPARE32_H
#include <linux/b535-bch.h>
int b535_native_record_encode_spare32(struct b535_private_bch_control *bch,
	const unsigned char logical[2048], const unsigned char *spare32,
	unsigned char raw[2112]);
int b535_native_record_encode_spare32_buf(struct b535_private_bch_control *bch,
	const unsigned char logical[2048], const unsigned char *spare32,
	unsigned char raw[2112], unsigned char data[1040]);
#endif
