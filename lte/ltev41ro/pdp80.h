#ifndef PDP80_H
#define PDP80_H
/* Pure source-only codecs. No transport, initcall, kernel task or modem action. */
#ifdef __KERNEL__
#include <linux/types.h>
typedef u8 p80_u8;typedef u16 p80_u16;typedef u32 p80_u32;
#else
#include <stdint.h>
typedef uint8_t p80_u8;typedef uint16_t p80_u16;typedef uint32_t p80_u32;
#endif
#define P80_CIDS 31
#define P80_STATE_EVENT 0x912U
#define P80_IP_EVENT 0x913U
enum p80_parse { P80_NOT_OWNED=-1,P80_MALFORMED=-2,P80_OK=0,P80_PEER_ERROR=1 };
struct p80_row {p80_u8 cid,state,pdp_type,ipv4_nonzero,ipv6_nonzero;};
struct p80_report {p80_u32 event,cause,count,active_count;struct p80_row rows[P80_CIDS];};
int pdp80_make_state_query(p80_u8 *out,p80_u32 capacity,p80_u16 client,p80_u8 op);
int pdp80_make_ip_query(p80_u8 *out,p80_u32 capacity,p80_u16 client,p80_u8 op,const p80_u8 selected[32]);
/* VOS payload ONLY; caller owns outerICC framing and stable/exclusive snapshot.
 * Output deliberately exposes no APN, credentials, address or location bytes. */
int pdp80_parse_reply(const p80_u8 *wire,p80_u32 length,p80_u32 expected_event,p80_u16 client,p80_u8 op,struct p80_report *out);
/* OFFLINE mutable protocol planners only: no caller/runtime path is provided.
 * Root must supply APN/selection and real activation consumers before use. */
int pdp80_plan_apn(p80_u8 *out,p80_u32 capacity,p80_u16 client,p80_u8 op,p80_u8 cid,p80_u8 type,const char *apn);
int pdp80_plan_context_state(p80_u8 *out,p80_u32 capacity,p80_u16 client,p80_u8 op,p80_u8 activate,const p80_u8 selected[32]);
#endif
