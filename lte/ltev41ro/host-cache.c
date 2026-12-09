#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
typedef uint8_t u8;typedef uint16_t u16;typedef uint32_t u32;typedef uint64_t u64;
#define CLIENT 0
#include "state107.h"
#include "cid1addr.h"
#include "dynamic917.h"
struct kernel_param {int unused;};
struct command124{int result;bool attempted,received,valid,timed_out,late;};
static struct command124 statecmd,cid1cmd,dynamiccmd,refreshcmd,cycle_cmd[4],*pending;
static struct s107_report committed_state,refresh_report,cycle_state,cycle_refresh;
static struct cid1_report committed_address,cycle_address;
static struct d917_snapshot dynamic_snapshot,cycle_dynamic;
static bool owned=1,blocked,ownership_fault,armed,cycle_selected,cycle_ready,cycle_busy;
static u64 evidence_epoch=1,commit_serial,state_generation,address_generation,dynamic_generation,refresh_generation,state_ns,address_ns,dynamic_ns,refresh_ns,cycle_gen[4],cycle_ns[4];
static u16 next_cycle_op=117;static u8 cycle_ops[4];
static unsigned pending_op;
static unsigned cycle_attempts,cycle_successes;static int cycle_result,transport_error;
static bool query_mutex;static u64 clock_ns=1000;
static u64 ktime_get_ns(void){return clock_ns;}
#define owner_lock 0
#define spin_lock_irqsave(a,b) ((void)(b))
#define spin_unlock_irqrestore(a,b) ((void)(b))
static bool mutex_trylock(bool*p){if(*p)return false;*p=1;return true;}
static void mutex_unlock(bool*p){assert(*p);*p=0;}
static bool sysfs_streq(const char*a,const char*b){return !strcmp(a,b);}
static int query_once(const char*,const struct kernel_param*,bool);
static bool allow_serial_tag_reuse,serial_reuse_fault;static u64 cycle_transaction_generation,serial_reuse_rounds;
/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_LTE_EVIDENCE_H
#define B535_LTE_EVIDENCE_H

#define B535_LTE_EVIDENCE_VERSION 2U
#define B535_LTE_EVIDENCE_TTL_NS 10000000000ULL
/* ABI2: pending is never hidden. ready+pending permitted only when
 * readonly_refresh_inflight==1 and prior committed evidence is unexpired,
 * unchanged, and not invalidated by any observed refresh stage/error.
 * No timestamp or generation extension occurs during refresh.
 * Getter fills a consistent copy even on -EAGAIN. No active/carrier mutation.
 * Epoch and times are boot-monotonic ns. Generations are owner commit sequence.
 * max_age_ns must be nonzero and <= TTL_NS; consumer rechecks immediately before
 * finite publication. Caller owns no pointers into module memory. */
struct b535_lte_evidence {
 u32 version, size;
 u64 epoch, now_ns, ttl_ns;
 u64 state_generation, address_generation, dynamic_generation, refresh_generation;
 u64 state_ns, address_ns, dynamic_ns, refresh_ns;
 u32 owned, blocked, ownership_fault, pending, transport_error;
 u32 ready, modem, cid, rab, dynamic_flags, dynamic_type, address_type;
 u32 state_active, refresh_active, address_match;
 u8 ipv4[4];
 u32 readonly_refresh_inflight;
};
int b535_lte_v42_get_evidence(struct b535_lte_evidence *out, u64 max_age_ns);
#endif
static bool cache_prior_allowed,committed_invalidated;
static u64 cache_epoch;
static bool evidence_cid1_active(const struct s107_report *);
static void cache_invalidate(void)
{cache_prior_allowed=false;committed_invalidated=true;serial_reuse_fault=true;}
static bool cache_address_valid(const struct cid1_report *r)
{return !r->cause && r->header_ok && r->actual_cid_known && r->actual_cid==1 &&
 r->count==1 && r->rows[0].cid==1 && r->rows[0].ipv4_nonzero &&
 (r->rows[0].pdp_type==1 || r->rows[0].pdp_type==3);}
