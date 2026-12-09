/* SPDX-License-Identifier: GPL-2.0-only
 * Enabled path follows b535_writer_command (native V4):
 *   CFG stays 0x483 for program and becomes saved&~0xf00 (0x083) for erase,
 *   ECC register 0xc4 must read 0x222 before either OP,
 *   command word 0x701080 / OP 0xa7d for program, 0x70d060 / OP 0x66d for erase,
 *   issued counter increments before the OP write,
 *   wait is the caller's bounded hi6932_nand_ro_wait,
 *   status bit 8 after completion is failure,
 *   uncertain completion latches and skips restore, retry, and readback.
 * Source buffer is logical 2048 || spare 32 || 0xFF through 2112.
 * Gate 0 returns -EROFS and does not call ops.
 */
#include "online-pilot.h"
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif

static bool g_fault;
static bool g_programmed;
static bool g_acked;
static bool g_erased;
static bool g_block_ff;
static uint32_t g_token;
static unsigned g_programs;

bool b535_online_pilot_faulted(void)
{
	return g_fault;
}

static int spare_ok(const uint8_t *spare)
{
	unsigned i;
	if (!spare)
		return 0;
	if (spare[0] != 0xff || spare[1] != 0xff)
		return -B535_PILOT_EOPNOTSUPP;
	for (i = 2; i < 4; i++)
		if (spare[i] != 0xff)
			return -B535_PILOT_EINVAL;
	for (i = 20; i < 32; i++)
		if (spare[i] != 0xff)
			return -B535_PILOT_EINVAL;
	return 0;
}

static int in_online(uint32_t off, uint32_t len)
{
	if (len == 0 || off >= B535_CHIP_SIZE)
		return -B535_PILOT_EPERM;
	if ((uint64_t)off + len > B535_CHIP_SIZE)
		return -B535_PILOT_EPERM;
	if (off < B535_ONLINE_START || off + len > B535_ONLINE_END)
		return -B535_PILOT_EPERM;
	return 0;
}

static int prove_block(const struct b535_pilot_ops *ops)
{
	uint8_t *page = ops ? ops->scratch : NULL;
	uint32_t row, i, b;
	int rc;
	if (g_block_ff)
		return 0;
	if (!ops || !ops->read_raw || !page)
		return -B535_PILOT_EINVAL;
	row = B535_ONLINE_PILOT_PAGE;
	for (i = 0; i < (B535_ERASE_SIZE / B535_PAGE_DATA); i++) {
		memset(page, 0, 2112);
		rc = ops->read_raw(ops->ctx, row + i, page);
		if (rc)
			return rc;
		for (b = 0; b < 2112; b++)
			if (page[b] != 0xff)
				return -B535_PILOT_EROFS;
	}
	g_block_ff = true;
	return 0;
}

static int gates(const struct b535_pilot_ops *ops, uint32_t *cfg)
{
	uint32_t c, ecc;
	if (!ops || !ops->reg_read || !ops->reg_write || !ops->wait || !ops->faulted || !ops->issued)
		return -B535_PILOT_EINVAL;
	if (!ops->lock_held)
		return -B535_PILOT_EPERM;
	if (g_fault || *ops->faulted)
		return -B535_PILOT_EIO;
	c = ops->reg_read(ops->ctx, 0);
	ecc = ops->reg_read(ops->ctx, 0xc4);
	if (c != 0x483 || ecc != 0x222) {
		g_fault = true;
		*ops->faulted = true;
		return -B535_PILOT_EIO;
	}
	*cfg = c;
	return 0;
}

static int finish_op(const struct b535_pilot_ops *ops, const uint32_t saved[6])
{
	static const uint32_t offs[6] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};
	uint32_t status;
	unsigned i;
	int rc = ops->wait(ops->ctx);
	if (!rc) {
		status = ops->reg_read(ops->ctx, 0x20);
		if (status & (1u << 8))
			rc = -B535_PILOT_EIO;
	}
	if (rc) {
		g_fault = true;
		*ops->faulted = true;
		return -B535_PILOT_EIO;
	}
	for (i = 0; i < 6; i++)
		ops->reg_write(ops->ctx, offs[i], saved[i]);
	return 0;
}

