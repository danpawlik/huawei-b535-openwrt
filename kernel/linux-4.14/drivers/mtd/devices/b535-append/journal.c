/* SPDX-License-Identifier: GPL-2.0-only */
#include "journal.h"
#include <linux/string.h>
static int ffn(const uint8_t *p,size_t n){for(size_t i=0;i<n;i++)if(p[i]!=255)return 0;return 1;}
static unsigned pc8(unsigned x){unsigned n=0;for(x&=255;x;x>>=1)n+=x&1;return n;}
static unsigned pc32(uint32_t x){unsigned n=0;for(;x;x>>=1)n+=x&1;return n;}
/* Bit distance between raw physical main and the corrected logical bytes using the
 * captured permutation (same as frozen physical_record). Parity bytes excluded. */
static unsigned phys_bits(const uint8_t *raw,const uint8_t *lg){
 unsigned n=0,d=0,i;
 for(i=0;i<1040;i++)d+=pc8(raw[i]^lg[n++]);
 for(i=1054;i<2048;i++)d+=pc8(raw[i]^lg[n++]);
 for(i=2050;i<2064;i++)d+=pc8(raw[i]^lg[n++]);
 return d;
}
/* BBM/spare/tail stay FF. An allFF codeword legitimately has allFF parity.
 * Real backend validates actual BCH; parity occupancy alone never proves ECC. */
