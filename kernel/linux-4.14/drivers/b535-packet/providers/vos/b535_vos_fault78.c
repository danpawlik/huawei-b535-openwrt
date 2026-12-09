/* Explicit reduced OpenWrt VOS fault policy. Native system_error returns after
 * exception registration; this profile retains resources and gates VOS work,
 * without claiming a modem reset, engine stop, or system-wide quiescence. */
#include <linux/atomic.h>
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/compiler.h>
#include <asm/barrier.h>
#include "b535_vos_fault78.h"
/* 0 healthy, 1 gates closed/record publishing, 2 immutable first record. */
static atomic_t fault_state78=ATOMIC_INIT(0);
static struct b535_vos_fault_record78 first_fault78;
int b535_vos_faulted78(void) { return atomic_read(&fault_state78)!=0; }
void b535_vos_fault_latch78(u32 mod,u32 a,u32 b,char *data,u32 len)
{
 if(atomic_cmpxchg(&fault_state78,0,1))return;
 first_fault78.mod_id=mod;first_fault78.arg1=a;first_fault78.arg2=b;
 first_fault78.data=(unsigned long)data;first_fault78.length=len;
 /* Never dereference caller data after suspected corruption. No allocation,
  * checked-copy recursion, MMIO, IPC, wakeup, panic or hardware disable. */
 smp_wmb();atomic_set(&fault_state78,2);
 pr_err("b535-vos78: FAULT mod=%08x args=%08x/%08x data=%p len=%u; VOS gates closed, resources retained; hardware stop NOT performed\n",mod,a,b,data,len);
}
int b535_vos_fault_snapshot78(struct b535_vos_fault_record78 *out)
{
 int state;
 if(!out)return -EINVAL;
 state=atomic_read(&fault_state78);
 if(!state)return -ENOENT;
 if(state!=2)return -EAGAIN;
 smp_rmb();*out=first_fault78;return 0;
}
