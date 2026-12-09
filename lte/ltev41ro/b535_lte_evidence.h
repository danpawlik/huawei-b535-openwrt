/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_LTE_EVIDENCE_H
#define B535_LTE_EVIDENCE_H
#include <linux/types.h>
#define B535_LTE_EVIDENCE_VERSION 2U
#define B535_LTE_EVIDENCE_TTL_NS 10000000000ULL
/* ABI2: pending is never hidden. ready+pending permitted only when
 * readonly_refresh_inflight==1 and prior committed evidence is unexpired,
 * unchanged, and not invalidated by any observed refresh stage/error.
 * No timestamp or generation extension occurs during refresh.
 * Getter fills a consistent copy even on -EAGAIN. No active/carrier mutation.
 * Epoch and times are boot-monotonic ns. Generations are owner commit sequence.
 * max_age_ns must be nonzero and <= TTL_NS; consumer rechecks immediately before
 * finite publication. Caller owns no pointers into module memory. */
struct b535_lte_evidence {
 u32 version, size;
 u64 epoch, now_ns, ttl_ns;
 u64 state_generation, address_generation, dynamic_generation, refresh_generation;
 u64 state_ns, address_ns, dynamic_ns, refresh_ns;
 u32 owned, blocked, ownership_fault, pending, transport_error;
 u32 ready, modem, cid, rab, dynamic_flags, dynamic_type, address_type;
 u32 state_active, refresh_active, address_match;
 u8 ipv4[4];
 u32 readonly_refresh_inflight;
};
int b535_lte_v42_get_evidence(struct b535_lte_evidence *out, u64 max_age_ns);
#endif
