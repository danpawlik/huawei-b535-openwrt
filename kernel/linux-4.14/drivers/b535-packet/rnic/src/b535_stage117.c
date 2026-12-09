#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/capability.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/errno.h>
#include <linux/string.h>
#include "mdrv_ipf_comm.h"
#include "runtime115.h"
#include "AdsInit.h"
#include "AdsCtx.h"
#include "RnicInit.h"
#include "RnicCtx.h"
#include "b535_hostpool.h"
#include "b535_stage117_gate.h"
#include "b535_owner119.h"
#include "b535_pdp_diag.h"
#include "../../packet/profile/dl164.h"
#include "b535_services117.h"

/* 115 pair table: RNIC 65548 and ADS_UL 65551 are FID 5. ADS_DL 65552 is FID 6. */
#define B535117_FID_UL 5u
#define B535117_FID_DL 6u

int b535_ipf_ops_rc = 0x505E0003;
extern unsigned int b535_ads_nv_read_rc;
extern void b535_ipf_ul_diagnostic(unsigned int *no_slots, unsigned int *rejected);

static int b535117_attempted;
static int b535117_services_attempted;
static int b535117_services_rc = -EAGAIN;
static int b535117_start_rc = -EAGAIN;
unsigned b535117_tasks;
static struct b535_vos115_status b535117_vos;

extern int b535_ads_config_nv_preflight(void);
extern int rnic_iface_wake;
#include "delegate173.h"
#include "../../providers/nv/b535_nv_core.h"
#include <linux/moduleparam.h>
#include <linux/interrupt.h>

/* CONFIG only: exact permanent FID callbacks, no FID tasks or START phases. */
static int b535117_config_builtin(void)
{
 struct b535_nv_status nv;
 unsigned i;
 int rc;
 if (!uid_eq(current_euid(), GLOBAL_ROOT_UID) || !capable(CAP_SYS_ADMIN))
  return -EPERM;
 if (system_state != SYSTEM_RUNNING || in_interrupt() || irqs_disabled())
  return -EAGAIN;
 if (b535117_attempted) return -EALREADY;
 rc = b535_vos115_snapshot(&b535117_vos);
 if (rc) return rc;
 rc = b535117_accept_core(b535117_vos.abi, b535117_vos.stage,
       b535117_vos.fault, b535117_vos.backend_live, b535117_vos.rtc_alive);
 if (rc) return rc;
 if (b535117_vos.clients || b535117_vos.running_mask ||
     b535117_vos.complete_mask || b535117_vos.failed_mask) return -EBUSY;
 /* Check every native context before RNIC_InitCtx can clear device pointers. */
 for (i=0; i<RNIC_RMNET_ID_BUTT; i++)
  if (RNIC_GET_SPEC_NET_CTX(i)->pstPriv) return -EBUSY;
 if (rnic_iface_wake) return -EBUSY;
 rc = b535173_delegate_config();
 if (rc) return rc;
 memset(&nv, 0, sizeof(nv));
 b535_nv_trigger_2337(&nv);
 if (nv.read_rc || !nv.rx_type_valid) return -EAGAIN;
 rc = b535_ads_config_nv_preflight();
 if (rc) return rc;
 rc = b535173_bootstrap();
 if (rc) return rc;
 rc = b535_hostpool_select(B535_HOST_DMA_POLICY);
 if (rc) return rc;
 /* Failed prerequisite reads above are retryable. Partial init below is not. */
 b535117_attempted = 1;
 rc = b535_vos115_service_phase(B535117_FID_UL, VOS_IP_LOAD_CONFIG,
                               ADS_UL_FidInit, NULL);
 if (!rc)
  rc = b535_vos115_service_phase(B535117_FID_DL, VOS_IP_LOAD_CONFIG,
                                ADS_DL_FidInit, NULL);
 b535_vos115_snapshot(&b535117_vos);
 b535117_start_rc = rc;
 return rc;
}
static int b535117_config_set(const char *value, const struct kernel_param *kp)
{
 unsigned command;
 int rc;
 (void)kp;
 if (kstrtouint(value, 0, &command) || command != 1) return -EINVAL;
 b535119_svc_enter();
 rc = b535117_config_builtin();
 b535119_svc_leave();
 return rc;
}
/* owner119 -> runtime115 -> dl164. Workers ACK entry before dispatching
 * owner119 bodies, so holding the service transaction across start is safe. */
