/* SPDX-License-Identifier: GPL-2.0-only */
#include "intent.h"
#include <linux/string.h>

static const uint8_t role_identity[32]={0xbd,0xa9,0x39,0x66,0xbe,0x4e,0x2c,0x22,0xfd,0x6c,0x41,0xc3,0x48,0xfa,0xb1,0xc8,0x48,0xb,0xf,0xb3,0xdd,0x57,0x9a,0xfe,0x10,0x33,0x61,0x51,0x24,0xaa,0xe0,0xc7};
static const uint8_t legacy_identity[32]={0xda,0xe0,0x30,0xfe,0x9f,0x82,0x5b,0x48,0xf,0x1c,0xbb,0x54,0x4f,0x7e,0x62,0x5b,0x77,0x25,0x18,0xcf,0x30,0xae,0x0,0xf,0xc3,0xe9,0x4a,0x5c,0x9,0x46,0xef,0x5};
const uint8_t *b535_intent_role_identity(void){return role_identity;}
const uint8_t *b535_intent_legacy_identity(void){return legacy_identity;}
static int ops_complete(const struct b535_intent_ctx*c){return c&&c->ops.read_page&&c->ops.program_once&&c->ops.erase_block&&c->ops.data_program&&c->ops.data_erase&&c->ops.data_verify&&c->ops.data_pristine;}
static int mutation_authorized(const struct b535_intent_ctx*c){
 if(!ops_complete(c)||c->faulted||memcmp(c->map,legacy_identity,32)||memcmp(c->bound_role_sha,role_identity,32))return 0;
#ifdef B535_INTENT_HOST_MODEL
 return c->simulation_arm==0x53494d32U;
#else
 return b535_intent_hw_arm()!=0 && c->simulation_arm==0x48573331U;/* explicit driver grant; defaultOFF */
#endif
}
int b535_intent_bind_model(struct b535_intent_ctx*c,const uint8_t role_sha[32]){
#ifdef B535_INTENT_HOST_MODEL
 if(!ops_complete(c)||c->faulted||!role_sha||memcmp(role_sha,role_identity,32)||memcmp(c->map,legacy_identity,32))return B535_EROFS;
 memcpy(c->bound_role_sha,role_identity,32);c->simulation_arm=0x53494d32U;return 0;
#else
 (void)c;(void)role_sha;return B535_EROFS;
#endif
}

/* Target grant is separate from host simulation binding. Called only by the
 * reviewed driver after DT/runtime checks, under the transaction mutex. */
#ifdef __KERNEL__
int b535_intent_bind_hardware(struct b535_intent_ctx*c,const uint8_t role_sha[32],int armed){
 if(!B535_INTENT_HW_ARM||!armed)return B535_EROFS;
 if(!ops_complete(c)||c->faulted||!role_sha||memcmp(role_sha,role_identity,32)||memcmp(c->map,legacy_identity,32))return B535_EROFS;
 memcpy(c->bound_role_sha,role_identity,32);c->simulation_arm=0x48573331U;return 0;
}
#endif

/* INT3: page index is on the wire. INT2 magic/version is rejected, not aliased. */
static const uint8_t imagic[8] = {'B','5','3','5','I','N','T','3'};
enum { KIND_HEADER = 1, KIND_INTENT = 2, KIND_COMMIT = 3, KIND_SEAL = 4, KIND_RESOLVE = 5 };
enum { OFF_CRC = 80, REC_BYTES = 136, OFF_PAGE = 128, OFF_PPC = 132, WIRE_VERSION = 3 };

static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static uint64_t get64(const uint8_t *p){return get32(p)|((uint64_t)get32(p+4)<<32);}
static void put32(uint8_t *p, uint32_t x){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(x>>(8*i));}
static void put64(uint8_t *p, uint64_t x){put32(p,(uint32_t)x);put32(p+4,(uint32_t)(x>>32));}
static int allff(const uint8_t *p, size_t n){for(size_t i=0;i<n;i++)if(p[i]!=255)return 0;return 1;}
static uint32_t crc_page(const uint8_t *p){
 uint32_t c=~0U;
 for(unsigned i=0;i<B535_BBT_PAGE;i++){
  if(i>=OFF_CRC && i<OFF_CRC+4) continue;
  c^=p[i];
  for(unsigned b=0;b<8;b++) c=(c>>1)^(0xedb88320U&-(c&1));
 }
 return ~c;
}
int b535_intent_hw_arm(void){return B535_INTENT_HW_ARM;}

static int page_ok(uint32_t kind, uint32_t page){
 if(kind==KIND_HEADER||kind==KIND_SEAL) return page==B535_PAGE_NONE;
 if(page==B535_PAGE_ERASE) return 1;
 return page<B535_PAGES_PER_BLOCK;
}
static int encode(uint8_t p[B535_BBT_PAGE], const uint8_t map[32], const struct irec *r){
 if(!p||!map||!r||!r->epoch||r->seq>=B535_BBT_SLOTS||r->kind<KIND_HEADER||r->kind>KIND_RESOLVE) return B535_ERR;
 if(r->kind==KIND_HEADER||r->kind==KIND_SEAL){if(r->index!=0xffffffffU||r->op||r->page!=B535_PAGE_NONE)return B535_ERR;}
 else if(r->index>=B535_DATA_BLOCKS||!r->op||r->op==UINT64_MAX||!page_ok(r->kind,r->page))return B535_ERR;
 memset(p,255,B535_BBT_PAGE);
 memcpy(p,imagic,8);
 put32(p+8,WIRE_VERSION);
 put32(p+12,REC_BYTES);
 put64(p+16,r->epoch);
 put64(p+24,r->seq);
 put32(p+32,r->kind);
 put32(p+36,r->index);
 put64(p+40,r->op);
 memcpy(p+48,map,32);
 put32(p+84,B535_INTENT0_CHIP_OFFSET);put32(p+88,B535_INTENT1_CHIP_OFFSET);put32(p+92,B535_DATA_BLOCKS);memcpy(p+96,role_identity,32);
 put32(p+OFF_PAGE,r->page);
 put32(p+OFF_PPC,B535_PAGES_PER_BLOCK);
 put32(p+OFF_CRC,crc_page(p));
 return 0;
}
/* 1 blank, 0 record, -1 malformed. */
static int decode(const uint8_t p[B535_BBT_PAGE], const uint8_t map[32], struct irec *o){
 if(!p||!map||!o) return -1;
 if(allff(p,B535_BBT_PAGE)) return 1;
 if(memcmp(p,imagic,8)||get32(p+8)!=WIRE_VERSION||get32(p+12)!=REC_BYTES) return -1;
 if(memcmp(p+48,map,32)||!allff(p+REC_BYTES,B535_BBT_PAGE-REC_BYTES)) return -1;
 if(get32(p+OFF_CRC)!=crc_page(p)||get32(p+84)!=B535_INTENT0_CHIP_OFFSET||get32(p+88)!=B535_INTENT1_CHIP_OFFSET||get32(p+92)!=B535_DATA_BLOCKS||memcmp(p+96,role_identity,32)) return -1;
 if(get32(p+OFF_PPC)!=B535_PAGES_PER_BLOCK) return -1;
 o->epoch=get64(p+16); o->seq=get64(p+24); o->kind=get32(p+32); o->index=get32(p+36); o->op=get64(p+40);
 o->page=get32(p+OFF_PAGE);
 if(!o->epoch) return -1;
 if(o->kind<KIND_HEADER||o->kind>KIND_RESOLVE) return -1;
 if(!page_ok(o->kind,o->page)) return -1;
 if(o->kind==KIND_HEADER||o->kind==KIND_SEAL){ if(o->index!=0xffffffffU||o->op) return -1; }
 else if(o->index>=B535_DATA_BLOCKS||!o->op||o->op==UINT64_MAX) return -1;
 return 0;
}



