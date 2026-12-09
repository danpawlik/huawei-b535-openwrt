/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HEAD112_H
#define HEAD112_H
#ifdef __KERNEL__
#include <linux/types.h>
typedef u8 h112_u8;typedef u16 h112_u16;typedef u32 h112_u32;typedef u64 h112_u64;
#else
#include <stdint.h>
typedef uint8_t h112_u8;typedef uint16_t h112_u16;typedef uint32_t h112_u32;typedef uint64_t h112_u64;
#endif
/* ICC payload / VOS message for ID_MSG_L4A_LWCLASH_IND (0x1100f).
 * Newer L4A_READ_LwclashInd is 112 bytes. ulLength is 92.
 * CPU words are the captured pair 0x7f000001, VOS_LOCAL_CPUID from the
 * VOS_WIN32 branch of v_msg.h. This profile does not accept CPU 0. */
#define H112_WIRE 112U
#define H112_DECLARED 92U
#define H112_MSG 0x1100fU
#define H112_CPU 0x7f000001U
#define H112_SENDER 115U
#define H112_RECEIVER 65549U
#define H112_SCELL_MAX 4U
#define H112_OK 0
#define H112_NOT_OWNED (-1)
#define H112_SLOTS 8U
/* h112_cache_account: 0 stored in a free slot, 1 overwrote the oldest.
 * Neither code is a query completion. */
#define H112_CACHED 0
#define H112_OVERWROTE 1
struct h112_cache {
 unsigned records,next;
 unsigned long long total,overwritten;
};
struct h112_scell {
 h112_u32 ul_freq,dl_freq;
 h112_u16 ul_bw,dl_bw;
 h112_u8 mimo;
 h112_u8 reserved[3];
};
struct h112_report {
 h112_u32 cpu_tx,cpu_rx;
 h112_u16 client_id;
 h112_u8 op_id,qam;
 h112_u32 ul_freq,dl_freq;
 h112_u16 ul_bw,dl_bw;
 h112_u8 camped,state,band,mimo;
 h112_u32 scell_num;
 struct h112_scell scell[H112_SCELL_MAX];
};
/* p is the VOS message (ICC payload), n is its byte count. Exact 112 only. */
int head112_decode(const h112_u8 *p,h112_u32 n,struct h112_report *out);
/* Caller already stored the accepted 112-byte record at slots[c->next].
 * Eight slots stay. A ninth accepted record overwrites the oldest and
 * increments overwritten. records saturates at 8. total counts accepts.
 * Does not read camped or state and does not set registration. */
int h112_cache_account(struct h112_cache *c);
/* Diagnostic only. Age in ms between two CLOCK_MONOTONIC readings in ns.
 * Returns 0 and stores *age_ms, or -1 when nothing was ever stamped
 * (have==0) or the clock went backwards. Not a validity or CA signal. */
int h112_age_ms(int have,h112_u64 last_ns,h112_u64 now_ns,h112_u64 *age_ms);
#endif
