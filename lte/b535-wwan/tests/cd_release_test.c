// SPDX-License-Identifier: GPL-2.0
/*
 * Host test for b535_cd.h (cd_release_core), compiled against the exact
 * header the module includes. Build/run from the package directory:
 *   gcc -std=gnu99 -Wall -Wextra -Werror -Wno-error=maybe-uninitialized -O2 -I. \
 *       -o /tmp/cd_release_test tests/cd_release_test.c && /tmp/cd_release_test
 * Expected last line: "PASS: <N> checks, 0 failures", exit code 0.
 * (maybe-uninitialized is not fatal: tsnap[] is written and read only under
 * skip != 0, which some gcc versions cannot prove.)
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;

#define RING_SLOTS 1024

static u32 ring[RING_SLOTS * 2];	/* [slot*2] = w0, [slot*2+1] = w1 */
static u32 shared_rptr;

/* Event log: R = CD read, W = CD write, P = rptr read, U = rptr write. */
static char ev[65536];
static unsigned evn;

/* Hook: on the hook_nth read of byte offset hook_off, after the read, set
 * slot mut_slot to (mut0, mut1). */
static long hook_off = -1;
static unsigned hook_nth, hook_seen;
static u32 mut_slot, mut0, mut1;

/* Hook: the rptr_nth read of the shared rptr returns (and stores) rptr_new. */
static unsigned rptr_nth, rptr_reads;
static u32 rptr_new;

static void log_ev(char c)
{
	if (evn < sizeof(ev) - 1)
		ev[evn++] = c;
	ev[evn] = 0;
}

static u32 t_rd32(u32 off)
{
	u32 v = ring[off / 4];

	log_ev('R');
	if ((long)off == hook_off && ++hook_seen == hook_nth) {
		ring[mut_slot * 2] = mut0;
		ring[mut_slot * 2 + 1] = mut1;
	}
	return v;
}

static void t_wr16(u32 off, u32 v)
{
	u32 *p = &ring[off / 4];

	log_ev('W');
	if (off & 2)
		*p = (*p & 0x0000ffffu) | ((v & 0xffffu) << 16);
	else
		*p = (*p & 0xffff0000u) | (v & 0xffffu);
}

static void t_wr32(u32 off, u32 v)
{
	log_ev('W');
	ring[off / 4] = v;
}

static u32 t_rptr_rd(void)
{
	log_ev('P');
	if (rptr_nth && ++rptr_reads == rptr_nth)
		shared_rptr = rptr_new;
	return shared_rptr;
}

static void t_rptr_wr(u32 v)
{
	log_ev('U');
	shared_rptr = v;
}

#define CD_RD32(off)		t_rd32(off)
#define CD_WR16(off, v)		t_wr16((off), (v))
#define CD_WR32(off, v)		t_wr32((off), (v))
#define CD_RPTR_RD()		t_rptr_rd()
#define CD_RPTR_WR(v)		t_rptr_wr(v)
#define CD_RMB()		do { } while (0)
#define CD_WMB()		do { } while (0)
#include "b535_cd.h"

_Static_assert(CD_COUNT == RING_SLOTS, "ring size");

static int failures, checks;

#define CHECK(cond) do { \
	checks++; \
	if (!(cond)) { \
		failures++; \
		printf("  FAIL %s:%d: %s\n", __func__, __LINE__, #cond); \
	} \
} while (0)

/* Field values (live.log, 09.12.2026). */
#define F0_W0 0x02c00000u
#define F0_W1 0xa516803au
#define F1_W0 0x02c00000u
#define F1_W1 0xa516991au
#define F2_W0 0x00160001u
#define F2_W1 0xa4f6ba24u
#define F3_W0 0x02c00000u	/* "after" cd[3] */
#define F3_W1 0xa5168caau
#define FIELD_LEN 1430u		/* RD bytes 96 05 */

static u32 before[RING_SLOTS * 2];

static void reset(u32 rptr, struct cd_state *c)
{
	memset(ring, 0, sizeof(ring));
	memset(c, 0, sizeof(*c));
	c->rptr = rptr;
	shared_rptr = rptr;
	evn = 0;
	ev[0] = 0;
	hook_off = -1;
	hook_nth = hook_seen = 0;
	rptr_nth = rptr_reads = 0;
}

