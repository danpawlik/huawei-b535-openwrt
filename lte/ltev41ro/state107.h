/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef STATE107_H
#define STATE107_H
#ifdef __KERNEL__
#include <linux/types.h>
typedef u8 s107_u8;typedef u16 s107_u16;typedef u32 s107_u32;
#else
#include <stdint.h>
typedef uint8_t s107_u8;typedef uint16_t s107_u16;typedef uint32_t s107_u32;
#endif
#define S107_MAX_WIRE 172U /* Profile capacity; not count or native fixed total. */
#define S107_MAX_ROWS 31U
#define S107_NOT_OWNED (-1)
#define S107_MALFORMED (-2)
#define S107_UNSUPPORTED (-3)
#define S107_OK 0
#define S107_PEER_ERROR 1
struct s107_row {s107_u8 cid,state;};
struct s107_report {s107_u32 cause,count,active_count,semantic_bytes,tail_bytes;struct s107_row rows[S107_MAX_ROWS];};
/* Production native-prefix parser. Tail is deliberately uninterpreted. Caller
 * retains whole original message, including padding/capacity bytes. */
int state107_make_query(s107_u8 *,s107_u32,s107_u16,s107_u8);
struct s107_receipt {s107_u32 len;s107_u8 bytes[S107_MAX_WIRE];};
int state107_store(struct s107_receipt *,const s107_u8 *,s107_u32,s107_u16,s107_u8,struct s107_report *);
int state107_parse(const s107_u8 *,s107_u32,s107_u16,s107_u8,struct s107_report *);
#endif
