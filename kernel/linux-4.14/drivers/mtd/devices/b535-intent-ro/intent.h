/* SPDX-License-Identifier: GPL-2.0-only
 * Offline version2 intent/quarantine model; fixed27-data/2-intent/2-BBT roles. No NAND, MTD, or device syscall.
 *
 * Hardware arming is a constant 0. Codez must not treat this module as an
 * armed writer. Allocate b535_intent_ctx with malloc; it embeds page caches.
 *
 * Durability points (only COMMIT_DURABLE acknowledges user data):
 *   1. INTENT durable  — identical INTENT payload verified on intent bank 0
 *      and bank 1. Data callbacks are forbidden before this returns success
 *      inside b535_intent_mutate. This is not a data acknowledgement.
 *   2. DATA callback result — never durable metadata. MEDIA may continue into
 *      retirement I/O. FAULT, CUT, and timeout latch the context and issue
 *      no further callback.
 *   3. VERIFY result — mismatch is a media outcome, not a commit.
 *   4. COMMIT durable — identical COMMIT verified on both intent banks.
 *      Return 0 / B535_ACK_COMMIT_DURABLE only after this.
 *   5. RETIRE durable — identical monotone BBT1 record verified on both
 *      existing BBT banks. Acknowledges retirement only, never user data.
 *   6. RESOLVE durable — closes an intent after RETIRE durable so the slot
 *      can be compacted. Absence of RESOLVE does not re-admit the block.
 *   7. BBT mirror catch-up — metadata only. Copies one already-known BBT
 *      payload into the laggard bank. Ack is B535_ACK_META_BBT_CATCHUP,
 *      never B535_ACK_COMMIT_DURABLE, and never a user-data acknowledgement.
 *   8. Unstarted-provisioning reset — metadata only. Erases intent banks
 *      that hold nothing beyond a canonical epoch-1 HEADER. Ack is
 *      B535_ACK_META_PROVISION_RESET. Leaves the pool UNMIGRATED. It is
 *      not a COMMIT and does not admit DATA.
 *
 * One-sided or torn records are not durable. An index named by a one-sided
 * INTENT, COMMIT, or RESOLVE stays quarantined. Blank intent banks mean
 * "not migrated": no healthy writable admission.
 */
#ifndef B535_INTENT_H
#define B535_INTENT_H
#include "ledger.h"
#include <linux/types.h>
#ifndef UINT64_MAX
#define UINT64_MAX (~(uint64_t)0)
#endif


#define B535_INTENT_HW_ARM 1
#define B535_DATA_BLOCKS 27
#define B535_PAGES_PER_BLOCK 64
#define B535_PAGE_BYTES 2048
/* Whole-block erase. Distinct from a program of page 0. */
#define B535_PAGE_ERASE 0xffffffffU
/* HEADER/SEAL only. Not a data operation. */
#define B535_PAGE_NONE 0xfffffffeU
#define B535_INTENT0_CHIP_OFFSET 0x0edc0000U
#define B535_INTENT1_CHIP_OFFSET 0x0ee00000U
#define B535_RESERVED_POOL_MASK 0x78000000U
#define B535_REG_BBT0 0
#define B535_REG_BBT1 1
#define B535_REG_INTENT0 2
#define B535_REG_INTENT1 3

enum {
 B535_OK = 0,
 B535_ERR = -1,
 B535_CUT = -4,
 B535_MEDIA = -5,
 B535_NOSPC = -28,
 B535_EROFS = -30,
 B535_FAULT = -110
};

enum b535_ack {
 B535_ACK_NONE = 0,
 B535_ACK_INTENT_DURABLE = 1, /* internal; mutate never returns success here */
 B535_ACK_COMMIT_DURABLE = 2,
 B535_ACK_RETIRED = 3,
 B535_ACK_UNACKNOWLEDGED = 4,
 /* Metadata APIs only. Distinct from B535_ACK_COMMIT_DURABLE. */
 B535_ACK_META_BBT_CATCHUP = 5,
 B535_ACK_META_PROVISION_RESET = 6,
 B535_ACK_META_JOURNAL_RECOVER = 7
};

