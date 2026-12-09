#ifndef B535_VOS_FAULT78_H
#define B535_VOS_FAULT78_H
#include <linux/types.h>
struct b535_vos_fault_record78 { u32 mod_id,arg1,arg2; unsigned long data; u32 length; };
int b535_vos_faulted78(void);
void b535_vos_fault_latch78(u32 mod,u32 a,u32 b,char *data,u32 len);
/* Returns EAGAIN while first record publishes, ENOENT before any fault. */
int b535_vos_fault_snapshot78(struct b535_vos_fault_record78 *out);
/* No reset/recovery API. Retain pools/tasks/queues/mappings after a fault. */
#endif
