/* Own source reconstruction of observed B535 ARM allocation behavior.
 * Experimental: callers must serialize slot operations and stop using old
 * pointers before resize/free. Native code provides no observed locking.
 * Slot cache ownership/reinitialization with the full WiFi stack is unverified.
 */
#include <linux/slab.h>
#include <linux/interrupt.h>
#include <linux/export.h>
#include <linux/types.h>
struct b535_reserve_slot { u32 state, index, size; void *pointer; };
static struct b535_reserve_slot slots[16];
static void *reserve_alloc(u32 size)
{
 return kmalloc(size, in_interrupt() || irqs_disabled() ? GFP_ATOMIC : GFP_KERNEL);
}
void *plat_kmalloc_reserve(u32 index, u32 size)
{
 struct b535_reserve_slot *s;
 void *p;
 if (index >= ARRAY_SIZE(slots) || !size)
  return NULL;
 s = &slots[index];
 if (s->state == 1 && s->pointer) {
  if (s->size == size)
   return s->pointer;
  kfree(s->pointer);
  p = reserve_alloc(size);
  if (!p) {
   s->state = s->index = s->size = 0;
   s->pointer = NULL;
   return NULL;
  }
  s->size = size;
  s->pointer = p;
  return p;
 }
 if (s->state || s->pointer)
  return NULL;
 p = reserve_alloc(size);
 if (!p)
  return NULL;
 s->state = 1;
 s->index = index;
 s->size = size;
 s->pointer = p;
 return p;
}
EXPORT_SYMBOL(plat_kmalloc_reserve);
int plat_kfree_reserve(u32 index)
{
 struct b535_reserve_slot *s;
 if (index >= ARRAY_SIZE(slots))
  return -1;
 s = &slots[index];
 if (s->state != 1 || !s->pointer)
  return -1;
 kfree(s->pointer);
 s->state = s->index = s->size = 0;
 s->pointer = NULL;
 return 0;
}
EXPORT_SYMBOL(plat_kfree_reserve);