static bool cache_dynamic_valid(const struct d917_snapshot *r)
{return !r->cause && r->count==1 && r->found && r->cid==1 && r->bearer_valid &&
 !r->conflict && (r->type==1 || r->type==3) &&
 (r->ipv4[0]||r->ipv4[1]||r->ipv4[2]||r->ipv4[3]);}
/* Called only after the exact owned read matches peek, while owner_lock held. */
static void cache_observe(unsigned k,int parsed)
{
 bool good=false,same=true;
 if(k==0 || k==3)good=evidence_cid1_active(k==0?&cycle_state:&cycle_refresh);
 else if(k==1){good=cache_address_valid(&cycle_address);
  if(cache_prior_allowed)same=!memcmp(cycle_address.rows[0].ipv4,committed_address.rows[0].ipv4,4) &&
   cycle_address.rows[0].pdp_type==committed_address.rows[0].pdp_type;}
 else if(k==2){good=cache_dynamic_valid(&cycle_dynamic);
  if(cache_prior_allowed)same=cycle_dynamic.rab==dynamic_snapshot.rab &&
   cycle_dynamic.type==dynamic_snapshot.type && cycle_dynamic.flags==dynamic_snapshot.flags &&
   !memcmp(cycle_dynamic.ipv4,dynamic_snapshot.ipv4,4);}
 if(parsed || !good || !same)cache_invalidate();
}
static bool cycle_facts_valid(void)
{return evidence_cid1_active(&cycle_state)&&evidence_cid1_active(&cycle_refresh)&&
 cache_address_valid(&cycle_address)&&cache_dynamic_valid(&cycle_dynamic)&&
 !memcmp(cycle_address.rows[0].ipv4,cycle_dynamic.ipv4,4);}

