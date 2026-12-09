// SPDX-License-Identifier: GPL-2.0-only
/* Explicit read-only SysMode/EPS/PDP queries through the real ICC adapter.
 * Init does not send. PIN/CPIN stays refused. Transport calls go through icc_ops.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/spinlock.h>
#include <linux/completion.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/errno.h>
#include <linux/build_bug.h>
#include <linux/string.h>
#include "state107.h"
#include "unsolicited121.h"
#include "head920.h"
#include "head112.h"
#include "head60.h"
#include "lcacell-confirm.h"
#include "cid1addr.h"
#include "pending71-wire.h"
#include "ltev41_icc.h"
#include "dynamic917.h"
#include "b535_lte_evidence.h"
#include <linux/ktime.h>
#include <linux/seq_file.h>
#include <asm/unaligned.h>
#define REFRESH_OP 116U
#define DYNAMIC_OP 115U
#define CHAN 0x70000U
#define CAP 0x20000U
#define RXOFF 0x238138U
#define RSSI_RECORDS 64
#define CLIENT 0U
#define EPS_OP 112U
#define STATE_OP 113U
#define MAX_REPLY 172U
#define CID1_VOS CID1_MAX_VOS
static DEFINE_SPINLOCK(owner_lock);
static DEFINE_MUTEX(query_mutex);
static DECLARE_COMPLETION(done);
static void __iomem *fifo;
struct command124 {int result;bool attempted,received,valid,timed_out,late;};
static struct command124 syscmd={.result=-EAGAIN},epscmd={.result=-EAGAIN},statecmd={.result=-EAGAIN},cid1cmd={.result=-EAGAIN};
static struct command124 refreshcmd={.result=-EAGAIN};
static struct s107_report refresh_report, committed_state;
static struct cid1_report committed_address;
static u8 refresh_wire[S107_MAX_WIRE];
static u64 evidence_epoch, commit_serial;
static u64 state_generation,address_generation,refresh_generation;
static u64 state_ns,address_ns,dynamic_ns,refresh_ns;
static struct command124 dynamiccmd={.result=-EAGAIN};
static struct d917_snapshot dynamic_snapshot;
static unsigned long long dynamic_generation;
static u8 dynamic_wire[D917_MAX];
static struct command124 *pending;
static unsigned int pending_op;
/* Fresh per-stage op IDs; never wrap/reuse this module boot. */
static u16 next_cycle_op=117;
static u8 cycle_ops[4];
static struct command124 cycle_cmd[4];
static struct s107_report cycle_state,cycle_refresh;
static struct cid1_report cycle_address;
static struct d917_snapshot cycle_dynamic;
static u64 cycle_gen[4],cycle_ns[4];
static u8 cycle_wire[D917_MAX];
static bool cycle_selected,cycle_ready,cycle_busy;
static bool allow_serial_tag_reuse,serial_reuse_fault;
module_param(allow_serial_tag_reuse,bool,0400);
static u64 cycle_transaction_generation,serial_reuse_rounds;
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

static unsigned cycle_attempts,cycle_successes;
static int cycle_result=-EAGAIN;