static void set(u32 slot, u32 w0, u32 w1)
{
	ring[slot * 2] = w0;
	ring[slot * 2 + 1] = w1;
}

static void snapshot(void)
{
	memcpy(before, ring, sizeof(ring));
}

static int slot_eq(u32 slot, u32 w0, u32 w1)
{
	return ring[slot * 2] == w0 && ring[slot * 2 + 1] == w1;
}

/* Every slot except [first, first+count) (mod ring) must equal 'before',
 * and the released ones must be zero. */
static int only_released(u32 first, u32 count)
{
	u32 s, k;

	for (s = 0; s < RING_SLOTS; s++) {
		int rel = 0;

		for (k = 0; k < count; k++)
			if ((first + k) % RING_SLOTS == s)
				rel = 1;
		if (rel) {
			if (ring[s * 2] || ring[s * 2 + 1])
				return 0;
		} else if (ring[s * 2] != before[s * 2] || ring[s * 2 + 1] != before[s * 2 + 1]) {
			return 0;
		}
	}
	return 1;
}

/* Expected event log: p1 x P, r x R, p2 x P, w x W, then "UP". */
static const char *seq(int p1, int r, int p2, int w)
{
	static char b[256];
	int n = 0, k;

	for (k = 0; k < p1; k++)
		b[n++] = 'P';
	for (k = 0; k < r; k++)
		b[n++] = 'R';
	for (k = 0; k < p2; k++)
		b[n++] = 'P';
	for (k = 0; k < w; k++)
		b[n++] = 'W';
	b[n++] = 'U';
	b[n++] = 'P';
	b[n] = 0;
	return b;
}

static int ring_untouched(void)
{
	return !memcmp(ring, before, sizeof(ring));
}

static int no_writes(void)
{
	return !strchr(ev, 'W') && !strchr(ev, 'U');
}

static void field_ring(struct cd_state *c)
{
	reset(1023, c);
	set(1021, 0, 0);
	set(1022, 0, 0);
	set(1023, F0_W0, F0_W1);	/* tail = copy of cd[0] */
	set(0, F0_W0, F0_W1);
	set(1, F1_W0, F1_W1);
	set(2, F2_W0, F2_W1);
	set(3, F3_W0, F3_W1);
}

/* 1. Field positive: 1023 -> chain 0..2, tail kept, rptr published = 3. */
static void t_field_positive(void)
{
	struct cd_state c;
	u32 count = 99;
	int r;
	char *first_w;

	field_ring(&c);
	snapshot();
	r = cd_release_core(&c, CD_PHYS, FIELD_LEN, &count);
	CHECK(r == 0);
	CHECK(count == 3);
	CHECK(c.rptr == 3 && shared_rptr == 3);
	CHECK(c.released == 3 && c.chains == 1);
	CHECK(c.wrap_skips == 1 && c.skipped_slots == 1);
	CHECK(c.straddle == 0 && c.end_exact == 0 && c.len_mismatch == 0);
	CHECK(c.max_count == 3 && c.why == 0);
	CHECK(slot_eq(1023, F0_W0, F0_W1));	/* tail not written */
	CHECK(slot_eq(3, F3_W0, F3_W1));	/* neighbour after */
	CHECK(slot_eq(1021, 0, 0) && slot_eq(1022, 0, 0));
	CHECK(slot_eq(0, 0, 0) && slot_eq(1, 0, 0) && slot_eq(2, 0, 0));
	CHECK(only_released(0, 3));
	/* rptr read; chain snapshot 6 R; tail snapshot 2 R; chain re-read 6 R;
	 * tail re-read 2 R; rptr re-read directly before the first write; then
	 * 3 slots x 3 writes (chain only, tail never written); publish; read-back. */
	CHECK(!strcmp(ev, seq(1, 16, 1, 9)));
	first_w = strchr(ev, 'W');
	CHECK(first_w && first_w > ev && first_w[-1] == 'P');
}

/* 2. Wrap-skip with a zero tail: accepted, tail left as found. */
static void t_wrap_zero_tail(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	set(1023, 0, 0);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == 0);
	CHECK(count == 3 && c.rptr == 3 && shared_rptr == 3);
	CHECK(slot_eq(1023, 0, 0) && c.skipped_slots == 1);
	CHECK(only_released(0, 3));
}