static int scan_bank(const uint8_t pages[B535_BBT_SLOTS][B535_BBT_PAGE], const uint8_t map[32], struct bank *b){
 memset(b,0,sizeof(*b));
 int blank_seen=0, header=0, seal=0;
 for(unsigned i=0;i<B535_BBT_SLOTS;i++){
  struct irec r; int rc=decode(pages[i],map,&r);
  if(rc<0){b->damaged=1;return 0;}
  if(rc==1){blank_seen=1;continue;}
  if(blank_seen){b->damaged=1;return 0;}
  if(!header){
   if(i||r.kind!=KIND_HEADER||r.seq){b->damaged=1;return 0;}
   header=1; b->epoch=r.epoch;
  }else{
   if(r.epoch!=b->epoch||r.seq!=b->used){b->damaged=1;return 0;}
   if(r.kind==KIND_HEADER){b->damaged=1;return 0;}
   if(r.kind==KIND_SEAL){ if(seal){b->damaged=1;return 0;} seal=1; }
   /* Appends after the migration/checkpoint SEAL stay legal. SEAL is the
    * marker that this epoch was completely written once, not an end-of-log. */
  }
  b->rec[b->used++]=r;
 }
 if(!b->used){b->blank=1;return 0;}
 if(!header){b->damaged=1;return 0;}
 b->sealed=seal;
 return 0;
}

static void note_op(struct b535_intent_ctx *c,uint64_t op){if(op==UINT64_MAX){c->journal_damaged=1;c->next_op=0;return;}if(c->next_op&&op>=c->next_op)c->next_op=op+1;}

static int parse_durable(struct b535_intent_ctx *c, const struct bank *b, unsigned n, uint32_t *open_m, uint64_t *open_op, uint32_t *open_page){
 memset(open_op,0,sizeof(uint64_t)*B535_DATA_BLOCKS);
 memset(open_page,0,sizeof(uint32_t)*B535_DATA_BLOCKS);
 *open_m=0;
 int saw_header=0, saw_seal=0;
 for(unsigned i=0;i<n;i++){
  const struct irec *r=&b->rec[i];
  note_op(c,r->op);
  if(r->kind==KIND_HEADER){ if(saw_header) return -1; saw_header=1; c->epoch=r->epoch; continue; }
  if(r->kind==KIND_SEAL){ saw_seal=1; continue; }
  if(r->index>=B535_DATA_BLOCKS) return -1;
  if(r->kind==KIND_INTENT){
   if(*open_m & (1U<<r->index)) return -1;
   if(!page_ok(r->kind,r->page)) return -1;
   *open_m |= 1U<<r->index; open_op[r->index]=r->op; open_page[r->index]=r->page;
  }else if(r->kind==KIND_COMMIT||r->kind==KIND_RESOLVE){
   if(!(*open_m & (1U<<r->index)) || open_op[r->index]!=r->op || open_page[r->index]!=r->page) return -1;
   if(r->kind==KIND_RESOLVE && !(c->retired_both & (1U<<r->index))) return -1;
   *open_m &= ~(1U<<r->index); open_op[r->index]=0; open_page[r->index]=0;
  }else return -1;
 }
 return saw_header ? saw_seal : -1;
}

static void quarantine_extras(struct b535_intent_ctx *c, const struct bank *b, unsigned from, unsigned to){
 for(unsigned i=from;i<to;i++){
  const struct irec *r=&b->rec[i];
  note_op(c,r->op);
  if(r->kind==KIND_INTENT||r->kind==KIND_COMMIT||r->kind==KIND_RESOLVE){
   if(r->index<B535_DATA_BLOCKS) c->quarantine |= 1U<<r->index;
  }else {
   c->journal_damaged=1;
  }
 }
}

static int load_bbt(struct b535_intent_ctx *c){
 struct b535_bbt_bank banks[2];
 for(unsigned i=0;i<2;i++){
  for(unsigned s=0;s<B535_BBT_SLOTS;s++){
   int rc=c->ops.read_page(c->opaque,i,s,c->bbt[i][s]);
   if(rc){c->faulted=1;c->bbt_uncertain=1;return rc>0?B535_ERR:rc;}
  }
  if(b535_bbt_scan_bank(c->bbt[i],c->map,&banks[i])){c->bbt_uncertain=1;return B535_ERR;}
 }
 if(b535_bbt_merge(banks,&c->bbt_view)){c->bbt_uncertain=1;return B535_ERR;}
 if(!c->bbt_view.initialized||!c->bbt_view.mirrors_equal) c->bbt_uncertain=1;
 if(c->bbt_view.mirrors_equal && memcmp(c->bbt[0],c->bbt[1],sizeof(c->bbt[0])))c->bbt_uncertain=1;
 c->retired_both=0; c->retired_either=0;
 if(banks[0].initialized && banks[1].initialized){
  c->retired_both = banks[0].last.bad & banks[1].last.bad;
  c->retired_either = banks[0].last.bad | banks[1].last.bad;
 }else if(banks[0].initialized || banks[1].initialized){
  c->bbt_uncertain=1;
  c->retired_either = banks[0].initialized?banks[0].last.bad:banks[1].last.bad;
 }
 if(c->retired_either & B535_RESERVED_POOL_MASK) c->bbt_uncertain=1;
 return 0;
}

static void finish_admission(struct b535_intent_ctx *c){
 c->pool_writable = mutation_authorized(c) && c->migrated && c->mirrors_identical && !c->journal_damaged && !c->bbt_uncertain && !c->faulted && !c->degraded && c->next_op && c->next_op!=UINT64_MAX;
 /* Questionable bits never become healthy just because the pool is writable. */
 c->quarantine &= ~c->retired_both;
 c->quarantine &= ((1U<<B535_DATA_BLOCKS)-1);
}

