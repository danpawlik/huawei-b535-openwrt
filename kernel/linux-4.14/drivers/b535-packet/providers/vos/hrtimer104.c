/* GPL-2.0: explicitly non-native, UP awake-only VOS one-shot Linux backend. */
#include <linux/hrtimer.h>
#include <linux/timer.h>
#include <linux/spinlock.h>
#include <linux/interrupt.h>
#include <linux/errno.h>
#include <linux/math64.h>
#include <linux/suspend.h>
#include <bsp_hardtimer.h>
#include <bsp_slice.h>
#include "hrtimer104.h"
#define RATE104 32764u
static DEFINE_SPINLOCK(lock104);
static struct hrtimer timer104;
static enum { COLD104, LIVE104, CLOSED104 } state104;
static bool armed104,inflight104,attempted104,pm_registered104;
static u64 generation104,delivered104;
static ktime_t deadline104;
static unsigned count104;
static FUNCPTR_1 routine104;
static int arg104;
static enum hrtimer_restart expire104(struct hrtimer *timer)
{
 unsigned long flags;FUNCPTR_1 fn=NULL;int arg=0;u64 generation=0;
 spin_lock_irqsave(&lock104,flags);
 if(state104==LIVE104 && armed104){
  armed104=false;inflight104=true;fn=routine104;arg=arg104;
  generation=generation104;delivered104=generation;
 }
 spin_unlock_irqrestore(&lock104,flags);
 /* Never invoke VOS under backend lock; VOS may stop/rearm this timer while
  * holding its own IRQ-save lock. UP hardirq means no parallel VOS callback. */
 if(fn)fn(arg);
 spin_lock_irqsave(&lock104,flags);
 if(generation)inflight104=false; /* Never clear armed/new-generation state. */
 spin_unlock_irqrestore(&lock104,flags);
 return HRTIMER_NORESTART;
}
static int pm104(struct notifier_block *nb,unsigned long event,void *unused)
{
 /* This awake profile refuses system suspend/hibernate while bound, rather
  * than claiming native wake-from-suspend or CLOCK_BOOTTIME semantics. */
 if(event==PM_SUSPEND_PREPARE || event==PM_HIBERNATION_PREPARE || event==PM_RESTORE_PREPARE)
  return NOTIFY_BAD;
 return NOTIFY_DONE;
}
static struct notifier_block pm_nb104={.notifier_call=pm104};
int b535_sw104_init(void)
{
 unsigned long flags;int r;
 BUILD_BUG_ON(sizeof(struct hrtimer)!=48);
 BUILD_BUG_ON(__alignof__(struct hrtimer)!=8);
 BUILD_BUG_ON(offsetof(struct hrtimer,node)!=0);
 BUILD_BUG_ON(offsetof(struct hrtimer,_softexpires)!=24);
 BUILD_BUG_ON(offsetof(struct hrtimer,function)!=32);
 BUILD_BUG_ON(offsetof(struct hrtimer,base)!=36);
 BUILD_BUG_ON(offsetof(struct hrtimer,state)!=40);
 BUILD_BUG_ON(offsetof(struct hrtimer,is_rel)!=41);
 BUILD_BUG_ON(sizeof(struct timer_list)!=24);
 BUILD_BUG_ON(offsetof(struct timer_list,expires)!=8);
 BUILD_BUG_ON(offsetof(struct timer_list,function)!=12);
 BUILD_BUG_ON(offsetof(struct timer_list,data)!=16);
 BUILD_BUG_ON(offsetof(struct timer_list,flags)!=20);
 BUILD_BUG_ON(CLOCK_MONOTONIC!=1 || HRTIMER_MODE_ABS!=0 || HRTIMER_NORESTART!=0);
 if(IS_ENABLED(CONFIG_SMP) || IS_ENABLED(CONFIG_PREEMPT_RT_FULL))return -EOPNOTSUPP;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 if(bsp_get_slice_freq()!=RATE104)return -ERANGE;
 spin_lock_irqsave(&lock104,flags);
 if(attempted104){spin_unlock_irqrestore(&lock104,flags);return -EALREADY;}
 attempted104=true;
 spin_unlock_irqrestore(&lock104,flags);
 /* Caller must serialize initial bind against an already-entered system
  * sleep transition. Registration vetoes every subsequent prepare event. */
 r=register_pm_notifier(&pm_nb104);if(r)return r;
 pm_registered104=true;
 hrtimer_init(&timer104,CLOCK_MONOTONIC,HRTIMER_MODE_ABS);
 timer104.function=expire104;
 spin_lock_irqsave(&lock104,flags);state104=LIVE104;spin_unlock_irqrestore(&lock104,flags);
 return 0;
}
int mdrv_timer_start(unsigned int id,FUNCPTR_1 fn,int arg,unsigned int count,
                     DRV_TIMER_MODE_E mode,DRV_TIMER_UNIT_E unit)
{
 unsigned long flags;u64 ns;s64 now;int r;
 if(id!=7)return -ENODEV;
 if(!fn || mode!=TIMER_ONCE_COUNT || unit!=TIMER_UNIT_NONE)return -EINVAL;
 if(count<2)count=2;
 ns=div_u64((u64)count*NSEC_PER_SEC+RATE104-1,RATE104);
 spin_lock_irqsave(&lock104,flags);
 if(state104!=LIVE104){spin_unlock_irqrestore(&lock104,flags);return -ESHUTDOWN;}
 now=ktime_to_ns(ktime_get());
 if(now<0 || ns>(u64)KTIME_MAX-(u64)now){spin_unlock_irqrestore(&lock104,flags);return -ERANGE;}
 /* Nonblocking even from own callback/VOS lock. UP guarantees -1 denotes
  * this same callback, not a callback blocked on another CPU's VOS lock. */
 r=hrtimer_try_to_cancel(&timer104);
 if(r<0 && !inflight104){spin_unlock_irqrestore(&lock104,flags);return -EBUSY;}
 generation104++;if(!generation104)generation104++;
 routine104=fn;arg104=arg;count104=count;deadline104=ns_to_ktime((u64)now+ns);armed104=true;
 hrtimer_start(&timer104,deadline104,HRTIMER_MODE_ABS);
 spin_unlock_irqrestore(&lock104,flags);return 0;
}
int mdrv_timer_stop(unsigned int id)
{
 unsigned long flags;int r;
 if(id!=7)return -ENODEV;
 spin_lock_irqsave(&lock104,flags);
 if(state104!=LIVE104){spin_unlock_irqrestore(&lock104,flags);return -ESHUTDOWN;}
 r=hrtimer_try_to_cancel(&timer104);
 if(r<0 && !inflight104){spin_unlock_irqrestore(&lock104,flags);return -EBUSY;}
 armed104=false;generation104++;if(!generation104)generation104++;
 spin_unlock_irqrestore(&lock104,flags);return 0;
}
int mdrv_timer_get_rest_time(unsigned int id,unsigned int unit,unsigned int *rest)
{
 unsigned long flags;s64 ns;u64 ticks=0;
 if(id!=7)return -ENODEV;
 if(!rest || unit!=TIMER_UNIT_NONE)return -EINVAL;
 spin_lock_irqsave(&lock104,flags);
 if(state104!=LIVE104){spin_unlock_irqrestore(&lock104,flags);return -ESHUTDOWN;}
 ns=ktime_to_ns(ktime_sub(deadline104,ktime_get()));
 if(armed104 && ns>0)ticks=div_u64((u64)ns*RATE104+NSEC_PER_SEC-1,NSEC_PER_SEC);
 /* Upward ns rounding may add <1 count; never report above actual load. */
 if(ticks>count104)ticks=count104;
 *rest=(unsigned)ticks;
 spin_unlock_irqrestore(&lock104,flags);return 0;
}
unsigned mdrv_timer_get_normal_timestamp(void){return bsp_get_slice_value();}
unsigned mdrv_timer_get_hrt_timestamp(void){return bsp_get_slice_value_hrt();}
int b535_sw104_quiesce(void)
{
 unsigned long flags;int r;
 if(in_interrupt() || irqs_disabled())return -EWOULDBLOCK;
 /* Caller must not hold VOS lock or wait for VOS delivery here. Closing state
  * first rejects callback/process rearm before the only blocking join. */
 spin_lock_irqsave(&lock104,flags);
 if(state104!=LIVE104){spin_unlock_irqrestore(&lock104,flags);return -ESHUTDOWN;}
 state104=CLOSED104;armed104=false;generation104++;
 spin_unlock_irqrestore(&lock104,flags);
 hrtimer_cancel(&timer104);
 if(pm_registered104){r=unregister_pm_notifier(&pm_nb104);if(r)return r;pm_registered104=false;}
 return 0;
}

int b535_sw104_live115(void){unsigned long f;int r;spin_lock_irqsave(&lock104,f);r=(state104==LIVE104);spin_unlock_irqrestore(&lock104,f);return r;}
