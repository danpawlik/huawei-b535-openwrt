/* SPDX-License-Identifier: GPL-2.0-only */
#include "head920.h"
/* Layout from taf_ps_api.h (base 0x0800) and v_msg.h / ps_type_def.h:
 * VOS header 20 + msgName + evtId + TAF_PS_ReportDsflowInd.
 * TAF_Ctrl is 8 bytes (moduleId u32, clientId u16, opId u8, callId u8).
 * TAF_DSFLOW_Report is 40 bytes and has no cause word. The ME919
 * TAF_PS_REPORT_DSFLOW_IND_STRU inserts enCause and is not this event id.
 * 20 + 4 + 4 + 8 + 40 = 76, and ulLength is total-20 = 56. */
struct h920_wire {
 h920_u32 cpu_tx,sender,cpu_rx,receiver,declared,name,event;
 h920_u32 module_id;
 h920_u16 client_id;
 h920_u8 op_id,call_id;
 h920_u32 send_rate,recv_rate,qos_send,qos_recv;
 h920_u32 reserved,link_time,send_lo,send_hi,recv_lo,recv_hi;
} __attribute__((packed));
#ifdef __KERNEL__
#include <linux/build_bug.h>
#else
#define BUILD_BUG_ON(c) _Static_assert(!(c), #c)
#endif
static h920_u32 get32(const h920_u8 *p)
{return (h920_u32)p[0]|((h920_u32)p[1]<<8)|((h920_u32)p[2]<<16)|((h920_u32)p[3]<<24);}
int head920_decode(const h920_u8 *p,h920_u32 n,struct h920_report *out)
{
 struct h920_report e;
 BUILD_BUG_ON(sizeof(struct h920_wire)!=H920_WIRE);
 BUILD_BUG_ON(__builtin_offsetof(struct h920_wire,event)!=24);
 BUILD_BUG_ON(__builtin_offsetof(struct h920_wire,module_id)!=28);
 BUILD_BUG_ON(__builtin_offsetof(struct h920_wire,send_rate)!=36);
 BUILD_BUG_ON(__builtin_offsetof(struct h920_wire,link_time)!=56);
 BUILD_BUG_ON(__builtin_offsetof(struct h920_wire,recv_hi)!=72);
 if(!p||!out||n!=H920_WIRE)return H920_NOT_OWNED;
 if(get32(p+0)!=0||get32(p+4)!=152||get32(p+8)!=0||get32(p+12)!=65549)return H920_NOT_OWNED;
 if(get32(p+16)!=56||get32(p+20)!=1||get32(p+24)!=H920_EVENT)return H920_NOT_OWNED;
 e.module_id=get32(p+28);
 e.client_id=(h920_u16)(p[32]|((h920_u16)p[33]<<8));
 e.op_id=p[34];e.call_id=p[35];
 e.send_rate=get32(p+36);e.recv_rate=get32(p+40);
 e.qos_send=get32(p+44);e.qos_recv=get32(p+48);
 e.reserved=get32(p+52);e.link_time=get32(p+56);
 e.send_lo=get32(p+60);e.send_hi=get32(p+64);
 e.recv_lo=get32(p+68);e.recv_hi=get32(p+72);
 *out=e;return H920_OK;
}