static int layout_ok(const uint8_t *raw){
 return ffn(raw+2048,2)&&ffn(raw+2078,30)&&ffn(raw+2108,4)&&(!ffn(raw+1040,14)||!ffn(raw+2064,14));
}
int b535_j_classify(const uint8_t map[32],int ecc,unsigned nbits,const uint8_t corrected[2048],
                    const uint8_t raw[B535_J_RAW],struct b535_bbt_record *rec,unsigned *taint){
 struct b535_bbt_record r;int rc;
 *taint=0;
 if(ecc==B535_ECC_ERASED)return ffn(corrected,2048)&&ffn(raw,B535_J_RAW)?B535_SLOT_BLANK:B535_SLOT_DAMAGED;
 if(ecc!=B535_ECC_OK&&ecc!=B535_ECC_CORRECTED)return B535_SLOT_DAMAGED;/* UNCORR or unknown */
 if(ecc==B535_ECC_OK)nbits=0;
 rc=b535_bbt_decode(corrected,map,&r);
 if(rc==1)return ffn(raw,B535_J_RAW)?B535_SLOT_BLANK:B535_SLOT_DAMAGED;/* logical FF but programmed: torn */
 if(rc<0)return B535_SLOT_DAMAGED;/* CRC/magic/map/complement mismatch */
 if(!layout_ok(raw)||phys_bits(raw,corrected)>nbits)return B535_SLOT_DAMAGED;
 *rec=r;*taint=nbits;return B535_SLOT_VALID;
}
static int fault(struct b535_j_ctx *c){c->faulted=1;c->data_ok=0;c->state=B535_J_FATAL;if(!c->fatal)c->fatal=B535_JF_IO;return -1;}
static int read_slot(struct b535_j_ctx *c,unsigned b,unsigned s,struct b535_bbt_record *r,unsigned *t,int *cls){
 int ecc=-1;unsigned nb=0;
 if(c->ops.corrected(c->opaque,b,s,c->cbuf,&ecc,&nb))return fault(c);
 if(c->ops.raw(c->opaque,b,s,c->rbuf))return fault(c);
 *cls=b535_j_classify(c->map,ecc,nb,c->cbuf,c->rbuf,r,t);return 0;
}
static int scan_bank(struct b535_j_ctx *c,unsigned b){
 struct b535_j_bank *k=&c->bank[b];unsigned s,seen_blank=0;
 memset(k,0,sizeof(*k));k->next=B535_BBT_SLOTS;
 for(s=0;s<B535_BBT_SLOTS;s++){
  struct b535_bbt_record r;unsigned t=0;int cls=0;
  if(read_slot(c,b,s,&r,&t,&cls))return -1;
  if(cls==B535_SLOT_BLANK){k->nblank++;if(!seen_blank){seen_blank=1;k->next=s;}}
  else if(cls==B535_SLOT_VALID){
   if(seen_blank&&!c->fatal)c->fatal=B535_JF_VALID_AFTER_BLANK;
   k->v[k->nvalid].gen=r.generation;k->v[k->nvalid].bad=r.bad;k->v[k->nvalid].slot=s;k->v[k->nvalid].taint=t;
   k->nvalid++;k->trailing=0;k->tail_taint=t;
  }else{k->ndamaged++;if(!seen_blank)k->trailing=1;}/* damage beyond the frontier is harmless */
 }
 return 0;
}
static void setup(struct b535_j_ctx *c){
 unsigned used=pc32(c->auth.bad&B535_J_DATA_MASK);
 c->remaining=B535_J_DATA_BLOCKS-used;
 c->extra=c->auth.generation>1+used?(unsigned)(c->auth.generation-1-used):0;
}
static void analyze(struct b535_j_ctx *c){
 struct b535_j_bank *b=c->bank;unsigned i,j,p,q;
 const struct b535_j_rec *l0,*l1;
 c->state=B535_J_FATAL;memset(&c->auth,0,sizeof(c->auth));
 if(c->fatal)return;
 for(i=0;i<2;i++){
  if(b[i].ndamaged>B535_J_DAMAGE_LIMIT){c->fatal=B535_JF_DAMAGE_LIMIT;return;}
  for(p=1;p<b[i].nvalid;p++)if(b[i].v[p].gen<=b[i].v[p-1].gen){c->fatal=B535_JF_NONMONOTONE;return;}
 }
 /* Every valid record in either bank must be consistent with every other: newer => superset. */
 for(i=0;i<2;i++)for(j=0;j<2;j++)for(p=0;p<b[i].nvalid;p++)for(q=0;q<b[j].nvalid;q++){
  const struct b535_j_rec *x=&b[i].v[p],*y=&b[j].v[q];
  if(x->gen<y->gen?(x->bad&y->bad)!=x->bad:(x->gen==y->gen&&x->bad!=y->bad)){c->fatal=B535_JF_NONMONOTONE;return;}
 }
 if(!b[0].nvalid&&!b[1].nvalid){
  /* Committed history needs a valid record in BOTH banks, so a wholly blank bank proves "never committed". */
  if(!b[0].ndamaged&&!b[1].ndamaged)c->state=B535_J_UNINIT;
  else if(b[0].ndamaged&&!b[1].ndamaged)c->state=B535_J_HALF_INIT;
  else c->fatal=B535_JF_NO_VALID;
  setup(c);return;
 }
 if(b[0].trailing&&b[1].trailing){c->fatal=B535_JF_DOUBLE_TAIL;return;}
 l0=b[0].nvalid?&b[0].v[b[0].nvalid-1]:0;l1=b[1].nvalid?&b[1].v[b[1].nvalid-1]:0;
 if(l0&&l1&&l0->gen==l1->gen){c->auth.generation=l0->gen;c->auth.bad=l0->bad;c->state=B535_J_CLEAN;}
 else{
  unsigned lead=(l0&&(!l1||l0->gen>l1->gen))?0:1,lag=!lead;
  const struct b535_j_bank *L=&b[lead],*G=&b[lag];
  const struct b535_j_rec *ll=&L->v[L->nvalid-1];
  if(G->nvalid){
   const struct b535_j_rec *gl=&G->v[G->nvalid-1];
   if(L->nvalid<2||L->v[L->nvalid-2].gen!=gl->gen||L->v[L->nvalid-2].bad!=gl->bad){c->fatal=B535_JF_MULTI_LAG;return;}
  }else if(L->nvalid!=1||ll->gen!=1||ll->bad!=0){c->fatal=B535_JF_MULTI_LAG;return;}
  if(L->trailing){c->fatal=B535_JF_LEADER_TAIL_LAG;return;}
  c->auth.generation=ll->gen;c->auth.bad=ll->bad;c->lag_bank=lag;c->state=B535_J_LAG;
 }
 setup(c);
}
static void admit(struct b535_j_ctx *c){
 unsigned i;
 c->data_ok=0;
 if(c->state!=B535_J_CLEAN||c->fatal||c->faulted||!c->armed||!c->controller_ready||(c->auth.bad&B535_J_FLAG_MASK))return;
 if(!c->auth.generation || UINT64_MAX-c->auth.generation<(uint64_t)c->remaining+1)return;
 for(i=0;i<2;i++)if(c->bank[i].nblank<c->remaining+1||c->bank[i].tail_taint>B535_J_TAINT_LIMIT)return;
 c->data_ok=1;
}
static int reload(struct b535_j_ctx *c){
 c->fatal=0;
 if(scan_bank(c,0)||scan_bank(c,1))return -1;
 analyze(c);admit(c);return 0;
}
/* Program one record into bank b's first BLANK slot. Pre-read must be BLANK; post-read must be an
 * untainted exact copy. Any deviation latches the fault (burnt slot stays burnt, reboot recovers). */
