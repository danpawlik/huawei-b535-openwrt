/* SPDX-License-Identifier: GPL-2.0 */
#include "b535_owned_stage.h"
#include "dl164.h"
#include <linux/errno.h>
#include <linux/string.h>
/* No initcall, user interface, default provider or metadata-derived success. */
static DEFINE_MUTEX(proof_lock);
static struct b535_owned_stage_proof owned_proof;
static int validate(const struct b535_owned_stage_proof *p)
{
 int ret;
 if (!b535_icc58_providers_ready() || !b535_ipf_resources_ready() ||
     !b535_psam_resources_ready()) return -EAGAIN;
 if (b535_ipf164_healthy() || b535_psam164_healthy()) return -EAGAIN;
 ret = p->resources(p->context);
 if (!ret) ret = p->fresh_buffers(p->context);
 if (!ret) ret = p->descriptors(p->context);
 if (!ret) ret = p->start(p->context);
 return ret > 0 ? -EINVAL : ret;
}
int b535_owned_stage_qualify(const struct b535_owned_stage_proof *p)
{
 int ret;
 if (in_interrupt() || irqs_disabled()) return -EWOULDBLOCK;
 if (IS_ENABLED(CONFIG_SMP)) return -EOPNOTSUPP;
 if (!p || !p->owner || p->owner->state != MODULE_STATE_LIVE || !p->resources || !p->fresh_buffers ||
     !p->descriptors || !p->start) return -EINVAL;
 /* Validators and callback lifetime cannot disappear after admission. */
 if (!within_module_core((unsigned long)p->resources, p->owner) ||
     !within_module_core((unsigned long)p->fresh_buffers, p->owner) ||
     !within_module_core((unsigned long)p->descriptors, p->owner) ||
     !within_module_core((unsigned long)p->start, p->owner)) return -EINVAL;
 mutex_lock(&proof_lock);
 if (owned_proof.owner) { ret = -EBUSY; goto out; }
 if (!try_module_get(p->owner)) { ret = -ENODEV; goto out; }
 ret = validate(p);
 if (ret) module_put(p->owner);
 else owned_proof = *p; /* permanent pin: no unsafe revoke while DMA lives */
out:
 mutex_unlock(&proof_lock);
 return ret;
}
int b535_owned_stage_validate(void)
{
 int ret;
 if (in_interrupt() || irqs_disabled()) return -EWOULDBLOCK;
 mutex_lock(&proof_lock);
 /* Drop proof_lock before entering the engine: no proof/engine lock cycle.
  * Module proof remains permanently pinned and retains its original path. */
 if (!owned_proof.owner) {
  mutex_unlock(&proof_lock);
  return dl164_validate_owned();
 }
 ret = validate(&owned_proof);
 mutex_unlock(&proof_lock);
 return ret;
}

EXPORT_SYMBOL_GPL(b535_owned_stage_qualify);
