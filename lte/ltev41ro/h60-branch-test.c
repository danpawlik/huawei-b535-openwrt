
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "head60.h"
#define U64_MAX UINT64_MAX
#define CHAN 1
#define memzero_explicit(ptr, size) memset(ptr, 0, size)
typedef uint8_t u8;
static unsigned peek_copy;
static unsigned char frame[32+H60_WIRE], h60_journal[H112_SLOTS][H60_WIRE];
static struct h60_report h60_last;
static struct h112_cache h60_cache;
static uint64_t h60_short_copy, h60_decode_rejected;
static bool h60_known, ownership_fault;
static int read_result, decoder, reads;
int head60_decode(const h112_u8 *data, h112_u32 n, struct h60_report *out) {
 (void)data; (void)n;
 out->values_binary = 1;
 return decoder;
}
static int fake_read(unsigned channel, unsigned char *dst, unsigned n) {
 assert(channel == CHAN);
 ++reads;
 memcpy(dst, frame + 32, n);
 return n;
}
static const struct { int (*read)(unsigned, unsigned char *, unsigned); } provider = { fake_read };
static const __typeof__(provider) *icc_ops = &provider;
static int call(void) {
 unsigned h[14] = { [1]=H60_WIRE, [9]=H60_SENDER, [11]=H60_RECEIVER, [13]=H60_MSG };
 if(h[1]==H60_WIRE && h[9]==H60_SENDER && h[11]==H60_RECEIVER && h[13]==H60_MSG) {
  struct h60_report ca;
  u8 actual[H60_WIRE];
  int rc=-EBUSY;
  unsigned slot=h60_cache.next;
  memset(actual,0,sizeof(actual));memset(&ca,0,sizeof(ca));
  if (peek_copy < 32 + H60_WIRE) {
   if (h60_short_copy != U64_MAX) h60_short_copy++;
   goto ca_out;
  }
  if (head60_decode(frame+32,h[1],&ca)!=H112_OK) {
   if (h60_decode_rejected != U64_MAX) h60_decode_rejected++;
   goto ca_out;
  }
  read_result=icc_ops->read(CHAN,actual,H60_WIRE);
  if(read_result!=(int)H60_WIRE){ownership_fault=true;rc=-EIO;goto ca_out;}
  if(memcmp(actual,frame+32,H60_WIRE)){ownership_fault=true;rc=-EUCLEAN;goto ca_out;}
  if(h112_cache_account(&h60_cache)<0){ownership_fault=true;rc=-EUCLEAN;goto ca_out;}
  memcpy(h60_journal[slot],actual,H60_WIRE);
  h60_last=ca;h60_known=true;rc=1;
ca_out:
  memzero_explicit(actual,sizeof(actual));memzero_explicit(&ca,sizeof(ca));
  memzero_explicit(frame,sizeof(frame));return rc;
 }
 return 0;
}
int main(void) {
 assert(call() == -EBUSY && h60_short_copy == 1 && reads == 0);
 assert(!h60_known && h60_cache.total == 0);
 peek_copy = 32 + H60_WIRE;
 decoder = H112_NOT_OWNED;
 assert(call() == -EBUSY && h60_decode_rejected == 1 && reads == 0);
 assert(!h60_known && h60_cache.total == 0);
 decoder = H112_OK;
 assert(call() == 1 && reads == 1);
 assert(h60_known && h60_cache.total == 1 && h60_last.values_binary == 1);
 assert(!ownership_fault && h60_short_copy == 1 && h60_decode_rejected == 1);
 puts("OK H60 short copy, decoder rejection, accepted report");
}
