/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HEAD920_H
#define HEAD920_H
#ifdef __KERNEL__
#include <linux/types.h>
typedef u8 h920_u8;typedef u16 h920_u16;typedef u32 h920_u32;
#else
#include <stdint.h>
typedef uint8_t h920_u8;typedef uint16_t h920_u16;typedef uint32_t h920_u32;
#endif
/* ICC payload / VOS message size for ID_EVT_TAF_PS_REPORT_DSFLOW_IND.
 * TAF_PS_EVT_ID_BASE 0x0800 + 0x0120. Not the ME919 0x0A00 numbering. */
#define H920_WIRE 76U
#define H920_EVENT 0x920U
#define H920_OK 0
#define H920_NOT_OWNED (-1)
#define H920_SLOTS 8U
struct h920_report {
 h920_u32 module_id;
 h920_u16 client_id;
 h920_u8 op_id;
 h920_u8 call_id;
 h920_u32 send_rate,recv_rate,qos_send,qos_recv;
 h920_u32 reserved,link_time,send_lo,send_hi,recv_lo,recv_hi;
};
/* p is the VOS message (ICC payload), n is its byte count. Exact 76 only. */
int head920_decode(const h920_u8 *p,h920_u32 n,struct h920_report *out);
#endif
