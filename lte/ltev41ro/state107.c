/* SPDX-License-Identifier: GPL-2.0-only */
#include "state107.h"
static s107_u32 le32(const s107_u8 *p)
{return (s107_u32)p[0]|((s107_u32)p[1]<<8)|((s107_u32)p[2]<<16)|((s107_u32)p[3]<<24);}
int state107_parse(const s107_u8 *p,s107_u32 n,s107_u16 client,s107_u8 op,struct s107_report *out)
{
 struct s107_report r={0};s107_u32 i,seen=0;const s107_u8 *row;
 if(!p || !out || n<28)return S107_NOT_OWNED;
 if(n>S107_MAX_WIRE)return S107_UNSUPPORTED;
 if(le32(p+4)!=308 || le32(p+12)!=65549 || le32(p+20)!=1 || le32(p+24)!=0x912)return S107_NOT_OWNED;
 if(n<44 || le32(p+16)!=n-20)return S107_MALFORMED;
 if(le32(p+28)!=65549 || (s107_u16)(p[32]|((s107_u16)p[33]<<8))!=client || p[34]!=op)return S107_NOT_OWNED;
 r.cause=le32(p+36);r.count=le32(p+40);
 if(r.count>S107_MAX_ROWS)return S107_UNSUPPORTED;
 r.semantic_bytes=44+4*r.count;
 if(n<r.semantic_bytes)return S107_MALFORMED;
 r.tail_bytes=n-r.semantic_bytes;
 /* Native callback count, not allocation size, determines logical rows.
  * Error cause bypasses presentation. Preserve it; no fabricated emptyOK. */
 if(r.cause){*out=r;return S107_PEER_ERROR;}
 for(i=0;i<r.count;i++){
  row=p+44+4*i;
  if(row[0]<1 || row[0]>31 || row[1]>1 || (seen&(1U<<row[0])))return S107_UNSUPPORTED;
  seen|=1U<<row[0];r.rows[i].cid=row[0];r.rows[i].state=row[1];r.active_count+=row[1];
 }
 *out=r;return S107_OK;
}

static void put32(s107_u8 *p,s107_u32 x)
{p[0]=x;p[1]=x>>8;p[2]=x>>16;p[3]=x>>24;}
int state107_make_query(s107_u8 *p,s107_u32 cap,s107_u16 client,s107_u8 op)
{
 s107_u32 i;if(!p || cap<32 || client>0xfff)return -1;
 for(i=0;i<32;i++)p[i]=0;
 put32(p+4,152);put32(p+12,308);put32(p+16,12);put32(p+20,0x10c);put32(p+24,65549);p[28]=client;p[29]=client>>8;p[30]=op;return 32;
}
int state107_store(struct s107_receipt *r,const s107_u8 *p,s107_u32 n,s107_u16 client,s107_u8 op,struct s107_report *out)
{
 struct s107_report v;s107_u32 i;int rc;
 if(!r || !out || r->len)return S107_UNSUPPORTED;
 rc=state107_parse(p,n,client,op,&v);if(rc<0)return rc;
 for(i=0;i<n;i++)r->bytes[i]=p[i];
 r->len=n;*out=v;return rc;
}
