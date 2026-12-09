/* SPDX-License-Identifier: GPL-2.0-only
 * ONLINE alias mutate path. Reuses V4 normalECC program/erase words from
 * the integrated spare32 pilot. Gate 0 never issues MMIO. No retries.
 * Controller uncertainty (timeout, encoder mismatch) latches; a single
 * page/block media failure returns -EIO only. BBM columns stay 0xFF.
 */
#include "online-alias.h"
#ifdef __KERNEL__
#include <linux/string.h>
#include <linux/errno.h>
#else
#include <string.h>
#endif

static bool alias_core_g_fault;

bool b535_alias_faulted(void)
{
	return alias_core_g_fault;
}

#ifndef __KERNEL__
void b535_alias_test_reset(void)
{
	alias_core_g_fault = false;
}
#endif

int b535_alias_markbad(void)
{
	return -B535_ALIAS_EOPNOTSUPP;
}

int b535_alias_register_ok(bool compile_gate, bool runtime_arm,
	bool online_mtd_busy, bool parent_writeable)
{
	if (parent_writeable)
		return -B535_ALIAS_EPERM;
	if (!compile_gate || !runtime_arm)
		return -B535_ALIAS_EROFS;
	if (online_mtd_busy)
		return -B535_ALIAS_EBUSY;
	return 0;
}

int b535_alias_map(uint32_t alias_off, uint32_t len, uint32_t *chip_off)
{
	uint64_t end;

	if (!len)
		return -B535_ALIAS_EINVAL;
	end = (uint64_t)alias_off + len;
	if (end > B535_ONLINE_LEN)
		return -B535_ALIAS_EPERM;
	if (chip_off)
		*chip_off = B535_ONLINE_START + alias_off;
	if ((uint64_t)B535_ONLINE_START + alias_off + len > B535_ONLINE_END)
		return -B535_ALIAS_EPERM;
	if ((uint64_t)B535_ONLINE_START + alias_off + len > B535_CHIP_SIZE)
		return -B535_ALIAS_EPERM;
	return 0;
}

static int alias_core_spare32_ok(const uint8_t *spare)
{
	unsigned i;

	if (!spare)
		return -B535_ALIAS_EINVAL;
	if (spare[0] != 0xff || spare[1] != 0xff)
		return -B535_ALIAS_EOPNOTSUPP;
	for (i = 2; i < 4; i++)
		if (spare[i] != 0xff)
			return -B535_ALIAS_EOPNOTSUPP;
	for (i = 20; i < 32; i++)
		if (spare[i] != 0xff)
			return -B535_ALIAS_EOPNOTSUPP;
	return 0;
}

int b535_alias_admit_write(const struct b535_alias_write *w, uint8_t spare32[32])
{
	uint32_t chip;
	int rc;
	unsigned i;

	if (!w || !w->data || !spare32)
		return -B535_ALIAS_EINVAL;
	if (w->len != B535_PAGE_DATA || (w->alias_off & (B535_PAGE_DATA - 1)))
		return -B535_ALIAS_EOPNOTSUPP;
	if (w->ooboffs)
		return -B535_ALIAS_EOPNOTSUPP;
	rc = b535_alias_map(w->alias_off, w->len, &chip);
	if (rc)
		return rc;
	memset(spare32, 0xff, 32);
	if (w->mode == B535_ALIAS_MODE_AUTO) {
		if (!w->oob || w->ooblen != B535_AUTO_TAG)
			return -B535_ALIAS_EOPNOTSUPP;
		memcpy(spare32 + B535_AUTO_OFF, w->oob, B535_AUTO_TAG);
	} else if (w->mode == B535_ALIAS_MODE_PLACE32) {
		if (!w->oob || w->ooblen != B535_SPARE32)
			return -B535_ALIAS_EOPNOTSUPP;
		memcpy(spare32, w->oob, B535_SPARE32);
	} else {
		return -B535_ALIAS_EOPNOTSUPP;
	}
	rc = alias_core_spare32_ok(spare32);
	if (rc)
		return rc;
	for (i = 0; i < 32; i++)
		if (i < 2 || (i >= 2 && i < 4) || i >= 20)
			if (spare32[i] != 0xff)
				return -B535_ALIAS_EOPNOTSUPP;
	return 0;
}