static bool readonly_cycle_pending(void)
{
 if(!cycle_busy || blocked || ownership_fault || transport_error)return false;
 if(!armed && !pending)return pending_op==0;
 return armed && pending && pending_op>=7 && pending_op<=10 &&
  pending==&cycle_cmd[pending_op-7] && !pending->received && !pending->timed_out;
}
static int cycle_decode(unsigned k,const u8 *wire,unsigned n,bool commit)
{
 int rc;
 if(k==0||k==3){
  struct s107_report r;
  rc=state107_parse(wire,n,CLIENT,cycle_ops[k],&r);
  if(rc==S107_NOT_OWNED)return -EBUSY;
  if(rc!=S107_OK&&rc!=S107_PEER_ERROR)return -EPROTO;
  if(commit){if(k==0)cycle_state=r;else cycle_refresh=r;}
  return rc==S107_OK?0:1;
 }
 if(k==1){
  struct cid1_report r;
  rc=cid1_parse(wire,n,CLIENT,cycle_ops[k],&r);
  if(rc==CID1_NOT_OWNED)return -EBUSY;
  if(rc!=CID1_OK&&rc!=CID1_PEER_ERROR)return -EPROTO;
  if(commit)cycle_address=r;
  return rc==CID1_OK?0:1;
 }
 if(k==2){
  struct d917_snapshot r;
  rc=d917_parse(wire,n,CLIENT,cycle_ops[k],&r);
  if(rc==-1)return -EBUSY;
  if(rc!=0&&rc!=1)return -EPROTO;
  if(commit)cycle_dynamic=r;
  return rc;
 }
 return -EINVAL;
}
static void finish_cid1_query(struct command124 *cmd, int parsed,
                              const struct cid1_report *address)
{
 bool decoded = parsed == CID1_OK && address->header_ok && !address->cause;

 cmd->valid = decoded && address->count == 1 && address->actual_cid_known &&
              address->actual_cid == 1;
 if (parsed == CID1_PEER_ERROR)
  cmd->result = -EREMOTEIO;
 else
  /* An empty, correlated reply completes the query without an address. */
  cmd->result = cmd->valid || (decoded && !address->count) ? 0 : -EPROTO;
}
static bool evidence_cid1_active(const struct s107_report *r)
{
 unsigned i,seen=0;bool active=false;
 if(r->cause)return false;
 for(i=0;i<r->count && i<S107_MAX_ROWS;i++)if(r->rows[i].cid==1){seen++;active=r->rows[i].state==1;}
 return seen==1 && active;
}
int b535_lte_v42_get_evidence(struct b535_lte_evidence *out,u64 max_age_ns)
{
 struct b535_lte_evidence e={0};unsigned long flags;bool valid;u64 oldest;
 if(!out || !max_age_ns || max_age_ns>B535_LTE_EVIDENCE_TTL_NS)return -EINVAL;
 spin_lock_irqsave(&owner_lock,flags);
 e.version=B535_LTE_EVIDENCE_VERSION;e.size=sizeof(e);e.epoch=evidence_epoch;
 e.now_ns=ktime_get_ns();e.ttl_ns=max_age_ns;
 e.state_generation=state_generation;e.address_generation=address_generation;
 e.dynamic_generation=dynamic_generation;e.refresh_generation=refresh_generation;
 e.state_ns=state_ns;e.address_ns=address_ns;e.dynamic_ns=dynamic_ns;e.refresh_ns=refresh_ns;
 e.owned=owned;e.blocked=blocked;e.ownership_fault=ownership_fault;e.pending=armed || pending!=NULL || cycle_busy;
 e.readonly_refresh_inflight=readonly_cycle_pending();
 e.transport_error=transport_error;e.modem=0;e.cid=dynamic_snapshot.cid;
 e.rab=dynamic_snapshot.rab;e.dynamic_flags=dynamic_snapshot.flags;e.dynamic_type=dynamic_snapshot.type;
 e.state_active=evidence_cid1_active(&committed_state);
 e.refresh_active=evidence_cid1_active(&refresh_report);
 if(committed_address.count==1){
  e.address_type=committed_address.rows[0].pdp_type;
  memcpy(e.ipv4,committed_address.rows[0].ipv4,4);
 }
 e.address_match=!memcmp(e.ipv4,dynamic_snapshot.ipv4,4);
 oldest=state_ns;
 valid=e.epoch && owned && !blocked && !ownership_fault && !committed_invalidated && !transport_error &&
  (!e.pending || (e.readonly_refresh_inflight && cache_prior_allowed && cache_epoch==evidence_epoch)) &&
  ((e.readonly_refresh_inflight && cache_prior_allowed && cache_epoch==evidence_epoch) ||
   (cycle_selected && cycle_ready &&
    cycle_cmd[0].received && cycle_cmd[0].valid && !cycle_cmd[0].timed_out &&
    cycle_cmd[1].received && cycle_cmd[1].valid && !cycle_cmd[1].timed_out &&
    cycle_cmd[2].received && cycle_cmd[2].valid && !cycle_cmd[2].timed_out &&
    cycle_cmd[3].received && cycle_cmd[3].valid && !cycle_cmd[3].timed_out) ||
   (!cycle_selected && statecmd.received && statecmd.valid && !statecmd.timed_out &&
    cid1cmd.received && cid1cmd.valid && !cid1cmd.timed_out &&
    dynamiccmd.received && dynamiccmd.valid && !dynamiccmd.timed_out &&
    refreshcmd.received && refreshcmd.valid && !refreshcmd.timed_out)) &&
  e.state_active && e.refresh_active && state_generation &&
  address_generation>state_generation && dynamic_generation>state_generation &&
  refresh_generation>address_generation && refresh_generation>dynamic_generation &&
  committed_address.header_ok && committed_address.actual_cid_known && committed_address.actual_cid==1 &&
  committed_address.count==1 && committed_address.rows[0].cid==1 && committed_address.rows[0].ipv4_nonzero &&
  (e.address_type==1 || e.address_type==3) &&
  !dynamic_snapshot.cause && dynamic_snapshot.count==1 && dynamic_snapshot.found &&
  dynamic_snapshot.cid==1 && dynamic_snapshot.bearer_valid && !dynamic_snapshot.conflict &&
  (dynamic_snapshot.type==1 || dynamic_snapshot.type==3) && e.address_match &&
  (e.ipv4[0] || e.ipv4[1] || e.ipv4[2] || e.ipv4[3]) &&
  oldest && e.now_ns>=oldest && e.now_ns-oldest<=max_age_ns;
 e.ready=valid;
 *out=e;
 spin_unlock_irqrestore(&owner_lock,flags);
 return valid?0:-EAGAIN;
}
static int query_set(const char *value,const struct kernel_param *kp)
{
 static const char *steps[]={"cycle_state","cycle_address","cycle_dynamic","cycle_refresh"};
 struct b535_lte_evidence e;unsigned long flags;unsigned i;int rc;
 if(!sysfs_streq(value,"refresh_evidence"))return query_once(value,kp,false);
 if(!mutex_trylock(&query_mutex))return -EBUSY;
 rc=b535_lte_v42_get_evidence(&e,B535_LTE_EVIDENCE_TTL_NS);
 spin_lock_irqsave(&owner_lock,flags);
 if(armed||pending||blocked||ownership_fault){rc=-EBUSY;goto reject;}
 if(allow_serial_tag_reuse && serial_reuse_fault){rc=-EIO;goto reject;}
 if(cycle_transaction_generation==~0ULL || commit_serial>~0ULL-4){rc=-EOVERFLOW;goto reject;}
 if(next_cycle_op>252){
  unsigned k;
  if(!allow_serial_tag_reuse){rc=-EOVERFLOW;goto reject;}
  /* Native AT uses op0 repeatedly. This opts into the same reliable serial
   * one-response-per-request contract, not wire nonce freshness. Actual
   * empty ICC preflight remains mandatory before each subsequent send. */
  if(!cycle_ready || cycle_busy || cycle_result || !cycle_successes ||
     committed_invalidated || transport_error){rc=-EIO;goto reject;}
  for(k=0;k<4;k++)if(!cycle_cmd[k].received||!cycle_cmd[k].valid||cycle_cmd[k].timed_out){rc=-EIO;goto reject;}
  next_cycle_op=117;serial_reuse_rounds++;
 }
 cycle_transaction_generation++;
 for(i=0;i<4;i++)cycle_ops[i]=next_cycle_op+i;
 cache_prior_allowed=!rc && e.epoch==evidence_epoch &&
  e.state_generation==state_generation && e.address_generation==address_generation &&
  e.dynamic_generation==dynamic_generation && e.refresh_generation==refresh_generation &&
  !committed_invalidated;
 cache_epoch=evidence_epoch;
 next_cycle_op+=4;if(cycle_attempts!=~0U)cycle_attempts++;cycle_busy=true;cycle_selected=true;cycle_ready=false;
 memset(cycle_cmd,0,sizeof(cycle_cmd));memset(cycle_gen,0,sizeof(cycle_gen));memset(cycle_ns,0,sizeof(cycle_ns));
 spin_unlock_irqrestore(&owner_lock,flags);
 for(i=0;i<4;i++){
  rc=query_once(steps[i],kp,true);if(rc)break;
 }
 spin_lock_irqsave(&owner_lock,flags);
 cycle_busy=false;
 cache_prior_allowed=false;
 if(!rc && !cycle_facts_valid())rc=-EPROTO;
 if(!rc){
  committed_state=cycle_state;committed_address=cycle_address;
  dynamic_snapshot=cycle_dynamic;refresh_report=cycle_refresh;
  state_generation=cycle_gen[0];address_generation=cycle_gen[1];
  dynamic_generation=cycle_gen[2];refresh_generation=cycle_gen[3];
  state_ns=cycle_ns[0];address_ns=cycle_ns[1];dynamic_ns=cycle_ns[2];refresh_ns=cycle_ns[3];
  cycle_ready=true;committed_invalidated=false;
 }else cache_invalidate();
 cycle_result=rc;
 spin_unlock_irqrestore(&owner_lock,flags);
 if(!rc){
  rc=b535_lte_v42_get_evidence(&e,B535_LTE_EVIDENCE_TTL_NS);
  spin_lock_irqsave(&owner_lock,flags);cycle_result=rc;
  if(!rc){if(cycle_successes!=~0U)cycle_successes++;}else cycle_ready=false;
  spin_unlock_irqrestore(&owner_lock,flags);
 }
 mutex_unlock(&query_mutex);return rc;
reject:
 cycle_result=rc;spin_unlock_irqrestore(&owner_lock,flags);mutex_unlock(&query_mutex);return rc;
}
static int actual_commit(unsigned stage,const u8 *record,unsigned reply_length){int parsed;pending_op=stage+7;pending=&cycle_cmd[stage];armed=true;
  unsigned k=pending_op-7;
  parsed=cycle_decode(k,record,reply_length,true);
  if(parsed<0){ownership_fault=true;return -EUCLEAN;}
  cache_observe(k,parsed);
  cycle_gen[k]=++commit_serial;cycle_ns[k]=ktime_get_ns();
  pending->valid=parsed==0;pending->result=parsed==1?-EREMOTEIO:0;
 return parsed;}
