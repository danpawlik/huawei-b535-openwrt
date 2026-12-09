#ifndef B535_CONTEXT_H
#define B535_CONTEXT_H
/* Permanent built-in storage. No reset/unload/retry after partial initialization. */
enum b535_context_stage { B535_CTX_FRESH, B535_CTX_MEM, B535_CTX_SEM,
 B535_CTX_QUEUE, B535_CTX_TASK, B535_CTX_TIMER, B535_CTX_RTC,
 B535_CTX_PID, B535_CTX_FID, B535_CTX_QUEUES };
struct b535_context_result { unsigned stage; unsigned vendor_error; };
unsigned b535_vos_context_init(struct b535_context_result *result);
/* This API initializes only control blocks and queues. It creates no tasks,
 * starts no timer and releases no startup semaphore. RTC context invokes the
 * genuine mdrv_timer_debug_register dependency; it must be supplied by BSP.
 * All LTE service initialization (TAF, USIM, NV included) is still required. */
#endif
