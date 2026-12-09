/* SPDX-License-Identifier: GPL-2.0-only */
/* Real warm ring reader/refill/copy engine. No initcall, no unload/free path.
 * Every hardware-returned identity is compared numerically before pointer use.
 * ONLY own permanent allocations can be synced/recycled or read as payload. */
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/workqueue.h>
#include <linux/dma-mapping.h>
#include <linux/slab.h>
#include <linux/errno.h>
#include <linux/mm.h>
#include <linux/preempt.h>
#include <linux/of_address.h>
#include <bsp_s_memory.h>
#include <mdrv_ipf_comm.h>
#include <linux/atomic.h>
#include <linux/irqflags.h>
#include <linux/sched.h>
#ifdef CONFIG_SMP
#error dl164_transaction_requires_audited_UP_kernel86
#endif
extern int b535_ipf164_resources(struct device **,void __iomem **);
extern int b535_psam164_resources(void __iomem **);
extern int b535_ipf164_healthy(void);
extern int b535_psam164_healthy(void);
extern int b535_ipf164_check(struct device *,void __iomem *);
extern int b535_psam164_check(void __iomem *);
extern int b535_ipf164_callback(int (*)(void), bool);
extern int b535_psam164_callback(int (*)(unsigned int), bool);
extern int b535_ipf164_irq_arm(void);
extern int b535_psam164_irq_arm(void);
#include <asm/io.h>
#include "dl164.h"
#include "b535_owned_stage.h"
#define RD_COUNT 64U
#define AD_COUNT 128U
#define RD_BASE 0x170
#define RD_SIZE 0x174
#define RD_WPTR 0x178
#define RD_RPTR 0x17c
#define RD_DEPTH 0x188
#define AD_CTRL 0x284
#define HEADROOM 14U
#define DL164_FAULT_START 13U
#define CD_COUNT 1024U
#define CD_PHYS 0xa640cc00U
#define CD_OFFSET 0x28cc00U
#define CD_RPTR_PHYS 0xa6415540U
#define CD_RPTR_OFFSET 0x295540U
static const u32 ad_base[2]={0x290,0x2a0},ad_wp[2]={0x298,0x2a8},ad_rp[2]={0x29c,0x2ac};
#include "rx_result_policy.h"
enum lease {NEW,READY,POSTED,COMPLETED,QUARANTINED};
struct slot {struct sk_buff *storage;dma_addr_t dma;u32 cookie,map_len;u16 capacity,ad_index;u8 queue,state;};
struct quarantine {u8 rd[24];u8 reason;};
static struct {
 int (*receiver)(struct sk_buff *,u16,u16);struct module *receiver_owner;
 struct mdrv_ipf_ops legacy_ops;struct module *legacy_owner;u32 ops_registered;
 struct dl164_config c;struct slot slots[DL164_POOL];
 struct quarantine quarantine[DL164_QUARANTINE];
 unsigned count,qcount,ring_maps;u32 resource_phase;void __iomem *ad_mapping[2];u32 prepared,attached,started,fault,pktlen,adconfig;
 u32 *cd_snapshot;void *cd_shared_alias;u32 cd_ready,cd_rptr,cd_released,cd_chains;
 u64 completed,receiver_calls,receiver_rejects,copy_drops;
} engine;
static DEFINE_MUTEX(lock164);
/* Optional permanent one-shot retained lease consumer. No import by default. */
static int (*foreign_finish164)(const u8 *,int (*)(struct sk_buff *,u16,u16));
int dl164_bind_foreign_finish(int (*fn)(const u8 *,int (*)(struct sk_buff *,u16,u16)),struct module *owner)
{
 int r=0;
 if(in_interrupt()||irqs_disabled())return -EWOULDBLOCK;
 if(!fn||!owner||owner->state!=MODULE_STATE_LIVE||
    !within_module_core((unsigned long)fn,owner))return -EINVAL;
 mutex_lock(&lock164);
 if(foreign_finish164||engine.started||engine.fault||
    (engine.resource_phase!=DL164_PHASE_CLOSED&&engine.resource_phase!=DL164_PHASE_PREPARED)){r=-EBUSY;goto out;}
 if(!try_module_get(owner)){r=-ENODEV;goto out;}
 WRITE_ONCE(foreign_finish164,fn); /* pin is permanent even after terminal stop */
 out:mutex_unlock(&lock164);return r;
}
EXPORT_SYMBOL_GPL(dl164_bind_foreign_finish);
/* Set only by the engine while holding lock164 across IRQ admission. */
static struct task_struct *admission_task;
static bool proof_in_progress;
extern int __wrap_ADS_DL_IpfIntCB(void);
extern int __wrap_ADS_DL_IpfAdqEmptyCB(IPF_ADQ_EMPTY_E);
static bool builtin_ads_ops(const struct mdrv_ipf_ops *ops)
{
 return ops->rx_complete_cb == __wrap_ADS_DL_IpfIntCB &&
        ops->adq_empty_cb == __wrap_ADS_DL_IpfAdqEmptyCB;
}
static atomic_t pending_rx=ATOMIC_INIT(0),pending_ad=ATOMIC_INIT(0);
static void work164(struct work_struct *);
static DECLARE_WORK(job164,work164);
static u16 get16(const u8*p){return p[0]|((u16)p[1]<<8);}
static u32 get32(const u8*p){return (u32)p[0]|((u32)p[1]<<8)|((u32)p[2]<<16)|((u32)p[3]<<24);}
static int gate(void)
{if(!engine.c.gate.validate_resources||!engine.c.gate.new_span)return -EACCES;if(engine.attached&&(b535_ipf164_healthy()||b535_psam164_healthy()))return -EIO;return engine.c.gate.validate_resources(engine.c.gate.context);}
static int gate_run(void)
{int r=gate();if(r)return r;if(!engine.receiver||!engine.ops_registered||!engine.c.gate.validate_start)return -ENODEV;return engine.c.gate.validate_start(engine.c.gate.context);}
/* Actual native shared WC alias only: never remap or follow a CD data ptr. */
static void __iomem *cd_ring(void)
{return (void __iomem *)((unsigned long)(engine.cd_ready?engine.cd_shared_alias:g_mem_ctrl.sddr_virt_addr)+CD_OFFSET);}
static void __iomem *cd_rptr(void)
{return (void __iomem *)((unsigned long)(engine.cd_ready?engine.cd_shared_alias:g_mem_ctrl.sddr_virt_addr)+CD_RPTR_OFFSET);}
static int cd_alias(void)
{
 return g_mem_ctrl.sddr_virt_addr &&
  (!engine.cd_ready||engine.cd_shared_alias==g_mem_ctrl.sddr_virt_addr) &&
  (unsigned long)g_mem_ctrl.sddr_phy_addr==0xa6180000UL &&
  g_mem_ctrl.sddr_mem_size>=CD_RPTR_OFFSET+4 ? 0:-ENODEV;
}
static int cd_prepare(void)
{
 u32 rp;int r;
 if(!engine.c.gate.cd_state)return 0; /* missing proof keeps original CD stop */
 r=cd_alias();if(r)return r;
 r=engine.c.gate.cd_state(engine.c.gate.context,&rp);if(r)return r;
 if(rp>=CD_COUNT||readl(cd_rptr())!=rp)return -ESTALE;
 engine.cd_snapshot=kmalloc(CD_COUNT*8,GFP_KERNEL);
 if(!engine.cd_snapshot)return -ENOMEM;
 r=engine.c.gate.new_span(engine.c.gate.context,
    virt_to_phys(engine.cd_snapshot),CD_COUNT*8);
 if(r){kfree(engine.cd_snapshot);engine.cd_snapshot=NULL;return r;}
 engine.cd_rptr=rp;engine.cd_shared_alias=g_mem_ctrl.sddr_virt_addr;engine.cd_ready=1;return 0;
}
/* Bounded two-pass stable proof before ANY clear/publication. RD visibility is
 * the native CP-completion ownership handoff. No CP producer code is invented.
 * Shared RP/start equality is additional strict consumer ordering, not native ABI.
 */