/* 3. Wrap-skip with a 2-slot tail (copies of chain[0..1]), chain of 3. */
static void t_wrap_tail2(void)
{
	struct cd_state c;
	u32 count;

	reset(1022, &c);
	set(1021, 0x11110000u, 0x22222222u);	/* neighbour before: must stay */
	set(1022, F0_W0, F0_W1);
	set(1023, F1_W0, F1_W1);
	set(0, F0_W0, F0_W1);
	set(1, F1_W0, F1_W1);
	set(2, F2_W0, F2_W1);
	set(3, F3_W0, F3_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == 0);
	CHECK(count == 3 && c.rptr == 3 && c.skipped_slots == 2 && c.released == 3);
	CHECK(slot_eq(1022, F0_W0, F0_W1) && slot_eq(1023, F1_W0, F1_W1));
	CHECK(only_released(0, 3));
}

/* 4. Wrong length: refused, nothing published. */
static void t_wrong_len(void)
{
	static const u32 lens[] = { 0, 704, 1408, 1429, 1431, 2860 };
	unsigned k;

	for (k = 0; k < sizeof(lens) / sizeof(lens[0]); k++) {
		struct cd_state c;
		u32 count = 99;

		field_ring(&c);
		snapshot();
		CHECK(cd_release_core(&c, CD_PHYS, lens[k], &count) == -ESTALE);
		CHECK(c.why == 6 && c.len_sum == 1430 && c.rd_len == lens[k]);
		CHECK(count == 0 && c.rptr == 1023 && shared_rptr == 1023);
		CHECK(ring_untouched() && no_writes());
		CHECK(c.released == 0 && c.chains == 0 && c.wrap_skips == 0 && c.skipped_slots == 0);
	}
}

/* 5. Shared rptr differs before the snapshot. */
static void t_rptr_before(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	shared_rptr = 1022;
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 2 && c.shared == 1022 && c.rptr == 1023 && shared_rptr == 1022);
	CHECK(ring_untouched() && no_writes());
}

/* 6. Shared rptr changes right before the first write (2nd read). */
static void t_rptr_before_write(void)
{
	static const u32 vals[] = { 0, 3, 1022, 0xffffffffu };
	unsigned k;

	for (k = 0; k < sizeof(vals) / sizeof(vals[0]); k++) {
		struct cd_state c;
		u32 count;

		field_ring(&c);
		rptr_nth = 2;
		rptr_new = vals[k];
		snapshot();
		CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
		CHECK(c.why == 7 && c.shared == vals[k] && c.rptr == 1023);
		CHECK(shared_rptr == vals[k]);	/* not overwritten by us */
		CHECK(ring_untouched() && no_writes());
	}
}

/* 7. Chain descriptor changes between snapshot and re-read. */
static void t_chain_changes(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	hook_off = 2 * 8 + 4;	/* after snapshot read of cd[2].w1 ... */
	hook_nth = 1;
	mut_slot = 1;		/* ... cd[1] gets a new buffer pointer */
	mut0 = F1_W0;
	mut1 = 0xa5160000u;
	snapshot();
	before[1 * 2 + 1] = mut1;	/* expected ring = before + mutation */
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 3 && c.idx == 1 && c.new1 == 0xa5160000u && c.old1 == F1_W1);
	CHECK(ring_untouched() && no_writes() && c.rptr == 1023 && shared_rptr == 1023);
}

/* 8. Tail slot changes between snapshot and re-read (even to zero). */
static void t_tail_changes(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	hook_off = 1023 * 8 + 4;
	hook_nth = 1;		/* tail snapshot read */
	mut_slot = 1023;
	mut0 = 0;
	mut1 = 0;
	snapshot();
	before[1023 * 2] = 0;
	before[1023 * 2 + 1] = 0;
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 3 && c.idx == 1023 && c.old0 == F0_W0 && c.new0 == 0);
	CHECK(ring_untouched() && no_writes() && c.rptr == 1023);
}

