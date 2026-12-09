/* SPDX-License-Identifier: GPL-2.0-only */
/* Pure installed-ABI codec. No transport, state activation or RNIC writes. */
#ifndef DYNAMIC917_H
#define DYNAMIC917_H
#define D917_MAX 9772U
struct d917_snapshot { unsigned cause,count,flags; unsigned char cid,rab,type,ipv4[4]; unsigned char found,bearer_valid,conflict; };
static unsigned d917_get(const unsigned char *p){return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
static void d917_put(unsigned char *p,unsigned v){p[0]=v;p[1]=v>>8;p[2]=v>>16;p[3]=v>>24;}
static int d917_request(unsigned char *p,unsigned cap,unsigned short client,unsigned char op)
{
 unsigned i;if(!p||cap<36||client>4095)return -1;
 for(i=0;i<36;i++)p[i]=0;
 d917_put(p+4,152);d917_put(p+12,308);d917_put(p+16,16);
 d917_put(p+20,0x111);d917_put(p+24,65549);p[28]=client;p[29]=client>>8;p[30]=op;p[32]=1;
 return 36;
}
/* 0 success, 1 correlated peer error, -1 other message, -2 malformed.
 * Payload is VOS only, after ICC32. Caller commits only after exact owner
 * bsp_icc_read + comparison to peek; snapshot does not assert PDP active. */
static int d917_parse(const unsigned char *p,unsigned n,unsigned short client,unsigned char op,struct d917_snapshot *out)
{
 struct d917_snapshot s={0};unsigned i,j;const unsigned char *r;
 if(!p||!out||n<44)return -1;
 if(d917_get(p+4)!=308||d917_get(p+12)!=65549||d917_get(p+20)!=1||d917_get(p+24)!=0x917||d917_get(p+28)!=65549||p[32]!=(unsigned char)client||p[33]!=(unsigned char)(client>>8)||p[34]!=op)return -1;
 if(d917_get(p)||d917_get(p+8)||p[35]||d917_get(p+16)!=n-20)return -2;
 s.cause=d917_get(p+36);s.count=d917_get(p+40);
 if(s.count>32||n<44+304*s.count||(n!=44+304*s.count&&n!=D917_MAX))return -2;
 if(s.cause){*out=s;return 1;}
 for(i=0;i<s.count;i++){
  r=p+44+304*i;if(r[4]!=1)continue;
  /* Duplicate CID1 rows must not silently overwrite contradictory metadata. */
  if(s.found){s.conflict=1;continue;}
  s.found=1;s.cid=r[4];s.flags=d917_get(r);s.rab=r[5];s.type=r[120];
  if(s.type==1||s.type==3||s.type==4)for(j=0;j<4;j++)s.ipv4[j]=r[124+j];
  s.bearer_valid=(s.flags&1)&&s.rab>=5&&s.rab<=15;
 }
 if(s.conflict)s.bearer_valid=0;
 *out=s;return 0;
}
#endif