int b535_online_pilot_program(const struct b535_pilot_ops *ops,
	uint32_t chip_off, const uint8_t logical[2048], const uint8_t *spare32,
	uint32_t *token)
{
	uint8_t *src;
	uint8_t ff[32];
	uint32_t saved[6], cfg, row;
	static const uint32_t offs[6] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};
	unsigned i;
	int rc;
	if (token)
		*token = 0;
	rc = in_online(chip_off, B535_PAGE_DATA);
	if (rc)
		return rc;
	if (chip_off != B535_ONLINE_PILOT_OFF)
		return -B535_PILOT_EPERM;
	if (!logical)
		return -B535_PILOT_EINVAL;
	rc = spare_ok(spare32);
	if (rc)
		return rc;
	if (!B535_ONLINE_PILOT_ENABLE)
		return -B535_PILOT_EROFS;
	if (g_fault)
		return -B535_PILOT_EIO;
	if (g_programmed || g_erased || g_programs)
		return -B535_PILOT_EROFS;
	rc = gates(ops, &cfg);
	if (rc)
		return rc;
	if (!ops->copy_to || !ops->scratch)
		return -B535_PILOT_EINVAL;
	rc = prove_block(ops);
	if (rc)
		return rc;
	rc = gates(ops, &cfg);
	if (rc)
		return rc;
	src = ops->scratch;
	memset(ff, 0xff, 32);
	memset(src, 0xff, 2112);
	memcpy(src, logical, 2048);
	memcpy(src + 2048, spare32 ? spare32 : ff, 32);
	for (i = 0; i < 6; i++)
		saved[i] = ops->reg_read(ops->ctx, offs[i]);
	row = chip_off / B535_PAGE_DATA;
	ops->reg_write(ops->ctx, 0, cfg);
	ops->reg_write(ops->ctx, 0x24, 0);
	ops->reg_write(ops->ctx, 0x18, 2112);
	ops->copy_to(ops->ctx, src, 2112);
	ops->reg_write(ops->ctx, 0xc, 0x701080);
	ops->reg_write(ops->ctx, 0x10, row << 16);
	ops->reg_write(ops->ctx, 0x14, row >> 16);
	ops->reg_write(ops->ctx, 0x2c, 0x7ff);
	(*ops->issued)++;
	ops->reg_write(ops->ctx, 0x1c, 0xa7d);
	rc = finish_op(ops, saved);
	if (rc)
		return rc;
	g_programs = 1;
	g_programmed = true;
	g_token = 0x50494c4fu ^ row ^ (uint32_t)(*ops->issued << 16);
	if (!g_token)
		g_token = 1;
	if (token)
		*token = g_token;
	return 0;
}

int b535_online_pilot_ack(uint32_t token)
{
	if (!g_programmed || g_fault || g_erased)
		return -B535_PILOT_EINVAL;
	if (token == 0 || token != g_token)
		return -B535_PILOT_EPERM;
	g_acked = true;
	return 0;
}

int b535_online_pilot_erase(const struct b535_pilot_ops *ops,
	uint32_t chip_off, uint32_t len, uint32_t token)
{
	uint32_t saved[6], cfg, row;
	static const uint32_t offs[6] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};
	unsigned i;
	int rc;
	rc = in_online(chip_off, len);
	if (rc)
		return rc;
	if (len != B535_ERASE_SIZE || (chip_off & (B535_ERASE_SIZE - 1)))
		return -B535_PILOT_EINVAL;
	if (chip_off != B535_ONLINE_PILOT_OFF)
		return -B535_PILOT_EPERM;
	if (!B535_ONLINE_PILOT_ENABLE)
		return -B535_PILOT_EROFS;
	if (g_fault)
		return -B535_PILOT_EIO;
	if (!g_programmed || !g_acked || token != g_token)
		return -B535_PILOT_EAGAIN;
	if (g_erased)
		return -B535_PILOT_EROFS;
	rc = gates(ops, &cfg);
	if (rc)
		return rc;
	for (i = 0; i < 6; i++)
		saved[i] = ops->reg_read(ops->ctx, offs[i]);
	row = chip_off / B535_PAGE_DATA;
	ops->reg_write(ops->ctx, 0, cfg & ~0xf00u);
	ops->reg_write(ops->ctx, 0x24, 0);
	ops->reg_write(ops->ctx, 0x18, 2112);
	ops->reg_write(ops->ctx, 0xc, 0x70d060);
	ops->reg_write(ops->ctx, 0x10, row);
	ops->reg_write(ops->ctx, 0x14, 0);
	ops->reg_write(ops->ctx, 0x2c, 0x7ff);
	(*ops->issued)++;
	ops->reg_write(ops->ctx, 0x1c, 0x66d);
	rc = finish_op(ops, saved);
	if (rc)
		return rc;
	g_erased = true;
	return 0;
}
