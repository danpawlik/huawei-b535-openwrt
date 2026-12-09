#ifdef __KERNEL__
#include <linux/math64.h>
#endif
/* SPDX-License-Identifier: GPL-2.0-only */
#include "head112.h"
/* L4A_READ_LwclashInd, newer gen_msg.h. Not the 40-byte b535-packet
 * indication and not the 116-byte confirmation (that one inserts errorCode).
 * 20-byte VOS header + msgId + 4 + primary 16 + count 4 + 4*16 SCell = 112.
 * SCell slot: u32 UL, u32 DL, u16 UL bw, u16 DL bw, u8 MIMO, 3 reserved.
 * scellNum above 4 is not this contract. Raw bytes are not range-clamped. */
struct h112_wire {
 h112_u32 cpu_tx,sender,cpu_rx,receiver,declared,msgid;
 h112_u16 client_id;
 h112_u8 op_id,qam;
 h112_u32 ul_freq,dl_freq;
 h112_u16 ul_bw,dl_bw;
 h112_u8 camped,state,band,mimo;
 h112_u32 scell_num;
 struct h112_scell scell[H112_SCELL_MAX];
} __attribute__((packed));
#ifdef __KERNEL__
#include <linux/build_bug.h>
#else
#define BUILD_BUG_ON(c) _Static_assert(!(c), #c)
#endif
static h112_u32 get32(const h112_u8 *p)
{return (h112_u32)p[0]|((h112_u32)p[1]<<8)|((h112_u32)p[2]<<16)|((h112_u32)p[3]<<24);}
static h112_u16 get16(const h112_u8 *p)
{return (h112_u16)p[0]|((h112_u16)p[1]<<8);}
int head112_decode(const h112_u8 *p,h112_u32 n,struct h112_report *out)
{
 struct h112_report e;
 unsigned i;
 BUILD_BUG_ON(sizeof(struct h112_wire)!=H112_WIRE);
 BUILD_BUG_ON(sizeof(struct h112_scell)!=16);
 BUILD_BUG_ON(__builtin_offsetof(struct h112_wire,client_id)!=24);
 BUILD_BUG_ON(__builtin_offsetof(struct h112_wire,ul_freq)!=28);
 BUILD_BUG_ON(__builtin_offsetof(struct h112_wire,ul_bw)!=36);
 BUILD_BUG_ON(__builtin_offsetof(struct h112_wire,camped)!=40);
 BUILD_BUG_ON(__builtin_offsetof(struct h112_wire,scell_num)!=44);
 BUILD_BUG_ON(__builtin_offsetof(struct h112_wire,scell)!=48);
 if(!p||!out||n!=H112_WIRE)return H112_NOT_OWNED;
 if(get32(p+0)!=H112_CPU||get32(p+4)!=H112_SENDER)return H112_NOT_OWNED;
 if(get32(p+8)!=H112_CPU||get32(p+12)!=H112_RECEIVER)return H112_NOT_OWNED;
 if(get32(p+16)!=H112_DECLARED||get32(p+20)!=H112_MSG)return H112_NOT_OWNED;
 e.cpu_tx=get32(p+0);e.cpu_rx=get32(p+8);
 e.client_id=get16(p+24);e.op_id=p[26];e.qam=p[27];
 e.ul_freq=get32(p+28);e.dl_freq=get32(p+32);
 e.ul_bw=get16(p+36);e.dl_bw=get16(p+38);
 e.camped=p[40];e.state=p[41];e.band=p[42];e.mimo=p[43];
 e.scell_num=get32(p+44);
 if(e.scell_num>H112_SCELL_MAX)return H112_NOT_OWNED;
 for(i=0;i<H112_SCELL_MAX;i++){
  const h112_u8 *s=p+48+16*i;
  e.scell[i].ul_freq=get32(s);
  e.scell[i].dl_freq=get32(s+4);
  e.scell[i].ul_bw=get16(s+8);
  e.scell[i].dl_bw=get16(s+10);
  e.scell[i].mimo=s[12];
  e.scell[i].reserved[0]=s[13];
  e.scell[i].reserved[1]=s[14];
  e.scell[i].reserved[2]=s[15];
 }
 *out=e;return H112_OK;
}
int h112_cache_account(struct h112_cache *c)
{
 int overwrote;
 if(!c||c->records>H112_SLOTS||c->next>=H112_SLOTS)return H112_NOT_OWNED;
 overwrote=c->records>=H112_SLOTS;
 if(!overwrote)c->records++;
 else if(c->overwritten!=~0ULL)c->overwritten++;
 if(c->total!=~0ULL)c->total++;
 c->next=(c->next+1U)%H112_SLOTS;
 return overwrote?H112_OVERWROTE:H112_CACHED;
}
int h112_age_ms(int have,h112_u64 last_ns,h112_u64 now_ns,h112_u64 *age_ms)
{
 if(!have||!age_ms||now_ns<last_ns)return -1;
#ifdef __KERNEL__
 *age_ms=div_u64(now_ns-last_ns,1000000);
#else
 *age_ms=(now_ns-last_ns)/1000000ULL;
#endif
 return 0;
}