static int cd_release(u32 input)
{
 u32 start,i,n,count=0,next;void __iomem *ring;int r;
 if(!engine.cd_ready||!engine.cd_snapshot)return -EOPNOTSUPP;
 r=cd_alias();if(r)return r;
 if(input<CD_PHYS||input>=CD_PHYS+CD_COUNT*8||((input-CD_PHYS)&7))return -ERANGE;
 start=(input-CD_PHYS)/8;
 if(start!=engine.cd_rptr||readl(cd_rptr())!=engine.cd_rptr)return -ESTALE;
 ring=cd_ring();dma_rmb();i=start;
 for(n=0;n<CD_COUNT;n++){
  u32 word0=readl(ring+i*8),word1=readl(ring+i*8+4);
  /* Additional narrow normal-CD profile: never bridge zero/free gaps into
   * a future terminal. Pointer is checked numerically, NEVER dereferenced. */
  if((word0&0xffff)>1)return -EPROTONOSUPPORT;
  if(!(word0>>16)||!word1)return -EBADMSG;
  engine.cd_snapshot[n*2]=word0;engine.cd_snapshot[n*2+1]=word1;
  count=n+1;
  if((word0&0xffff)==1)break; /* FULL u16 attr==1, not attr bit0 */
  i=(i+1)%CD_COUNT;
 }
 if(n==CD_COUNT)return -ENODATA; /* unterminated: no clears, no RP movement */
 dma_rmb();i=start;
 for(n=0;n<count;n++){
  if(readl(ring+i*8)!=engine.cd_snapshot[n*2]||
     readl(ring+i*8+4)!=engine.cd_snapshot[n*2+1])return -ESTALE;
  i=(i+1)%CD_COUNT;
 }
 if(readl(cd_rptr())!=engine.cd_rptr)return -ESTALE;
 next=i;i=start;
 for(n=0;n<count;n++){
  /* Exact native c04be958..9bc: clear attr16, len16, pointer32, including end. */
  writew(0,ring+i*8);writew(0,ring+i*8+2);writel(0,ring+i*8+4);
  i=(i+1)%CD_COUNT;
 }
 dma_wmb();writel(next,cd_rptr());
 if(readl(cd_rptr())!=next)return -EIO;
 engine.cd_rptr=next;engine.cd_released+=count;engine.cd_chains++;
 return 0;
}
static bool native_ad_geometry(u32 control)
{
 /* Exact native context desc_num[0/1]=128 was validated by the successful
  * census with ADCTRL=00d30028. Size selectors occupy bits[3:2]/[5:4].
  * Reject other geometries; never rewrite the hardware to force a match. */
 return AD_COUNT==128U && (control&0x3cU)==((2U<<2)|(2U<<4));
}
static int cursors(void)
{
 unsigned q;u32 v;
 if(engine.cd_ready&&(cd_alias()||readl(cd_rptr())!=engine.cd_rptr))return -ESTALE;
 if(readl(engine.c.ipf+0x20)!=0x31333061)return -ENODEV;
 if(engine.prepared && (readl(engine.c.ipf+0x48)!=engine.pktlen || (readl(engine.c.psam+AD_CTRL)&~3U)!=engine.adconfig))return -ESTALE;
 if(!native_ad_geometry(readl(engine.c.psam+AD_CTRL)))return -EPROTONOSUPPORT;
 if(readl(engine.c.ipf+RD_BASE)!=engine.c.rd_phys||readl(engine.c.ipf+RD_SIZE)!=RD_COUNT-1)return -ESTALE;
 if(readl(engine.c.ipf+RD_RPTR)>=RD_COUNT||readl(engine.c.ipf+RD_WPTR)>=RD_COUNT)return -ERANGE;
 v=(readl(engine.c.ipf+RD_DEPTH)>>16)&0x3ff;
 if(v>RD_COUNT)return -ERANGE;
 for(q=0;q<2;q++)if(readl(engine.c.psam+ad_base[q])!=engine.c.ad_phys[q]||readl(engine.c.psam+ad_wp[q])>=AD_COUNT||readl(engine.c.psam+ad_rp[q])>=AD_COUNT)return -ESTALE;
 return 0;
}
static void contain(unsigned reason)
{
 engine.fault=reason;engine.started=0;WRITE_ONCE(engine.resource_phase,DL164_PHASE_FAULT);
 /* Preserve UL bit0 and all CP-owned queues; never claim DMA retirement. */
 writel(readl(engine.c.ipf+8)&~2U,engine.c.ipf+8);
 writel(readl(engine.c.psam+AD_CTRL)&~3U,engine.c.psam+AD_CTRL);
 (void)readl(engine.c.psam+AD_CTRL);
}
static int quiet(void)
{return !(readl(engine.c.ipf+8)&2)&&!(readl(engine.c.psam+AD_CTRL)&3)?0:-EBUSY;}
static void discard_unpublished(void)
{
 unsigned i;
 for(i=0;i<engine.count;i++){
  struct slot*s=&engine.slots[i];
  /* prepare failure only: never called after first descriptor publication. */
  dma_unmap_single(engine.c.dev,s->dma,s->map_len,DMA_FROM_DEVICE);
  kfree_skb(s->storage);memset(s,0,sizeof(*s));
 }
 engine.count=0;
 while (engine.ring_maps) {
  unsigned int j = --engine.ring_maps;

  engine.c.ad_ring[j] = NULL;
  iounmap(engine.ad_mapping[j]);
  engine.ad_mapping[j] = NULL;
 }
 put_device(engine.c.dev);
}
/* Genuine no-map RAM route: no cached alias and no streaming-DMA API on IO.
 * DT coverage and architecture map-memory exclusion are both mandatory. */
