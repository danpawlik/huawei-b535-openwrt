/* SPDX-License-Identifier: GPL-2.0-only */
#include "ledger.h"
#include <linux/string.h>
static const uint8_t magic[8]={'B','5','3','5','B','B','T','1'};
static uint32_t get32(const uint8_t*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t get64(const uint8_t*p){return get32(p)|((uint64_t)get32(p+4)<<32);}
static void put32(uint8_t*p,uint32_t x){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(x>>(8*i));}
static void put64(uint8_t*p,uint64_t x){put32(p,(uint32_t)x);put32(p+4,(uint32_t)(x>>32));}
static int ff(const uint8_t*p,size_t n){for(size_t i=0;i<n;i++)if(p[i]!=255)return 0;return 1;}
static uint32_t record_crc(const uint8_t*p){uint32_t c=~0U;for(unsigned i=0;i<B535_BBT_PAGE;i++){if(i>=64&&i<68)continue;c^=p[i];for(unsigned b=0;b<8;b++)c=(c>>1)^(0xedb88320U&-(c&1));}return ~c;}
int b535_bbt_decode(const uint8_t p[B535_BBT_PAGE],const uint8_t map[32],struct b535_bbt_record*out){
 struct b535_bbt_record r;if(!p||!map||!out)return -1;if(ff(p,B535_BBT_PAGE))return 1;
 if(memcmp(p,magic,8)||get32(p+8)!=1||get32(p+12)!=68||memcmp(p+32,map,32)||!ff(p+68,B535_BBT_PAGE-68)||get32(p+64)!=record_crc(p))return -1;
 r.generation=get64(p+16);r.bad=get32(p+24);if(!r.generation||(r.bad&0x80000000U)||get32(p+28)!=~r.bad)return -1;*out=r;return 0;
}
int b535_bbt_encode(uint8_t p[B535_BBT_PAGE],const uint8_t map[32],const struct b535_bbt_record*r){
 if(!p||!map||!r||!r->generation||(r->bad&0x80000000U))return -1;
 memset(p,255,B535_BBT_PAGE);memcpy(p,magic,8);put32(p+8,1);put32(p+12,68);put64(p+16,r->generation);put32(p+24,r->bad);put32(p+28,~r->bad);memcpy(p+32,map,32);put32(p+64,record_crc(p));return 0;
}
int b535_bbt_scan_bank(const uint8_t pages[B535_BBT_SLOTS][B535_BBT_PAGE],const uint8_t map[32],struct b535_bbt_bank*out){
 struct b535_bbt_bank b={0};int blank=0;if(!pages||!map||!out)return -1;
 for(unsigned i=0;i<B535_BBT_SLOTS;i++){
  struct b535_bbt_record r;int rc=b535_bbt_decode(pages[i],map,&r);if(rc<0)return -1;if(rc==1){blank=1;continue;}
  if(blank)return -1;/* A non-prefix journal is never silently normalized. */
  if(b.initialized&&(r.generation<=b.last.generation||(r.bad&b.last.bad)!=b.last.bad))return -1;
  b.last=r;b.initialized=1;b.used++;
 }
 *out=b;return 0;
}
int b535_bbt_merge(const struct b535_bbt_bank b[2],struct b535_bbt_view*out){
 struct b535_bbt_view v={0};if(!b||!out)return -1;
 for(unsigned i=0;i<2;i++){
  if(b[i].used>B535_BBT_SLOTS||!!b[i].used!=!!b[i].initialized)return -1;
  if(b[i].initialized&&(!b[i].last.generation||(b[i].last.bad&0x80000000U)))return -1;
  if(!b[i].initialized&&(b[i].last.generation||b[i].last.bad))return -1;
  v.append[i]=b[i].used;
 }
 if(!b[0].initialized&&!b[1].initialized){*out=v;return 0;}
 unsigned newer=b[1].last.generation>b[0].last.generation;v.authoritative=b[newer].last;v.initialized=1;
 if(b[0].initialized&&b[1].initialized){
  const struct b535_bbt_record*old=&b[!newer].last;
  if((v.authoritative.bad&old->bad)!=old->bad)return -1;
  if(v.authoritative.generation==old->generation&&v.authoritative.bad!=old->bad)return -1;
  v.mirrors_equal=v.authoritative.generation==old->generation;
 }
 *out=v;return 0;
}
int b535_bbt_retire(const struct b535_bbt_view*v,unsigned index,struct b535_bbt_record*out){
 if(!v||!out||index>=B535_BBT_BITS||!v->initialized||!v->mirrors_equal||v->append[0]>=B535_BBT_SLOTS||v->append[1]>=B535_BBT_SLOTS||!v->append[0]||!v->append[1]||!v->authoritative.generation||(v->authoritative.bad&0x80000000U)||v->authoritative.generation==UINT64_MAX)return -1;
 struct b535_bbt_record r=v->authoritative;if(r.bad&(1U<<index)){*out=r;return 1;}r.bad|=1U<<index;r.generation++;*out=r;return 0;
}
