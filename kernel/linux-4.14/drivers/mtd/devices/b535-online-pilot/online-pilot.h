/* SPDX-License-Identifier: GPL-2.0-only
 * Online erased-block pilot. B535_ONLINE_PILOT_ENABLE defaults to 0.
 * The enabled body is the V4 normalECC program/erase sequence. It does not
 * change MTD flags and does not mark bad blocks. No hardware clearance.
 */
#ifndef B535_ONLINE_PILOT_H
#define B535_ONLINE_PILOT_H
#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#ifndef B535_ONLINE_PILOT_ENABLE
#define B535_ONLINE_PILOT_ENABLE 0
#endif

#define B535_ONLINE_START      0x4d80000u
#define B535_ONLINE_LEN        0x4e00000u
#define B535_ONLINE_END        (B535_ONLINE_START + B535_ONLINE_LEN)
#define B535_CHIP_SIZE         0x10000000u
#define B535_ERASE_SIZE        0x20000u
#define B535_PAGE_DATA         2048u
#define B535_PAGE_RAW          2112u
/* Last 128 KiB eraseblock of the online window. One page, then erase. */
#define B535_ONLINE_PILOT_OFF  (B535_ONLINE_END - B535_ERASE_SIZE)
#define B535_ONLINE_PILOT_PAGE (B535_ONLINE_PILOT_OFF / B535_PAGE_DATA)

#define B535_PILOT_EPERM       1
#define B535_PILOT_EIO         5
#define B535_PILOT_EAGAIN      11
#define B535_PILOT_EINVAL      22
#define B535_PILOT_EROFS       30
#define B535_PILOT_EOPNOTSUPP  95

struct b535_pilot_ops {
	uint32_t (*reg_read)(void *ctx, uint32_t off);
	void (*reg_write)(void *ctx, uint32_t off, uint32_t val);
	void (*copy_to)(void *ctx, const uint8_t *src, uint32_t n);
	int (*wait)(void *ctx);
	/* Raw 2112 read of one controller row. Used only to prove the pilot
	 * block is all 0xFF before the first program. Not a post-OP readback. */
	int (*read_raw)(void *ctx, uint32_t row, uint8_t out[2112]);
	uint8_t *scratch; /* Dedicated 2112-byte buffer, not the read callback buffer. */
	void *ctx;
	bool lock_held;
	unsigned *issued;
	bool *faulted;
};

bool b535_online_pilot_faulted(void);
int b535_online_pilot_program(const struct b535_pilot_ops *ops,
	uint32_t chip_off, const uint8_t logical[2048], const uint8_t *spare32,
	uint32_t *token);
/* Records an external verify of the programmed page. No MMIO. */
int b535_online_pilot_ack(uint32_t token);
int b535_online_pilot_erase(const struct b535_pilot_ops *ops,
	uint32_t chip_off, uint32_t len, uint32_t token);
#endif