static int nomap_span(phys_addr_t phys,size_t len)
{
 struct device_node *parent,*np;struct resource r;phys_addr_t first,last,p;bool covered=false;
 if(!len||phys+len<phys)return -EINVAL;
 first=phys&PAGE_MASK;last=PAGE_ALIGN(phys+len);
 parent=of_find_node_by_path("/reserved-memory");if(!parent)return -EACCES;
 for_each_child_of_node(parent,np){
  if(!of_device_is_available(np)||!of_property_read_bool(np,"no-map"))continue;
  if(!of_address_to_resource(np,0,&r)&&r.start<=first&&r.end>=last-1){covered=true;of_node_put(np);break;}
 }
 of_node_put(parent);if(!covered)return -EACCES;
 for(p=first;p<last;p+=PAGE_SIZE)if(pfn_valid(p>>PAGE_SHIFT))return -EXDEV;
 return 0;
}
static int map_rings(void)
{
 unsigned j;unsigned long base=(unsigned long)g_mem_ctrl.sddr_virt_addr;
 /* Native DL_RD is shared DDR below AP RAM. Reuse the OWN BSP mapping;
  * native old virtual addresses are never accepted or reused. */
 if(!base||(unsigned long)g_mem_ctrl.sddr_phy_addr!=0xa6180000UL||g_mem_ctrl.sddr_mem_size!=0x380000||
    engine.c.rd_phys!=0xa640be00U||(unsigned long)engine.c.rd_ring!=base+0x28be00UL)return -EXDEV;
 for(j=0;j<2;j++){
  phys_addr_t first=engine.c.ad_phys[j]&PAGE_MASK;
  size_t len=PAGE_ALIGN((engine.c.ad_phys[j]&(PAGE_SIZE-1))+AD_COUNT*8);
  int r=nomap_span(engine.c.ad_phys[j],AD_COUNT*8);if(r)return r;
  engine.ad_mapping[j]=ioremap_nocache(first,len);if(!engine.ad_mapping[j])return -ENOMEM;
  engine.ring_maps++;
  engine.c.ad_ring[j]=engine.ad_mapping[j]+(engine.c.ad_phys[j]&(PAGE_SIZE-1));
 }
 return 0;
}
static int new_slot(unsigned q)
{
 struct slot *s=&engine.slots[engine.count];struct sk_buff *skb;phys_addr_t cookie_phys,data_phys;int r;
 skb=alloc_skb(engine.c.capacity[q]+HEADROOM,GFP_KERNEL);if(!skb)return -ENOMEM;
 cookie_phys=virt_to_phys(skb);data_phys=virt_to_phys(skb->data);
 if(cookie_phys>U32_MAX||!cookie_phys){kfree_skb(skb);return -ERANGE;}
 r=engine.c.gate.new_span(engine.c.gate.context,cookie_phys,sizeof(*skb));
 if(!r)r=engine.c.gate.new_span(engine.c.gate.context,data_phys,engine.c.capacity[q]+HEADROOM);
 if(r){kfree_skb(skb);return r;}
 s->map_len=engine.c.capacity[q]+HEADROOM;
 s->dma=dma_map_single(engine.c.dev,skb->data,s->map_len,DMA_FROM_DEVICE);
 if(dma_mapping_error(engine.c.dev,s->dma)){kfree_skb(skb);return -EIO;}
 if(s->dma>U32_MAX-s->map_len||engine.c.gate.new_span(engine.c.gate.context,(phys_addr_t)s->dma,s->map_len)){
  dma_unmap_single(engine.c.dev,s->dma,s->map_len,DMA_FROM_DEVICE);kfree_skb(skb);return -ERANGE;
 }
 s->storage=skb;s->cookie=(u32)cookie_phys;s->capacity=engine.c.capacity[q];s->queue=q;s->state=READY;engine.count++;return 0;
}
/* Publish only FREE slots between current WPTR and RPTR-1; never replace old
 * outstanding entries, reset RPTR or reinterpret hardware internal cache. */