static int b535117_services_builtin(void)
{
 struct dl164_status engine;
 int rc, snapshot_rc;
 if (!uid_eq(current_euid(), GLOBAL_ROOT_UID) || !capable(CAP_SYS_ADMIN))
  return -EPERM;
 if (system_state != SYSTEM_RUNNING || in_interrupt() || irqs_disabled())
  return -EAGAIN;
 if (b535117_services_attempted) return -EALREADY;
 if (!b535117_attempted || b535117_start_rc || b535_ipf_ops_rc ||
     !b535173_delegate_selected()) return -EAGAIN;
 rc = b535_vos115_snapshot(&b535117_vos);
 if (rc) return rc;
 rc = b535117_accept_core(b535117_vos.abi, b535117_vos.stage,
       b535117_vos.fault, b535117_vos.backend_live, b535117_vos.rtc_alive);
 if (rc) return rc;
 if (b535117_vos.clients != 2 || b535117_vos.running_mask ||
     b535117_vos.complete_mask || b535117_vos.failed_mask) return -EBUSY;
 rc = b535173_delegate_config();
 if (rc) return rc;
 rc = dl164_query(&engine);
 if (rc) return rc;
 if (engine.version != 164 || !engine.prepared || !engine.claimed ||
     engine.allocated != DL164_POOL || engine.fault || engine.started ||
     !engine.ops_registered || !engine.receiver_bound) return -EAGAIN;
 /* No rollback or retry after the first phase, including task-start failure. */
 b535117_services_attempted = 1;
 rc = b535117_services_run();
 snapshot_rc = b535_vos115_snapshot(&b535117_vos);
 b535117_tasks = !snapshot_rc && !b535117_vos.fault &&
   (b535117_vos.running_mask & ((1u<<5)|(1u<<6))) == ((1u<<5)|(1u<<6));
 if (!rc && snapshot_rc) rc = snapshot_rc;
 if (!rc && !b535117_tasks) rc = -EIO;
 b535117_services_rc = rc;
 return rc;
}
static int b535117_services_set(const char *value, const struct kernel_param *kp)
{
 unsigned command;
 int rc;
 (void)kp;
 if (kstrtouint(value, 0, &command) || command != 1) return -EINVAL;
 b535119_svc_enter();
 rc = b535117_services_builtin();
 b535119_svc_leave();
 return rc;
}
static ssize_t b535117_status_show(struct kobject *kobj, struct kobj_attribute *attr,
				   char *buf)
{
	struct net_device *dev = NULL;
	unsigned carrier = 0, stopped = 0, rmnet = 0;
	unsigned int no_slots, rejected;
	int rc;

	b535_ipf_ul_diagnostic(&no_slots, &rejected);

 rc = b535_vos115_snapshot(&b535117_vos);
 if (rc) {
  b535117_tasks = 0;
  return rc;
 }
 b535117_tasks = !b535117_vos.fault &&
  (b535117_vos.running_mask & ((1u<<5)|(1u<<6))) == ((1u<<5)|(1u<<6));

	(void)kobj;
	(void)attr;
	if (RNIC_GET_SPEC_NET_CTX(RNIC_RMNET_ID_0)->pstPriv)
		dev = RNIC_GET_SPEC_NET_CTX(RNIC_RMNET_ID_0)->pstPriv->pstDev;
	if (dev) {
		rmnet = 1;
		carrier = netif_carrier_ok(dev) ? 1u : 0u;
		stopped = netif_tx_queue_stopped(netdev_get_tx_queue(dev, 0)) ? 1u : 0u;
	}
	return scnprintf(buf, PAGE_SIZE,
		"attempt=%d services_attempt=%d services_rc=%d complete=0x%x running=0x%x failed=0x%x start_rc=%d tasks=%u ipf_ops_rc=%d nv_read_rc=%u rmnet0=%u carrier_on=%u queue_stopped=%u policy=%u abi=0x%x stage=%u fault=%u backend=%u rtc=%u vendor=0x%x session=%d svc_held=%d svc_depth=%d ul_no_slot_queries=%u ul_submit_rejected=%u\n",
		b535117_attempted, b535117_services_attempted, b535117_services_rc,
        b535117_vos.complete_mask, b535117_vos.running_mask, b535117_vos.failed_mask,
        b535117_start_rc, b535117_tasks,
		b535_ipf_ops_rc, b535_ads_nv_read_rc, rmnet, carrier, stopped,
		b535_hostpool_mode(), b535117_vos.abi, b535117_vos.stage,
		b535117_vos.fault, b535117_vos.backend_live, b535117_vos.rtc_alive,
		b535117_vos.vendor_error, b535_vos115_session_ready(),
		b535119_svc_held(), b535119_svc_depth(), no_slots, rejected);
}


static int b535117_config_get(char *buf, const struct kernel_param *kp)
{
 int rc;
 (void)kp;
 b535119_svc_enter();
 rc = b535117_status_show(NULL, NULL, buf);
 b535119_svc_leave();
 return rc;
}
static const struct kernel_param_ops config_ops = {
 .set = b535117_config_set, .get = b535117_config_get,
};
module_param_cb(config_builtin, &config_ops, NULL, 0600);
static const struct kernel_param_ops services_ops = {
 .set = b535117_services_set, .get = b535117_config_get,
};
module_param_cb(services_builtin, &services_ops, NULL, 0600);
/* Existing typed getter, raw diagnostic fields only. */
static int b535117_pdp_get(char *buf, const struct kernel_param *kp)
{
 struct b535_pdp_diag d;
 int rc;
 (void)kp;
 b535119_svc_enter();
 rc = b535_rnic_v41_pdp_diag(RNIC_RMNET_ID_0, &d);
 b535119_svc_leave();
 if (rc) return rc;
 return scnprintf(buf, PAGE_SIZE,
  "version=%u rmnet=%u registration=%u rab=%u ipv4=0x%08x\n",
  d.version, d.rmnet, d.registration, d.rab, d.ipv4);
}
static const struct kernel_param_ops pdp_ops = { .get = b535117_pdp_get };
module_param_cb(pdp_diag, &pdp_ops, NULL, 0400);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 builtin explicit CONFIG and software services; DMA START separate");
