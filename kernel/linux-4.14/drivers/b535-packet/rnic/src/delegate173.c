/* GPL-2.0-only: builtin CONFIG delegation, no DMA/service/START admission. */
#include <linux/errno.h>
#include "../../packet/profile/dl164.h"
#include "../../packet/profile/b535_owned_stage.h"
#include "delegate173.h"
static unsigned delegated;
int b535173_delegate_selected(void) { return delegated; }
int b535173_delegate_config(void)
{
 struct dl164_status s;
 int r=dl164_query(&s);
 if(r)return r;
 if(s.version!=164 || !s.prepared || !s.claimed ||
    s.allocated!=DL164_POOL || s.fault || s.started ||
    !b535_ipf_resources_ready() || !b535_psam_resources_ready())return -EAGAIN;
 return 0;
}
int b535173_bootstrap(void)
{
 int r=b535173_delegate_config();
 if(r)return r;
 if(delegated)return -EALREADY;
 r=dl164_ads_attach_builtin();
 if(!r)delegated=1;
 return r;
}
/* CONFIG callbacks never run the old ring reader or a service pass. */
void b535173_delegate_event(void) { }
int b535173_reset_unsupported(unsigned phase)
{ (void)phase; return -EOPNOTSUPP; }