static int refill(void)
{
 unsigned q,i;int r=gate();if(r)return r;
 for(q=0;q<2;q++){
  u32 w=readl(engine.c.psam+ad_wp[q]),p=readl(engine.c.psam+ad_rp[q]);
  unsigned free;
  if(w>=AD_COUNT||p>=AD_COUNT)return -ERANGE;
  free=(AD_COUNT+p-w-1)%AD_COUNT;

  for(i=0;i<engine.count&&free;i++){
   struct slot*s=&engine.slots[i];
   if(s->queue!=q||s->state!=READY)continue;
   dma_sync_single_for_device(engine.c.dev,s->dma,s->map_len,DMA_FROM_DEVICE);
   /* Native PSAM OutPtr1 cookie@4 then target@0, stride8, barrier->WPTR. */
   writel(s->cookie,engine.c.ad_ring[q]+w*8+4);
   writel((u32)s->dma+HEADROOM,engine.c.ad_ring[q]+w*8);
   s->ad_index=w;s->state=POSTED;w=(w+1)%AD_COUNT;free--;
  }

  dma_wmb();writel(w,engine.c.psam+ad_wp[q]);
 }
 return 0;
}
static struct slot* find(u32 cookie)
{unsigned i;for(i=0;i<engine.count;i++)if(engine.slots[i].cookie==cookie)return &engine.slots[i];return NULL;}
static int quarantine(const u8 *rd,unsigned reason)
{if(engine.qcount==DL164_QUARANTINE)return -ENOSPC;memcpy(engine.quarantine[engine.qcount].rd,rd,24);engine.quarantine[engine.qcount++].reason=reason;return 0;}
/* RD completion retires one published AD lease. No HW generation is invented.
 * Cookie cannot change/reuse while allocated storage remains permanent. */
