#ifndef B535_RUNTIME115_H
#define B535_RUNTIME115_H
#include <linux/module.h>
#include "vos.h"
/* Explicit port scheduler: coreRTC SCHED_FIFO/1, serviceFID SCHED_NORMAL/0.
 * Native numeric priority stored in VOS metadata is not Linux FIFO policy. */
#define B535_VOS115_RTC_LINUX_FIFO_PRIORITY 1
#define B535_VOS115_SERVICE_LINUX_NORMAL_PRIORITY 0
#define B535_VOS115_ABI 0x11500001u
struct b535_vos115_status { unsigned abi,stage,vendor_error,fault,backend_live,rtc_alive,queue_mask,running_mask,complete_mask,failed_mask,clients; };
int b535_vos115_snapshot(struct b535_vos115_status*);
int b535_vos115_start_core(void);
int b535_vos115_close(void);
/* NULL owner means permanent core text in builtin builds only.
 * Selected FIDs5/6/7/9 only. Phase0..10 in order, real init handlers and
 * LIVE owner pinned permanently. No tasks started by a phase call. */
int b535_vos115_service_phase(unsigned fid,enum VOS_INIT_PHASE_DEFINE phase,Init_Fun_Type fid_init,struct module*owner);
int b535_vos115_start_fid(unsigned fid);
int b535_vos115_session_ready(void);
int b535115_core_ready(void);
int b535115_profile_pid(unsigned pid);
int b535115_callback_owner(unsigned pid,void*fn);
int b535115_pid_ready(unsigned pid);
int b535115_task_valid(unsigned tid);
int b535115_registration(unsigned fid,void *init,void *message,int pid_registration);
#endif
