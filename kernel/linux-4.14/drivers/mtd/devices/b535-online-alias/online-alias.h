/* SPDX-License-Identifier: GPL-2.0-only
 * Separate ONLINE-only writable MTD alias. Compile gate defaults to 1;
 * runtime arm param defaults OFF. Parent master and the 41 DT partitions
 * stay read-only. markbad is RAM-only (online-alias-mtd.inc).
 * Hardware pilot success does not validate filesystem writes.
 */
#ifndef B535_ONLINE_ALIAS_H
#define B535_ONLINE_ALIAS_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#ifndef B535_ONLINE_ALIAS_ENABLE
#define B535_ONLINE_ALIAS_ENABLE 1
#endif

#define B535_ONLINE_START      0x4d80000u
#define B535_ONLINE_LEN        0x4e00000u
#define B535_ONLINE_END        (B535_ONLINE_START + B535_ONLINE_LEN)
#define B535_CHIP_SIZE         0x10000000u
#define B535_ERASE_SIZE        0x20000u
#define B535_PAGE_DATA         2048u
#define B535_PAGE_RAW          2112u
#define B535_SPARE32           32u
#define B535_AUTO_TAG          16u
#define B535_AUTO_OFF          4u

#define B535_ALIAS_EPERM       1
#define B535_ALIAS_EIO         5
#define B535_ALIAS_EBUSY       16
#define B535_ALIAS_EINVAL      22
#define B535_ALIAS_EROFS       30
#define B535_ALIAS_EOPNOTSUPP  95

enum b535_alias_mode {
	B535_ALIAS_MODE_AUTO = 1,
	B535_ALIAS_MODE_PLACE32 = 2
};

struct b535_alias_ops {
	uint32_t (*reg_read)(void *ctx, uint32_t off);
	void (*reg_write)(void *ctx, uint32_t off, uint32_t val);
	void (*copy_to)(void *ctx, const uint8_t *src, uint32_t n);
	int (*wait)(void *ctx);
	int (*read_raw)(void *ctx, uint32_t row, uint8_t out[2112]);
	int (*read_normal)(void *ctx, uint32_t row, uint8_t out[2080],
		uint32_t *ecc_code);
	int (*factory_bad)(void *ctx, uint32_t chip_off);
	int (*encode)(void *ctx, const uint8_t logical[2048],
		const uint8_t spare32[32], uint8_t raw[2112]);
	uint8_t *expected; /* dedicated2112 */
	uint8_t *normal; /* dedicated2080 */
	uint8_t *scratch; /* dedicated 2112, not the read buffer */
	void *ctx;
	bool lock_held;
	unsigned *issued;
	bool *faulted;
};

struct b535_alias_write {
	uint32_t alias_off;
	uint32_t len;
	const uint8_t *data;
	const uint8_t *oob;
	uint32_t ooblen;
	uint32_t ooboffs;
	enum b535_alias_mode mode;
};

int b535_alias_map(uint32_t alias_off, uint32_t len, uint32_t *chip_off);
int b535_alias_admit_write(const struct b535_alias_write *w, uint8_t spare32[32]);
int b535_alias_admit_erase(uint32_t alias_off, uint32_t len);
int b535_alias_program(const struct b535_alias_ops *ops,
	const struct b535_alias_write *w);
int b535_alias_erase(const struct b535_alias_ops *ops,
	uint32_t alias_off, uint32_t len);
int b535_alias_register_ok(bool compile_gate, bool runtime_arm,
	bool online_mtd_busy, bool parent_writeable);
int b535_alias_markbad(void);
bool b535_alias_faulted(void);
#ifndef __KERNEL__
void b535_alias_test_reset(void);
#endif
#endif
