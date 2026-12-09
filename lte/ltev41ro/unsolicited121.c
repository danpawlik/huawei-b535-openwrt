/* SPDX-License-Identifier: GPL-2.0-only */
#include "unsolicited121.h"
static u121_u32 get32(const u121_u8 *p)
{return (u121_u32)p[0]|((u121_u32)p[1]<<8)|((u121_u32)p[2]<<16)|((u121_u32)p[3]<<24);}
int unsolicited121_decode(const u121_u8 *p,u121_u32 n,struct u121_event *out)
{
 struct u121_event e={0};u121_u32 dst,id;
 if(!p || !out || n<24)return U121_UNKNOWN;
 if(get32(p+16)!=n-20)return U121_MALFORMED;
 e.sender=get32(p+4);dst=get32(p+12);id=get32(p+20);
 if(dst==65541 && id==100){
  /* Native PCSC dispatcher does not filter senderPID; exact route/type/size
   * are its genuine contract. Do NOT invent a reference PIH PID filter. */
  if(n!=220)return U121_MALFORMED;
  e.kind=U121_PCSC_CARD;e.card_service=get32(p+28);
 } else if(e.sender==157 && dst==65549 && id==0x1002){
  /* Full native handler accesses through49; own profile never reads the
   * identity bytes40..49. max64 is own capacity, NOT native fixed size. */
  if(n<50)return U121_MALFORMED;
  if(n>64)return U121_UNSUPPORTED;
  e.kind=U121_MMA_CARD;e.card_type=get32(p+24);e.type_present=1;e.card_service=get32(p+28);
 } else if(e.sender==157 && dst==65549 && id==0x1089){
  /* Native indication status begins28, not query response32. Flags1/2,
   * CS32,PS33,access34 and native RAT36; location/private tail excluded. */
  if(n<37)return U121_MALFORMED;
  if(n>88)return U121_UNSUPPORTED;
  e.kind=U121_MMA_REG;e.flags=get32(p+28);e.cs_present=!!(e.flags&1);e.ps_present=!!(e.flags&2);
  if(e.cs_present){e.cs_state=p[32];if(e.cs_state>5)return U121_UNSUPPORTED;}
  if(e.ps_present){e.ps_state=p[33];if(e.ps_state>5)return U121_UNSUPPORTED;}
  e.access_raw=p[34];e.rat_raw=p[36];*out=e;return U121_OK;
 } else if(e.sender==308 && dst==65549 && id==1 && n>=28 && get32(p+24)==0x943){
  /* Native real fallback-list cleanup cannot be silently replaced by status
   * formatting. No ownership/backend for that list in this read-only profile. */
  return U121_NEEDS_EFFECT;
 } else return U121_UNKNOWN;
 if(e.card_service>10)return U121_UNSUPPORTED;
 /* Native CheckUsimStatus0 => absent,9 => available,10 initialized unknown.
  * Other real service/error values remain opaque: never guess physical SIM
  * presence, PIN codes, APDU success or network readiness from them. */
 e.presence_known=e.card_service==0 || e.card_service==9;e.present=e.card_service==9;
 *out=e;return U121_OK;
}
int unsolicited121_apply(struct u121_status *s,const struct u121_event *e)
{
 if(!s || !e)return U121_MALFORMED;
 if(e->kind==U121_PCSC_CARD || e->kind==U121_MMA_CARD){
  if(e->card_service>10)return U121_UNSUPPORTED;
  s->card_seen=1;s->card_service=e->card_service;s->presence_known=e->presence_known;s->present=e->present;
  if(e->type_present){s->card_type=e->card_type;s->card_type_known=1;}
  if(s->card_updates!=~0U)s->card_updates++;
  /* On reported absence, invalidate OWN cached knowledge rather than invent
   * modem registration state0; a later genuine reg indication restores it. */
  if(e->card_service==0){s->cs_known=s->ps_known=0;s->card_type_known=0;s->ps_registered=s->lte_rat=0;}
  return U121_OK;
 }
 if(e->kind!=U121_MMA_REG)return U121_UNKNOWN;
 if((e->cs_present && e->cs_state>5)||(e->ps_present && e->ps_state>5))return U121_UNSUPPORTED;
 if(e->cs_present){s->cs_known=1;s->cs_state=e->cs_state;}
 if(e->ps_present){s->ps_known=1;s->ps_state=e->ps_state;s->ps_registered=e->ps_state==1 || e->ps_state==5;}
 s->access_raw=e->access_raw;s->rat_raw=e->rat_raw;s->lte_rat=e->rat_raw==7;
 if(s->reg_updates!=~0U)s->reg_updates++;
 return U121_OK;
}