int b535_alias_admit_erase(uint32_t alias_off, uint32_t len)
{
	uint32_t chip;
	int rc;

	if (!len || (len % B535_ERASE_SIZE) || (alias_off & (B535_ERASE_SIZE - 1)))
		return -B535_ALIAS_EINVAL;
	rc = b535_alias_map(alias_off, len, &chip);
	if (rc)
		return rc;
	if (chip < B535_ONLINE_START || chip + len > B535_ONLINE_END)
		return -B535_ALIAS_EPERM;
	return 0;
}

static int alias_core_latch(const struct b535_alias_ops *ops)
{
	alias_core_g_fault = true;
	if (ops && ops->faulted)
		*ops->faulted = true;
	return -B535_ALIAS_EIO;
}

/* A single page/block that fails to program, erase or verify is a media
 * defect, not an unknown controller state: report -EIO for that operation
 * only, so YAFFS retires the block, instead of latching every NAND access
 * off until reboot. A controller timeout already set *ops->faulted in
 * hi6932_nand_ro_wait() and still latches. */
static int alias_core_media_fail(const struct b535_alias_ops *ops)
{
	if (*ops->faulted)
		return alias_core_latch(ops);
	return -B535_ALIAS_EIO;
}

static int alias_core_gates(const struct b535_alias_ops *ops, uint32_t *cfg)
{
	uint32_t c, ecc;

	if (!ops || !ops->reg_read || !ops->reg_write || !ops->wait ||
	    !ops->faulted || !ops->issued || !ops->scratch)
		return -B535_ALIAS_EINVAL;
	if (!ops->lock_held)
		return -B535_ALIAS_EPERM;
	if (alias_core_g_fault || *ops->faulted)
		return -B535_ALIAS_EIO;
	if (!B535_ONLINE_ALIAS_ENABLE)
		return -B535_ALIAS_EROFS;
	c = ops->reg_read(ops->ctx, 0);
	ecc = ops->reg_read(ops->ctx, 0xc4);
	if (c != 0x483 || ecc != 0x222)
		return alias_core_latch(ops);
	*cfg = c;
	return 0;
}

static int alias_core_finish_op(const struct b535_alias_ops *ops, const uint32_t saved[6])
{
	static const uint32_t offs[6] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};
	uint32_t status;
	unsigned i;
	int rc = ops->wait(ops->ctx);

	if (rc)
		return alias_core_latch(ops);
	status = ops->reg_read(ops->ctx, 0x20);
	for (i = 0; i < 6; i++)
		ops->reg_write(ops->ctx, offs[i], saved[i]);
	/* NAND status FAIL: the chip finished and rejected this program/erase. */
	if (status & (1u << 8))
		return alias_core_media_fail(ops);
	return 0;
}

static int alias_core_prove_page_ff(const struct b535_alias_ops *ops, uint32_t row)
{
	uint8_t *page = ops->scratch;
	unsigned b;
	int rc;

	if (!ops->read_raw)
		return -B535_ALIAS_EINVAL;
	memset(page, 0, 2112);
	rc = ops->read_raw(ops->ctx, row, page);
	if (rc)
		return alias_core_latch(ops);
	for (b = 0; b < 2112; b++)
		if (page[b] != 0xff)
			return -B535_ALIAS_EROFS;
	return 0;
}

