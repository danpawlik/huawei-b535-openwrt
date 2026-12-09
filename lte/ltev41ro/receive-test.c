
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define U64_MAX UINT64_MAX
#define CHAN 7
#define spin_lock_irqsave(l, f) ((f) = 0)
#define spin_unlock_irqrestore(l, f) ((void)(f))
static uint64_t receive_budget_hits, receive_retries;
static bool serial_reuse_fault, cycle_busy, blocked, armed;
static int result, transport_error, done;
static struct request { int result; } *pending;
static void cache_invalidate(void) {}
static void complete(int *d) { ++*d; }
static int remaining, terminal, calls;
static int consume(void) {
 ++calls;
 if (remaining > 0) { --remaining; return 1; }
 return terminal;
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

int main(void) {
 remaining = 63;
 receive(CHAN, 0, 0);
 assert(calls == 64 && receive_budget_hits == 0 && !blocked);
 remaining = 64; calls = 0;
 receive(CHAN, 0, 0);
 assert(calls == 64 && receive_budget_hits == 1 && !blocked);
 remaining = 65; calls = 0;
 receive(CHAN, 0, 0);
 assert(calls == 64 && remaining == 1 && receive_budget_hits == 2);
 terminal = -EAGAIN;
 receive(CHAN, 0, 0);
 assert(!remaining && receive_retries == 1 && !blocked);
 receive_retries = U64_MAX;
 receive(CHAN, 0, 0);
 assert(receive_retries == U64_MAX && !blocked);
 puts("OK receive budget, deferred work, retry, saturation");
}
