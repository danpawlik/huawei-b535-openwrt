/* GPL-2.0: one permanent, explicitly started production VOS software context; durable lifecycle completions127. */
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/capability.h>
#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/kthread.h>
#include <linux/sched/task.h>
#include <linux/interrupt.h>
#include <linux/errno.h>
#include <linux/jiffies.h>
#include <linux/kallsyms.h>
#include <linux/mutex.h>
#include "runtime115.h"
#include "vos_Id.h"
#include "v_blkMem.h"
#include "v_timer.h"
#include "v_queue.h"
#include "b535_vos_fault78.h"
#include "hrtimer104.h"
#include <linux/hrtimer.h>
#include <linux/timer.h>
#include <asm/sections.h>
/* Same-link identity: no private-address lookup or self-referential build-id. */
extern struct mutex pm_mutex;
static DEFINE_MUTEX(control115);
static atomic_t attempted115=ATOMIC_INIT(0);
static unsigned stage115,vendor115,queue_mask115,running115,failed115,complete115,clients115;
static int rc115,capture115=-1,backend115,cleanup115;
static struct task_struct *held115[12],*phase_task115;
static struct completion entered115[12],returned115[12];
static unsigned tids115[12],next_phase115[12];
static Init_Fun_Type fid_init115[12];
static struct module *owners115[12];
static bool bound115[12];
static unsigned phase_fid115;
extern VOS_FID_CONTROL_BLOCK vos_FidCtrlBlk[];
extern VOS_PID_RECORD vos_PidRecords[];
extern unsigned VOS_MemInit(void),VOS_TimerCtrlBlkInit(void),RTC_TimerCtrlBlkInit(void),VOS_PidCtrlBlkInit(void),VOS_FidCtrlBlkInit(void),CreateFidsQueque(void);
extern void VOS_SemCtrlBlkInit(void),VOS_QueueCtrlBlkInit(void),VOS_TaskCtrlBlkInit(void);
extern void RTC_TimerTaskFunc(unsigned,unsigned,unsigned,unsigned);
extern unsigned PidInitFuncDefault(enum VOS_INIT_PHASE_DEFINE);
extern void MsgProcFuncDefault(MsgBlock*);
extern int b535_sw104_live115(void);
extern unsigned b535_impl_VOS_GetCurrentTaskID(void);
extern void b53595_release_start(void);
/* Static native registration subset only, never a claim of complete registry. */
static const struct {unsigned pid,fid;} pairs115[]={
{65563,1},{65564,1},{65549,2},{65537,3},{65558,3},{65548,5},{65550,4},{65551,5},{65552,6},{65554,7},{65565,8},{65541,9},{65545,9},{65566,10},{65538,11}};
static int fid_for115(unsigned pid){unsigned i;for(i=0;i<ARRAY_SIZE(pairs115);i++)if(pairs115[i].pid==pid)return pairs115[i].fid;return -1;}
static int code_owner115(struct module*m,void*fn){if(!fn)return 0;
 if(m)return within_module_core((unsigned long)fn,m);
#ifdef MODULE
 return 0;
#else
 /* Permanent core .text excludes init/exit and dynamically loaded text. */
 return core_kernel_text((unsigned long)fn) && !((unsigned long)fn >= (unsigned long)__init_begin && (unsigned long)fn < (unsigned long)__init_end);
#endif
}
static int alive115(unsigned slot){return held115[slot] && completion_done(&entered115[slot]) && !completion_done(&returned115[slot]);}
int b535115_core_ready(void){return READ_ONCE(stage115)==10 && !b535_vos_faulted78() && b535_sw104_live115() && alive115(0);}
int b535115_profile_pid(unsigned pid){return fid_for115(pid)>0;}
int b535115_callback_owner(unsigned pid,void*fn){int f=fid_for115(pid);return f>0 && READ_ONCE(bound115[f]) && code_owner115(owners115[f],fn);}
int b535115_pid_ready(unsigned pid){int f=fid_for115(pid);return f>0 && b535115_core_ready() && (READ_ONCE(running115)&(1u<<f)) && !(READ_ONCE(failed115)&(1u<<f)) && alive115(f);}
int b535115_task_valid(unsigned tid){unsigned i;if(!b535115_core_ready())return 0;for(i=1;i<12;i++)if(held115[i] && tids115[i]==tid && alive115(i))return 1;return 0;}
int b535115_registration(unsigned id,void*init,void*message,int pid_registration)
{
 int f=pid_registration?fid_for115(id):(int)id;
 if(!b535115_core_ready() || f<=0 || f>=12 || phase_task115!=current || phase_fid115!=(unsigned)f ||
    (running115&(1u<<f)) || !bound115[f])return 0;
 if(message && !code_owner115(owners115[f],message))return 0;
 if(pid_registration){
  if(!message)return 0;
  /* Native PCSC65541 genuinely has no init callback; other selected PIDs must. */
  if(!init)return id==65541;
  if(!code_owner115(owners115[f],init))return 0;
 }
 return 1;
}
int b535115_task_scheduler(unsigned native_priority,int*policy,int*linux_priority)
{
 int n=READ_ONCE(capture115);
 if(!policy || !linux_priority || native_priority<1 || native_priority>99)return -EINVAL;
 if(n==0){*policy=SCHED_FIFO;*linux_priority=1;return 0;}
 if(n>0 && n<12){*policy=SCHED_NORMAL;*linux_priority=0;return 0;}
 return -EPERM;
}
int b53595_stop_requested(void){return b535_vos_faulted78() || kthread_should_stop();}
int b53595_sem_owned(unsigned long id){return 0;} /* no public wake/stop interface */
int b53595_capture_task(struct task_struct*t,unsigned tid)
{
 int n=READ_ONCE(capture115);if(n<0 || n>=12 || held115[n] || IS_ERR_OR_NULL(t))return -EINVAL;
 get_task_struct(t);held115[n]=t;tids115[n]=tid;return 0;
}
void b535115_entry_entered(void){unsigned i;for(i=0;i<12;i++)if(current==held115[i]){complete_all(&entered115[i]);return;}}
void b53595_entry_returning(void){unsigned i;for(i=0;i<12;i++)if(current==held115[i]){complete_all(&returned115[i]);b535_vos_fault_latch78(0x11500003,i,0,NULL,0);return;}}
/* On success the caller holds pm_mutex across notifier installation. */
static int lock_pm_for_bind115(void)
{
 BUILD_BUG_ON(sizeof(struct mutex)!=12);
 BUILD_BUG_ON(__alignof__(struct mutex)!=4);
 BUILD_BUG_ON(offsetof(struct mutex,owner)!=0);
 BUILD_BUG_ON(offsetof(struct mutex,wait_lock)!=4);
 BUILD_BUG_ON(offsetof(struct mutex,wait_list)!=4);
 BUILD_BUG_ON(sizeof(ktime_t)!=8);
 BUILD_BUG_ON(sizeof(((struct hrtimer *)0)->function)!=sizeof(void *));
 if(IS_ENABLED(CONFIG_SMP) || !IS_ENABLED(CONFIG_PREEMPT) || !IS_ENABLED(CONFIG_HIGH_RES_TIMERS) || !IS_ENABLED(CONFIG_PM_SLEEP) || IS_ENABLED(CONFIG_PREEMPT_RT_FULL))return -EOPNOTSUPP;
 /* pm_mutex is defined by this candidate's kernel/power/main.c. Its typed
  * relocation and actual kernel mutex API serialize notifier installation
  * with sleep transitions; no copied address/layout or mutable notes pin. */
 return mutex_trylock(&pm_mutex) ? 0 : -EBUSY;
}

