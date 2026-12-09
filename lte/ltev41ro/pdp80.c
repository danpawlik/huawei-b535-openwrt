// SPDX-License-Identifier: GPL-2.0-only
/* Narrow native B535 DSM wire profile. IDs/lengths from installed native ARM,
 * source structures used only where native offsets/stride agree. No send API. */
#include "pdp80.h"
static p80_u32 get32(const p80_u8 *p){return (p80_u32)p[0]|((p80_u32)p[1]<<8)|((p80_u32)p[2]<<16)|((p80_u32)p[3]<<24);}
static void put32(p80_u8 *p,p80_u32 v){p[0]=v;p[1]=v>>8;p[2]=v>>16;p[3]=v>>24;}
static void zero(p80_u8 *p,p80_u32 n){p80_u32 i;for(i=0;i<n;i++)p[i]=0;}
static void envelope(p80_u8 *p,p80_u32 total,p80_u32 message,p80_u16 client,p80_u8 op)
{zero(p,total);put32(p+4,152);put32(p+12,308);put32(p+16,total-20);put32(p+20,message);put32(p+24,65549);p[28]=client;p[29]=client>>8;p[30]=op;}
static int valid_selection(const p80_u8 *s)
{p80_u32 i;int any=0;if(!s || s[0])return 0;for(i=1;i<32;i++){if(s[i]>1)return 0;any|=s[i];}return any;}
int pdp80_make_state_query(p80_u8 *out,p80_u32 cap,p80_u16 client,p80_u8 op)
{if(!out || cap<32 || client>0xfff)return -1;envelope(out,32,0x10c,client,op);return 32;}
int pdp80_make_ip_query(p80_u8 *out,p80_u32 cap,p80_u16 client,p80_u8 op,const p80_u8 selected[32])
{p80_u32 i;if(!out || cap<64 || client>0xfff || !valid_selection(selected))return -1;envelope(out,64,0x10d,client,op);for(i=0;i<32;i++)out[32+i]=selected[i];return 64;}
int pdp80_parse_reply(const p80_u8 *p,p80_u32 n,p80_u32 expected,p80_u16 client,p80_u8 op,struct p80_report *out)
{
 struct p80_report r;p80_u32 stride,count,i,j,seen=0;const p80_u8 *row;
 if(!p || !out || n<28 || (expected!=P80_STATE_EVENT && expected!=P80_IP_EVENT))return P80_NOT_OWNED;
 /* callbacktype1 is NOT the eventID: eventID occupies the next32B-header word. */
 if(get32(p+4)!=308 || get32(p+12)!=65549 || get32(p+20)!=1 || get32(p+24)!=expected)return P80_NOT_OWNED;
 if(n<44 || get32(p+16)!=n-20)return P80_MALFORMED;
 if(get32(p+28)!=65549 || (p80_u16)(p[32]|((p80_u16)p[33]<<8))!=client || p[34]!=op)return P80_NOT_OWNED;
 stride=expected==P80_STATE_EVENT?4:28;count=get32(p+40);
 if(count>P80_CIDS || n!=44+count*stride)return P80_MALFORMED;
 zero((p80_u8 *)&r,sizeof(r));r.event=expected;r.cause=get32(p+36);r.count=count;
 /* A real cause is not silently replaced by empty success or SIM/attach flags.
  * Error replies may carry no usable rows; preserve them as actual peererror. */
 if(r.cause){*out=r;return P80_PEER_ERROR;}
 for(i=0;i<count;i++) {
  row=p+44+i*stride;
  if(row[0]<1 || row[0]>31 || (seen&(1U<<row[0])))return P80_MALFORMED;
  seen|=1U<<row[0];r.rows[i].cid=row[0];
  if(expected==P80_STATE_EVENT) {
   if(row[1]>1)return P80_MALFORMED;
   r.rows[i].state=row[1];r.active_count+=row[1];
  } else {
   if(row[4]<1 || row[4]>4)return P80_MALFORMED;
   r.rows[i].pdp_type=row[4];
   if(row[4]==1 || row[4]==3 || row[4]==4)for(j=8;j<12;j++)r.rows[i].ipv4_nonzero|=row[j]!=0;
   if(row[4]==2 || row[4]==3)for(j=12;j<28;j++)r.rows[i].ipv6_nonzero|=row[j]!=0;
  }
 }
 *out=r;return P80_OK;
}