static int finish_rd(const u8 *rd)
{
 struct slot*s=find(get32(rd+20));struct sk_buff *copy;u16 len=get16(rd+2),attr=get16(rd),result=get16(rd+12),usr=get16(rd+14);
 int r;
 if(!s){
  /* Only a separately verified, permanently mapped retained lease may handle
   * an exact numeric identity. Unknown remains original opaque quarantine. */
  if(foreign_finish164){r=foreign_finish164(rd,engine.receiver);if(r!=-ENOENT)return r;}
  return quarantine(rd,1);
 }
 if(s->state!=POSTED)return quarantine(rd,2); /* duplicate/stale, no double recycle */
 if((attr&8)||!len||len>s->capacity){r=quarantine(rd,3);if(!r)s->state=QUARANTINED;return r?r:-EPROTO;}
 /* CD-bearing completions require native CP CD ownership handling, excluded. */
 s->state=COMPLETED;engine.completed++;
 /* Modem/RAB identity remains a terminal refusal, not packet policy. */
 if((usr>>8)||((usr&255)<5)||((usr&255)>15)){
  r=quarantine(rd,4);s->state=QUARANTINED;return r?r:-EPROTONOSUPPORT;
 }
 if(b535_rx_unsupported_result(result)){
  /* Genuine known completed OWN lease: discard unsupported packet without
   * CPU payload access. Recycle only our permanent mapped AD storage. */
  engine.copy_drops++;
  dma_sync_single_for_device(engine.c.dev,s->dma,s->map_len,DMA_FROM_DEVICE);
  s->state=READY;return 0;
 }
 dma_sync_single_for_cpu(engine.c.dev,s->dma,s->map_len,DMA_FROM_DEVICE);
 if(len<20||(s->storage->data[HEADROOM]>>4)!=4){r=quarantine(rd,5);s->state=QUARANTINED;return r?r:-EBADMSG;}
 copy=alloc_skb(len+HEADROOM,GFP_KERNEL);
 if(copy){skb_reserve(copy,HEADROOM);memcpy(skb_put(copy,len),s->storage->data+HEADROOM,len);
  /* Consume only the NEW copied network skb through actual ADS route. */
  r=engine.receiver(copy,result,usr);engine.receiver_calls++;if(r)engine.receiver_rejects++;
 }else engine.copy_drops++;
 /* Only actual matching RD completion permits CPU->device lease transition. */
 dma_sync_single_for_device(engine.c.dev,s->dma,s->map_len,DMA_FROM_DEVICE);s->state=READY;
 return 0;
}
static int service_locked(void)
{
 unsigned n;u32 depth,rp;int r;if(!engine.prepared)return -ENODEV;if(engine.fault)return -EIO;
 r=engine.started?gate_run():gate();if(r)return r;r=cursors();if(r)return r;
 depth = (readl(engine.c.ipf + RD_DEPTH) >> 16) & 0x3ff;
 rp = readl(engine.c.ipf + RD_RPTR);
 if (rp >= RD_COUNT || depth > RD_COUNT)
  return -ERANGE;

 for(n=0;n<depth;n++){
  u8 rd[24];

  dma_rmb();memcpy_fromio(rd,engine.c.rd_ring+rp*24,24);
  if(get16(rd)&8){
   r=cd_release(get32(rd+4));if(r){contain(8);return r;}
   /* CD protocol has been consumed upstream. Normalize ONLY this local copy
    * for ordinary lease finish; actual raw RD and CD data pointers not followed. */
   rd[0]&=~8U;
  }
  r=finish_rd(rd);if(r){contain(9);return r;}
  rp=(rp+1)%RD_COUNT;

  dma_wmb();writel(rp,engine.c.ipf+RD_RPTR);
 }
 return refill();
}
/* Called explicitly by the genuine ADS module after LIVE, never its initcall.
 * Immutable permanent module pin precedes function-pointer publication. */
int dl164_bind_receiver(int (*fn)(struct sk_buff *,u16,u16),struct module *owner)
{
 int r=0;
 if(!fn||!owner||owner->state!=MODULE_STATE_LIVE||!within_module_core((unsigned long)fn,owner))return -EINVAL;
 mutex_lock(&lock164);
 if(engine.receiver){r=-EBUSY;goto out;}
 if(!try_module_get(owner)){r=-ENODEV;goto out;}
 engine.receiver_owner=owner;WRITE_ONCE(engine.receiver,fn);
out:mutex_unlock(&lock164);return r;
}
EXPORT_SYMBOL_GPL(dl164_bind_receiver);
/* No caller-supplied pointer or owner: permanent exact builtin adapter. */
int dl164_bind_builtin_ads(void)
{
 int r=0;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 mutex_lock(&lock164);
 if(engine.receiver)r=-EBUSY;
 else WRITE_ONCE(engine.receiver,dl164_ads_copy);
 mutex_unlock(&lock164);return r;
}
EXPORT_SYMBOL_GPL(dl164_bind_builtin_ads);
int dl164_prepare(const struct dl164_config*c)
{
 int r=0;unsigned q,i;bool acquired=false;if(!c||!c->dev||!c->ipf||!c->psam||!c->rd_ring||c->ad_ring[0]||c->ad_ring[1]||!c->gate.validate_resources||!c->gate.validate_start||!c->gate.new_span)return -EINVAL;
 if(!c->gate.owner||c->gate.owner->state!=MODULE_STATE_LIVE||
    !within_module_core((unsigned long)c->gate.validate_resources,c->gate.owner)||
    !within_module_core((unsigned long)c->gate.validate_start,c->gate.owner)||
    !within_module_core((unsigned long)c->gate.new_span,c->gate.owner)||
    (c->gate.cd_state&&!within_module_core((unsigned long)c->gate.cd_state,c->gate.owner)))return -EINVAL;
 mutex_lock(&lock164);if(engine.prepared||engine.count){r=-EALREADY;goto out;}
 if(!try_module_get(c->gate.owner)){r=-ENODEV;goto out;}acquired=true;
 engine.c=*c;r=b535_ipf164_check(c->dev,c->ipf);if(r)goto out;r=b535_psam164_check(c->psam);if(r)goto out;r=gate();if(r)goto out;r=quiet();if(r)goto out;r=cursors();if(r)goto out;
 r=cd_prepare();if(r)goto out;
 engine.pktlen=readl(c->ipf+0x48);engine.adconfig=readl(c->psam+AD_CTRL)&~3U;
 for(q=0;q<2;q++)if(c->capacity[q]<20||c->capacity[q]<((engine.pktlen>>16)&0x3fff)){r=-EINVAL;goto out;}
 if(!((engine.pktlen>>16)&0x3fff)){r=-EINVAL;goto out;}
 get_device(c->dev);
 r=map_rings();if(r){discard_unpublished();goto out;}
 for(q=0;q<2;q++)for(i=0;i<DL164_POOL/2;i++){r=new_slot(q);if(r){discard_unpublished();goto out;}}
 engine.prepared=1;WRITE_ONCE(engine.resource_phase,DL164_PHASE_PREPARED);
out:if(acquired&&!engine.prepared){
  kfree(engine.cd_snapshot);engine.cd_snapshot=NULL;engine.cd_shared_alias=NULL;engine.cd_ready=0;
  module_put(c->gate.owner);
 }mutex_unlock(&lock164);return r;
}
/* Concrete root-manager API: obtain OWN resources/live bases, never old VA or
 * guessed capacity. Manager supplies genuine digest/boot/DT lifetime verifier. */