int b535_vos115_start_core(void)
{
 unsigned r=0,i,tid=~0u;VOS_UINT32 args[4]={0};
 if(!capable(CAP_SYS_ADMIN))return -EPERM;
 #ifdef MODULE
 if(READ_ONCE(THIS_MODULE->state)!=MODULE_STATE_LIVE)return -EAGAIN;
#endif
 /* Boot parameter parsing must never initialize tasks before the scheduler. */
 if(system_state!=SYSTEM_RUNNING)return -EAGAIN;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 mutex_lock(&control115);
 if(atomic_read(&attempted115)){int prior=rc115?rc115:-EALREADY;mutex_unlock(&control115);return prior;}
 rc115=lock_pm_for_bind115();
 if (rc115 == -EBUSY) {
  mutex_unlock(&control115);
  return -EBUSY;
 }
 if (rc115)
  goto out;
 atomic_set(&attempted115,1);
#ifdef MODULE
 if (!try_module_get(THIS_MODULE)) {
  mutex_unlock(&pm_mutex);
  rc115=-ENODEV;
  goto out;
 }
#endif
 for(i=0;i<12;i++){init_completion(&entered115[i]);init_completion(&returned115[i]);tids115[i]=~0u;}
 stage115=1;
 rc115=b535_sw104_init();
 mutex_unlock(&pm_mutex);
 if (rc115)
  goto out;
 backend115=1;
#define STEP115(call,s) do{r=(call);if(r || b535_vos_faulted78())goto failed;stage115=(s);}while(0)
 STEP115(VOS_MemInit(),2);VOS_SemCtrlBlkInit();if(b535_vos_faulted78())goto failed;stage115=3;
 VOS_QueueCtrlBlkInit();if(b535_vos_faulted78())goto failed;stage115=4;
 VOS_TaskCtrlBlkInit();if(b535_vos_faulted78())goto failed;stage115=5;
 STEP115(VOS_TimerCtrlBlkInit(),6);STEP115(RTC_TimerCtrlBlkInit(),7);
 STEP115(VOS_PidCtrlBlkInit(),8);STEP115(VOS_FidCtrlBlkInit(),8);
 STEP115(CreateFidsQueque(),9);queue_mask115=0xffeu;
 capture115=0;r=VOS_CreateTask("vos-rtc115",&tid,RTC_TimerTaskFunc,1,3072,args);capture115=-1;
 if(r || !held115[0] || tids115[0]!=tid)goto failed;
 if(!wait_for_completion_timeout(&entered115[0],msecs_to_jiffies(3000)) || completion_done(&returned115[0]) || b535_vos_faulted78()){r=(unsigned)-ETIMEDOUT;goto failed;}
 stage115=10;rc115=0;goto out;
 failed:vendor115=r?r:1;rc115=(r==(unsigned)-ETIMEDOUT)?-ETIMEDOUT:-EIO;
 b535_vos_fault_latch78(0x11500002,stage115,rc115,NULL,0);
 /* Partial contexts/resources retained. Real terminal fault closes gates if a
  * core task escaped but initialization cannot publish usable state. */
 if(backend115){cleanup115=b535_sw104_quiesce();if(!cleanup115)backend115=0;}
 out:atomic_set(&attempted115,2);mutex_unlock(&control115);return rc115;
#undef STEP115
}
int b535_vos115_service_phase(unsigned f,enum VOS_INIT_PHASE_DEFINE phase,Init_Fun_Type fn,struct module *owner)
{
 unsigned i,r=0;int ret=0;
 if(!capable(CAP_SYS_ADMIN))return -EPERM;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 if(f==0 || f>=12 || (unsigned)phase>VOS_IP_BROADCAST_STATE)return -EINVAL;
 if(f!=5 && f!=6 && f!=7 && f!=9)return -EOPNOTSUPP; /* only source-proven selected service bindings */
 mutex_lock(&control115);
 if(!b535115_core_ready()){ret=-EAGAIN;goto out;}
 if((running115|failed115)&(1u<<f)){ret=-EBUSY;goto out;}
 if(next_phase115[f]!=(unsigned)phase){ret=-EPROTO;goto out;}
 if(!code_owner115(owner,(void*)fn) || (owner && READ_ONCE(owner->state)!=MODULE_STATE_LIVE)){ret=-EINVAL;goto out;}
 if(bound115[f] && (owners115[f]!=owner || fid_init115[f]!=fn)){ret=-EBUSY;goto out;}
 if(!bound115[f]){if(owner && !try_module_get(owner)){ret=-ENODEV;goto out;}owners115[f]=owner;bound115[f]=true;fid_init115[f]=fn;vos_FidCtrlBlk[f].InitFunc=fn;clients115++;}
 phase_task115=current;phase_fid115=f;r=fn(phase);
 if(r || b535_vos_faulted78())goto failed;
 for(i=0;i<ARRAY_SIZE(pairs115);i++)if(pairs115[i].fid==f){
  unsigned pid=pairs115[i].pid;VOS_PID_RECORD*p=&vos_PidRecords[pid-VOS_PID_DOPRAEND];
  if(p->Fid!=(int)f || p->Pid!=(int)pid || p->MsgFunction==MsgProcFuncDefault || !code_owner115(owner,(void*)p->MsgFunction)){r=1;goto failed;}
  if(pid==65541 && p->InitFunc==PidInitFuncDefault)continue; /* proven native NULL-init service */
  if(p->InitFunc==PidInitFuncDefault || !code_owner115(owner,(void*)p->InitFunc)){r=1;goto failed;}
  r=p->InitFunc(phase);if(r || b535_vos_faulted78())goto failed;
 }
 next_phase115[f]++;if(phase==VOS_IP_BROADCAST_STATE)complete115|=1u<<f;
 goto out;
 failed:failed115|=1u<<f;vendor115=r;ret=-EIO;
 b535_vos_fault_latch78(0x11500004,f,r,NULL,0);
 if(backend115){cleanup115=b535_sw104_quiesce();if(!cleanup115)backend115=0;}
 out:phase_task115=NULL;mutex_unlock(&control115);return ret;
}
int b535_vos115_start_fid(unsigned f)
{
 unsigned r,tid=~0u;VOS_UINT32 args[4]={0};int ret=0;VOS_FID_CONTROL_BLOCK*p;
 if(!capable(CAP_SYS_ADMIN))return -EPERM;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 if(!f || f>=12)return -EINVAL;
 mutex_lock(&control115);
 if(!b535115_core_ready() || !(complete115&(1u<<f))){ret=-EAGAIN;goto out;}
 if((running115|failed115)&(1u<<f)){ret=-EBUSY;goto out;}
 p=&vos_FidCtrlBlk[f];if(!bound115[f] || !code_owner115(owners115[f],(void*)p->TaskFunction) || p->Priority<1 || p->Priority>99){ret=-EINVAL;goto out;}
 args[0]=p->Qid;args[1]=f;args[3]=VOS_NULL_DWORD;capture115=f;
 r=VOS_CreateTask(p->Name,&tid,p->TaskFunction,p->Priority,p->StackSize,args);capture115=-1;
 if(r || !held115[f] || tids115[f]!=tid){ret=-EIO;vendor115=r;goto failed;}
 p->Tid=tid;r=VOS_RecordFIDTIDInfo(f,tid);if(r){ret=-EIO;vendor115=r;goto failed;}
 running115|=1u<<f; /* real created/recorded task, queries additionally require entry ACK */
 b53595_release_start();
 if(!wait_for_completion_timeout(&entered115[f],msecs_to_jiffies(3000)) || completion_done(&returned115[f]) || b535_vos_faulted78()){ret=-ETIMEDOUT;goto failed;}
 running115|=1u<<f;goto out;
 failed:failed115|=1u<<f;running115&=~(1u<<f);
 b535_vos_fault_latch78(0x11500001,(int)f,ret,NULL,0); /* escaped task: terminal software gates, retained refs */
 if(backend115){cleanup115=b535_sw104_quiesce();if(!cleanup115)backend115=0;}
 out:mutex_unlock(&control115);return ret;
}
/* Terminal close: callbacks/timer are closed; blocked task storage and text
 * references remain permanent. This is not a hardware drain or restart API. */
