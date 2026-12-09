#include "b535_vos_fault78.h"
#include "b535_profile72.h"
#include <linux/atomic.h>
#include "b535_context.h"
extern unsigned VOS_MemInit(void), VOS_TimerCtrlBlkInit(void);
extern unsigned RTC_TimerCtrlBlkInit(void), VOS_PidCtrlBlkInit(void);
extern unsigned VOS_FidCtrlBlkInit(void), CreateFidsQueque(void);
extern void VOS_SemCtrlBlkInit(void), VOS_QueueCtrlBlkInit(void);
extern void VOS_TaskCtrlBlkInit(void);
static atomic_t claimed = ATOMIC_INIT(0);
#define CONTEXT_INVALID 0xb5350001u
#define CONTEXT_ALREADY_ATTEMPTED 0xb5350002u
/* Fail closed after every fallible prerequisite. A partial pool/queue setup
 * cannot safely be rolled back by the supplied vendor code. */
unsigned b535_vos_context_init(struct b535_context_result *r)
{
 int __b535_fault_entry __attribute__((unused)) = ({ if (b535_vos_faulted78()) { return 1u /* VOS_ERR */; } 0; });

 unsigned rc;
 if (!r) return CONTEXT_INVALID;
 if (atomic_cmpxchg(&claimed, 0, 1)) return CONTEXT_ALREADY_ATTEMPTED;
 r->stage = B535_CTX_FRESH; r->vendor_error = 0;
#define CHECK(call,done) do { rc=(call); if(!rc && b535_vos_faulted78())rc=1u; if(rc) { r->vendor_error=rc; return rc; } r->stage=(done); } while(0)
 CHECK(VOS_MemInit(), B535_CTX_MEM);
 VOS_SemCtrlBlkInit(); if(b535_vos_faulted78()){r->vendor_error=1u;return 1u;} r->stage=B535_CTX_SEM;
 VOS_QueueCtrlBlkInit(); if(b535_vos_faulted78()){r->vendor_error=1u;return 1u;} r->stage=B535_CTX_QUEUE;
 VOS_TaskCtrlBlkInit(); if(b535_vos_faulted78()){r->vendor_error=1u;return 1u;} r->stage=B535_CTX_TASK;
 CHECK(VOS_TimerCtrlBlkInit(), B535_CTX_TIMER);
 CHECK(RTC_TimerCtrlBlkInit(), B535_CTX_RTC);
 CHECK(VOS_PidCtrlBlkInit(), B535_CTX_PID);
 CHECK(VOS_FidCtrlBlkInit(), B535_CTX_FID);
 CHECK(CreateFidsQueque(), B535_CTX_QUEUES);
 return 0;
#undef CHECK
}
