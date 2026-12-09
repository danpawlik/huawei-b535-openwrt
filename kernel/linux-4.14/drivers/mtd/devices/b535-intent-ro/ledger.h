/* SPDX-License-Identifier: GPL-2.0-only
 * Offline journal format candidate only. No NAND/MMIO/syscalls or mutation.
 * Each record must occupy ONE pristine full ECC-enabled2048-byte page.
 */
#ifndef B535_LEDGER_H
#define B535_LEDGER_H
#include <linux/types.h>
#ifndef UINT64_MAX
#define UINT64_MAX (~(uint64_t)0)
#endif

#define B535_BBT_PAGE 2048
#define B535_BBT_SLOTS 64
#define B535_BBT_BITS 31
struct b535_bbt_record {uint64_t generation;uint32_t bad;};
struct b535_bbt_bank {struct b535_bbt_record last;unsigned used;int initialized;};
struct b535_bbt_view {struct b535_bbt_record authoritative;unsigned append[2];int initialized,mirrors_equal;};
/* Caller must have validated corrected-mode ECC status before decode/scan.
 * -1 means preserve evidence and READONLY; no repair/erase/retry implied.
 * decode returns1 only for an entirely logicalFF page;0 valid;-1 malformed. */
int b535_bbt_decode(const uint8_t page[B535_BBT_PAGE],const uint8_t map[32],struct b535_bbt_record *out);
int b535_bbt_encode(uint8_t page[B535_BBT_PAGE],const uint8_t map[32],const struct b535_bbt_record *r);
int b535_bbt_scan_bank(const uint8_t pages[B535_BBT_SLOTS][B535_BBT_PAGE],const uint8_t map[32],struct b535_bbt_bank *out);
int b535_bbt_merge(const struct b535_bbt_bank bank[2],struct b535_bbt_view *out);
/* Produces next monotonic record only; hardware transaction is NOT supplied.
 * Refuses uninitialized/lagging/full journals and generation overflow.
 * Real writer must reserve+verify BOTH pristine slots, program/readback both
 * records before reporting durable retirement. No data write may overlap it. */
int b535_bbt_retire(const struct b535_bbt_view *v,unsigned index,struct b535_bbt_record *out);
#endif
