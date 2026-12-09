// SPDX-License-Identifier: GPL-2.0-only
/* CID1 address request is exactly pdp80 message 0x10d, 64 bytes, selection[1]=1.
 * A tight 0x913 reply stays 44+28*count and still goes through pdp80.
 * The 940-byte envelope is the TAF_MAX_CID+1 slot buffer. Only count==1 is a
 * true row. Bytes after that row are not read. Success requires the row CID
 * to be 1 and the header words to match this query. pdp80 is not patched. */
#include "cid1addr.h"
#include "pdp80.h"
#ifdef __KERNEL__
#include <linux/build_bug.h>
#endif
static c1_u32 get32(const c1_u8 *p)
{
	return (c1_u32)p[0] | ((c1_u32)p[1] << 8) | ((c1_u32)p[2] << 16) | ((c1_u32)p[3] << 24);
}
static void zero(c1_u8 *p,c1_u32 n){c1_u32 i;for(i=0;i<n;i++)p[i]=0;}
int cid1_make_request(c1_u8 *out,c1_u32 cap,c1_u16 client,c1_u8 op)
{
 p80_u8 selected[32];p80_u32 i;int n;
 if(!out || cap<64 || client>0xfff)return -1;
 zero(selected,32);selected[1]=1;
 n=pdp80_make_ip_query(out,cap,client,op,selected);
 if(n!=64)return -1;
 if(out[20]!=(p80_u8)0x0d || out[21]!=(p80_u8)0x01)return -1;
 if(out[32]!=0 || out[33]!=1)return -1;
 for(i=34;i<64;i++)if(out[i])return -1;
 return 64;
}
static int copy_row(const c1_u8 *row,struct cid1_row *dst,const struct p80_row *flag)
{
 c1_u32 j;c1_u8 v4=0,v6=0;
 if(row[0]!=flag->cid || row[4]!=flag->pdp_type)return CID1_MALFORMED;
 if(row[0]!=1)return CID1_MALFORMED;
 dst->cid=row[0];dst->pdp_type=row[4];
 for(j=0;j<4;j++)dst->ipv4[j]=row[8+j];
 for(j=0;j<16;j++)dst->ipv6[j]=row[12+j];
 if(row[4]==1 || row[4]==3 || row[4]==4)for(j=0;j<4;j++)v4|=row[8+j]!=0;
 if(row[4]==2 || row[4]==3)for(j=0;j<16;j++)v6|=row[12+j]!=0;
 if(v4!=flag->ipv4_nonzero || v6!=flag->ipv6_nonzero)return CID1_MALFORMED;
 dst->ipv4_nonzero=v4;dst->ipv6_nonzero=v6;
 return CID1_OK;
}
/* Exact 940-byte slot buffer. Returns CID1_NOT_OWNED when the frame is not
 * this IP header, so the caller keeps the tight parser for every other size. */
