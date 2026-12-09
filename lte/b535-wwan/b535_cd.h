/* SPDX-License-Identifier: GPL-2.0 */
/*
 * B535 DL CD ring release (IPF CH1, mode 0 / cd_en). Shared by b535_wwan.c
 * and the host-side test (tests/cd_release_test.c), so it has no kernel
 * dependencies beyond u32/u64 and errno values.
 *
 * The includer must define before including:
 *   CD_RD32(off)        read  u32 of the CD ring at byte offset off
 *   CD_WR16(off, v)     write u16 of the CD ring
 *   CD_WR32(off, v)     write u32 of the CD ring
 *   CD_RPTR_RD()        read  the shared CD read-pointer word
 *   CD_RPTR_WR(v)       write the shared CD read-pointer word
 *   CD_RMB(), CD_WMB()  barriers
 *
 * CD entry: w0 = attr (low 16, 1 = last of chain) | len << 16, w1 = CP pointer.
 * The CD entries and the data they point at belong to the CP; the AP only
 * returns ring slots (zero the chain entries, advance the shared rptr).
 *
 * Normal path (RD.in == local rptr): unchanged from the previous field build.
 * Zero the chain RD.in..terminator, publish rptr = slot after the terminator.
 *
 * Wrap-skip path (field fault=23, 09.12.2026, one event in 2555 chains):
 * local rptr = 1023, RD.in = cd[0], chain cd[0..2] = 704+704+22 = 1430 = RD
 * len, cd[1023] held a copy of cd[0]. Our reading of that single event (a
 * hypothesis, not a documented CP rule): the CP did not place this chain
 * across 1023 -> 0 but started it at 0, leaving the tail [rptr..1023] unused.
 * We do not know why cd[1023] contained the copy, nor whether the CP checks
 * that slot before reusing it.
 *
 * What the stock AP code does (reference/ipf_balong.c, mdrv_ipf_get_dlrd):
 * it frees only the entries of the chain RD.in..terminator and writes
 * rptr = terminator + 1. It never compares RD.in with its previous rptr and
 * never touches the slots it jumps over. So under the stock driver a skipped
 * tail is passed only implicitly, by the published rptr moving past it.
 * We do the same on this path: the tail is left exactly as found (not even
 * zeroed when it matches), and is accounted in skipped_slots, not released.
 *
 * Unlike the stock code we only accept the wrap-skip under these conditions;
 * anything else is an undefined state and is refused without any write:
 *   - start == 0, local rptr != 0: the only jump observed is a restart at 0.
 *   - chain does not fit in the tail (count > tail): otherwise there was no
 *     reason to skip, and the gap means a lost RD or a desynchronised rptr.
 *     count <= CD_CHAIN_MAX, so tail >= CD_CHAIN_MAX is refused up front.
 *   - sum of chain lengths == RD len: binds this RD to the chain at 0, so a
 *     stale or foreign chain at 0 is not released on the strength of RD.in
 *     alone (checked only here; on the normal path it is only counted).
 *   - every tail slot is zero or an exact copy of the chain entry at the same
 *     offset. Such entries are non-terminators (offset < tail < count), so no
 *     complete chain (= an RD we have not seen) can live in the tail and the
 *     implicit advance cannot drop one. Any other content is refused (why 5);
 *     note this includes a stale copy left by an earlier wrap-skip, if the CP
 *     ever skips the same slot again without rewriting it.
 *   - chain and tail read twice with identical results, and the shared rptr
 *     equals the local one both before the snapshot and again immediately
 *     before the first write (no CD access in between).
 *
 * why (set on -ESTALE):
 *   1 = RD.in != local rptr and not a wrap-skip candidate
 *       (start != 0, rptr == 0, or tail >= CD_CHAIN_MAX)
 *   2 = shared rptr word != local rptr (before the snapshot)
 *   3 = CD entry (chain or skipped tail) changed between snapshot and re-read
 *   4 = wrap-skip candidate, but the chain would have fit in the tail
 *   5 = wrap-skip candidate, a tail slot is neither zero nor a copy of the
 *       chain entry at the same offset
 *   6 = wrap-skip candidate, sum of chain lengths != RD len
 *   7 = wrap-skip candidate, shared rptr changed before the first write
 * Every -E return before the final CD_RPTR_WR leaves ring and rptr unwritten.
 * -EIO means the rptr was written but did not read back (already published).
 */
#ifndef B535_CD_H
#define B535_CD_H

#define CD_COUNT	1024U
#define CD_PHYS		0xa640cc00U
#define CD_RPTR_PHYS	0xa6415540U
#define CD_CHAIN_MAX	16U

struct cd_state {
	u32 rptr;
	u64 released;		/* chain entries zeroed and returned */
	u64 chains, straddle, end_exact;
	u64 wrap_skips;		/* wrap-skip chains accepted */
	u64 skipped_slots;	/* tail slots passed by rptr only, never written */
	u64 len_mismatch;	/* chains with sum(len) != RD len (diagnostic) */
	u32 max_count;
	u32 why, shared, idx, old0, old1, new0, new1, len_sum, rd_len;
};