static unsigned calls,normal_calls;static int fail_stage,fail_type;
static bool used_ops[256];static bool cached_expected;static u64 priorgen,priortime;static unsigned char wire[348];
static unsigned make_reply(unsigned k,unsigned char*p)
{
 unsigned n=k==2?348:k==1?72:48;memset(p,0,348);
 d917_put(p+4,308);d917_put(p+12,65549);d917_put(p+16,n-20);d917_put(p+20,1);
 d917_put(p+24,k==2?0x917:k==1?0x913:0x912);d917_put(p+28,65549);p[34]=cycle_ops[k];d917_put(p+40,1);
 if(k==2){p[44]=127;p[48]=1;p[49]=5;p[164]=3;p[168]=10;p[171]=1;}
 else if(k==1){p[44]=1;p[48]=3;p[52]=10;p[55]=1;}
 else {p[44]=1;p[45]=1;}
 return n;
}
static int query_once(const char*name,const struct kernel_param*kp,bool inner)
{
 unsigned k,n;unsigned char request[64];int rc;struct b535_lte_evidence during;(void)kp;
 if(!inner){normal_calls++;return 42;}
 k=!strcmp(name,"cycle_state")?0:!strcmp(name,"cycle_address")?1:!strcmp(name,"cycle_dynamic")?2:3;
 assert(cycle_busy&&query_mutex&&cycle_selected&&!cycle_ready);
 if(cached_expected && !committed_invalidated && clock_ns-state_ns<=10000000000ULL){
  assert(!b535_lte_v42_get_evidence(&during,10000000000ULL)&&during.ready&&during.pending&&during.readonly_refresh_inflight);
  assert(during.state_generation==priorgen&&during.state_ns==priortime);
 }else assert(b535_lte_v42_get_evidence(&during,10000000000ULL)==-EAGAIN&&!during.ready);
 if(!allow_serial_tag_reuse){assert(!used_ops[cycle_ops[k]]);}used_ops[cycle_ops[k]]=1;calls++;
 rc=k==1?cid1_make_request(request,64,0,cycle_ops[k]):k==2?d917_request(request,64,0,cycle_ops[k]):state107_make_query(request,64,0,cycle_ops[k]);
 assert(rc==(k==1?64:k==2?36:32)&&request[30]==cycle_ops[k]);
 cycle_cmd[k].attempted=1;
 if(fail_stage==(int)k+1&&fail_type==2){cycle_cmd[k].timed_out=1;armed=true;pending=&cycle_cmd[k];pending_op=k+7;cache_invalidate();assert(b535_lte_v42_get_evidence(&during,10000000000ULL)==-EAGAIN);return -ETIMEDOUT;}
 n=make_reply(k,wire);
 if(fail_stage==(int)k+1&&fail_type==1)d917_put(wire+36,1);
 if(fail_stage==(int)k+1&&fail_type==3)wire[168]=11;
 if(fail_stage==(int)k+1&&fail_type==4)wire[45]=0;
 rc=cycle_decode(k,wire,n,false);assert(rc>=0);
 assert(cycle_gen[k]==0);clock_ns++;rc=actual_commit(k,wire,n);assert(rc>=0);

 if(fail_stage==(int)k+1){assert(b535_lte_v42_get_evidence(&during,10000000000ULL)==-EAGAIN&&!during.ready);}

 cycle_cmd[k].received=1;cycle_cmd[k].valid=rc==0;cycle_cmd[k].result=rc?-EREMOTEIO:0;
 armed=false;pending=NULL;pending_op=0;return cycle_cmd[k].result;
}