static int parse_fixed(const c1_u8 *wire,c1_u32 length,c1_u16 client,c1_u8 op,struct cid1_report *out)
{
 struct cid1_report r;c1_u8 view[CID1_PREFIX+CID1_ROW];struct p80_report flags;const c1_u8 *row;int rc;
#ifdef __KERNEL__
 BUILD_BUG_ON(CID1_FIXED_SLOTS != 32);
 BUILD_BUG_ON(CID1_FIXED_VOS != 940);
 BUILD_BUG_ON(CID1_FIXED_DECLARED != 920);
 BUILD_BUG_ON(CID1_PREFIX + CID1_ROW * 31 != 912);
#endif
 if(length!=CID1_FIXED_VOS)return CID1_NOT_OWNED;
 if(get32(wire+4)!=308 || get32(wire+12)!=65549 || get32(wire+20)!=1 || get32(wire+24)!=P80_IP_EVENT)
  return CID1_NOT_OWNED;
 zero((c1_u8 *)&r,sizeof(r));
 if(get32(wire+28)!=65549 || (c1_u16)(wire[32]|((c1_u16)wire[33]<<8))!=client || wire[34]!=op)
  return CID1_NOT_OWNED;
 if(get32(wire+16)!=CID1_FIXED_DECLARED)return CID1_MALFORMED;
 r.header_ok=1;
 r.cause=get32(wire+36);
 r.count=get32(wire+40);
 
 /* Like a tight empty reply, an empty fixed buffer carries no CID row.
  * Ignore all padding and preserve the peer cause without publishing an address. */
 if(!r.count){*out=r;return r.cause ? CID1_PEER_ERROR : CID1_OK;}
 if(r.count!=1){*out=r;return CID1_MALFORMED;}
 row=wire+CID1_PREFIX;
 r.actual_cid=row[0];
 r.actual_cid_known=1;
 if(r.cause){*out=r;return CID1_PEER_ERROR;}
 /* Header matched, but the row is not the selected CID. No address commit. */
 if(r.actual_cid!=1){*out=r;return CID1_MALFORMED;}
 /* Ask pdp80 to judge only the one true row, with a tight declared length.
  * The 868-byte slot tail is not part of that view. */
 zero(view,sizeof(view));
 for(rc=0;rc<CID1_PREFIX+CID1_ROW;rc++)view[rc]=wire[rc];
 view[16]=52;view[17]=0;view[18]=0;view[19]=0;
 rc=pdp80_parse_reply(view,CID1_PREFIX+CID1_ROW,P80_IP_EVENT,client,op,&flags);
 if(rc!=P80_OK){*out=r;return CID1_MALFORMED;}
 if(copy_row(row,&r.rows[0],&flags.rows[0])!=CID1_OK){*out=r;return CID1_MALFORMED;}
 r.count=1;
 *out=r;
 return CID1_OK;
}
int cid1_parse(const c1_u8 *wire,c1_u32 length,c1_u16 client,c1_u8 op,struct cid1_report *out)
{
 struct p80_report flags;struct cid1_report r;c1_u32 i;int rc;const c1_u8 *row;
 if(!wire || !out)return CID1_NOT_OWNED;
 if(length==CID1_FIXED_VOS)return parse_fixed(wire,length,client,op,out);
 rc=pdp80_parse_reply(wire,length,P80_IP_EVENT,client,op,&flags);
 if(rc==P80_NOT_OWNED)return CID1_NOT_OWNED;
 if(rc==P80_MALFORMED)return CID1_MALFORMED;
 if(rc!=P80_OK && rc!=P80_PEER_ERROR)return CID1_MALFORMED;
 if(flags.event!=P80_IP_EVENT || flags.count>CID1_MAX_ROWS)return CID1_MALFORMED;
 if(length!=44+28*flags.count || length>CID1_MAX_VOS)return CID1_MALFORMED;
 zero((c1_u8 *)&r,sizeof(r));r.cause=flags.cause;r.count=flags.count;
 r.header_ok=1;
 if(rc==P80_PEER_ERROR){if(!r.cause)return CID1_MALFORMED;*out=r;return CID1_PEER_ERROR;}
 if(r.cause)return CID1_MALFORMED;
 for(i=0;i<r.count;i++){
  row=wire+44+28*i;
  if(copy_row(row,&r.rows[i],&flags.rows[i])!=CID1_OK)return CID1_MALFORMED;
 }
 if(r.count==1){r.actual_cid=r.rows[0].cid;r.actual_cid_known=1;}
 *out=r;return CID1_OK;
}
static const char *family_name(c1_u8 type)
{
 if(type==1)return "ipv4";
 if(type==2)return "ipv6";
 if(type==3)return "ipv4v6";
 if(type==4)return "ppp";
 return "unknown";
}
int cid1_status_text(const struct cid1_report *report,int valid,char *buf,c1_u32 cap)
{
 const struct cid1_row *row;c1_u32 n;
 if(!buf || cap<8)return -1;
 if(!valid || !report || report->count!=1 || report->actual_cid!=1 || !report->rows[0].cid){
  if(cap<11)return -1;
  buf[0]='p';buf[1]='r';buf[2]='e';buf[3]='s';buf[4]='e';buf[5]='n';buf[6]='t';buf[7]='=';buf[8]='0';buf[9]='\n';buf[10]=0;
  return 10;
 }
 row=&report->rows[0];
 n=0;
#define PUT(s) do{const char *_s=(s);while(*_s && n+1<cap)buf[n++]=*_s++;}while(0)
 PUT("present=1 cid=1 pdp_type=");
 if(n+1<cap)buf[n++]=(char)('0'+(row->pdp_type%10));
 PUT(" family=");
 PUT(family_name(row->pdp_type));
 if(n+1<cap)buf[n++]='\n';
 if(n<cap)buf[n]=0;
#undef PUT
 return (int)n;
}