/* 9. Tail with foreign / stale content, or copy at the wrong offset. */
static void t_tail_foreign(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	set(1023, F0_W0, 0xa5000000u);	/* old copy from an earlier lap */
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 5 && c.idx == 1023 && ring_untouched() && no_writes());

	field_ring(&c);
	set(1023, F2_W0, F2_W1);	/* a terminator in the tail = possible lost RD */
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 5 && ring_untouched() && no_writes());

	reset(1022, &c);			/* copy of chain[1] at tail offset 0 */
	set(1022, F1_W0, F1_W1);
	set(1023, F1_W0, F1_W1);
	set(0, F0_W0, F0_W1);
	set(1, F1_W0, F1_W1);
	set(2, F2_W0, F2_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 5 && c.idx == 1022 && ring_untouched() && no_writes());
}

/* 10. Chain would fit into the tail: no reason to skip. */
static void t_fits_in_tail(void)
{
	struct cd_state c;
	u32 count;

	reset(1021, &c);
	set(0, F0_W0, F0_W1);
	set(1, F1_W0, F1_W1);
	set(2, F2_W0, F2_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -ESTALE);
	CHECK(c.why == 4 && ring_untouched() && no_writes());
}

/* 11. Other jumps: start != 0, rptr == 0, tail >= CD_CHAIN_MAX. */
static void t_other_jumps(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	set(5, F2_W0, F2_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 5 * 8, 22, &count) == -ESTALE);
	CHECK(c.why == 1 && ring_untouched() && evn == 0);

	reset(0, &c);
	set(4, F2_W0, F2_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 4 * 8, 22, &count) == -ESTALE);
	CHECK(c.why == 1 && ring_untouched() && evn == 0);

	reset(1024 - 16, &c);
	set(0, F2_W0, F2_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, 22, &count) == -ESTALE);
	CHECK(c.why == 1 && ring_untouched() && evn == 0);
}

/* 12. Malformed chains and RD.in values: nothing written. */
static void t_malformed(void)
{
	struct cd_state c;
	u32 count;

	reset(100, &c);
	set(100, 0x02c00002u, 1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 800, 704, &count) == -EPROTONOSUPPORT);
	CHECK(ring_untouched() && no_writes());

	reset(100, &c);
	set(100, 0x00000001u, 1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 800, 0, &count) == -EBADMSG);
	CHECK(ring_untouched() && no_writes());

	reset(100, &c);
	for (count = 0; count < 16; count++)
		set(100 + count, 0x00400000u, 0x1000u + count);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 800, 1024, &count) == -ENODATA);
	CHECK(ring_untouched() && no_writes());

	reset(100, &c);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 801, 0, &count) == -ERANGE);
	CHECK(cd_release_core(&c, CD_PHYS - 8, 0, &count) == -ERANGE);
	CHECK(cd_release_core(&c, CD_PHYS + 1024 * 8, 0, &count) == -ERANGE);
	CHECK(ring_untouched() && evn == 0);

	/* Wrap candidate whose chain at 0 is malformed. */
	field_ring(&c);
	set(2, 0x00160000u, F2_W1);	/* terminator missing ... */
	set(3, 0, 0);			/* ... and the next entry empty */
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == -EBADMSG);
	CHECK(ring_untouched() && no_writes());
}

