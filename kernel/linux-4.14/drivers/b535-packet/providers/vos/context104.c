#include <linux/errno.h>
#include "b535_context.h"
#include "hrtimer104.h"
/* Explicit guarded control-block-only entry: no task, timer or service starts.
 * A partial vendor context is retained, never reset or declared initialized. */
int b535_sw104_context_init(struct b535_context_result *result,int *cleanup_error)
{
 int rc;unsigned vendor;
 if(!result || !cleanup_error)return -EINVAL;
 *cleanup_error=0;result->stage=B535_CTX_FRESH;result->vendor_error=0;
 rc=b535_sw104_init();if(rc)return rc;
 vendor=b535_vos_context_init(result);
 if(vendor){*cleanup_error=b535_sw104_quiesce();return -EIO;}
 return 0;
}