static void prior(void){cached_expected=true;priorgen=state_generation;priortime=state_ns;}
static void test_cid1_completion(void)
{
 unsigned char reply[CID1_FIXED_VOS] = {0};
 const unsigned sizes[] = {CID1_PREFIX, CID1_FIXED_VOS};
 struct b535_lte_evidence e;
 char status[64];
 unsigned i;
 int parsed;

 /* Give every other evidence stage a known good result. */
 assert(query_set("refresh_evidence", NULL) == 0);
 cycle_selected = false;
 statecmd.received = statecmd.valid = true;
 dynamiccmd.received = dynamiccmd.valid = true;
 refreshcmd.received = refreshcmd.valid = true;
 cid1cmd.received = cid1cmd.valid = true;
 assert(b535_lte_v42_get_evidence(&e, B535_LTE_EVIDENCE_TTL_NS) == 0);

 make_reply(1, reply);
 reply[34] = CID1_ADDR_OP;
 parsed = cid1_parse(reply, 72, 0, CID1_ADDR_OP, &committed_address);
 finish_cid1_query(&cid1cmd, parsed, &committed_address);
 assert(cid1cmd.result == 0 && cid1cmd.valid);
 for (i = 0; i < sizeof(sizes)/sizeof(sizes[0]); i++) {
  /* Keep stale bytes for the old row in the padded case. */
  d917_put(reply + 16, sizes[i] - 20);
  d917_put(reply + 36, 0);
  d917_put(reply + 40, 0);
  parsed = cid1_parse(reply, sizes[i], 0, CID1_ADDR_OP, &committed_address);
  assert(parsed == CID1_OK);
  finish_cid1_query(&cid1cmd, parsed, &committed_address);
  assert(cid1cmd.result == 0 && !cid1cmd.valid);
  assert(cid1_status_text(&committed_address, cid1cmd.valid, status, sizeof(status)) > 0);
  assert(strcmp(status, "present=0\n") == 0);
  assert(b535_lte_v42_get_evidence(&e, B535_LTE_EVIDENCE_TTL_NS) == -EAGAIN);
  assert(!e.ready && !e.ipv4[0] && !e.ipv4[1] && !e.ipv4[2] && !e.ipv4[3]);

  d917_put(reply + 36, 4);
  parsed = cid1_parse(reply, sizes[i], 0, CID1_ADDR_OP, &committed_address);
  assert(parsed == CID1_PEER_ERROR);
  finish_cid1_query(&cid1cmd, parsed, &committed_address);
  assert(cid1cmd.result == -EREMOTEIO && !cid1cmd.valid);
 }
}
int main(int argc,char **argv){struct b535_lte_evidence e;u64 gen,time;unsigned i;
if(argc==2 && !strcmp(argv[1],"cid1-completion")){test_cid1_completion();return 0;}
if(argc==2){
 allow_serial_tag_reuse=true;
 for(i=0;i<1024;i++){if(i)prior();assert(!query_set("refresh_evidence",NULL));}
 assert(cycle_transaction_generation==1024&&serial_reuse_rounds==30&&cycle_successes==1024);
 assert(next_cycle_op<=253&&!serial_reuse_fault);
 prior();
 if(!strcmp(argv[1],"serial-error")){fail_stage=2;fail_type=1;assert(query_set("refresh_evidence",NULL)==-EREMOTEIO);}
 else if(!strcmp(argv[1],"serial-timeout")){fail_stage=1;fail_type=2;assert(query_set("refresh_evidence",NULL)==-ETIMEDOUT);armed=false;pending=NULL;pending_op=0;}
 else {assert(!strcmp(argv[1],"serial-generation"));cycle_transaction_generation=~0ULL;assert(query_set("refresh_evidence",NULL)==-EOVERFLOW);return 0;}
 assert(serial_reuse_fault);fail_stage=0;gen=cycle_transaction_generation;
 assert(query_set("refresh_evidence",NULL)==-EIO&&cycle_transaction_generation==gen);
 return 0;
}
assert(query_set("sysmode",NULL)==42&&normal_calls==1);
assert(!query_set("refresh_evidence",NULL));assert(!b535_lte_v42_get_evidence(&e,10000000000ULL)&&e.version==2&&!e.pending&&!e.readonly_refresh_inflight);
prior();gen=state_generation;time=state_ns;assert(!query_set("refresh_evidence",NULL));assert(state_generation>gen&&state_ns>time);
/* Every proven negative invalidates old ready before stage callback unlock. */
for(i=1;i<=4;i++){
 prior();gen=state_generation;time=state_ns;fail_stage=i;fail_type=1;
 assert(query_set("refresh_evidence",NULL)==-EREMOTEIO);
 assert(state_generation==gen&&state_ns==time&&b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN);
 cached_expected=false;fail_stage=0;assert(!query_set("refresh_evidence",NULL));
}
/* Address/RAB disagreement invalidates immediately, complete new facts may
 * become ready only after a complete, internally consistent fresh bracket. */
prior();fail_stage=3;fail_type=3;gen=state_generation;
assert(query_set("refresh_evidence",NULL)==-EPROTO&&state_generation==gen);
cached_expected=false;fail_stage=0;assert(!query_set("refresh_evidence",NULL));
prior();fail_stage=4;fail_type=4;assert(query_set("refresh_evidence",NULL)==-EPROTO);
cached_expected=false;fail_stage=0;assert(!query_set("refresh_evidence",NULL));
/* Explicit cache-pending API: unchanged times, expiry, unexpected pending,
 * epoch mismatch, and stale transport all fail closed. */
prior();cycle_busy=true;cache_prior_allowed=true;cache_epoch=evidence_epoch;
assert(!b535_lte_v42_get_evidence(&e,10000000000ULL)&&e.pending&&e.readonly_refresh_inflight);
clock_ns=state_ns+10000000001ULL;assert(b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN&&!e.ready);
clock_ns=state_ns+1;pending=&statecmd;pending_op=3;armed=true;
assert(b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN&&!e.readonly_refresh_inflight);
armed=false;pending=NULL;pending_op=0;cache_epoch++;assert(b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN);cache_epoch=evidence_epoch;
transport_error=-EIO;assert(b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN);transport_error=0;cycle_busy=false;
/* Timeout invalidates and late receipts never restore old cache. */
prior();fail_stage=1;fail_type=2;assert(query_set("refresh_evidence",NULL)==-ETIMEDOUT);
assert(b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN);armed=false;pending=NULL;pending_op=0;
assert(b535_lte_v42_get_evidence(&e,10000000000ULL)==-EAGAIN);
cached_expected=false;fail_stage=0;assert(!query_set("refresh_evidence",NULL));
while(next_cycle_op<=252){prior();assert(!query_set("refresh_evidence",NULL));}
assert(cycle_attempts==34&&next_cycle_op==253&&query_set("refresh_evidence",NULL)==-EOVERFLOW);
assert(!statecmd.attempted&&!cid1cmd.attempted);return 0;}