int b535_intent_load(struct b535_intent_ctx *ctx){
 if(!ctx||!ctx->ops.read_page) return B535_ERR;
 if(ctx->faulted)return B535_FAULT;/* fresh boot requires a NEW context */
 ctx->quarantine=0; ctx->retired_both=0; ctx->retired_either=0; ctx->next_op=1; ctx->epoch=0;
 ctx->migrated=0; ctx->mirrors_identical=0; ctx->journal_damaged=0; ctx->bbt_uncertain=0;
 ctx->pool_writable=0; ctx->degraded=0; ctx->free_slots=0;
 ctx->intent_used[0]=ctx->intent_used[1]=0;
 int bbt_rc=load_bbt(ctx);if(bbt_rc){finish_admission(ctx);return bbt_rc;}
 struct bank *b=ctx->parser_banks;
 for(unsigned i=0;i<2;i++){
  for(unsigned s=0;s<B535_BBT_SLOTS;s++){
   int rc=ctx->ops.read_page(ctx->opaque,2+i,s,ctx->intent[i][s]);
   if(rc){ctx->faulted=1;ctx->journal_damaged=1;finish_admission(ctx);return rc>0?B535_ERR:rc;}
  }
  scan_bank(ctx->intent[i],ctx->map,&b[i]);
  ctx->intent_used[i]=b[i].blank?0:b[i].used;
  if(b[i].damaged) ctx->journal_damaged=1;
 }
 if(b[0].damaged || b[1].damaged){
  uint64_t dummy[B535_DATA_BLOCKS]; uint32_t dpage[B535_DATA_BLOCKS];
  for(unsigned i=0;i<2;i++) if(!b[i].damaged && !b[i].blank){
   uint32_t o=0; if(parse_durable(ctx,&b[i],b[i].used,&o,dummy,dpage)<0) ctx->journal_damaged=1;
   else ctx->quarantine |= o;
  }
  ctx->migrated = !(b[0].blank && b[1].blank);
  ctx->mirrors_identical=0; ctx->degraded=1; ctx->pool_writable=0;
  finish_admission(ctx);
  return 0;
 }
 if(b[0].blank && b[1].blank){ finish_admission(ctx); return 0; }
 if(b[0].blank ^ b[1].blank){
  const struct bank *live = b[0].blank ? &b[1] : &b[0];
  uint64_t oops[B535_DATA_BLOCKS]; uint32_t opg[B535_DATA_BLOCKS]; uint32_t o=0;
  if(!live->sealed || parse_durable(ctx,live,live->used,&o,oops,opg)<0){ ctx->journal_damaged=1; ctx->degraded=1; }
  else { ctx->quarantine=o; ctx->degraded=1; ctx->migrated=1; ctx->epoch=live->epoch; }
  finish_admission(ctx); return 0;
 }
 if(b[0].epoch != b[1].epoch){
  unsigned hi = b[1].epoch > b[0].epoch;
  const struct bank *high=&b[hi], *low=&b[!hi];
  uint64_t hop[B535_DATA_BLOCKS], lop[B535_DATA_BLOCKS]; uint32_t hpg[B535_DATA_BLOCKS], lpg[B535_DATA_BLOCKS]; uint32_t ho=0, lo=0;
  int hs=parse_durable(ctx,high,high->used,&ho,hop,hpg);
  int ls=parse_durable(ctx,low,low->used,&lo,lop,lpg);
  (void)hpg;(void)lpg;
  if(hs<0||ls<0||!high->sealed){ ctx->journal_damaged=1; ctx->degraded=1; ctx->quarantine|=ho|lo; }
  else if(lo & ~ho){ ctx->journal_damaged=1; ctx->degraded=1; ctx->quarantine|=ho|lo; }
  else { ctx->quarantine=ho; ctx->migrated=1; ctx->degraded=1; ctx->epoch=high->epoch; }
  finish_admission(ctx); return 0;
 }
 unsigned n=0, u0=b[0].used, u1=b[1].used, lim=u0<u1?u0:u1;
 while(n<lim && !memcmp(ctx->intent[0][n],ctx->intent[1][n],B535_BBT_PAGE)) n++;
 for(unsigned i=0;i<n;i++) if(memcmp(ctx->intent[0][i],ctx->intent[1][i],B535_BBT_PAGE)){ctx->journal_damaged=1;break;}
 /* Divergence at the first mismatch makes the whole tail uncertain. */
 int diverged=0;
 if(n<u0 && n<u1) diverged=1;
 if(diverged){ ctx->journal_damaged=1; ctx->degraded=1; }
 uint64_t opx[B535_DATA_BLOCKS]; uint32_t pgx[B535_DATA_BLOCKS]; uint32_t opens=0;
 int seal = parse_durable(ctx,&b[0],n,&opens,opx,pgx);
 if(seal<0){ ctx->journal_damaged=1; }
 else ctx->quarantine |= opens;
 if(u0!=u1 || diverged){
  quarantine_extras(ctx,&b[0],n,u0);
  quarantine_extras(ctx,&b[1],n,u1);
  ctx->mirrors_identical=0;
 }else ctx->mirrors_identical = !ctx->journal_damaged && seal==1;
 unsigned durable_used = n;
 int both_seal = b[0].sealed && b[1].sealed && u0==u1 && !diverged;
 ctx->migrated = both_seal && !ctx->journal_damaged;
 if(ctx->migrated){
  ctx->free_slots = B535_BBT_SLOTS - durable_used;
  ctx->epoch=b[0].epoch;
 }
 finish_admission(ctx);
 return 0;
}

int b535_intent_classify(const struct b535_intent_ctx *c, unsigned index){
 if(!c||index>=B535_DATA_BLOCKS) return B535_CLASS_DENIED;
 if(c->retired_both & (1U<<index)) return B535_CLASS_RETIRED;
 if(c->quarantine & (1U<<index)) return B535_CLASS_QUARANTINE;
 if((c->retired_either & (1U<<index)) || !c->pool_writable || !mutation_authorized(c)) return B535_CLASS_DENIED;
 return B535_CLASS_HEALTHY;
}

int b535_intent_read_admit(const struct b535_intent_ctx *c, unsigned index, unsigned page){
 if(!c||index>=B535_DATA_BLOCKS||page>=B535_PAGES_PER_BLOCK) return B535_ERR;
 if(b535_intent_classify(c,index)!=B535_CLASS_HEALTHY) return B535_EROFS;
 return B535_OK;
}

static int latch(struct b535_intent_ctx *c, int rc){ c->faulted=1; c->pool_writable=0; return rc<0?rc:B535_ERR; }

