/* SPDX-License-Identifier: GPL-2.0-only
 * OFFLINE journal update/retirement policy. Pure C: no NAND/MMIO/syscalls.
 * Reuses the frozen ledger.h record format unchanged (ledger.c/.h are byte
 * copies of the reviewed inputs; run-tests.sh verifies with cmp).
 *
 * Differences from the frozen transaction.c policy:
 *  - a slot is BLANK / VALID / DAMAGED; a DAMAGED slot (torn write, ECC
 *    uncorrectable, CRC/map mismatch) is burnt forever (never reprogrammed,
 *    never erased) and skipped, instead of faulting the whole journal;
 *  - a lagging mirror (half-commit / half-init) is healed by copying the
 *    leader's last record into the laggard bank's next BLANK slot;
 *  - ECC-corrected but CRC-valid records are accepted (tainted) and refreshed;
 *  - data admission is a separate, fail-stop predicate (b535_j_admit).
 * No erase, no wrap: capacity is proven sufficient (see static assert).
 */
#ifndef B535_JOURNAL_H
#define B535_JOURNAL_H
#include "ledger.h"
#define B535_J_RAW 2112
#define B535_J_DATA_BLOCKS 29
#define B535_J_DATA_MASK 0x1fffffffU
#define B535_J_FLAG_MASK 0x60000000U
#define B535_J_DAMAGE_LIMIT 8   /* burnt slots tolerated per bank */
#define B535_J_REFRESH_LIMIT 8  /* generations that are not retirements */
#define B535_J_TAINT_LIMIT 2    /* corrected bits tolerated in a bank tail for data admission */
/* valid records per bank <= 1+29+8; damaged <= 8; heal copies reuse the laggard's slot count */
_Static_assert(1+B535_J_DATA_BLOCKS+B535_J_REFRESH_LIMIT+B535_J_DAMAGE_LIMIT<=B535_BBT_SLOTS,"journal capacity");

enum {B535_ECC_OK=0,B535_ECC_CORRECTED=1,B535_ECC_ERASED=2,B535_ECC_UNCORR=3};
enum {B535_SLOT_BLANK=0,B535_SLOT_VALID=1,B535_SLOT_DAMAGED=2};
enum {B535_J_UNLOADED=0,B535_J_UNINIT,B535_J_HALF_INIT,B535_J_CLEAN,B535_J_LAG,B535_J_FATAL};
enum {B535_JF_NONE=0,B535_JF_IO,B535_JF_VALID_AFTER_BLANK,B535_JF_DAMAGE_LIMIT,B535_JF_NONMONOTONE,
      B535_JF_NO_VALID,B535_JF_MULTI_LAG,B535_JF_DOUBLE_TAIL,B535_JF_LEADER_TAIL_LAG};

struct b535_j_rec {uint64_t gen;uint32_t bad;unsigned slot,taint;};
struct b535_j_bank {
 struct b535_j_rec v[B535_BBT_SLOTS];
 unsigned nvalid,ndamaged,nblank,next;
 int trailing;        /* damaged slot before the append frontier, after the last valid */
 unsigned tail_taint; /* corrected bits seen in the last valid record */
};
struct b535_j_ops {
 /* Corrected read. Return 0 iff the controller delivered a definite result;
  * ecc and nbits MUST come from that very read (not a later register sample).
  * Any timeout/unknown controller state: return nonzero (latches fault). */
 int (*corrected)(void*,unsigned bank,unsigned slot,uint8_t out[2048],int *ecc,unsigned *nbits);
 int (*raw)(void*,unsigned bank,unsigned slot,uint8_t out[2112]);
 /* Exactly one normal-ECC full-page program; nonzero = ambiguous, never retried. */
 int (*program_once)(void*,unsigned bank,unsigned slot,const uint8_t in[2048]);
};
struct b535_j_ctx {
 struct b535_j_ops ops;void *opaque;uint8_t map[32];
 int armed;           /* journal programs permitted at all */
 int allow_init;      /* owner-gated: first-ever initialization permitted */
 int controller_ready,faulted,data_ok;
 int state,fatal;unsigned lag_bank;
 struct b535_bbt_record auth;
 struct b535_j_bank bank[2];
 unsigned remaining,extra;
 uint8_t cbuf[2048],rbuf[B535_J_RAW],enc[2048];
};

int b535_j_classify(const uint8_t map[32],int ecc,unsigned nbits,const uint8_t corrected[2048],
                    const uint8_t raw[B535_J_RAW],struct b535_bbt_record *rec,unsigned *taint);
/* 0: data admitted. 1: consistent but read-only/fail-stop (see ->state,->fatal). -1: fault latched. */
int b535_j_load(struct b535_j_ctx *c);
int b535_j_init(struct b535_j_ctx *c);   /* needs allow_init+armed and state UNINIT/HALF_INIT */
/* Durable retirement of data block idx (0..28). 0 durable+admitting, 1 durable but RO, -1 fault.
 * Nothing is programmed unless state==CLEAN. Caller holds the single I/O lock. */
int b535_j_retire(struct b535_j_ctx *c,unsigned idx);
/* 1 iff data I/O to data block idx is allowed right now. */
int b535_j_admit(const struct b535_j_ctx *c,unsigned idx);
#endif