static int cd_release_core(struct cd_state *c, u32 input, u32 rd_len, u32 *countp)
{
	u32 start, i, n, count = 0, next, skip = 0, sum = 0;
	u32 snap[CD_CHAIN_MAX * 2], tsnap[CD_CHAIN_MAX * 2];

	c->why = 0;
	*countp = 0;
	if (input < CD_PHYS || input >= CD_PHYS + CD_COUNT * 8 || ((input - CD_PHYS) & 7))
		return -ERANGE;
	start = (input - CD_PHYS) / 8;
	if (start != c->rptr) {
		/* skip < count <= CD_CHAIN_MAX, so a tail >= CD_CHAIN_MAX is never a skip. */
		if (start != 0 || c->rptr == 0 || CD_COUNT - c->rptr >= CD_CHAIN_MAX) {
			c->why = 1;
			return -ESTALE;
		}
		skip = CD_COUNT - c->rptr;
	}
	c->shared = CD_RPTR_RD();
	if (c->shared != c->rptr) {
		c->why = 2;
		return -ESTALE;
	}
	CD_RMB();
	i = start;
	for (n = 0; n < CD_CHAIN_MAX; n++) {
		u32 w0 = CD_RD32(i * 8), w1 = CD_RD32(i * 8 + 4);

		if ((w0 & 0xffff) > 1)
			return -EPROTONOSUPPORT;
		if (!(w0 >> 16) || !w1)
			return -EBADMSG;
		snap[n * 2] = w0;
		snap[n * 2 + 1] = w1;
		sum += w0 >> 16;	/* <= 16 * 0xffff, no overflow */
		count = n + 1;
		if ((w0 & 0xffff) == 1)
			break;
		i = (i + 1) % CD_COUNT;
	}
	if (n == CD_CHAIN_MAX)
		return -ENODATA;
	if (sum != rd_len) {
		/* Normal path: counted only, behaviour unchanged. */
		c->len_mismatch++;
		c->len_sum = sum;
		c->rd_len = rd_len;
	}
	if (skip) {
		if (count <= skip) {
			c->why = 4;
			return -ESTALE;
		}
		if (sum != rd_len) {
			c->why = 6;
			return -ESTALE;
		}
		/* n < skip < count: snap[n] exists and is never the terminator. */
		for (n = 0; n < skip; n++) {
			u32 t0, t1;

			i = c->rptr + n;
			t0 = CD_RD32(i * 8);
			t1 = CD_RD32(i * 8 + 4);
			if ((t0 | t1) && (t0 != snap[n * 2] || t1 != snap[n * 2 + 1])) {
				c->why = 5;
				c->idx = i;
				c->old0 = snap[n * 2];
				c->old1 = snap[n * 2 + 1];
				c->new0 = t0;
				c->new1 = t1;
				return -ESTALE;
			}
			tsnap[n * 2] = t0;
			tsnap[n * 2 + 1] = t1;
		}
	}
	i = start;
	for (n = 0; n < count; n++) {
		/* w1 is read only if w0 matched. */
		u32 r0 = CD_RD32(i * 8);
		u32 r1 = r0 == snap[n * 2] ? CD_RD32(i * 8 + 4) : 0;

		if (r0 != snap[n * 2] || r1 != snap[n * 2 + 1]) {
			c->why = 3;
			c->idx = i;
			c->old0 = snap[n * 2];
			c->old1 = snap[n * 2 + 1];
			c->new0 = r0;
			c->new1 = r1;	/* 0 = not read (w0 already differed) */
			return -ESTALE;
		}
		i = (i + 1) % CD_COUNT;
	}
	next = i;
	for (n = 0; n < skip; n++) {
		u32 r0, r1;

		i = c->rptr + n;
		r0 = CD_RD32(i * 8);
		r1 = CD_RD32(i * 8 + 4);
		if (r0 != tsnap[n * 2] || r1 != tsnap[n * 2 + 1]) {
			c->why = 3;
			c->idx = i;
			c->old0 = tsnap[n * 2];
			c->old1 = tsnap[n * 2 + 1];
			c->new0 = r0;
			c->new1 = r1;
			return -ESTALE;
		}
	}
	if (skip) {
		/* Last access before the first write. */
		u32 now = CD_RPTR_RD();

		if (now != c->rptr) {
			c->why = 7;
			c->shared = now;
			return -ESTALE;
		}
	}
	/* Only the chain is returned; a skipped tail is left as found. */
	i = start;
	for (n = 0; n < count; n++) {
		CD_WR16(i * 8, 0);
		CD_WR16(i * 8 + 2, 0);
		CD_WR32(i * 8 + 4, 0);
		i = (i + 1) % CD_COUNT;
	}
	CD_WMB();
	CD_RPTR_WR(next);
	if (CD_RPTR_RD() != next)
		return -EIO;
	c->rptr = next;
	c->released += count;
	c->chains++;
	if (skip) {
		c->wrap_skips++;
		c->skipped_slots += skip;
	}
	if (start + count > CD_COUNT)
		c->straddle++;
	else if (!next)
		c->end_exact++;
	if (count > c->max_count)
		c->max_count = count;
	*countp = count;
	return 0;
}

#endif /* B535_CD_H */