/* One serialized controller transaction is still mandatory. Reject a stale
 * loaded context before it can use cached admission/erase positions. */
static int metadata_fresh(struct b535_intent_ctx *c){
 if(c->faulted)return B535_FAULT;
 if(!mutation_authorized(c))return B535_EROFS;
 for(unsigned r=0;r<4;r++)for(unsigned slot=0;slot<B535_BBT_SLOTS;slot++){
  int rc=c->ops.read_page(c->opaque,r,slot,c->verify);
  if(rc)return latch(c,rc);
  const uint8_t *cached=r<2?c->bbt[r][slot]:c->intent[r-2][slot];
  if(memcmp(cached,c->verify,B535_BBT_PAGE))return latch(c,B535_ERR);
 }
 return 0;
}

static int program_verified(struct b535_intent_ctx *c, unsigned region, unsigned slot, const uint8_t page[B535_BBT_PAGE]){
 if(c->faulted) return B535_FAULT;
 if(!mutation_authorized(c))return B535_EROFS;
 if(region>3||slot>=B535_BBT_SLOTS)return latch(c,B535_EROFS);
 if(region<=B535_REG_BBT1){
  /* BBT append only, and never slot 0 (generation-1 record is immutable here). */
  if(slot==0||slot>=B535_BBT_SLOTS) return latch(c,B535_EROFS);
 }
 int rc=c->ops.read_page(c->opaque,region,slot,c->verify);
 if(rc)return latch(c,rc);
 if(!allff(c->verify,B535_BBT_PAGE))return latch(c,B535_ERR);
 rc=c->ops.program_once(c->opaque,region,slot,page);
 c->meta_programs++;
 if(rc) return latch(c,rc);
 rc=c->ops.read_page(c->opaque,region,slot,c->verify);
 if(rc) return latch(c,rc);
 if(memcmp(c->verify,page,B535_BBT_PAGE)) return latch(c,B535_ERR);
 if(region>=B535_REG_INTENT0) memcpy(c->intent[region-2][slot],page,B535_BBT_PAGE);
 else memcpy(c->bbt[region][slot],page,B535_BBT_PAGE);
 return 0;
}

static int write_both_intent(struct b535_intent_ctx *c, const struct irec *r){
 if(encode(c->scratch,c->map,r)) return B535_ERR;
 unsigned s0=c->intent_used[0], s1=c->intent_used[1];
 if(s0>=B535_BBT_SLOTS||s1>=B535_BBT_SLOTS) return B535_NOSPC;
 if(!allff(c->intent[0][s0],B535_BBT_PAGE)||!allff(c->intent[1][s1],B535_BBT_PAGE)) return latch(c,B535_ERR);
 {int op_rc=program_verified(c,B535_REG_INTENT0,s0,c->scratch);if(op_rc)return op_rc;}
 c->intent_used[0]=s0+1;
 {int op_rc=program_verified(c,B535_REG_INTENT1,s1,c->scratch);if(op_rc)return op_rc;}
 c->intent_used[1]=s1+1;
 if(c->free_slots) c->free_slots--;
 return 0;
}

int b535_intent_migrate(struct b535_intent_ctx *c){
 if(!c||c->faulted) return B535_FAULT;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 if(c->bbt_uncertain||!c->bbt_view.initialized||!c->bbt_view.mirrors_equal) return B535_EROFS;
 /* Initial provisioning only: never adopt unknown nonempty legacy DATA. */
 for(unsigned index=0;index<B535_DATA_BLOCKS;index++){int rc=c->ops.data_pristine(c->opaque,index);if(rc==B535_MEDIA)return B535_EROFS;if(rc)return latch(c,rc);}
 for(unsigned reg=0;reg<2;reg++) for(unsigned s=0;s<B535_BBT_SLOTS;s++){
  int rc=c->ops.read_page(c->opaque,2+reg,s,c->verify);
  if(rc) return latch(c,rc);
  if(!allff(c->verify,B535_BBT_PAGE)) return B535_EROFS;
 }
 struct irec h={.kind=KIND_HEADER,.index=0xffffffffU,.epoch=1,.seq=0,.op=0,.page=B535_PAGE_NONE};
 struct irec s={.kind=KIND_SEAL,.index=0xffffffffU,.epoch=1,.seq=1,.op=0,.page=B535_PAGE_NONE};
 /* HEADER both, then SEAL both, so a cut cannot leave a sealed bank beside a blank one
  * without an explicit later restore — blank+unsealed is not admission. */
 {int op_rc=write_both_intent(c,&h);if(op_rc)return op_rc;}
 {int op_rc=write_both_intent(c,&s);if(op_rc)return op_rc;}
 return b535_intent_load(c);
}

static int retire_both(struct b535_intent_ctx *c, unsigned index){
 struct b535_bbt_record rec;
 int rr=b535_bbt_retire(&c->bbt_view,index,&rec);
 if(rr<0) return B535_EROFS;
 if(rr==1) return 0;
 uint8_t *page=c->record_page;
 if(b535_bbt_encode(page,c->map,&rec)) return B535_ERR;
 unsigned s0=c->bbt_view.append[0], s1=c->bbt_view.append[1];
 {int op_rc=program_verified(c,B535_REG_BBT0,s0,page);if(op_rc)return op_rc;}
 {int op_rc=program_verified(c,B535_REG_BBT1,s1,page);if(op_rc)return op_rc;}
 c->bbt_view.authoritative=rec;
 c->bbt_view.append[0]=s0+1; c->bbt_view.append[1]=s1+1;
 c->bbt_view.mirrors_equal=1;
 c->retired_both |= 1U<<index;
 c->retired_either |= 1U<<index;
 c->quarantine &= ~(1U<<index);
 return 0;
}

static int resolve_open(struct b535_intent_ctx *c, unsigned index, uint64_t op, uint32_t page){
 struct irec r={.kind=KIND_RESOLVE,.index=index,.epoch=c->epoch,.seq=c->intent_used[0],.op=op,.page=page};
 if(c->intent_used[0]!=c->intent_used[1]) return B535_EROFS;
 if(r.seq==0||c->free_slots<1) return B535_NOSPC;
 /* seq must equal the slot index, which is intent_used. */
 return write_both_intent(c,&r);
}