int b535_vos115_close(void)
{
 int r=0;
 if(!capable(CAP_SYS_ADMIN))return -EPERM;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 mutex_lock(&control115);
 b535_vos_fault_latch78(0x11500005,stage115,0,NULL,0);
 if(backend115){r=b535_sw104_quiesce();cleanup115=r;if(!r)backend115=0;}
 rc115=-ESHUTDOWN;atomic_set(&attempted115,2);
 mutex_unlock(&control115);return r;
}
int b535_vos115_snapshot(struct b535_vos115_status*out)
{
 if(!out)return -EINVAL;
 memset(out,0,sizeof(*out));out->abi=B535_VOS115_ABI;out->stage=READ_ONCE(stage115);out->vendor_error=READ_ONCE(vendor115);out->fault=b535_vos_faulted78();out->backend_live=backend115&&b535_sw104_live115();out->rtc_alive=alive115(0);out->queue_mask=queue_mask115;out->running_mask=0;{unsigned i;for(i=1;i<12;i++)if((READ_ONCE(running115)&(1u<<i)) && !(READ_ONCE(failed115)&(1u<<i)) && alive115(i))out->running_mask|=1u<<i;}out->complete_mask=complete115;out->failed_mask=failed115;out->clients=clients115;return 0;
}
int b535_vos115_session_ready(void){return b535115_pid_ready(65548)&&b535115_pid_ready(65551)&&b535115_pid_ready(65552);}
static int set115(const char*v,const struct kernel_param*p){unsigned n;int r;(void)p;r=kstrtouint(v,0,&n);if(r)return r;return n==1?b535_vos115_start_core():-EINVAL;}
static int get115(char*b,const struct kernel_param*p){struct b535_vos115_status s;(void)p;b535_vos115_snapshot(&s);return scnprintf(b,PAGE_SIZE,"attempt=%d rc=%d cleanup=%d stage=%u vendor=0x%x core=%d backend=%u rtc=%u queues=0x%x complete=0x%x running=0x%x failed=0x%x clients=%u fault=%u scheduler=RTC_FIFO1_SERVICE_NORMAL0\n",atomic_read(&attempted115),rc115,READ_ONCE(cleanup115),s.stage,s.vendor_error,b535115_core_ready(),s.backend_live,s.rtc_alive,s.queue_mask,s.complete_mask,s.running_mask,s.failed_mask,s.clients,s.fault);}
static const struct kernel_param_ops ops115={.set=set115,.get=get115};
module_param_cb(run,&ops115,NULL,0600);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 permanent single VOS software runtime115; explicit v41 core/RTC start, guarded native services");
