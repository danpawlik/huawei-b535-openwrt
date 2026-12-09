#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "head60.h"
typedef uint8_t u8;
typedef uint32_t u32;
static u32 get_unaligned_le32(const u8 *p)
{
 return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
#include "gate-host.inc"
int main(void)
{
 u8 req[36] = { [4]=13, [6]=1, [20]=0x32, [21]=0x10, [22]=1, [24]=13, [26]=1 };
 assert(lcacell_query_allowed(req, sizeof(req), H60_RECEIVER, 0x11033));
 assert(!lcacell_query_allowed(req, sizeof(req), H60_RECEIVER, 0));
 assert(!lcacell_query_allowed(req, sizeof(req)-1, H60_RECEIVER, 0x11033));
 req[20] = 0x34;
 assert(!lcacell_query_allowed(req, sizeof(req), H60_RECEIVER, 0x11033));
 puts("LCACELL request filter: 4 checks passed");
}
