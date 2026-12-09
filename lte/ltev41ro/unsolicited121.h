/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UNSOLICITED121_H
#define UNSOLICITED121_H
#ifdef __KERNEL__
#include <linux/types.h>
typedef u8 u121_u8;typedef u32 u121_u32;
#else
#include <stdint.h>
typedef uint8_t u121_u8;typedef uint32_t u121_u32;
#endif
#define U121_UNKNOWN (-1)
#define U121_MALFORMED (-2)
#define U121_UNSUPPORTED (-3)
#define U121_NEEDS_EFFECT (-4)
#define U121_OK 0
#define U121_PCSC_CARD 1U
#define U121_MMA_CARD 2U
#define U121_MMA_REG 3U
struct u121_event {
 u121_u32 kind,sender,card_type,card_service,flags;
 u121_u8 type_present,presence_known,present,cs_present,ps_present;
 u121_u8 cs_state,ps_state,access_raw,rat_raw;
};
struct u121_status {
 u121_u32 card_service,card_type,card_updates,reg_updates;
 u121_u8 card_seen,card_type_known,presence_known,present;
 u121_u8 cs_known,ps_known,cs_state,ps_state,ps_registered,lte_rat;
 u121_u8 access_raw,rat_raw;
};
/* Input is a complete immutable VOS message from genuine physical ICC7 CP
 * origin. Pure decoder: NEVER authorizes native full AT/PB/APDU handlers.
 * Unknown/malformed/unsupported/NEEDS_EFFECT must stay retained. No wire dump. */
int unsolicited121_decode(const u121_u8 *,u121_u32,struct u121_event *);
/* Own read-only status projection only; caller serializes. No identity cache,
 * modem ACK, network command, APDU/PIN action, native context alias or initcall. */
int unsolicited121_apply(struct u121_status *,const struct u121_event *);
#endif