int dl164_prepare_live(const struct dl164_gate *proof)
{
 struct dl164_config c;int r;u32 max;
 if(!proof)return -EINVAL;
 memset(&c,0,sizeof(c));
 r=b535_ipf164_resources(&c.dev,&c.ipf);if(r)return r;
 r=b535_psam164_resources(&c.psam);if(r)return r;
 c.rd_phys=readl(c.ipf+RD_BASE);
 if(c.rd_phys!=0xa640be00U)return -ESTALE;
 c.rd_ring=(void __iomem *)((unsigned long)g_mem_ctrl.sddr_virt_addr+0x28be00UL);
 c.ad_phys[0]=readl(c.psam+ad_base[0]);c.ad_phys[1]=readl(c.psam+ad_base[1]);
 max=(readl(c.ipf+0x48)>>16)&0x3fff;if(max<20)return -ERANGE;
 c.capacity[0]=c.capacity[1]=max;c.gate=*proof;
 return dl164_prepare(&c);
}

int dl164_service(void)
{int r;mutex_lock(&lock164);if(!engine.started)r=-EPERM;else {r=service_locked();if(r&&!engine.fault)contain(11);}mutex_unlock(&lock164);return r;}
int dl164_attach(void)
{
 unsigned long flags;int r;
 mutex_lock(&lock164);
 if(!engine.prepared||engine.attached||engine.fault){r=-EPERM;goto out;}
 r=gate();if(r)goto out;r=quiet();if(r)goto out;
 /* Actual UP preflight+publication: no allocation, wait, callback or MMIO.
  * Both actual provider slots validated empty before either is published. */
 preempt_disable();local_irq_save(flags);
 r=b535_ipf164_callback(dl164_rx_complete,false);
 if(!r)r=b535_psam164_callback(dl164_adq_empty,false);
 if(!r){r=b535_ipf164_callback(dl164_rx_complete,true);if(!r)r=b535_psam164_callback(dl164_adq_empty,true);}
 local_irq_restore(flags);preempt_enable();
 if(!r)engine.attached=1;
out:mutex_unlock(&lock164);return r;
}
int dl164_start(void)
{
 int r;u32 ch,adq;mutex_lock(&lock164);
 if(!engine.prepared||!engine.attached||engine.started||engine.fault||engine.resource_phase!=DL164_PHASE_PREPARED){r=-EPERM;goto out;}
 WRITE_ONCE(admission_task,current);
 WRITE_ONCE(engine.resource_phase,DL164_PHASE_ARMING);
 r=gate_run();if(r)goto out;r=quiet();if(r)goto out;r=cursors();if(r)goto out;
 /* Drain/quarantine already-visible foreign RDs without any old pointer follow. */
 r=service_locked();if(r)goto out;
 r=gate_run();if(r)goto out;ch=readl(engine.c.ipf+8);adq=readl(engine.c.psam+AD_CTRL);
 if((ch&2)||(adq&3)){r=-EBUSY;goto out;}
 /* Arm actual owned callbacks while engines remain closed. Pending IRQs
  * only schedule the permanent worker, which waits for this mutex. */
 engine.started=1;
 r=b535_ipf164_irq_arm();if(!r)r=b535_psam164_irq_arm();
 if(r){contain(12);goto out;}
 writel(adq|2,engine.c.psam+AD_CTRL);wmb();writel(ch|2,engine.c.ipf+8);
 if(readl(engine.c.ipf+8)!=(ch|2)||readl(engine.c.psam+AD_CTRL)!=(adq|2)){contain(10);r=-EIO;goto out;}

 r=0;
out:
 if(READ_ONCE(admission_task)==current){
  /* Preserve a specific containment reason. Errors before IRQ arming
   * also close the engine, but do not justify touching hardware here. */
  if (r && !engine.fault)
   WRITE_ONCE(engine.fault, DL164_FAULT_START);
  WRITE_ONCE(engine.resource_phase,r?DL164_PHASE_FAULT:DL164_PHASE_RUN);
  WRITE_ONCE(admission_task,NULL);
 }
 mutex_unlock(&lock164);return r;
}
void dl164_notify(void){schedule_work(&job164);}
int dl164_rx_complete(void){atomic_set(&pending_rx,1);dl164_notify();return 0;}
int dl164_adq_empty(unsigned int queue){if(queue>2)return -EINVAL;atomic_or(1U<<queue,&pending_ad);dl164_notify();return 0;}
static void work164(struct work_struct*w)
{
 int r=0;bool notify=false;struct mdrv_ipf_ops ops;unsigned rx,ad,q;(void)w;
 rx=atomic_xchg(&pending_rx,0);ad=atomic_xchg(&pending_ad,0);
 mutex_lock(&lock164);
 if(engine.started){r=service_locked();if(r&&!engine.fault)contain(11);if(!r){ops=engine.legacy_ops;notify=true;}}
 mutex_unlock(&lock164);
 /* Genuine configured notification callbacks, never a second ring reader.
  * Invoke outside engine lock; native callback posts its real VOS event. */
 if(notify){if(rx)ops.rx_complete_cb();for(q=0;q<3;q++)if(ad&(1U<<q))ops.adq_empty_cb(q);}
}
/* CONFIG capability: actual callback registration before FID6 LIVE. No reads,
 * delivery, publication, IRQ enables, RAB readiness or start-valid gate here. */
