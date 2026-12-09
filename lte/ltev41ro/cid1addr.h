/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CID1ADDR_H
#define CID1ADDR_H
/* Read-only selected CID1 address query. Request bytes come from pdp80.
 * This view keeps wire address bytes that pdp80_parse_reply withholds.
 * No APN, activation, bearer, or RAB field is produced. */
#ifdef __KERNEL__
#include <linux/types.h>
typedef u8 c1_u8;typedef u16 c1_u16;typedef u32 c1_u32;
#else
#include <stdint.h>
typedef uint8_t c1_u8;typedef uint16_t c1_u16;typedef uint32_t c1_u32;
#endif
#define CID1_ADDR_OP 114U
#define CID1_MAX_ROWS 31U
/* FEATURE_LTE TAF_MAX_CID is 31 (taf_ps_api.h). The IP CNF prefix is
 * 16 bytes and each TAF_PDP_AddrQueryInfo row is 28. A producer buffer of
 * TAF_MAX_CID+1 slots is 16+28*32 = 912 bytes of CNF, which is VOS 940
 * (20 + callback 4 + event 4 + 912) and declared ulLength 920.
 * The header itself declares pdpAddrQueryInfo[0], so this capacity is used
 * only for that exact envelope. CID1_MAX_VOS is that envelope. A tight
 * reply is still 44+28*count with count <= 31. */
#define CID1_LTE_MAX_CID 31U
#define CID1_FIXED_SLOTS (CID1_LTE_MAX_CID + 1U)
#define CID1_ROW 28U
#define CID1_PREFIX 44U
#define CID1_FIXED_VOS (CID1_PREFIX + CID1_ROW * CID1_FIXED_SLOTS)
#define CID1_FIXED_DECLARED (CID1_FIXED_VOS - 20U)
#define CID1_MAX_VOS CID1_FIXED_VOS
#define CID1_NOT_OWNED (-1)
#define CID1_MALFORMED (-2)
#define CID1_OK 0
#define CID1_PEER_ERROR 1
struct cid1_row {
	c1_u8 cid,pdp_type,ipv4_nonzero,ipv6_nonzero;
	c1_u8 ipv4[4];
	c1_u8 ipv6[16];
};
struct cid1_report {
	c1_u32 cause,count;
	c1_u8 actual_cid, actual_cid_known, header_ok;
	struct cid1_row rows[CID1_MAX_ROWS];
};
int cid1_make_request(c1_u8 *out,c1_u32 capacity,c1_u16 client,c1_u8 op);
int cid1_parse(const c1_u8 *wire,c1_u32 length,c1_u16 client,c1_u8 op,struct cid1_report *out);
/* LuCI status. Names presence and PDP type only. Never writes address bytes. */
int cid1_status_text(const struct cid1_report *report,int valid,char *buf,c1_u32 cap);
#endif
