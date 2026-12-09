/* SPDX-License-Identifier: GPL-2.0-only */
#include "head60.h"
static h112_u32 get32(const h112_u8 *p)
{return (h112_u32)p[0]|((h112_u32)p[1]<<8)|((h112_u32)p[2]<<16)|((h112_u32)p[3]<<24);}
/* LCACELL indication only. No count, errorCode, or completion semantics. */
int head60_decode(const h112_u8 *p,h112_u32 n,struct h60_report *out)
{
 struct h60_report e={0};unsigned i;
 if(!p||!out||n!=H60_WIRE)return H112_NOT_OWNED;
 if(get32(p)!=H60_CPU||get32(p+4)!=H60_SENDER||
    get32(p+8)!=H60_CPU||get32(p+12)!=H60_RECEIVER||
    get32(p+16)!=H60_DECLARED||get32(p+20)!=H60_MSG)return H112_NOT_OWNED;
 e.cpu_tx=get32(p);e.cpu_rx=get32(p+8);
 e.client_id=(h112_u16)p[24]|((h112_u16)p[25]<<8);
 e.op_id=p[26];e.reserved=p[27];e.values_binary=1;
 for(i=0;i<8;i++){
  const h112_u8 *c=p+28+4*i;
  e.cell[i].ulConfigured=c[0];e.cell[i].dlConfigured=c[1];
  e.cell[i].actived=c[2];e.cell[i].rsv=c[3];
  if(c[0]>1||c[1]>1||c[2]>1)e.values_binary=0;
 }
 *out=e;return H112_OK;
}