int b535_alias_program(const struct b535_alias_ops *ops,
	const struct b535_alias_write *w)
{
	uint8_t spare32[32], *expected, *normal;
	uint8_t *src;
	uint32_t saved[6], cfg, row, chip, ecc_code = 3;
	static const uint32_t offs[6] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};
	unsigned i;
	int rc;

	rc = b535_alias_admit_write(w, spare32);
	if (rc)
		return rc;
	rc = b535_alias_map(w->alias_off, w->len, &chip);
	if (rc)
		return rc;
	if (!B535_ONLINE_ALIAS_ENABLE)
		return -B535_ALIAS_EROFS;
	if (alias_core_g_fault)
		return -B535_ALIAS_EIO;
	rc = alias_core_gates(ops, &cfg);
	if (rc)
		return rc;
	if (!ops->copy_to || !ops->encode || !ops->read_normal || !ops->expected || !ops->normal || !ops->factory_bad)
		return -B535_ALIAS_EINVAL;
	expected = ops->expected; normal = ops->normal;
	rc = ops->factory_bad(ops->ctx, chip & ~(B535_ERASE_SIZE - 1));
	if (rc < 0) return alias_core_latch(ops);
	if (rc) return -B535_ALIAS_EPERM;
	row = chip / B535_PAGE_DATA;
	rc = alias_core_prove_page_ff(ops, row);
	if (rc)
		return rc;
	rc = alias_core_gates(ops, &cfg);
	if (rc)
		return rc;
	rc = ops->encode(ops->ctx, w->data, spare32, expected);
	if (rc)
		return rc;
	if (expected[2048] != 0xff || expected[2049] != 0xff)
		return -B535_ALIAS_EOPNOTSUPP;
	src = ops->scratch;
	memset(src, 0xff, 2112);
	memcpy(src, w->data, 2048);
	memcpy(src + 2048, spare32, 32);
	for (i = 0; i < 6; i++)
		saved[i] = ops->reg_read(ops->ctx, offs[i]);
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
	rc = alias_core_finish_op(ops, saved);
	if (rc)
		return rc;
	rc = ops->read_normal(ops->ctx, row, normal, &ecc_code);
	/* Fresh page needing ECC correction (code 1) or failing it: weak page. */
	if (rc || ecc_code != 0 || memcmp(normal, w->data, 2048) ||
	    memcmp(normal + 2048, spare32, 32))
		return alias_core_media_fail(ops);
	rc = ops->read_raw(ops->ctx, row, src);
	if (rc)
		return alias_core_media_fail(ops);
	/* Controller reported a clean page yet the raw image differs from the
	 * software encoder: encoder/controller disagreement, not media. Latch. */
	if (memcmp(src, expected, 2112))
		return alias_core_latch(ops);
	return 0;
}

int b535_alias_erase(const struct b535_alias_ops *ops,
	uint32_t alias_off, uint32_t len)
{
	uint32_t saved[6], cfg, row, chip, remain, cur;
	static const uint32_t offs[6] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};
	unsigned i;
	int rc, bad;

	rc = b535_alias_admit_erase(alias_off, len);
	if (rc)
		return rc;
	rc = b535_alias_map(alias_off, len, &chip);
	if (rc)
		return rc;
	if (!B535_ONLINE_ALIAS_ENABLE)
		return -B535_ALIAS_EROFS;
	if (alias_core_g_fault)
		return -B535_ALIAS_EIO;
	rc = alias_core_gates(ops, &cfg);
	if (rc)
		return rc;
	if (!ops->factory_bad || !ops->read_raw)
		return -B535_ALIAS_EINVAL;
	remain = len;
	cur = chip;
	while (remain) {
		if (cur < B535_ONLINE_START || cur + B535_ERASE_SIZE > B535_ONLINE_END)
			return -B535_ALIAS_EPERM;
		bad = ops->factory_bad(ops->ctx, cur);
		if (bad < 0)
			return alias_core_latch(ops);
		if (bad)
			return -B535_ALIAS_EPERM;
		rc = alias_core_gates(ops, &cfg);
		if (rc) return rc;
		for (i = 0; i < 6; i++)
			saved[i] = ops->reg_read(ops->ctx, offs[i]);
		row = cur / B535_PAGE_DATA;
		ops->reg_write(ops->ctx, 0, cfg & ~0xf00u);
		ops->reg_write(ops->ctx, 0x24, 0);
		ops->reg_write(ops->ctx, 0x18, 2112);
		ops->reg_write(ops->ctx, 0xc, 0x70d060);
		ops->reg_write(ops->ctx, 0x10, row);
		ops->reg_write(ops->ctx, 0x14, 0);
		ops->reg_write(ops->ctx, 0x2c, 0x7ff);
		(*ops->issued)++;
		ops->reg_write(ops->ctx, 0x1c, 0x66d);
		rc = alias_core_finish_op(ops, saved);
		if (rc)
			return rc;
		for (i = 0; i < 64; i++) {
			unsigned b;
			rc = ops->read_raw(ops->ctx, row+i, ops->scratch);
			if (rc) return alias_core_media_fail(ops);
			for (b=0;b<2112;b++) if (ops->scratch[b]!=0xff) return alias_core_media_fail(ops);
		}
		remain -= B535_ERASE_SIZE;
		cur += B535_ERASE_SIZE;
	}
	return 0;
}