int dl164_register_ops(struct mdrv_ipf_ops *ops)
{
 struct module *owner;unsigned long flags;int r=0;
 if(!ops||!ops->rx_complete_cb||!ops->adq_empty_cb)return -EINVAL;
 mutex_lock(&lock164);
 if(!engine.prepared||!engine.attached||engine.started){r=-EAGAIN;goto out;}
 if(engine.ops_registered){r=-EBUSY;goto out;}
 r=gate();if(r)goto out;
 preempt_disable();local_irq_save(flags);
 owner=__module_address((unsigned long)ops->rx_complete_cb);
 if(builtin_ads_ops(ops)){engine.legacy_ops=*ops;engine.ops_registered=1;}
 else if(!owner||owner->state!=MODULE_STATE_LIVE||!within_module_core((unsigned long)ops->adq_empty_cb,owner)||!try_module_get(owner))r=-ENODEV;
 else {engine.legacy_owner=owner;engine.legacy_ops=*ops;engine.ops_registered=1;}
 local_irq_restore(flags);preempt_enable();
out:mutex_unlock(&lock164);return r;
}

EXPORT_SYMBOL_GPL(dl164_prepare);
EXPORT_SYMBOL_GPL(dl164_attach);
EXPORT_SYMBOL_GPL(dl164_start);
EXPORT_SYMBOL_GPL(dl164_service);

EXPORT_SYMBOL_GPL(dl164_prepare_live);

int dl164_query(struct dl164_status *s)
{
 unsigned i;if(!s)return -EINVAL;mutex_lock(&lock164);memset(s,0,sizeof(*s));
 s->version=164;s->prepared=engine.prepared;s->claimed=engine.attached;
 s->ops_registered=engine.ops_registered;s->receiver_bound=!!engine.receiver;
 s->started=engine.started;s->fault=engine.fault;s->allocated=engine.count;
 s->quarantine_records=engine.qcount;s->completed=engine.completed;
 s->receiver_calls=engine.receiver_calls;s->receiver_rejects=engine.receiver_rejects;s->copy_drops=engine.copy_drops;
 for(i=0;i<engine.count;i++){if(engine.slots[i].state==POSTED)s->posted++;else if(engine.slots[i].state==READY)s->ready++;else if(engine.slots[i].state==QUARANTINED)s->quarantined++;}
 mutex_unlock(&lock164);return 0;
}
EXPORT_SYMBOL_GPL(dl164_query);

/* Fixed actual engine proof. Never calls owned-stage validation. Resource and
 * PDP checks remain supplied by the pinned manager; missing checks stay closed.
 * IRQ arm is called under lock164; only that admission task is accepted. */
