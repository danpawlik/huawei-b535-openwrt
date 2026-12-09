/* SPDX-License-Identifier: GPL-2.0 */
#ifndef B535_OWNED_STAGE_H
#define B535_OWNED_STAGE_H
#include <linux/platform_device.h>
#include <linux/module.h>
#include <linux/interrupt.h>
#include <linux/mutex.h>
#include <linux/io.h>
extern int b535_icc58_providers_ready(void);
/* Permanent builtin resource lifetime only. Caller must own and retain pdev;
 * it must never unbind/unregister it after success. No engine initialization,
 * reset, descriptor publication, or IRQ enable happens in prepare.
 */
int b535_ipf164_prepare(struct platform_device *pdev);
int b535_psam164_prepare(struct platform_device *pdev);
/* Bounded transaction-only checks; reject outside the actual engine task. */
int b535_ipf164_check_arming(struct device *,void __iomem *);
int b535_psam164_check_arming(void __iomem *);
bool b535_ipf_resources_ready(void);
bool b535_psam_resources_ready(void);
int b535_ipf164_resources(struct device **dev, void __iomem **regs);
int b535_psam164_resources(void __iomem **regs);
int b535_ipf164_check(struct device *dev, void __iomem *regs);
int b535_psam164_check(void __iomem *regs);
/* UP-only paired claim: preempt_disable + local_irq_save around both
 * preflights, then both commits. These callbacks must only schedule work.
 */
int b535_ipf164_callback(int (*fn)(void), bool commit);
int b535_psam164_callback(int (*fn)(unsigned int), bool commit);
int b535_ipf164_healthy(void);
int b535_psam164_healthy(void);
/* These are supplied by the future actual owning engine, never metadata-only
 * helpers. All validators are mandatory, repeatable, process-context checks.
 * fresh_buffers must verify fresh DMA allocations, capacity, mappings and
 * retained-range exclusion for EVERY posted span. descriptors must verify
 * owned initialized rings, cursors and quiescence. start must verify the
 * actual consumer/FID/RAB/IP readiness. No provider is installed here.
 */
struct b535_owned_stage_proof {
 struct module *owner;
 void *context;
 int (*resources)(void *);
 int (*fresh_buffers)(void *);
 int (*descriptors)(void *);
 int (*start)(void *);
};
int b535_owned_stage_qualify(const struct b535_owned_stage_proof *proof);
int b535_owned_stage_validate(void);
int b535_ipf164_irq_arm(void);
int b535_psam164_irq_arm(void);
#endif
