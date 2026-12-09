#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "head112.h"
typedef unsigned long long u64;
#define PAGE_SIZE 4096
#define spin_lock_irqsave(lock, flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags))
#define ktime_get_ns() (100000000ULL)
#define scnprintf snprintf
struct kernel_param;
static struct h60_sample {
 u64 time_ns;
 unsigned int active_flags;
 bool values_binary;
} h60_journal[H112_SLOTS];
static struct h112_cache h60_cache;
#include "history-host.inc"
static void sample(unsigned int i) {
 unsigned int slot = h60_cache.next;
 h60_journal[slot] = (struct h60_sample){i * 1000000ULL, i == 10 ? 1 : 0, i != 10};
 assert(h112_cache_account(&h60_cache) >= 0);
}
int main(void) {
 char buf[PAGE_SIZE];
 h60_history_get(buf, NULL);
 assert(!strcmp(buf, "records=0 total=0\n"));
 sample(1);
 h60_history_get(buf, NULL);
 assert(!strcmp(buf, "records=1 total=1\nage_ms=99 values_binary=1 active_flags=0\n"));
 for (unsigned int i=2; i<=10; ++i) sample(i);
 h60_history_get(buf, NULL);
 assert(!strncmp(buf, "records=8 total=10\nage_ms=97 ", 29));
 assert(!strstr(buf, "age_ms=99 ") && !strstr(buf, "age_ms=98 "));
 assert(strstr(buf, "age_ms=90 values_binary=0 active_flags=1\n"));
 puts("H60 empty, partial, and wrap: passed");
}