int dl164_validate_owned(void)
{
 unsigned i;int r=0;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 /* Only the engine admission task may prove its locked state. This also
  * prevents external IRQ-arm -> engine -> IRQ-arm lock inversion. */
 if(READ_ONCE(admission_task)!=current)return -EAGAIN;
 if(proof_in_progress)return -EDEADLK;
 proof_in_progress=true;
 if(!b535_icc58_providers_ready()||!b535_ipf_resources_ready()||
    !b535_psam_resources_ready()||
    !engine.prepared||!engine.attached||engine.fault||
    engine.count!=DL164_POOL||engine.ring_maps!=2){r=-EAGAIN;goto out;}
 r=gate_run();if(r)goto out;
 r=cursors();if(r)goto out;r=quiet();if(r)goto out;
 for(i=0;i<engine.count;i++){
  struct slot *s=&engine.slots[i];
  if(!s->storage||!s->dma||s->queue>1||s->capacity!=engine.c.capacity[s->queue]||
     s->map_len!=s->capacity+HEADROOM||
     (s->state!=READY&&s->state!=POSTED)){r=-ESTALE;break;}
  if(s->cookie!=(u32)virt_to_phys(s->storage)||
     (s->state==POSTED && (s->ad_index>=AD_COUNT ||
      readl(engine.c.ad_ring[s->queue]+s->ad_index*8+4)!=s->cookie ||
      readl(engine.c.ad_ring[s->queue]+s->ad_index*8)!=(u32)s->dma+HEADROOM))){r=-ESTALE;break;}
  r=engine.c.gate.new_span(engine.c.gate.context,virt_to_phys(s->storage),sizeof(*s->storage));
  if(!r)r=engine.c.gate.new_span(engine.c.gate.context,virt_to_phys(s->storage->data),s->map_len);
  if(!r)r=engine.c.gate.new_span(engine.c.gate.context,s->dma,s->map_len);
  if(r)break;
 }
 out:proof_in_progress=false;return r;
}

/* Read-only final transaction status; no lock164 recursion or gate callback.
 * This is engine phase/health, not retained-resource admission or PDP proof. */
int dl164_check_live(void)
{
 if (IS_ENABLED(CONFIG_SMP))return -EOPNOTSUPP;
 if (READ_ONCE(engine.fault))return -EIO;
 if (READ_ONCE(engine.resource_phase)!=DL164_PHASE_RUN||
     !READ_ONCE(engine.prepared)||!READ_ONCE(engine.attached)||
     !READ_ONCE(engine.started)||!READ_ONCE(engine.ops_registered)||
     !READ_ONCE(engine.receiver))return -EAGAIN;
 return 0;
}
EXPORT_SYMBOL_GPL(dl164_check_live);

/* The engine publishes phase while holding lock164, never caller evidence. */
int dl164_resource_phase(void)
{
 return READ_ONCE(engine.fault)?DL164_PHASE_FAULT:READ_ONCE(engine.resource_phase);
}
int dl164_check_arming(void)
{
 if(IS_ENABLED(CONFIG_SMP)||in_interrupt()||irqs_disabled())return -EWOULDBLOCK;
 if(READ_ONCE(engine.fault))return -EIO;
 if(READ_ONCE(engine.resource_phase)!=DL164_PHASE_ARMING ||
    READ_ONCE(admission_task)!=current || !READ_ONCE(engine.prepared) ||
    !READ_ONCE(engine.attached) || !READ_ONCE(engine.ops_registered) ||
    !READ_ONCE(engine.receiver))return -EAGAIN;
 return 0;
}
EXPORT_SYMBOL_GPL(dl164_resource_phase);
EXPORT_SYMBOL_GPL(dl164_check_arming);

/* Explicit finite lab containment. No DMA retirement or allocation release.
 * Never invoke from a gate/RX callback or atomic context. Busy engine refuses
 * immediately, allowing a process-context supervisor a bounded retry policy. */
int dl164_lab_stop(void)
{
 u32 ch,adq;int rc=0;
 if(in_interrupt() || in_atomic() || irqs_disabled())return -EWOULDBLOCK;
 if(!mutex_trylock(&lock164))return -EBUSY;
 if(!engine.prepared || !engine.attached || !engine.c.ipf || !engine.c.psam){rc=-ENODEV;goto out;}
 /* Builtin resources are permanently pinned by prepare/attach. No gate or
  * sleeping query here; still retain everything if readback fails. */
 engine.started=0;
 if(!engine.fault)engine.fault=51; /* explicit terminal lab stop */
 WRITE_ONCE(engine.resource_phase,DL164_PHASE_FAULT);
 ch=readl(engine.c.ipf+8);adq=readl(engine.c.psam+AD_CTRL);
 writel(ch&~2U,engine.c.ipf+8);
 writel(adq&~2U,engine.c.psam+AD_CTRL);
 wmb();
 if(readl(engine.c.ipf+8)!=(ch&~2U) ||
    readl(engine.c.psam+AD_CTRL)!=(adq&~2U))rc=-EIO;
 /* IRQ callbacks may still queue work; started0 prevents its ring service.
  * No flush_work under lock, IRQ disable, ring reset, unmap or free. */
 out:mutex_unlock(&lock164);return rc;
}
EXPORT_SYMBOL_GPL(dl164_lab_stop);

/* Separate query preserves the existing dl164_status binary layout. */
int dl164_cd_query(struct dl164_cd_status *s)
{
 if(!s)return -EINVAL;
 mutex_lock(&lock164);s->ready=engine.cd_ready;s->rptr=engine.cd_rptr;
 s->released=engine.cd_released;s->chains=engine.cd_chains;
 mutex_unlock(&lock164);return 0;
}
EXPORT_SYMBOL_GPL(dl164_cd_query);