int b535_intent_recover_retire(struct b535_intent_ctx *c, unsigned index, int *ack){
 if(ack) *ack=B535_ACK_NONE;
 if(!c||index>=B535_DATA_BLOCKS) return B535_ERR;
 if(c->faulted) return B535_FAULT;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 if(c->retired_both & (1U<<index)){
  if(!c->mirrors_identical||c->journal_damaged||c->bbt_uncertain||c->degraded)return B535_EROFS;
  struct bank *retired_bank=&c->parser_banks[0];uint64_t retired_ops[B535_DATA_BLOCKS];uint32_t retired_pg[B535_DATA_BLOCKS];uint32_t retired_open=0;
  scan_bank(c->intent[0],c->map,retired_bank);
  if(parse_durable(c,retired_bank,retired_bank->used,&retired_open,retired_ops,retired_pg)<0)return B535_ERR;
  if(retired_open&(1U<<index)){int rr=resolve_open(c,index,retired_ops[index],retired_pg[index]);if(rr){if(ack)*ack=B535_ACK_UNACKNOWLEDGED;return rr;}}
  if(ack)*ack=B535_ACK_RETIRED;
  return B535_EROFS;
 }
 if(!(c->quarantine & (1U<<index))) return B535_EROFS;
 if(!c->mirrors_identical||c->journal_damaged||c->bbt_uncertain||c->degraded) return B535_EROFS;
 uint64_t op=0;
 struct bank *b=&c->parser_banks[0]; scan_bank(c->intent[0],c->map,b);
 uint32_t open=0; uint64_t ops[B535_DATA_BLOCKS]; uint32_t pgs[B535_DATA_BLOCKS];
 if(parse_durable(c,b,b->used,&open,ops,pgs)<0) return B535_ERR;
 op=ops[index];
 if(!op) return B535_EROFS;
 int rc=retire_both(c,index);
 if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc>0?B535_ERR:rc; }
 rc=resolve_open(c,index,op,pgs[index]);
 if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc>0?B535_ERR:rc; }
 c->quarantine &= ~(1U<<index);
 if(ack) *ack=B535_ACK_RETIRED;
 return B535_EROFS; /* retired, data not acknowledged */
}

/* Backend witness for the newly appended INTENT. No callbacks or durable
 * bytes change. Logical state is restored even on malformed replay; only the
 * dedicated heap-backed witness scratch changes. The transaction lock is held. */
int b535_intent_open_matches(struct b535_intent_ctx *c,unsigned index,unsigned page){
 uint64_t ops[B535_DATA_BLOCKS];uint32_t pgs[B535_DATA_BLOCKS],open=0;
 if(!c||c->faulted||c->journal_damaged||index>=B535_DATA_BLOCKS)return B535_FAULT;
 if(page>=B535_PAGES_PER_BLOCK&&page!=B535_PAGE_ERASE)return B535_FAULT;
 if(!c->intent_used[0]||c->intent_used[0]!=c->intent_used[1]||
    memcmp(c->intent[0],c->intent[1],sizeof c->intent[0]))return B535_FAULT;
 struct bank *b=&c->witness_bank;scan_bank(c->intent[0],c->map,b);
 if(b->damaged||!b->sealed||b->used!=c->intent_used[0]||b->epoch!=c->epoch)return B535_FAULT;
 /* A rotated checkpoint ending in SEAL is recovery evidence, never permission
  * to replay the old DATA command. Only the new tail INTENT may admit OP. */
 const struct irec *last=&b->rec[b->used-1];
 if(last->kind!=KIND_INTENT||last->index!=index||last->page!=page)return B535_FAULT;
 uint64_t saved_epoch=c->epoch,saved_next=c->next_op;
 int saved_damaged=c->journal_damaged;
 int parsed=parse_durable(c,b,b->used,&open,ops,pgs);
 uint64_t replay_epoch=c->epoch,replay_next=c->next_op;
 int replay_damaged=c->journal_damaged;
 c->epoch=saved_epoch;c->next_op=saved_next;c->journal_damaged=saved_damaged;
 if(parsed<0||replay_damaged||replay_epoch!=saved_epoch||replay_next!=saved_next)return B535_FAULT;
 if(!(open&(1U<<index))||pgs[index]!=page||!ops[index]||ops[index]==UINT64_MAX||
    last->op!=ops[index]||saved_next!=ops[index]+1||!(c->quarantine&(1U<<index)))return B535_FAULT;
 return B535_OK;
}

int b535_intent_mutate(struct b535_intent_ctx *c, unsigned index, unsigned page_index, const uint8_t page[2048], int *ack){
 if(ack) *ack=B535_ACK_NONE;
 if(!c||index>=B535_DATA_BLOCKS) return B535_ERR;
 if(page){ if(page_index>=B535_PAGES_PER_BLOCK) return B535_ERR; }
 else if(page_index!=B535_PAGE_ERASE) return B535_ERR;
 if(c->faulted) return B535_FAULT;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 if(b535_intent_classify(c,index)!=B535_CLASS_HEALTHY) return B535_EROFS;
 if(c->free_slots<2||c->intent_used[0]!=c->intent_used[1]) return B535_NOSPC;
 if(c->intent_used[0]>=B535_BBT_SLOTS) return B535_NOSPC;
 if(!c->next_op||c->next_op==UINT64_MAX){c->pool_writable=0;return B535_NOSPC;}
 uint64_t op=c->next_op++;
 struct irec intent={.kind=KIND_INTENT,.index=index,.epoch=c->epoch,.seq=c->intent_used[0],.op=op,.page=page?page_index:B535_PAGE_ERASE};
 int rc=write_both_intent(c,&intent);
 if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc>0?B535_ERR:rc; }
 c->quarantine |= 1U<<index;
 if(!mutation_authorized(c))return B535_EROFS;
 c->data_callbacks++;
 if(page) rc=c->ops.data_program(c->opaque,index,page_index,page);
 else rc=c->ops.data_erase(c->opaque,index);
 if(rc==B535_MEDIA){
  int rr=retire_both(c,index);
  if(rr){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rr; }
  rr=resolve_open(c,index,op,intent.page);
  if(ack) *ack = rr?B535_ACK_UNACKNOWLEDGED:B535_ACK_RETIRED;
  return rr?rr:B535_EROFS;
 }
 if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return latch(c,rc); }
 if(!mutation_authorized(c))return B535_EROFS;
 if(page){
  c->data_callbacks++;
  rc=c->ops.data_verify(c->opaque,index,page_index,page);
  if(rc==B535_MEDIA){
   int rr=retire_both(c,index);
   if(rr){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rr; }
   rr=resolve_open(c,index,op,intent.page);
   if(ack) *ack = rr?B535_ACK_UNACKNOWLEDGED:B535_ACK_RETIRED;
   return rr?rr:B535_EROFS;
  }
  if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return latch(c,rc); }
 }else{
  for(unsigned pg=0;pg<B535_PAGES_PER_BLOCK;pg++){
   c->data_callbacks++;
   rc=c->ops.data_verify(c->opaque,index,pg,NULL);
   if(rc==B535_MEDIA){
    int rr=retire_both(c,index);
    if(rr){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rr; }
    rr=resolve_open(c,index,op,intent.page);
    if(ack) *ack = rr?B535_ACK_UNACKNOWLEDGED:B535_ACK_RETIRED;
    return rr?rr:B535_EROFS;
   }
   if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return latch(c,rc); }
  }
 }
 struct irec commit={.kind=KIND_COMMIT,.index=index,.epoch=c->epoch,.seq=c->intent_used[0],.op=op,.page=intent.page};
 rc=write_both_intent(c,&commit);
 if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc>0?B535_ERR:rc; }
 c->quarantine &= ~(1U<<index);
 if(ack) *ack=B535_ACK_COMMIT_DURABLE;
 return B535_OK;
}

