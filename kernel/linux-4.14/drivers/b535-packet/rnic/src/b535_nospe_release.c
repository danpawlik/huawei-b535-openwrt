#include "b535_nospe_release.h"
#ifdef B535_HOSTPOOL_USER
#include "host_skb.h"
#else
#include <linux/skbuff.h>
#endif

/* IMM_ZcFree. Host-owned unmapped skbs only. A refusal leaves the skb
 * with the caller: no lease slot is overwritten and nothing is freed.
 */
void b535_nospe_release(struct sk_buff *skb)
{
	(void)b535_hostpool_release(skb);
}