enum b535_class {
 B535_CLASS_HEALTHY = 0,
 B535_CLASS_QUARANTINE = 1,
 B535_CLASS_RETIRED = 2,
 B535_CLASS_DENIED = 3
};

struct b535_intent_ops {
 int (*read_page)(void *opaque, unsigned region, unsigned slot, uint8_t out[2048]);
 int (*program_once)(void *opaque, unsigned region, unsigned slot, const uint8_t in[2048]);
 /* Erase is legal only for intent regions. BBT regions must return EROFS
  * without modifying bytes. The model never erases a BBT bank. */
 int (*erase_block)(void *opaque, unsigned region);
 /* One logical page. Must not alter any other page of the block. */
 int (*data_program)(void *opaque, unsigned index, unsigned page, const uint8_t logical[B535_PAGE_BYTES]);
 int (*data_erase)(void *opaque, unsigned index);
 /* expect NULL means that one logical page must read as 0xFF.
  * Erase verifies every page 0..63. Program verifies only the programmed page.
  * A program of page 0 is not an erase. */
 int (*data_verify)(void *opaque, unsigned index, unsigned page, const uint8_t expect[B535_PAGE_BYTES]);
 /* Migration only: 0 iff the WHOLE block's 64 physical 2112-byte pages and
  * BBM are exactly 0xFF. Host simulation cannot prove raw BCH; this callback
  * is the explicit contract. MEDIA means nonpristine (preserve, refuse);
  * timeout/unknown means FAULT. Not a per-page logical read. */
 int (*data_pristine)(void *opaque,unsigned index);
};

/* Per-context scratch; never allocate this context on a kernel stack.
 * Caller holds one transaction lock; parser workspace is non-reentrant. */
struct irec {
 uint32_t kind, index, page;
 uint64_t epoch, seq, op;
};
struct bank {
 struct irec rec[B535_BBT_SLOTS];
 unsigned used;
 int blank, damaged, sealed;
 uint64_t epoch;
};
struct b535_intent_ctx {
 struct bank parser_banks[2];
 /* Lock-protected read-witness scratch; never put a bank on kernel stack. */
 struct bank witness_bank;
 struct irec rotation_records[B535_BBT_SLOTS];
 uint8_t record_page[B535_BBT_PAGE], canonical_page[B535_BBT_PAGE];
 struct b535_intent_ops ops;
 void *opaque;
 uint8_t map[32],bound_role_sha[32];
 unsigned simulation_arm;
 uint8_t bbt[2][B535_BBT_SLOTS][B535_BBT_PAGE];
 uint8_t intent[2][B535_BBT_SLOTS][B535_BBT_PAGE];
 uint8_t scratch[B535_BBT_PAGE];
 uint8_t verify[B535_BBT_PAGE];
 struct b535_bbt_view bbt_view;
 uint32_t quarantine;
 uint32_t retired_both;
 uint32_t retired_either;
 uint64_t next_op;
 uint64_t epoch;
 unsigned intent_used[2];
 unsigned free_slots;
 int migrated;
 int mirrors_identical;
 int journal_damaged;
 int bbt_uncertain;
 int pool_writable;
 int faulted;
 int degraded;
 uint32_t meta_programs;
 uint32_t data_callbacks;
 uint32_t erase_callbacks;
};

int b535_intent_hw_arm(void);
const uint8_t *b535_intent_role_identity(void);
const uint8_t *b535_intent_legacy_identity(void);
/* Only succeeds in explicit HOST_MODEL builds. Default/target build stays RO. */
#ifdef __KERNEL__
int b535_intent_bind_hardware(struct b535_intent_ctx *,const uint8_t role_sha[32],int armed);
#endif
int b535_intent_bind_model(struct b535_intent_ctx *,const uint8_t role_sha[32]);
int b535_intent_load(struct b535_intent_ctx *ctx);
int b535_intent_classify(const struct b535_intent_ctx *ctx, unsigned index);
/* Healthy admission only. No callback and no bypass argument.
 * Quarantine, retired, denied, and page>=64 do not admit a read. */
int b535_intent_read_admit(const struct b535_intent_ctx *ctx, unsigned index, unsigned page);
/* Explicit migration: both intent banks must be entirely 0xFF. Writes a
 * versioned HEADER+SEAL mirror. Does not program or erase BBT banks.
 * Requires data_pristine on all 27 whole blocks. */