static int erase_intent_bank(struct b535_intent_ctx *c, unsigned region){
 if(region<B535_REG_INTENT0||region>B535_REG_INTENT1) return B535_EROFS;
 if(c->faulted) return B535_FAULT;
 if(!mutation_authorized(c))return B535_EROFS;
 int rc=c->ops.erase_block(c->opaque,region);
 c->erase_callbacks++;
 if(rc) return latch(c,rc);
 for(unsigned s=0;s<B535_BBT_SLOTS;s++){
  rc=c->ops.read_page(c->opaque,region,s,c->verify);
  if(rc) return latch(c,rc);
  if(!allff(c->verify,B535_BBT_PAGE)) return latch(c,B535_ERR);
  memset(c->intent[region-2][s],255,B535_BBT_PAGE);
 }
 return 0;
}

static int program_log(struct b535_intent_ctx *c, unsigned region, const struct irec *recs, unsigned n){
 memset(c->intent[region-2],255,sizeof c->intent[region-2]);
 for(unsigned i=0;i<n;i++){
  struct irec r=recs[i]; r.seq=i; r.epoch=recs[0].epoch;
  if(encode(c->scratch,c->map,&r)) return latch(c,B535_ERR);
  {int op_rc=program_verified(c,region,i,c->scratch);if(op_rc)return op_rc;}
 }
 return 0;
}

/* Canonical migrate/rotate image: HEADER, one INTENT per open index in
 * ascending order (same op id), SEAL. Single definition shared by rotate and
 * recover_journal so a recovered tail is byte-identical to a completed rotate. */
static unsigned build_image(struct irec recs[B535_BBT_SLOTS], uint64_t epoch, uint32_t open, const uint64_t ops[B535_DATA_BLOCKS], const uint32_t pgs[B535_DATA_BLOCKS]){
 unsigned n=0;
 recs[n]=(struct irec){.kind=KIND_HEADER,.index=0xffffffffU,.epoch=epoch,.seq=n,.op=0,.page=B535_PAGE_NONE}; n++;
 for(unsigned i=0;i<B535_DATA_BLOCKS;i++) if(open&(1U<<i)){
  recs[n]=(struct irec){.kind=KIND_INTENT,.index=i,.epoch=epoch,.seq=n,.op=ops[i],.page=pgs[i]}; n++;
 }
 recs[n]=(struct irec){.kind=KIND_SEAL,.index=0xffffffffU,.epoch=epoch,.seq=n,.op=0,.page=B535_PAGE_NONE}; n++;
 return n;
}

int b535_intent_rotate(struct b535_intent_ctx *c){
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 if(!c->pool_writable||!c->mirrors_identical) return B535_EROFS;
 struct bank *b=&c->parser_banks[0]; scan_bank(c->intent[0],c->map,b);
 if(b->damaged||!b->sealed) return B535_EROFS;
 uint64_t ops[B535_DATA_BLOCKS]; uint32_t pgs[B535_DATA_BLOCKS]; uint32_t open=0;
 if(parse_durable(c,b,b->used,&open,ops,pgs)<0) return B535_ERR;
 unsigned nopen=0; for(unsigned i=0;i<B535_DATA_BLOCKS;i++) if(open&(1U<<i)) nopen++;
 if(nopen+2>B535_BBT_SLOTS) return B535_NOSPC;
 struct irec *recs=c->rotation_records;
 if(b->epoch==UINT64_MAX)return B535_NOSPC;/* refuse BEFORE erasing either mirror */
 unsigned n=build_image(recs,b->epoch+1,open,ops,pgs);
 /* Erase the second mirror first. The first still holds the previous epoch. */
 {int op_rc=erase_intent_bank(c,B535_REG_INTENT1);if(op_rc)return op_rc;}
 {int op_rc=program_log(c,B535_REG_INTENT1,recs,n);if(op_rc)return op_rc;}
 {int op_rc=erase_intent_bank(c,B535_REG_INTENT0);if(op_rc)return op_rc;}
 {int op_rc=program_log(c,B535_REG_INTENT0,recs,n);if(op_rc)return op_rc;}
 return b535_intent_load(c);
}

int b535_intent_catchup(struct b535_intent_ctx *c){
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 if(c->journal_damaged||c->bbt_uncertain) return B535_EROFS;
 struct bank *b=c->parser_banks;
 for(unsigned i=0;i<2;i++) scan_bank(c->intent[i],c->map,&b[i]);
 if(b[0].damaged||b[1].damaged||b[0].blank||b[1].blank) return B535_EROFS;
 if(b[0].epoch!=b[1].epoch||b[0].used==b[1].used) return B535_EROFS;
 unsigned longi = b[1].used>b[0].used;
 unsigned shorti = 1-longi;
 unsigned ns=b[shorti].used, nl=b[longi].used;
 for(unsigned i=0;i<ns;i++) if(memcmp(c->intent[0][i],c->intent[1][i],B535_BBT_PAGE)) return B535_EROFS;
 for(unsigned s=ns;s<nl;s++) if(!allff(c->intent[shorti][s],B535_BBT_PAGE)) return B535_EROFS;
 for(unsigned s=ns;s<nl;s++) {int op_rc=program_verified(c,2+shorti,s,c->intent[longi][s]);if(op_rc)return op_rc;}
 return b535_intent_load(c);
}

int b535_intent_adopt_epoch(struct b535_intent_ctx *c){
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 struct bank *b=c->parser_banks;
 for(unsigned i=0;i<2;i++) scan_bank(c->intent[i],c->map,&b[i]);
 if(b[0].damaged||b[1].damaged||b[0].blank||b[1].blank) return B535_EROFS;
 if(b[0].epoch==b[1].epoch) return B535_EROFS;
 unsigned hi = b[1].epoch>b[0].epoch;
 if(!b[hi].sealed) return B535_EROFS;
 uint64_t hop[B535_DATA_BLOCKS], lop[B535_DATA_BLOCKS];
 uint32_t hpg[B535_DATA_BLOCKS], lpg[B535_DATA_BLOCKS];
 uint32_t ho=0, lo=0;
 if(parse_durable(c,&b[hi],b[hi].used,&ho,hop,hpg)<0) return B535_ERR;
 if(parse_durable(c,&b[!hi],b[!hi].used,&lo,lop,lpg)<0) return B535_ERR;
 (void)hpg;(void)lpg;
 if(lo & ~ho) return B535_EROFS;
 for(unsigned i=0;i<B535_DATA_BLOCKS;i++)if((lo&(1U<<i))&&(lop[i]!=hop[i]||lpg[i]!=hpg[i]))return B535_EROFS;/* same op AND page identity */
 unsigned dst = 2+(!hi);
 {int op_rc=erase_intent_bank(c,dst);if(op_rc)return op_rc;}
 for(unsigned s=0;s<b[hi].used;s++) {int op_rc=program_verified(c,dst,s,c->intent[hi][s]);if(op_rc)return op_rc;}
 return b535_intent_load(c);
}

