// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/compiler.h>
#include "integration.h"
void __init b535_early_queue_trace(const char *stage);
void __init b535_queue_trace_flush(void);
static bool trial_enable;
static int __init b535_trial_option(char *value)
{
 return kstrtobool(value, &trial_enable);
}
early_param("b535_icc60.activate", b535_trial_option);
int b535_ipc_prepare(void);
int b535_icc_prepare(void);
int b535_mlog_attach(void);
int b535_icc_activate(void);
int b535_ipc_probe_ready(void);
int __init provider_init(void);
int __init b535_slice_init(void);
int __init b535_log_init(void);
const void *bsp_get_version_info(void);
static int providers_ready;
int b535_icc58_providers_ready(void)
{
 return smp_load_acquire(&providers_ready);
}
EXPORT_SYMBOL_GPL(b535_icc58_providers_ready);
/* Root-only reviewed boot trial. Missing option leaves transport OFF. */
int b535_icc58_activation_allowed(void)
{
 return trial_enable;
}
int b535_icc_prepared_status(void);
int b535_icc_active_status(void);
int b535_mlog_ready(void);
static int lifecycle_error;
static int b535_status_get(char *buffer, const struct kernel_param *kp)
{
 return scnprintf(buffer, PAGE_SIZE,
   "gate=%d providers=%d ipc=%d prepared=%d consumers=%d active=%d error=%d reset_monitoring=0 target_verified=0\n",
   trial_enable, b535_icc58_providers_ready(), b535_ipc_probe_ready(),
   b535_icc_prepared_status(), b535_mlog_ready(), b535_icc_active_status(), READ_ONCE(lifecycle_error));
}
static const struct kernel_param_ops b535_status_ops = { .get = b535_status_get };
module_param_cb(status, &b535_status_ops, NULL, 0444);
static int __init b535_icc58_prepare_providers(void)
{
 int ret;
 b535_early_queue_trace("pre-provider-log");
 ret = b535_log_init();
 b535_early_queue_trace("post-provider-log");
 if (ret) goto fail;
 /* Existing native version provider runs at device_initcall, unchanged. */
 if (!bsp_get_version_info()) { ret = -ENODEV; goto fail; }
 b535_early_queue_trace("pre-provider-ddr");
 ret = provider_init();
 b535_early_queue_trace("post-provider-ddr");
 if (ret) goto fail;
 ret = b535_slice_init();
 b535_early_queue_trace("post-provider-slice");
 if (ret) goto fail;
 smp_store_release(&providers_ready, 1);
 return 0;
fail:
 WRITE_ONCE(lifecycle_error, ret);
 pr_err("b535-icc58: provider preparation failed %d; no retry; objects retained\n", ret);
 return ret;
}
late_initcall(b535_icc58_prepare_providers);

/* Transport follows all ordinary late initcalls; never initialize DDR twice.
 * OFF still prepares log/version/DDR/slice above, including MMIO reads. */
static int __init b535_icc58_prepare_transport(void)
{
 int ret;
 if (!b535_icc58_providers_ready())
  return READ_ONCE(lifecycle_error) ?: -ENODEV;
 if (!trial_enable) {
  pr_info("b535-icc60: OFF; providers prepared; no transport mutation\n");
  return 0;
 }
 b535_early_queue_trace("pre-ipc-prepare");
 ret = b535_ipc_prepare();
 b535_early_queue_trace("post-ipc-prepare");
 if (ret || !b535_ipc_probe_ready()) { if (!ret) ret = -ENODEV; goto fail; }
 ret = b535_icc_prepare();
 b535_early_queue_trace("post-icc-prepare");
 if (ret) goto fail;
 ret = b535_mlog_attach();
 if (ret) goto fail;
 pr_info("b535-icc60: CONSUMERS attached 23/25; permanent builtin lifetime\n");
 b535_early_queue_trace("pre-icc-activate");
 ret = b535_icc_activate();
 b535_early_queue_trace("post-icc-activate");
 b535_queue_trace_flush();
 if (ret) goto fail;
 pr_info("b535-icc60: ACTIVE transport; LTE/SIM/traffic unverified; no reset recovery\n");
 return 0;
fail:
 WRITE_ONCE(lifecycle_error, ret);
 pr_err("b535-icc58: lifecycle failed %d; no retry; objects retained\n", ret);
 /* Successful earlier providers stay pinned. No retry or partial teardown. */
 return ret;
}
late_initcall_sync(b535_icc58_prepare_transport);
MODULE_LICENSE("GPL");