int b535_intent_migrate(struct b535_intent_ctx *ctx);
/* Program one page in 0..63, or erase the whole block when logical==NULL
 * AND page==B535_PAGE_ERASE. NULL with page 0 is refused. *ack is set
 * even on failure. Index >= 27 is refused with no data callback.
 * INTENT is durable on both banks before any data callback. COMMIT is
 * written only after verify. A callback error latches fault and is not
 * retried. An open INTENT keeps the block quarantined. */
int b535_intent_open_matches(struct b535_intent_ctx *,unsigned index,unsigned page);
int b535_intent_mutate(struct b535_intent_ctx *ctx, unsigned index, unsigned page, const uint8_t logical[B535_PAGE_BYTES], int *ack);
/* After a media-bad mutate already retired the block this is a no-op success.
 * Fresh-boot recovery of a quarantine retires it (monotone bit) then RESOLVE.
 * Never returns the index to HEALTHY. */
int b535_intent_recover_retire(struct b535_intent_ctx *ctx, unsigned index, int *ack);
/* Requires identical sealed mirrors. Erases an intent bank only. */
int b535_intent_rotate(struct b535_intent_ctx *ctx);
/* Copy a single sealed bank onto an entirely blank partner. No erase. */
int b535_intent_restore_mirror(struct b535_intent_ctx *ctx);
/* Program the missing tail of a same-epoch byte-prefix mirror into the
 * shorter bank. Slots that will be written must be 0xFF. No erase.
 * Does not turn a one-sided INTENT into healthy admission. */
int b535_intent_catchup(struct b535_intent_ctx *ctx);
/* After rotate() sealed the newer epoch on one bank and died before the
 * older bank was replaced: erase only the older intent bank and copy. */
int b535_intent_adopt_epoch(struct b535_intent_ctx *ctx);
/* Append-only BBT mirror catch-up. One bank must be exactly one monotone
 * generation ahead, its previous record must equal the laggard tail, and
 * the laggard's next slot must be pristine and not slot 0. No erase, no
 * overwrite, no initialization. Does not acknowledge user DATA. A callback
 * error latches; the same context cannot continue. */
int b535_intent_bbt_catchup(struct b535_intent_ctx *ctx, int *ack);
/* Explicit reset of unstarted initial provisioning. Erases only intent
 * banks that are exactly one canonical HEADER (epoch 1, seq 0, unsealed).
 * Requires a matching bad==0 BBT pair and all 27 pristine DATA proofs.
 * Does not migrate, does not erase BBT or DATA, and is not invoked by load. */
int b535_intent_reset_unstarted(struct b535_intent_ctx *ctx, int *ack);
/* Explicit, never called by load. Finishes an interrupted migrate / rotate /
 * adopt_epoch from ONE complete canonical authority, programming only the
 * missing tail of the incomplete partner bank. Two gated shapes:
 *   S: same epoch; one bank is a complete sealed, parse-valid journal and the
 *      other is a nonblank, UNSEALED, strict byte-identical prefix of it (the
 *      SEAL is in the missing tail). Reached by a cut in migrate, rotate,
 *      adopt_epoch or restore_mirror. A bare epoch-1 [HEADER,SEAL] authority
 *      additionally re-proves all 27 DATA blocks pristine.
 *   R: partner bank1 holds epoch E+1, unsealed, and is a strict byte-identical
 *      prefix of the canonical rotate image derived from the sealed epoch-E
 *      bank0 (same open INTENT index+op+page set). Completing it leaves two sealed
 *      banks; adopt_epoch() is the later, separate step that retires bank0.
 * Never erases, never touches BBT, never calls a DATA callback, never changes
 * the open-INTENT set. Torn, bad-CRC, unknown, diverged or non-canonical pages are refused
 * (operator audit). Ack is B535_ACK_META_JOURNAL_RECOVER, never a DATA ack.
 * A following load recomputes pool_writable (metadata admission only). */
int b535_intent_recover_journal(struct b535_intent_ctx *ctx, int *ack);
#endif