int b535_intent_restore_mirror(struct b535_intent_ctx *c){
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c))return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 struct bank *b=c->parser_banks;
 for(unsigned i=0;i<2;i++) scan_bank(c->intent[i],c->map,&b[i]);
 if(b[0].damaged||b[1].damaged) return B535_EROFS;
 if(b[0].blank==b[1].blank) return B535_EROFS;
 unsigned src = b[0].blank ? 1 : 0;
 unsigned dst = 1-src;
 if(!b[src].sealed) return B535_EROFS;
 for(unsigned s=0;s<B535_BBT_SLOTS;s++) if(!allff(c->intent[dst][s],B535_BBT_PAGE)) return B535_EROFS;
 for(unsigned s=0;s<b[src].used;s++){
  {int op_rc=program_verified(c,2+dst,s,c->intent[src][s]);if(op_rc)return op_rc;}
 }
 return b535_intent_load(c);
}

static int read_region(struct b535_intent_ctx *c, unsigned region, uint8_t pages[B535_BBT_SLOTS][B535_BBT_PAGE]){
 for(unsigned s=0;s<B535_BBT_SLOTS;s++){
  int rc=c->ops.read_page(c->opaque,region,s,pages[s]);
  if(rc) return latch(c,rc>0?B535_ERR:rc);
 }
 return 0;
}