static int write_slot(struct b535_j_ctx *c,unsigned b,const struct b535_bbt_record *r){
 unsigned s=c->bank[b].next,t=0;int cls=0;struct b535_bbt_record got;
 if(s>=B535_BBT_SLOTS||c->bank[b].nblank<1)return fault(c);
 if(read_slot(c,b,s,&got,&t,&cls))return -1;
 if(cls!=B535_SLOT_BLANK)return fault(c);
 if(b535_bbt_encode(c->enc,c->map,r))return fault(c);
 if(c->ops.program_once(c->opaque,b,s,c->enc))return fault(c);
 if(read_slot(c,b,s,&got,&t,&cls))return -1;
 if(cls!=B535_SLOT_VALID||t||got.generation!=r->generation||got.bad!=r->bad||memcmp(c->cbuf,c->enc,2048))return fault(c);
 return 0;
}
static int commit(struct b535_j_ctx *c,const struct b535_bbt_record *n){
 if(c->bank[0].nblank<1||c->bank[1].nblank<1)return fault(c);
 if(write_slot(c,0,n)||write_slot(c,1,n))return -1;/* bank0 then bank1; second is the commit point */
 return 0;
}
static int need_refresh(const struct b535_j_ctx *c){
 return c->state==B535_J_CLEAN&&(c->bank[0].tail_taint||c->bank[1].tail_taint)&&c->extra<B535_J_REFRESH_LIMIT&&
  c->bank[0].nblank>=c->remaining+2&&c->bank[1].nblank>=c->remaining+2&&!(c->auth.bad&B535_J_FLAG_MASK)&&c->auth.generation!=UINT64_MAX;
}
int b535_j_load(struct b535_j_ctx *c){
 unsigned it;
 if(!c)return -1;
 if(c->faulted)return -1;
 if(!c->controller_ready||!c->ops.corrected||!c->ops.raw||!c->ops.program_once)return fault(c);
 c->data_ok=0;
 for(it=0;;it++){
  if(reload(c))return -1;
  if(it>=8||!c->armed||c->fatal||(c->auth.bad&B535_J_FLAG_MASK))break;
  if(c->state==B535_J_LAG&&c->bank[c->lag_bank].nblank){
   struct b535_bbt_record r=c->auth;/* copy leader's last record into the laggard bank */
   if(write_slot(c,c->lag_bank,&r))return -1;
   continue;
  }
  if(need_refresh(c)){
   struct b535_bbt_record n=c->auth;n.generation++;
   if(commit(c,&n))return -1;
   continue;
  }
  break;
 }
 return c->data_ok?0:1;
}
int b535_j_init(struct b535_j_ctx *c){
 struct b535_bbt_record r={1,0};unsigned b;
 if(!c||c->faulted)return -1;
 if(!c->allow_init||!c->armed||(c->state!=B535_J_UNINIT&&c->state!=B535_J_HALF_INIT))return 1;
 for(b=0;b<2;b++)if(c->bank[b].nblank<1)return fault(c);
 for(b=0;b<2;b++)if(write_slot(c,b,&r))return -1;
 if(reload(c))return -1;
 if(c->state!=B535_J_CLEAN||c->auth.generation!=1||c->auth.bad)return fault(c);
 return c->data_ok?0:1;
}
int b535_j_retire(struct b535_j_ctx *c,unsigned idx){
 struct b535_bbt_record n;
 if(!c||c->faulted)return -1;
 if(idx>=B535_J_DATA_BLOCKS||!c->armed||!c->controller_ready||c->state!=B535_J_CLEAN||
    (c->auth.bad&B535_J_FLAG_MASK)||c->auth.generation==UINT64_MAX)return fault(c);
 if(c->auth.bad>>idx&1)return c->data_ok?0:1;/* already durable: no I/O */
 n=c->auth;n.bad|=1U<<idx;n.generation++;
 if(commit(c,&n))return -1;
 if(reload(c))return -1;
 if(c->state!=B535_J_CLEAN||c->auth.generation!=n.generation||c->auth.bad!=n.bad)return fault(c);
 return c->data_ok?0:1;
}
int b535_j_admit(const struct b535_j_ctx *c,unsigned idx){
 return c&&c->data_ok&&!c->faulted&&idx<B535_J_DATA_BLOCKS&&!(c->auth.bad>>idx&1);
}