static u8 frame[32+D917_MAX],reply_journal[3][172],cid1_wire[CID1_VOS],unsolicited_scratch[220];
static u8 rssi_journal[64][472];
static u8 dsflow_journal[H920_SLOTS][H920_WIRE];
static u8 h112_journal[H112_SLOTS][H112_WIRE];
static unsigned int rssi_next,rssi_records;
static unsigned long long rssi_total,rssi_overwritten;
static unsigned int dsflow_next,dsflow_records,peek_copy;
static unsigned long long dsflow_total,dsflow_overwritten;
static unsigned int h112_next,h112_records;
static unsigned long long h112_total,h112_overwritten;
static struct h920_report dsflow_last;
static struct h112_report h112_last;
static bool h112_known;
/* Diagnostics: monotonic ns of last accepted/rejected exact-header h112. */
static u64 h112_last_ns,h112_reject_ns;
static unsigned long long h112_rejected;
static u64 h60_short_copy, h60_decode_rejected;
static u64 receive_budget_hits, receive_retries;
static struct h60_report h60_last;
static struct h60_sample {
 u64 time_ns;
 unsigned int active_flags;
 bool values_binary;
} h60_journal[H112_SLOTS];
static struct h112_cache h60_cache;
static bool h60_known;
static u64 h60_last_ns;
module_param(h60_known,bool,0444);
module_param_named(h60_records,h60_cache.records,uint,0444);
module_param_named(h60_total,h60_cache.total,ullong,0444);
module_param_named(h60_overwritten,h60_cache.overwritten,ullong,0444);
static struct s107_report report;
static struct cid1_report cid1_report;
/* Protected by owner_lock. Publish only after the ICC read matches the peek. */
static struct cid1_report pending_address;
static struct s107_report pending_state;
static struct u121_status unsolicited_status;
static struct u121_event unsolicited_event;
static unsigned int unsolicited_records,unsolicited_kind,unsolicited_source;
static bool owned,armed,blocked,ownership_fault;
static int result=-EAGAIN,transport_error,send_result,read_result,pin_result=-EOPNOTSUPP,pin_framing_closed;
static unsigned int reply_length,peer_cause,context_count,active_count,tail_bytes,semantic_bytes;
static unsigned int head_channel,head_length,head_sender,head_receiver,head_msgid,head_event;
static unsigned int signal_count,signal_rat,csq_raw,modem_return,rat,submode;
static unsigned int ps_reg_state,access_tech,reg_option_flags;
static bool lte_signal_valid,ps_registered,eps_registered;
static int rssi_raw,rsrp_raw,rsrq_raw,sinr_raw;
#define CMD_PARAMS(prefix,v) \
 module_param_named(prefix##_result,v.result,int,0444); \
 module_param_named(prefix##_attempted,v.attempted,bool,0444); \
 module_param_named(prefix##_received,v.received,bool,0444); \
 module_param_named(prefix##_valid,v.valid,bool,0444); \
 module_param_named(prefix##_timed_out,v.timed_out,bool,0444); \
 module_param_named(prefix##_late,v.late,bool,0444)
CMD_PARAMS(sysmode,syscmd);CMD_PARAMS(eps,epscmd);CMD_PARAMS(state,statecmd);CMD_PARAMS(cid1,cid1cmd);
module_param(pending_op,uint,0444);module_param(owned,bool,0444);module_param(armed,bool,0444);
module_param(blocked,bool,0444);module_param(ownership_fault,bool,0444);
module_param(result,int,0444);module_param(transport_error,int,0444);
module_param(pin_result,int,0444);module_param(pin_framing_closed,int,0444);
module_param(send_result,int,0444);module_param(read_result,int,0444);
module_param(tail_bytes,uint,0444);module_param(semantic_bytes,uint,0444);
module_param(reply_length,uint,0444);module_param(peer_cause,uint,0444);
module_param(context_count,uint,0444);module_param(active_count,uint,0444);
module_param(head_channel,uint,0444);module_param(head_length,uint,0444);
module_param(head_sender,uint,0444);module_param(head_receiver,uint,0444);
module_param(head_msgid,uint,0444);module_param(head_event,uint,0444);
module_param(rssi_records,uint,0444);module_param(rssi_total,ullong,0444);
module_param(rssi_overwritten,ullong,0444);
module_param(dsflow_records,uint,0444);module_param(dsflow_total,ullong,0444);
module_param(dsflow_overwritten,ullong,0444);
module_param_named(dsflow_module,dsflow_last.module_id,uint,0444);
module_param_named(dsflow_client,dsflow_last.client_id,ushort,0444);
module_param_named(dsflow_op,dsflow_last.op_id,byte,0444);
module_param_named(dsflow_call,dsflow_last.call_id,byte,0444);
module_param_named(dsflow_send_rate,dsflow_last.send_rate,uint,0444);
module_param_named(dsflow_recv_rate,dsflow_last.recv_rate,uint,0444);
module_param_named(dsflow_qos_send,dsflow_last.qos_send,uint,0444);
module_param_named(dsflow_qos_recv,dsflow_last.qos_recv,uint,0444);
module_param_named(dsflow_link_time,dsflow_last.link_time,uint,0444);
module_param_named(dsflow_send_lo,dsflow_last.send_lo,uint,0444);
module_param_named(dsflow_send_hi,dsflow_last.send_hi,uint,0444);
module_param_named(dsflow_recv_lo,dsflow_last.recv_lo,uint,0444);
module_param_named(dsflow_recv_hi,dsflow_last.recv_hi,uint,0444);
module_param(h112_records,uint,0444);module_param(h112_total,ullong,0444);
module_param(h112_overwritten,ullong,0444);
module_param(h112_known,bool,0444);
module_param_named(h112_cpu_tx,h112_last.cpu_tx,uint,0444);
module_param_named(h112_cpu_rx,h112_last.cpu_rx,uint,0444);
module_param_named(h112_client,h112_last.client_id,ushort,0444);
module_param_named(h112_op,h112_last.op_id,byte,0444);
module_param_named(h112_qam,h112_last.qam,byte,0444);
module_param_named(h112_ul_freq,h112_last.ul_freq,uint,0444);
module_param_named(h112_dl_freq,h112_last.dl_freq,uint,0444);
module_param_named(h112_ul_bw,h112_last.ul_bw,ushort,0444);
module_param_named(h112_dl_bw,h112_last.dl_bw,ushort,0444);
module_param_named(h112_camped,h112_last.camped,byte,0444);
module_param_named(h112_state,h112_last.state,byte,0444);
module_param_named(h112_band,h112_last.band,byte,0444);
module_param_named(h112_mimo,h112_last.mimo,byte,0444);
module_param_named(h112_scell_num,h112_last.scell_num,uint,0444);
module_param(signal_count,uint,0444);
module_param(signal_rat,uint,0444);module_param(csq_raw,uint,0444);
module_param(lte_signal_valid,bool,0444);module_param(rssi_raw,int,0444);
module_param(rsrp_raw,int,0444);module_param(rsrq_raw,int,0444);module_param(sinr_raw,int,0444);
module_param(modem_return,uint,0444);module_param(rat,uint,0444);module_param(submode,uint,0444);
module_param(ps_reg_state,uint,0444);module_param(access_tech,uint,0444);
module_param(reg_option_flags,uint,0444);module_param(ps_registered,bool,0444);module_param(eps_registered,bool,0444);
#include "session75-wire.h"
#include "rssi112.h"
/* Header and a bounded, recognized state reply/RSSI snapshot only. No shared
 * writes/cursor changes. Outer ICC header is32B; VOS begins at frame+32. */
static int peek(u32 *h)
{
 u32 r,w,size,magic,available,i,total,copy=56;
 memset(frame,0,sizeof(frame));peek_copy=0;
 magic=readl(fifo);size=readl(fifo+4);w=readl(fifo+8);r=readl(fifo+12);
 if((magic!=0xabcd8765 && magic!=0x87651234) || size!=CAP || r>=CAP || w>=CAP)return -EPROTO;
 available=(w+CAP-r)%CAP;if(!available)return 0;if(available<32)return -EAGAIN;
 rmb();for(i=0;i<32;i++)frame[i]=readb(fifo+20+(r+i)%CAP);
 head_channel=pending71_u32(frame);head_length=pending71_u32(frame+4);
 head_sender=head_receiver=head_msgid=head_event=0;
 if(head_channel!=CHAN || head_length>CAP-32)return -EPROTO;
 total=head_length+32;if(total>available)return -EAGAIN;
 if(head_length<24)return -EBUSY;
 for(i=32;i<56;i++)frame[i]=readb(fifo+20+(r+i)%CAP);
 memset(h,0,72);memcpy(h,frame,56);
 head_sender=h[9];head_receiver=h[11];head_msgid=h[13];
 if(pending71_is_rssi(h))copy=504;
 else if(h[11]==65541 && h[13]==100 && h[1]==220 && h[12]==200)copy=252;
 else if(h[9]==157 && h[11]==65549 && h[13]==0x1002 && h[1]>=50 && h[1]<=64)copy=total;
 else if(h[9]==157 && h[11]==65549 && h[13]==0x1089 && h[1]>=37 && h[1]<=88)copy=total;
 else if(h[9]==209 && h[11]==65554 && h[13]==0x2005 && h[1]==32 && h[12]==12)copy=64;
 else if(h[9]==157 && h[11]==65549 && h[13]==0x106a && h[1]==92 && h[12]==72)copy=124;
 else if(h[9]==308 && h[11]==65549 && h[13]==1 && head_length>=44 && head_length<=D917_MAX)copy=total;
 else if(h[1]==H920_WIRE && h[8]==0 && h[9]==152 && h[10]==0 && h[11]==65549 && h[12]==56 && h[13]==1)copy=total;
 else if(h[1]==H112_WIRE && h[8]==H112_CPU && h[9]==H112_SENDER && h[10]==H112_CPU && h[11]==H112_RECEIVER && h[12]==H112_DECLARED && h[13]==H112_MSG)copy=total;
 else if(h[1]==H60_WIRE && h[8]==H60_CPU && h[9]==H60_SENDER && h[10]==H60_CPU && h[11]==H60_RECEIVER && h[12]==H60_DECLARED && h[13]==H60_MSG)copy=total;
 if(copy>total || copy>sizeof(frame))return -EMSGSIZE;
 for(i=56;i<copy;i++)frame[i]=readb(fifo+20+(r+i)%CAP);
 peek_copy=copy;
 rmb();
 if(r!=readl(fifo+12) || w!=readl(fifo+8) || size!=readl(fifo+4) || magic!=readl(fifo))return -EAGAIN;
 if(copy>=72 && h[9]==157 && h[11]==65549 && h[13]==0x106a && h[1]==92)memcpy(h+14,frame+56,16);
 if(copy>=60 && h[9]==308 && h[11]==65549 && h[13]==1)head_event=pending71_u32(frame+56);
 if(copy>=32+H920_WIRE && h[1]==H920_WIRE && h[9]==152 && h[13]==1)head_event=pending71_u32(frame+56);
 return 1;
}
/* owner_lock held. Classification AND complete bounded parser run before the
 * only commit API. Unknown, unarmed and malformed frames never reach read. */
/* Called under owner_lock, parsed first from peek and again from owned read. */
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
static int consume(void);
static int consume_pending(u32 *h);
static int receive(u32 channel,u32 length,void *ctx);
#include "xact.inc"
static int consume(void)
{
 u32 h[18];int p,parsed=0;u8 *record;
 if(ownership_fault)return -EUCLEAN;
 p=peek(h);if(p<=0)return p;
 if(pending71_is_rssi(h)) {
  if(!rssi112_valid(frame+32))return -EPROTO;
  record=rssi_journal[rssi_next];read_result=icc_ops->read(CHAN,record,472);
  if(read_result!=472)return -EIO;
  if(memcmp(record,frame+32,472)){ownership_fault=true;return -EUCLEAN;}
  if(rssi_records<RSSI_RECORDS)rssi_records++;else if(rssi_overwritten!=~0ULL)rssi_overwritten++;
  if(rssi_total!=~0ULL)rssi_total++;
  rssi_next=(rssi_next+1)%RSSI_RECORDS;
  signal_count=record[44];signal_rat=record[45];csq_raw=record[56];
  lte_signal_valid=signal_rat==2 && signal_count>0;
  if(lte_signal_valid){rssi_raw=pending71_s16(record+60);rsrp_raw=pending71_s16(record+64);rsrq_raw=pending71_s16(record+66);sinr_raw=pending71_s32(record+68);}
  return 1; /* Service telemetry is never a command completion or modem ACK. */
 }
 /* Dispatch only3 exact native unsolicited routes. Length guards in decoder
  * precede all fields beyond the24B prefix; peek above snapshots every byte
  * of supported shapes. No unknown id is offered to a generic drop handler. */
 if((h[11]==65541 && h[13]==100) || (h[9]==157 && h[11]==65549 && (h[13]==0x1002 || h[13]==0x1089))) {
  parsed=unsolicited121_decode(frame+32,h[1],&unsolicited_event);
  if(parsed!=U121_OK){memzero_explicit(frame,sizeof(frame));return parsed==U121_MALFORMED?-EPROTO:-EBUSY;}
  /* Source-backed read-only normalized status only: do not copy raw SIM
   * identity/PLMN bytes into a journal. Input/commit comparison uses a single
   * private transient buffer, cleared before returning on every read path. */
  if(h[1]>sizeof(unsolicited_scratch)){memzero_explicit(frame,sizeof(frame));return -EMSGSIZE;}
  record=unsolicited_scratch;read_result=icc_ops->read(CHAN,record,h[1]);
  if(read_result!=(int)h[1]){memzero_explicit(record,220);memzero_explicit(frame,sizeof(frame));return -EIO;}
  if(memcmp(record,frame+32,h[1])){memzero_explicit(record,220);memzero_explicit(frame,sizeof(frame));ownership_fault=true;return -EUCLEAN;}
  p=unsolicited121_apply(&unsolicited_status,&unsolicited_event);memzero_explicit(record,220);memzero_explicit(frame,sizeof(frame));
  if(p!=U121_OK){ownership_fault=true;return -EUCLEAN;}
  if(unsolicited_records!=~0U)unsolicited_records++;
  unsolicited_kind=unsolicited_event.kind;unsolicited_source=unsolicited_event.sender;
  return 1; /* Known telemetry cannot complete or disarm a pending query. */
 }
 /* ^DSFLOWRPT indication. Adopt only the exact 76-byte source layout, and
  * only after icc read matches the peek. A full journal overwrites the oldest
  * slot after the new record is stored; the head itself is never discarded. */
 if(h[1]==H920_WIRE && h[9]==152 && h[11]==65549 && h[13]==1 && head_event==H920_EVENT && peek_copy>=32+H920_WIRE) {
  struct h920_report flow;
  parsed=head920_decode(frame+32,h[1],&flow);
  if(parsed!=H920_OK){memzero_explicit(frame,sizeof(frame));return -EBUSY;}
  record=dsflow_journal[dsflow_next];read_result=icc_ops->read(CHAN,record,H920_WIRE);
  if(read_result!=(int)H920_WIRE){memzero_explicit(frame,sizeof(frame));return -EIO;}
  if(memcmp(record,frame+32,H920_WIRE)){memzero_explicit(frame,sizeof(frame));ownership_fault=true;return -EUCLEAN;}
  if(head920_decode(record,H920_WIRE,&flow)!=H920_OK){memzero_explicit(frame,sizeof(frame));ownership_fault=true;return -EUCLEAN;}
  if(dsflow_records<H920_SLOTS)dsflow_records++;else if(dsflow_overwritten!=~0ULL)dsflow_overwritten++;
  if(dsflow_total!=~0ULL)dsflow_total++;
  dsflow_next=(dsflow_next+1)%H920_SLOTS;dsflow_last=flow;
  memzero_explicit(frame,sizeof(frame));
  return 1;
 }
 /* ID_MSG_L4A_LWCLASH_IND. Exact 112-byte newer indication, captured CPU pair
  * only. Eight slots. A later accepted record overwrites the oldest after
  * the read matches the peek. The head is consumed. camped/state/band stay
  * raw telemetry and do not complete a query or set EPS/PS registration. */
 if(h[1]==H112_WIRE && h[9]==H112_SENDER && h[11]==H112_RECEIVER && h[13]==H112_MSG && peek_copy>=32+H112_WIRE) {
  struct h112_report radio;
  struct h112_cache cache;
  int accounted;
  parsed=head112_decode(frame+32,h[1],&radio);
  if(parsed!=H112_OK){
   /* Header matched but body refused (e.g. scell_num>4). Count it; the
    * head stays unconsumed exactly as before. */
   if(h112_rejected!=~0ULL)h112_rejected++;
   h112_reject_ns=ktime_get_ns();
   memzero_explicit(frame,sizeof(frame));return -EBUSY;
  }
  record=h112_journal[h112_next];read_result=icc_ops->read(CHAN,record,H112_WIRE);
  if(read_result!=(int)H112_WIRE){memzero_explicit(frame,sizeof(frame));return -EIO;}
  if(memcmp(record,frame+32,H112_WIRE)){memzero_explicit(frame,sizeof(frame));ownership_fault=true;return -EUCLEAN;}
  if(head112_decode(record,H112_WIRE,&radio)!=H112_OK){memzero_explicit(frame,sizeof(frame));ownership_fault=true;return -EUCLEAN;}
  cache.records=h112_records;cache.next=h112_next;cache.total=h112_total;cache.overwritten=h112_overwritten;
  accounted=h112_cache_account(&cache);
  if(accounted!=H112_CACHED && accounted!=H112_OVERWROTE){memzero_explicit(frame,sizeof(frame));ownership_fault=true;return -EUCLEAN;}
  h112_records=cache.records;h112_next=cache.next;h112_total=cache.total;h112_overwritten=cache.overwritten;
  h112_last=radio;h112_known=true;h112_last_ns=ktime_get_ns();
  memzero_explicit(frame,sizeof(frame));
  return 1;
 }
 /* LCACELL unsolicited telemetry: commit only a validated exact read.
  * Reuse HEAD112 bounded cache accounting; retain latest typed report. */
 if(h[1]==H60_WIRE && h[9]==H60_SENDER && h[11]==H60_RECEIVER && h[13]==H60_MSG) {
  struct h60_report ca;
  u8 actual[H60_WIRE];
  int rc=-EBUSY;
  unsigned slot=h60_cache.next;
  memset(actual,0,sizeof(actual));memset(&ca,0,sizeof(ca));
  if (peek_copy < 32 + H60_WIRE) {
   if (h60_short_copy != U64_MAX) h60_short_copy++;
   goto ca_out;
  }
  if (head60_decode(frame+32,h[1],&ca)!=H112_OK) {
   if (h60_decode_rejected != U64_MAX) h60_decode_rejected++;
   goto ca_out;
  }
  read_result=icc_ops->read(CHAN,actual,H60_WIRE);
  if(read_result!=(int)H60_WIRE){ownership_fault=true;rc=-EIO;goto ca_out;}
  if(memcmp(actual,frame+32,H60_WIRE)){ownership_fault=true;rc=-EUCLEAN;goto ca_out;}
  if(h112_cache_account(&h60_cache)<0){ownership_fault=true;rc=-EUCLEAN;goto ca_out;}
  {
   struct h60_sample *sample = &h60_journal[slot];
   unsigned int i;

   sample->time_ns = ktime_get_ns();
   sample->active_flags = 0;
   sample->values_binary = ca.values_binary;
   for (i = 0; i < ARRAY_SIZE(ca.cell); i++)
    sample->active_flags += ca.cell[i].actived == 1;
   h60_last_ns = sample->time_ns;
  }
  h60_last = ca;
  h60_known = true;
  rc = 1;
ca_out:
  memzero_explicit(actual,sizeof(actual));memzero_explicit(&ca,sizeof(ca));
  memzero_explicit(frame,sizeof(frame));return rc;
 }
 p=consume_pending(h);
 /* v45: a frame that is neither known telemetry nor the pending reply is
  * consumed into the bounded raw log instead of wedging the FIFO head. */
 return p==-EBUSY?raw_consume(h):p;
}
static int consume_pending(u32 *h)
{
 int parsed=0;u8 *record;
 if(!armed || !pending || pending->received)return -EBUSY;
 if(pending_op==1) {
  if(h[1]!=32 || h[9]!=209 || h[11]!=65554 || h[12]!=12 || h[13]!=0x2005)return -EBUSY;
 } else if(pending_op==2) {
  if(!session75_is_eps_prefix(h,CLIENT,EPS_OP))return -EBUSY;
 } else if(pending_op==3) {
  if(h[9]!=308 || h[11]!=65549 || h[13]!=1 || h[1]<44 || h[1]>MAX_REPLY)return -EBUSY;
  parsed=state107_parse(frame+32,h[1],CLIENT,STATE_OP,&pending_state);
  if(parsed!=S107_OK && parsed!=S107_PEER_ERROR)return parsed==S107_MALFORMED?-EPROTO:-EBUSY;
 } else if(pending_op==4) {
  if(h[9]!=308 || h[11]!=65549 || h[13]!=1 || h[1]<44 || h[1]>CID1_VOS)return -EBUSY;
  parsed=cid1_parse(frame+32,h[1],CLIENT,CID1_ADDR_OP,&pending_address);
  if(parsed!=CID1_OK && parsed!=CID1_PEER_ERROR)return parsed==CID1_MALFORMED?-EPROTO:-EBUSY;
 } else if(pending_op==6) {
  struct s107_report candidate;
  if(h[9]!=308 || h[11]!=65549 || h[13]!=1 || h[1]<44 || h[1]>S107_MAX_WIRE || peek_copy<32+h[1])return -EBUSY;
  parsed=state107_parse(frame+32,h[1],CLIENT,REFRESH_OP,&candidate);
  if(parsed!=S107_OK && parsed!=S107_PEER_ERROR)return parsed==S107_NOT_OWNED?-EBUSY:-EPROTO;
 } else if(pending_op==5) {
  if(h[9]!=308 || h[11]!=65549 || h[13]!=1 || h[1]<44 || h[1]>D917_MAX || peek_copy<32+h[1])return -EBUSY;
  /* Decode again after the matching read before committing any snapshot. */
  { struct d917_snapshot candidate;
    parsed=d917_parse(frame+32,h[1],CLIENT,DYNAMIC_OP,&candidate);
  }
  if(parsed!=0 && parsed!=1)return parsed==-2?-EPROTO:-EBUSY;
 } else if(pending_op>=7 && pending_op<=10){
  unsigned k=pending_op-7,cap=k==2?D917_MAX:k==1?CID1_VOS:S107_MAX_WIRE;
  if(h[9]!=308||h[11]!=65549||h[13]!=1||h[1]<44||h[1]>cap||peek_copy<32+h[1])return -EBUSY;
  parsed=cycle_decode(k,frame+32,h[1],false);if(parsed<0)return parsed;
 } else return -EUCLEAN;
 record=(pending_op>=7)?cycle_wire:(pending_op==6)?refresh_wire:(pending_op==5)?dynamic_wire:(pending_op==4)?cid1_wire:reply_journal[pending_op-1];read_result=icc_ops->read(CHAN,record,h[1]);
 if(read_result!=(int)h[1])return -EIO;
 reply_length=h[1];
 if(memcmp(record,frame+32,reply_length)){ownership_fault=true;return -EUCLEAN;}
 if(pending_op==3)report=pending_state;
 if(pending_op==4)cid1_report=pending_address;
 if(pending_op==1){modem_return=pending71_u32(record+24);rat=record[28];submode=record[29];pending->valid=!modem_return;pending->result=modem_return?-EREMOTEIO:0;}
 else if(pending_op==2){reg_option_flags=pending71_u32(record+32);ps_reg_state=record[37];access_tech=record[38];ps_registered=ps_reg_state==1 || ps_reg_state==5;eps_registered=ps_registered && access_tech==7;pending->valid=true;pending->result=0;}
 else if(pending_op==3){tail_bytes=report.tail_bytes;semantic_bytes=report.semantic_bytes;peer_cause=report.cause;context_count=report.count;active_count=report.active_count;pending->valid=parsed==S107_OK;pending->result=parsed==S107_PEER_ERROR?-EREMOTEIO:0;}
 else if(pending_op==5){
  struct d917_snapshot committed;
  parsed=d917_parse(record,reply_length,CLIENT,DYNAMIC_OP,&committed);
  if(parsed!=0 && parsed!=1){ownership_fault=true;return -EUCLEAN;}
  dynamic_snapshot=committed;
  pending->valid=parsed==0;pending->result=parsed==1?-EREMOTEIO:0;
 }
 else if(pending_op==6){
  struct s107_report committed;
  parsed=state107_parse(record,reply_length,CLIENT,REFRESH_OP,&committed);
  if(parsed!=S107_OK && parsed!=S107_PEER_ERROR){ownership_fault=true;return -EUCLEAN;}
  refresh_report=committed;
  pending->valid=parsed==S107_OK;pending->result=parsed==S107_PEER_ERROR?-EREMOTEIO:0;
 }
 else if(pending_op>=7){
  unsigned k=pending_op-7;
  parsed=cycle_decode(k,record,reply_length,true);
  if(parsed<0){ownership_fault=true;return -EUCLEAN;}
  cache_observe(k,parsed);
  cycle_gen[k]=++commit_serial;cycle_ns[k]=ktime_get_ns();
  pending->valid=parsed==0;pending->result=parsed==1?-EREMOTEIO:0;
 }
 else finish_cid1_query(pending, parsed, &cid1_report);
 /* Commit evidence only after exact owned read comparison and decode. */
 if(pending_op==3){committed_state=report;state_generation=++commit_serial;state_ns=ktime_get_ns();}
 else if(pending_op==4){committed_address=cid1_report;address_generation=++commit_serial;address_ns=ktime_get_ns();}
 else if(pending_op==5){dynamic_generation=++commit_serial;dynamic_ns=ktime_get_ns();}
 else if(pending_op==6){refresh_generation=++commit_serial;refresh_ns=ktime_get_ns();}
 pending->received=true;pending->late=pending->timed_out;result=pending->result;
 armed=false;pending_op=0;pending=NULL;complete(&done);return 1;
}
static int receive(u32 channel,u32 length,void *ctx)
{
 unsigned long flags;int p;(void)length;(void)ctx;
 spin_lock_irqsave(&owner_lock,flags);
 /* v47: drain the whole backlog; one frame per callback let a big reply
  * leave later frames stranded until the next callback. */
 if (channel != CHAN) {
  p = -EPROTO;
 } else {
  int i;
  for (i = 0; i < 64; i++) {
   p = consume();
   if (p != 1)
    break;
  }
  if (i == 64 && receive_budget_hits != U64_MAX)
   receive_budget_hits++;
  if (p == -EAGAIN && receive_retries != U64_MAX)
   receive_retries++;
 }
 if(p<0 && p!=-EAGAIN){serial_reuse_fault=true;if(cycle_busy)cache_invalidate();blocked=true;transport_error=p;if(armed && pending){result=pending->result=p;complete(&done);}}
 spin_unlock_irqrestore(&owner_lock,flags);return 0;
}
/* owner_lock held. Leave transient queue conditions retryable. */
static int drain_before_query(void)
{
 unsigned int i;

 if (blocked)
  return transport_error < 0 ? transport_error : -EBUSY;
 for (i = 0; i < 512; i++) {
  int rc = consume();
  if (rc == 1)
   continue;
  if (rc < 0 && rc != -EAGAIN) {
   blocked = true;
   transport_error = rc;
  }
  return rc;
 }
 return -EAGAIN;
}
static int query_once(const char *value,const struct kernel_param *kp,bool cycle_inner)
{
 u32 h[18],sysreq[6]={0,65554,0,209,4,0x1005};u8 request[64];
 struct command124 *cmd;unsigned op,n;int p,reg;unsigned long flags;(void)kp;
 if(sysfs_streq(value,"pin")||sysfs_streq(value,"cpin")){pin_result=-EOPNOTSUPP;pin_framing_closed=0;result=-EOPNOTSUPP;return -EOPNOTSUPP;}
 if(cycle_inner && sysfs_streq(value,"cycle_state")){op=7;cmd=&cycle_cmd[0];}
 else if(cycle_inner && sysfs_streq(value,"cycle_address")){op=8;cmd=&cycle_cmd[1];}
 else if(cycle_inner && sysfs_streq(value,"cycle_dynamic")){op=9;cmd=&cycle_cmd[2];}
 else if(cycle_inner && sysfs_streq(value,"cycle_refresh")){op=10;cmd=&cycle_cmd[3];}
 else if(sysfs_streq(value,"sysmode")){op=1;cmd=&syscmd;}
 else if(sysfs_streq(value,"eps")){op=2;cmd=&epscmd;}
 else if(sysfs_streq(value,"state")){op=3;cmd=&statecmd;}
 else if(sysfs_streq(value,"cid1")){op=4;cmd=&cid1cmd;}
 else if(sysfs_streq(value,"dynamic")){op=5;cmd=&dynamiccmd;}
 else if(sysfs_streq(value,"state_refresh")){op=6;cmd=&refreshcmd;}else return -EINVAL;
 if(!cycle_inner && !mutex_trylock(&query_mutex))return -EBUSY;
 spin_lock_irqsave(&owner_lock,flags);
 if(armed || blocked){spin_unlock_irqrestore(&owner_lock,flags);p=-EBUSY;goto unlock;}
 if(cmd->attempted){spin_unlock_irqrestore(&owner_lock,flags);p=-EALREADY;goto unlock;}
 spin_unlock_irqrestore(&owner_lock,flags);
 BUILD_BUG_ON(sizeof(struct mem_ctrl124)!=24);BUILD_BUG_ON(offsetof(struct mem_ctrl124,dv)!=12);BUILD_BUG_ON(RXOFF+20+CAP>0x380000);
 if(!icc_ops||!icc_ops->providers_ready||!icc_ops->send||!icc_ops->read||!icc_ops->event_register||!icc_ops->mem){p=-ENODEV;goto finish;}
 if(!of_machine_is_compatible("huawei,b535-232a")||!icc_ops->providers_ready()||!icc_ops->mem->dv||icc_ops->mem->dp!=(void *)0xa6180000||icc_ops->mem->ds!=0x380000){p=-ENODEV;goto finish;}
 fifo=(void __iomem *)icc_ops->mem->dv+RXOFF;
 spin_lock_irqsave(&owner_lock,flags);p=peek(h);
 if(p>0 && !pending71_is_rssi(h)) {
  struct h920_report pre;
  int known=(h[11]==65541 && h[13]==100) || (h[9]==157 && h[11]==65549 && (h[13]==0x1002 || h[13]==0x1089));
  struct h112_report radio;
  struct h60_report ca;
  int lc=peek_copy>=32+H60_WIRE && head60_decode(frame+32,h[1],&ca)==H112_OK;
  int ds=peek_copy>=32+H920_WIRE && head920_decode(frame+32,h[1],&pre)==H920_OK;
  int lw=peek_copy>=32+H112_WIRE && head112_decode(frame+32,h[1],&radio)==H112_OK;
  memzero_explicit(&ca,sizeof(ca));
  if(ds||lw||lc){/* exact DSFLOW or LWCLASH head is drained by consume after register */}
  else if(!known || unsolicited121_decode(frame+32,h[1],&unsolicited_event)!=U121_OK)p=-EBUSY;
 } else if(p>0 && !rssi112_valid(frame+32))p=-EBUSY;
 memzero_explicit(frame,sizeof(frame));
 spin_unlock_irqrestore(&owner_lock,flags);
 if(p<0)goto finish;
 if(op>=7){
  unsigned k=op-7;
  if(k==1)n=cid1_make_request(request,sizeof(request),CLIENT,cycle_ops[k]);
  else if(k==2)n=d917_request(request,sizeof(request),CLIENT,cycle_ops[k]);
  else n=state107_make_query(request,sizeof(request),CLIENT,cycle_ops[k]);
  if(n!=(k==1?64:k==2?36:32)){p=-EINVAL;goto finish;}
 }
 else if(op==1){memcpy(request,sysreq,24);n=24;}
 else if(op==2){session75_eps_request(request,CLIENT,EPS_OP);n=36;}
 else if(op==3){p=state107_make_query(request,sizeof(request),CLIENT,STATE_OP);if(p!=32){p=-EINVAL;goto finish;}n=32;}
 else if(op==6){p=state107_make_query(request,sizeof(request),CLIENT,REFRESH_OP);if(p!=32){p=-EINVAL;goto finish;}n=32;}
 else if(op==5){p=d917_request(request,sizeof(request),CLIENT,DYNAMIC_OP);if(p!=36){p=-EINVAL;goto finish;}n=36;}
 else {p=cid1_make_request(request,sizeof(request),CLIENT,CID1_ADDR_OP);if(p!=64){p=-EINVAL;goto finish;}n=64;}
 /* bsp_icc_event_unregister always fails. A successful register pins receive
  * for the boot, so the module ref is taken first and never dropped. */
 if(!owned){
  if(!try_module_get(THIS_MODULE)){p=-EAGAIN;goto finish;}
  reg=icc_ops->event_register(CHAN,receive,NULL,NULL,NULL);
  if(reg){module_put(THIS_MODULE);p=-EBUSY;goto finish;}
  owned=true;
 }
 spin_lock_irqsave(&owner_lock,flags);
 p = drain_before_query();
 if (p) {
  spin_unlock_irqrestore(&owner_lock, flags);
  goto finish;
 }
 reinit_completion(&done);pending=cmd;pending_op=op;armed=true;cmd->attempted=true;result=cmd->result=-EINPROGRESS;
 send_result=icc_ops->send(1,CHAN,request,n);if(send_result!=(int)n){result=cmd->result=-EIO;if(cycle_busy)cache_invalidate();}
 spin_unlock_irqrestore(&owner_lock,flags);
 if(send_result!=(int)n){p=-EIO;goto finish;}
 if(!wait_for_completion_timeout(&done,msecs_to_jiffies(5000))){spin_lock_irqsave(&owner_lock,flags);if(armed && pending==cmd && !cmd->received){cmd->timed_out=true;if(cycle_busy)cache_invalidate();if(!blocked)result=cmd->result=-ETIMEDOUT;}spin_unlock_irqrestore(&owner_lock,flags);}
 p=READ_ONCE(cmd->result);
finish:
 spin_lock_irqsave(&owner_lock,flags);if(cmd->received)p=cmd->result;else result=cmd->result=p;if(cycle_busy && p)cache_invalidate();spin_unlock_irqrestore(&owner_lock,flags);
unlock:
 if(!cycle_inner)mutex_unlock(&query_mutex);
 return p;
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
static int cycle_status_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;int n;(void)kp;spin_lock_irqsave(&owner_lock,flags);
 n=scnprintf(buf,PAGE_SIZE,"attempts=%u successes=%u result=%d selected=%u ready=%u busy=%u next_op=%u remaining=%u ops=%u,%u,%u,%u serial_reuse=%u serial_fault=%u transaction_generation=%llu reuse_rounds=%llu\n",
 cycle_attempts,cycle_successes,cycle_result,cycle_selected,cycle_ready,cycle_busy,next_cycle_op,
 next_cycle_op<=252?(256-next_cycle_op)/4:0,cycle_ops[0],cycle_ops[1],cycle_ops[2],cycle_ops[3],allow_serial_tag_reuse,serial_reuse_fault,
 (unsigned long long)cycle_transaction_generation,(unsigned long long)serial_reuse_rounds);
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops cycle_status_ops={.get=cycle_status_get};
module_param_cb(refresh_status,&cycle_status_ops,NULL,0400);
static int states_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;unsigned i,n=0;(void)kp;spin_lock_irqsave(&owner_lock,flags);
 if(!statecmd.received || !statecmd.valid)n=scnprintf(buf,PAGE_SIZE,"unavailable cause=%u result=%d\n",peer_cause,statecmd.result);
 else {n=scnprintf(buf,PAGE_SIZE,"contexts=%u active=%u tail=%u\n",context_count,active_count,tail_bytes);for(i=0;i<report.count;i++)n+=scnprintf(buf+n,PAGE_SIZE-n,"cid=%u state=%u\n",report.rows[i].cid,report.rows[i].state);}
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static int radio_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;int n;(void)kp;spin_lock_irqsave(&owner_lock,flags);
 n=scnprintf(buf,PAGE_SIZE,"samples=%llu retained=%u overwritten=%llu rat=%u count=%u csq=%u lte_fields_present=%u",rssi_total,rssi_records,rssi_overwritten,signal_rat,signal_count,csq_raw,lte_signal_valid);
 if(lte_signal_valid)n+=scnprintf(buf+n,PAGE_SIZE-n," rssi_raw=%d rsrp_raw=%d rsrq_raw=%d sinr_raw=%d",rssi_raw,rsrp_raw,rsrq_raw,sinr_raw);
 n+=scnprintf(buf+n,PAGE_SIZE-n,"\n");spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops radio_ops={.get=radio_get};
module_param_cb(radio,&radio_ops,NULL,0444);
static int sim_reg_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;int n;(void)kp;spin_lock_irqsave(&owner_lock,flags);
 n=scnprintf(buf,PAGE_SIZE,"updates=%u kind=%u sender=%u card_seen=%u presence_known=%u present=%d service=%d cardtype_known=%u cardtype=%u cs_known=%u cs=%d ps_known=%u ps=%d ps_registered=%d lte_rat=%u access_raw=%u rat_raw=%u\n",unsolicited_records,unsolicited_kind,unsolicited_source,unsolicited_status.card_seen,unsolicited_status.presence_known,unsolicited_status.presence_known?(int)unsolicited_status.present:-1,unsolicited_status.card_seen?(int)unsolicited_status.card_service:-1,unsolicited_status.card_type_known,unsolicited_status.card_type,unsolicited_status.cs_known,unsolicited_status.cs_known?(int)unsolicited_status.cs_state:-1,unsolicited_status.ps_known,unsolicited_status.ps_known?(int)unsolicited_status.ps_state:-1,unsolicited_status.ps_known?(int)unsolicited_status.ps_registered:-1,unsolicited_status.lte_rat,unsolicited_status.access_raw,unsolicited_status.rat_raw);
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops sim_reg_ops={.get=sim_reg_get};
module_param_cb(sim_reg,&sim_reg_ops,NULL,0444);
static int h112_radio_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;unsigned i;int n;(void)kp;
 spin_lock_irqsave(&owner_lock,flags);
 if(!h112_known){n=scnprintf(buf,PAGE_SIZE,"unavailable records=%u\n",h112_records);spin_unlock_irqrestore(&owner_lock,flags);return n;}
 n=scnprintf(buf,PAGE_SIZE,"records=%u total=%llu overwritten=%llu cpu_tx=%u cpu_rx=%u client=%u op=%u qam=%u ul_freq=%u dl_freq=%u ul_bw=%u dl_bw=%u camped=%u state=%u band=%u mimo=%u scell_num=%u\n",
  h112_records,h112_total,h112_overwritten,h112_last.cpu_tx,h112_last.cpu_rx,h112_last.client_id,h112_last.op_id,h112_last.qam,
  h112_last.ul_freq,h112_last.dl_freq,h112_last.ul_bw,h112_last.dl_bw,
  h112_last.camped,h112_last.state,h112_last.band,h112_last.mimo,h112_last.scell_num);
 for(i=0;i<h112_last.scell_num && i<H112_SCELL_MAX && n<PAGE_SIZE;i++)
  n+=scnprintf(buf+n,PAGE_SIZE-n,"scell%u ul=%u dl=%u ul_bw=%u dl_bw=%u mimo=%u\n",i,
   h112_last.scell[i].ul_freq,h112_last.scell[i].dl_freq,h112_last.scell[i].ul_bw,h112_last.scell[i].dl_bw,h112_last.scell[i].mimo);
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops h112_radio_ops={.get=h112_radio_get};
module_param_cb(h112_radio,&h112_radio_ops,NULL,0444);
/* Read-only freshness diagnostics, separate from h112_radio (format kept).
 * Ages are CLOCK_MONOTONIC ms, -1 = never/unknown. LWCLASH is an indication:
 * a constant total only shows no new accepted report. Check
 * owned/blocked/ownership_fault/transport_error and rejected to tell a
 * stalled path from a quiet modem. */
static int h112_fresh_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;int n;u64 now,a,r;long long age=-1,rage=-1;(void)kp;
 spin_lock_irqsave(&owner_lock,flags);
 now=ktime_get_ns();
 if(!h112_age_ms(h112_known,h112_last_ns,now,&a))age=(long long)a;
 if(!h112_age_ms(h112_rejected!=0,h112_reject_ns,now,&r))rage=(long long)r;
 n=scnprintf(buf,PAGE_SIZE,"known=%u total=%llu rejected=%llu age_ms=%lld reject_age_ms=%lld owned=%u blocked=%u ownership_fault=%u transport_error=%d\n",
  h112_known,h112_total,h112_rejected,age,rage,owned,blocked,ownership_fault,transport_error);
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops h112_fresh_ops={.get=h112_fresh_get};
module_param_cb(h112_fresh,&h112_fresh_ops,NULL,0444);
/* Counters count observations, including repeated attempts at the same head. */
static int ca_queue_diag_get(char *buf, const struct kernel_param *kp)
{
 unsigned long flags;
 int n;

 (void)kp;
 spin_lock_irqsave(&owner_lock, flags);
 n = scnprintf(buf, PAGE_SIZE,
   "budget_hits=%llu receive_eagain=%llu h60_short_copy=%llu h60_decode_rejected=%llu h60_accepted=%llu\n",
   receive_budget_hits, receive_retries, h60_short_copy,
   h60_decode_rejected, h60_cache.total);
 spin_unlock_irqrestore(&owner_lock, flags);
 return n;
}
static const struct kernel_param_ops ca_queue_diag_ops = { .get = ca_queue_diag_get };
module_param_cb(ca_queue_diag, &ca_queue_diag_ops, NULL, 0444);

static int h60_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;unsigned i;int n;
 h112_u64 age_ms;
 s64 age = -1;(void)kp;
 spin_lock_irqsave(&owner_lock,flags);
 if (!h112_age_ms(h60_known, h60_last_ns, ktime_get_ns(), &age_ms))
  age = age_ms;
 n=scnprintf(buf,PAGE_SIZE,"known=%u records=%u total=%llu overwritten=%llu client=%u op=%u reserved=%u values_binary=%u age_ms=%lld\n",h60_known,h60_cache.records,h60_cache.total,h60_cache.overwritten,h60_last.client_id,h60_last.op_id,h60_last.reserved,h60_last.values_binary,age);
 if(h60_known)for(i=0;i<8;i++)n+=scnprintf(buf+n,PAGE_SIZE-n,"cell%u ulConfigured=%u dlConfigured=%u actived=%u rsv=%u\n",i,h60_last.cell[i].ulConfigured,h60_last.cell[i].dlConfigured,h60_last.cell[i].actived,h60_last.cell[i].rsv);
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops h60_ops={.get=h60_get};
module_param_cb(h60_telemetry,&h60_ops,NULL,0444);
static int h60_history_get(char *buf, const struct kernel_param *kp)
{
 struct h60_sample history[H112_SLOTS];
 unsigned int count, next, i;
 unsigned long flags;
 u64 now_ns, total;
 int n;

 spin_lock_irqsave(&owner_lock, flags);
 memcpy(history, h60_journal, sizeof(history));
 count = h60_cache.records;
 next = h60_cache.next;
 total = h60_cache.total;
 now_ns = ktime_get_ns();
 spin_unlock_irqrestore(&owner_lock, flags);

 n = scnprintf(buf, PAGE_SIZE, "records=%u total=%llu\n", count, total);
 for (i = 0; i < count; i++) {
  unsigned int slot = (next + H112_SLOTS - count + i) % H112_SLOTS;
  const struct h60_sample *sample = &history[slot];
  h112_u64 age_ms;

  if (h112_age_ms(true, sample->time_ns, now_ns, &age_ms))
   continue;
  n += scnprintf(buf + n, PAGE_SIZE - n,
   "age_ms=%llu values_binary=%u active_flags=%u\n",
   (unsigned long long)age_ms, sample->values_binary, sample->active_flags);
 }
 return n;
}
static const struct kernel_param_ops h60_history_ops = { .get = h60_history_get };
module_param_cb(h60_history, &h60_history_ops, NULL, 0444);

static const struct kernel_param_ops query_ops={.set=query_set};
static int cid1_address_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;unsigned i,j,n=0;const struct cid1_row *row;(void)kp;
 spin_lock_irqsave(&owner_lock,flags);
 if(!cid1cmd.received || !cid1cmd.valid)n=scnprintf(buf,PAGE_SIZE,"unavailable cause=%u result=%d header_ok=%u actual_cid_known=%u actual_cid=%u\n",cid1_report.cause,cid1cmd.result,cid1_report.header_ok,cid1_report.actual_cid_known,cid1_report.actual_cid);
 else {
  n=scnprintf(buf,PAGE_SIZE,"cid1 cause=%u rows=%u header_ok=%u actual_cid=%u\n",cid1_report.cause,cid1_report.count,cid1_report.header_ok,cid1_report.actual_cid);
  for(i=0;i<cid1_report.count && n<PAGE_SIZE;i++){
   row=&cid1_report.rows[i];
   n+=scnprintf(buf+n,PAGE_SIZE-n,"cid=%u pdp_type=%u ipv4_nonzero=%u ipv6_nonzero=%u ipv4_wire=",row->cid,row->pdp_type,row->ipv4_nonzero,row->ipv6_nonzero);
   for(j=0;j<4 && n<PAGE_SIZE;j++)n+=scnprintf(buf+n,PAGE_SIZE-n,"%02x",row->ipv4[j]);
   n+=scnprintf(buf+n,PAGE_SIZE-n," ipv6_wire=");
   for(j=0;j<16 && n<PAGE_SIZE;j++)n+=scnprintf(buf+n,PAGE_SIZE-n,"%02x",row->ipv6[j]);
   n+=scnprintf(buf+n,PAGE_SIZE-n,"\n");
  }
 }
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops cid1_address_ops={.get=cid1_address_get};
static int cid1_status_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;int n;(void)kp;
 spin_lock_irqsave(&owner_lock,flags);
 n=cid1_status_text(&cid1_report,cid1cmd.received && cid1cmd.valid,buf,PAGE_SIZE);
 spin_unlock_irqrestore(&owner_lock,flags);
 return n<0?0:n;
}
static const struct kernel_param_ops cid1_status_ops={.get=cid1_status_get};
static const struct kernel_param_ops states_ops={.get=states_get};
module_param_cb(query,&query_ops,NULL,0200);module_param_cb(states,&states_ops,NULL,0444);
module_param_cb(cid1_address,&cid1_address_ops,NULL,0444);
module_param_cb(cid1_status,&cid1_status_ops,NULL,0444);
static int dynamic_get(char *buf,const struct kernel_param *kp)
{
 unsigned long flags;int n;(void)kp;
 spin_lock_irqsave(&owner_lock,flags);
 n=scnprintf(buf,PAGE_SIZE,"generation=%llu attempted=%u received=%u valid=%u result=%d timed_out=%u late=%u cause=%u count=%u found=%u cid=%u rab=%u flags=%u type=%u bearer_valid=%u conflict=%u\n",
 dynamic_generation,dynamiccmd.attempted,dynamiccmd.received,dynamiccmd.valid,dynamiccmd.result,dynamiccmd.timed_out,dynamiccmd.late,dynamic_snapshot.cause,dynamic_snapshot.count,dynamic_snapshot.found,dynamic_snapshot.cid,dynamic_snapshot.rab,dynamic_snapshot.flags,dynamic_snapshot.type,dynamic_snapshot.bearer_valid,dynamic_snapshot.conflict);
 spin_unlock_irqrestore(&owner_lock,flags);return n;
}
static const struct kernel_param_ops dynamic_ops={.get=dynamic_get};
module_param_cb(dynamic_snapshot,&dynamic_ops,NULL,0400);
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
EXPORT_SYMBOL_GPL(b535_lte_v42_get_evidence);
static int __init ltev41_init(void)
{
 evidence_epoch=ktime_get_ns() | 1ULL;
 if(!proc_create("b535_modemctl",0600,NULL,&mctl_fops))return -ENOMEM;
 pin_framing_closed=0;
 pin_result=-EOPNOTSUPP;
 result=-EAGAIN;
 return 0;
}
static void __exit ltev41_exit(void)
{
 /* Reachable only when receive was never registered. Unregister is refused
  * by ICC, and the successful path holds a module ref for that callback. */
}
module_init(ltev41_init);
module_exit(ltev41_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("v47 modemctl xact + v41 explicit-only SysMode/EPS/PDP/CID1-address adapter on real ICC exports");