int b535_intent_bbt_catchup(struct b535_intent_ctx *c, int *ack){
 if(ack) *ack=B535_ACK_NONE;
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c)) return B535_EROFS;
 struct b535_bbt_bank banks[2];
 for(unsigned i=0;i<2;i++){
  int rc=read_region(c,i,c->bbt[i]);
  if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc; }
  if(b535_bbt_scan_bank(c->bbt[i],c->map,&banks[i])){
   c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
  }
 }
 if(!banks[0].initialized||!banks[1].initialized){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 if((banks[0].last.bad|banks[1].last.bad) & B535_RESERVED_POOL_MASK){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 if(banks[0].last.generation==banks[1].last.generation && banks[0].used==banks[1].used && banks[0].last.bad==banks[1].last.bad)
  return B535_EROFS;
 unsigned ahead = banks[1].last.generation>banks[0].last.generation ? 1U : 0U;
 unsigned lag = ahead^1U;
 if(banks[ahead].last.generation!=banks[lag].last.generation+1 || banks[ahead].used!=banks[lag].used+1){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 unsigned slot=banks[lag].used;
 if(slot==0 || slot>=B535_BBT_SLOTS){
  c->bbt_uncertain=1; c->pool_writable=0; return slot?B535_NOSPC:B535_EROFS;
 }
 if(memcmp(c->bbt[ahead],c->bbt[lag],slot*B535_BBT_PAGE)){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 struct b535_bbt_record newest, prev;
 if(b535_bbt_decode(c->bbt[ahead][slot],c->map,&newest)||b535_bbt_decode(c->bbt[lag][slot-1],c->map,&prev)){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 if(newest.generation!=prev.generation+1 || (newest.bad&prev.bad)!=prev.bad || (newest.bad&B535_RESERVED_POOL_MASK)){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 if(!allff(c->bbt[lag][slot],B535_BBT_PAGE)){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 for(unsigned s=slot+1;s<B535_BBT_SLOTS;s++) if(!allff(c->bbt[lag][s],B535_BBT_PAGE)||!allff(c->bbt[ahead][s],B535_BBT_PAGE)){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 /* Copy the known page bytes. No re-encode, so a bad bit cannot be cleared. */
 c->pool_writable=0;
 {int op_rc=program_verified(c,lag,slot,c->bbt[ahead][slot]);if(op_rc){if(ack)*ack=B535_ACK_UNACKNOWLEDGED;return op_rc;}}
 {int op_rc=b535_intent_load(c);if(op_rc){if(ack)*ack=B535_ACK_UNACKNOWLEDGED;return op_rc;}}
 if(!c->migrated||!c->mirrors_identical||c->bbt_uncertain||c->degraded||c->journal_damaged||c->faulted)
  c->pool_writable=0;
 if(ack) *ack=B535_ACK_META_BBT_CATCHUP;
 return 0;
}

static int unstarted_bank(const uint8_t pages[B535_BBT_SLOTS][B535_BBT_PAGE], const uint8_t map[32], int *blank, uint8_t canon[B535_BBT_PAGE]){
 for(unsigned s=0;s<B535_BBT_SLOTS;s++){
  if(allff(pages[s],B535_BBT_PAGE)) continue;
  if(s) return -1;
  struct irec h={.kind=KIND_HEADER,.index=0xffffffffU,.epoch=1,.seq=0,.op=0,.page=B535_PAGE_NONE};
  if(encode(canon,map,&h)||memcmp(pages[0],canon,B535_BBT_PAGE)) return -1;
 }
 int any=0;
 for(unsigned s=0;s<B535_BBT_SLOTS;s++) if(!allff(pages[s],B535_BBT_PAGE)) any=1;
 *blank=!any;
 return 0;
}

int b535_intent_reset_unstarted(struct b535_intent_ctx *c, int *ack){
 if(ack) *ack=B535_ACK_NONE;
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c)) return B535_EROFS;
 struct b535_bbt_bank banks[2];
 for(unsigned i=0;i<2;i++){
  int rc=read_region(c,i,c->bbt[i]);
  if(rc){ if(ack)*ack=B535_ACK_UNACKNOWLEDGED; return rc; }
  if(b535_bbt_scan_bank(c->bbt[i],c->map,&banks[i])){ c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS; }
 }
 if(!banks[0].initialized||!banks[1].initialized||banks[0].used!=banks[1].used||banks[0].last.generation!=banks[1].last.generation){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 for(unsigned s=0;s<banks[0].used;s++) if(memcmp(c->bbt[0][s],c->bbt[1][s],B535_BBT_PAGE)){
  c->bbt_uncertain=1; c->pool_writable=0; return B535_EROFS;
 }
 if(banks[0].last.bad||banks[1].last.bad){
  if((banks[0].last.bad|banks[1].last.bad)&B535_RESERVED_POOL_MASK){ c->bbt_uncertain=1; c->pool_writable=0; }
  return B535_EROFS;
 }
 int blank[2];
 for(unsigned i=0;i<2;i++){
  int rc=read_region(c,B535_REG_INTENT0+i,c->intent[i]);
  if(rc){ if(ack)*ack=B535_ACK_UNACKNOWLEDGED; return rc; }
  if(unstarted_bank(c->intent[i],c->map,&blank[i],c->canonical_page)) return B535_EROFS;
 }
 for(unsigned index=0;index<B535_DATA_BLOCKS;index++){
  int rc=c->ops.data_pristine(c->opaque,index);
  if(rc==B535_MEDIA) return B535_EROFS;
  if(rc){ if(ack)*ack=B535_ACK_UNACKNOWLEDGED; return latch(c,rc>0?B535_ERR:rc); }
 }
 int erased=0;
 c->pool_writable=0;
 for(unsigned i=0;i<2;i++){
  if(blank[i]) continue;
  int rc=erase_intent_bank(c,B535_REG_INTENT0+i);
  if(rc){ if(ack)*ack=B535_ACK_UNACKNOWLEDGED; return rc; }
  erased++;
 }
 {int rc=b535_intent_load(c); if(rc){ if(ack)*ack=B535_ACK_UNACKNOWLEDGED; return rc; }}
 c->pool_writable=0;
 if(c->migrated||c->journal_damaged||c->faulted) return latch(c,B535_ERR);
 if(ack && erased) *ack=B535_ACK_META_PROVISION_RESET;
 return 0;
}

/* parse_durable() updates epoch/next_op/journal_damaged as it goes. A refused
 * recovery must not leave those perturbed, so snapshot and restore them. */
static int parse_pure(struct b535_intent_ctx *c, const struct bank *b, uint32_t *open, uint64_t *ops, uint32_t *pgs){
 uint64_t e=c->epoch, n=c->next_op; int jd=c->journal_damaged;
 int rc=parse_durable(c,b,b->used,open,ops,pgs);
 c->epoch=e; c->next_op=n; c->journal_damaged=jd;
 return rc;
}

static int bank_prefix_is_image(struct b535_intent_ctx *c, unsigned bank, const struct irec *img, unsigned count){
 uint8_t *pg=c->canonical_page;
 for(unsigned i=0;i<count;i++){
  if(encode(pg,c->map,&img[i])||memcmp(pg,c->intent[bank][i],B535_BBT_PAGE)) return 0;
 }
 return 1;
}

int b535_intent_recover_journal(struct b535_intent_ctx *c, int *ack){
 if(ack) *ack=B535_ACK_NONE;
 if(!c||c->faulted) return c&&c->faulted?B535_FAULT:B535_ERR;
 if(!mutation_authorized(c)) return B535_EROFS;
 {int fresh_rc=metadata_fresh(c);if(fresh_rc)return fresh_rc;}
 /* BBT must already be one clean mirror; lag is bbt_catchup's job, not ours. */
 if(c->bbt_uncertain||!c->bbt_view.initialized||!c->bbt_view.mirrors_equal) return B535_EROFS;
 struct bank *b=c->parser_banks;
 for(unsigned i=0;i<2;i++) scan_bank(c->intent[i],c->map,&b[i]);
 if(b[0].damaged||b[1].damaged||b[0].blank||b[1].blank) return B535_EROFS;
 struct irec *img=c->rotation_records; uint64_t ops[B535_DATA_BLOCKS]; uint32_t pgs[B535_DATA_BLOCKS]; uint32_t open=0;
 unsigned dst, n, have;
 int bare=0;
 if(b[0].epoch==b[1].epoch){
  /* Shape S: a complete sealed bank (any valid live history) and a strict, byte-identical,
   * nonblank, UNSEALED prefix of it. The SEAL sits in the missing tail, which load() cannot
   * classify (it reads a SEAL extra as damage). Reached by a cut in migrate, rotate,
   * adopt_epoch or restore_mirror. Only the tail is copied; nothing is erased. */
  if(b[0].used==b[1].used) return B535_EROFS;
  unsigned longi=b[1].used>b[0].used; dst=1-longi;
  const struct bank *lb=&b[longi], *sb=&b[dst];
  if(!lb->sealed||sb->sealed) return B535_EROFS;
  if(parse_pure(c,lb,&open,ops,pgs)<0) return B535_EROFS;
  for(unsigned i=0;i<sb->used;i++) if(memcmp(c->intent[0][i],c->intent[1][i],B535_BBT_PAGE)) return B535_EROFS;
  n=lb->used; have=sb->used;
  for(unsigned i=0;i<n;i++){
   img[i]=lb->rec[i];
   if(i>=have){uint8_t *pg=c->canonical_page; if(encode(pg,c->map,&img[i])||memcmp(pg,c->intent[longi][i],B535_BBT_PAGE)) return B535_EROFS;}
  }
  bare=(n==2&&lb->epoch==1);
 }else{
  /* Shape R: sealed epoch E on bank0 is the authority; bank1 is an unsealed E+1 rotate prefix. */
  if(b[0].epoch==UINT64_MAX||b[1].epoch!=b[0].epoch+1) return B535_EROFS;
  if(!b[0].sealed||b[1].sealed) return B535_EROFS;
  if(parse_pure(c,&b[0],&open,ops,pgs)<0) return B535_EROFS;
  n=build_image(img,b[1].epoch,open,ops,pgs);
  if(b[1].used>=n||!bank_prefix_is_image(c,1,img,b[1].used)) return B535_EROFS;
  dst=1; have=b[1].used; bare=0;
 }
 /* A bare epoch-1 HEADER+SEAL completion admits a pool: re-prove virgin DATA as migrate did. */
 if(bare){
  for(unsigned index=0;index<B535_DATA_BLOCKS;index++){
   int rc=c->ops.data_pristine(c->opaque,index);
   if(rc==B535_MEDIA) return B535_EROFS;
   if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return latch(c,rc); }
  }
 }
 c->pool_writable=0;
 for(unsigned s=have;s<n;s++){
  if(encode(c->scratch,c->map,&img[s])) return latch(c,B535_ERR);
  int rc=program_verified(c,2+dst,s,c->scratch);
  if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc; }
 }
 {int rc=b535_intent_load(c); if(rc){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return rc; }}
 if(c->journal_damaged||c->faulted||!c->migrated){ if(ack) *ack=B535_ACK_UNACKNOWLEDGED; return latch(c,B535_ERR); }
 if(ack) *ack=B535_ACK_META_JOURNAL_RECOVER;
 return 0;
}