/* 13. Normal chain: behaviour as before (RD len not enforced, one rptr read). */
static void t_normal(void)
{
	struct cd_state c;
	u32 count;

	reset(100, &c);
	set(99, 0x0aaa0000u, 0xbbbbbbbbu);
	set(100, F0_W0, F0_W1);
	set(101, F1_W0, F1_W1);
	set(102, F2_W0, F2_W1);
	set(103, F3_W0, F3_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 800, 9999, &count) == 0);	/* len mismatch */
	CHECK(count == 3 && c.rptr == 103 && shared_rptr == 103);
	CHECK(c.released == 3 && c.chains == 1 && c.wrap_skips == 0 && c.skipped_slots == 0);
	CHECK(c.len_mismatch == 1 && c.len_sum == 1430 && c.rd_len == 9999);
	CHECK(only_released(100, 3));
	CHECK(slot_eq(99, 0x0aaa0000u, 0xbbbbbbbbu) && slot_eq(103, F3_W0, F3_W1));
	/* Unchanged normal path: one rptr read, 6 snapshot + 6 re-read CD reads,
	 * no rptr re-read, 9 writes, publish, read-back. */
	CHECK(!strcmp(ev, seq(1, 12, 0, 9)));

	/* Matching length: no mismatch counted. */
	reset(100, &c);
	set(100, F0_W0, F0_W1);
	set(101, F1_W0, F1_W1);
	set(102, F2_W0, F2_W1);
	CHECK(cd_release_core(&c, CD_PHYS + 800, FIELD_LEN, &count) == 0);
	CHECK(c.len_mismatch == 0 && c.rptr == 103);

	/* Normal path, shared rptr changed before the snapshot: refused. */
	reset(100, &c);
	set(100, F2_W0, F2_W1);
	shared_rptr = 101;
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 800, 22, &count) == -ESTALE);
	CHECK(c.why == 2 && ring_untouched() && no_writes());

	/* Normal path, chain changes between reads: refused. */
	reset(100, &c);
	set(100, F0_W0, F0_W1);
	set(101, F2_W0, F2_W1);
	hook_off = 101 * 8 + 4;
	hook_nth = 1;
	mut_slot = 100;
	mut0 = 0x02c10000u;
	mut1 = F0_W1;
	snapshot();
	before[200] = mut0;
	CHECK(cd_release_core(&c, CD_PHYS + 800, 726, &count) == -ESTALE);
	CHECK(c.why == 3 && c.idx == 100 && ring_untouched() && no_writes());
}

/* 14. Normal chains across and onto the ring end (not a wrap-skip). */
static void t_normal_wrap(void)
{
	struct cd_state c;
	u32 count;

	reset(1022, &c);	/* straddle 1022, 1023, 0 */
	set(1021, 0x0aaa0000u, 1);
	set(1022, F0_W0, F0_W1);
	set(1023, F1_W0, F1_W1);
	set(0, F2_W0, F2_W1);
	set(1, F3_W0, F3_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 1022 * 8, FIELD_LEN, &count) == 0);
	CHECK(count == 3 && c.rptr == 1 && shared_rptr == 1 && c.straddle == 1);
	CHECK(c.wrap_skips == 0 && c.skipped_slots == 0 && c.end_exact == 0);
	CHECK(only_released(1022, 3));

	reset(1021, &c);	/* ends exactly at 1023 */
	set(1021, F0_W0, F0_W1);
	set(1022, F1_W0, F1_W1);
	set(1023, F2_W0, F2_W1);
	set(0, F3_W0, F3_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 1021 * 8, FIELD_LEN, &count) == 0);
	CHECK(c.rptr == 0 && shared_rptr == 0 && c.end_exact == 1 && c.straddle == 0);
	CHECK(only_released(1021, 3));

	/* Next chain from 0 after an exact end: normal path, no skip. */
	set(0, F2_W0, F2_W1);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS, 22, &count) == 0);
	CHECK(c.rptr == 1 && c.wrap_skips == 0 && only_released(0, 1));
}

/* 15. Field sequence: wrap-skip, then the next normal chain at 3. */
static void t_field_sequence(void)
{
	struct cd_state c;
	u32 count;

	field_ring(&c);
	set(4, F2_W0 & 0xffff0000u, 0xa5169000u);
	set(5, 0x00300001u, 0xa5169100u);
	CHECK(cd_release_core(&c, CD_PHYS, FIELD_LEN, &count) == 0);
	snapshot();
	CHECK(cd_release_core(&c, CD_PHYS + 3 * 8, 704 + 22 + 48, &count) == 0);
	CHECK(count == 3 && c.rptr == 6 && c.released == 6 && c.chains == 2);
	CHECK(c.wrap_skips == 1 && c.skipped_slots == 1 && c.len_mismatch == 0);
	CHECK(slot_eq(1023, F0_W0, F0_W1) && only_released(3, 3));
}

int main(void)
{
	t_field_positive();
	t_wrap_zero_tail();
	t_wrap_tail2();
	t_wrong_len();
	t_rptr_before();
	t_rptr_before_write();
	t_chain_changes();
	t_tail_changes();
	t_tail_foreign();
	t_fits_in_tail();
	t_other_jumps();
	t_malformed();
	t_normal();
	t_normal_wrap();
	t_field_sequence();
	printf("%s: %d checks, %d failures\n", failures ? "FAIL" : "PASS", checks, failures);
	return failures ? 1 : 0;
}
