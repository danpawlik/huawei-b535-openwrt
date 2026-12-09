// SPDX-License-Identifier: GPL-2.0-only
/* Huawei B535-232a normal system restart. */

#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/moduleparam.h>
#include <linux/of_address.h>
#include <linux/reboot.h>
#include <linux/sizes.h>

#include <asm/barrier.h>

/* B535 sysboot/reboot uses bit 0; bit 1 controls power-down. */
#define B535_SYSCTRL_BASE	0x20000000
#define B535_RESET_OFFSET	0x41c
#define B535_RUNNING_CTRL	0x3

/* Normal reboot reason in the firmware's reserved shared-memory page. */
#define B535_REASON_PAGE	0xa64a4000
#define B535_REASON_OFFSET	0x6a0
#define B535_REASON_NORMAL	0x504f535e

static void __iomem *reset_ctrl;
static void __iomem *reset_reason;
static bool registered;

static const struct kernel_param_ops registered_ops = {
	.get = param_get_bool,
};
module_param_cb(registered, &registered_ops, &registered, 0444);

static bool __init b535_has_reason_page(void)
{
	struct device_node *reserved, *child;
	struct resource res;
	bool found = false;

	reserved = of_find_node_by_path("/reserved-memory");
	if (!reserved)
		return false;

	for_each_available_child_of_node(reserved, child) {
		if (of_property_read_bool(child, "no-map") &&
		    !of_address_to_resource(child, 0, &res) &&
		    res.start <= B535_REASON_PAGE &&
		    res.end >= B535_REASON_PAGE + SZ_4K - 1) {
			found = true;
			of_node_put(child);
			break;
		}
	}
	of_node_put(reserved);
	return found;
}

static int b535_normal_restart(struct notifier_block *nb, unsigned long mode,
			       void *cmd)
{
	u32 ctrl = readl_relaxed(reset_ctrl);

	dsb(sy);
	if (ctrl != B535_RUNNING_CTRL) {
		pr_err("B535: unexpected reboot control state %#x\n", ctrl);
		return NOTIFY_DONE;
	}

	/* Publish the normal reboot reason before asserting system reset. */
	writel_relaxed(B535_REASON_NORMAL, reset_reason);
	dsb(sy);
	writel_relaxed(ctrl & ~BIT(0), reset_ctrl);
	dsb(sy);

	mdelay(10000);
	pr_emerg("B535: normal restart timed out\n");
	return NOTIFY_DONE;
}

static struct notifier_block b535_restart_nb = {
	.notifier_call = b535_normal_restart,
	.priority = 192,
};

static int __init b535_restart_init(void)
{
	struct device_node *node;
	struct resource res;
	int ret;

	if (!of_machine_is_compatible("huawei,b535-232a") ||
	    !of_machine_is_compatible("hisilicon,hi6932") ||
	    of_property_read_bool(of_root, "hisilicon,ram-watchdog-restart"))
		return 0;

	/* The timer slice also describes the shared system-control window. */
	node = of_find_compatible_node(NULL, NULL, "hisilicon,timer_slice");
	if (!node)
		return -ENODEV;
	ret = of_device_is_available(node) ?
		of_address_to_resource(node, 0, &res) : -ENODEV;
	of_node_put(node);
	if (ret || res.start != B535_SYSCTRL_BASE ||
	    resource_size(&res) < SZ_4K || !b535_has_reason_page())
		return -ENODEV;

	reset_ctrl = ioremap(res.start + B535_RESET_OFFSET, sizeof(u32));
	if (!reset_ctrl)
		return -ENOMEM;

	ret = -ENODEV;
	if (readl(reset_ctrl) != B535_RUNNING_CTRL)
		goto unmap_ctrl;

	reset_reason = ioremap_wc(B535_REASON_PAGE + B535_REASON_OFFSET,
				  sizeof(u32));
	if (!reset_reason) {
		ret = -ENOMEM;
		goto unmap_ctrl;
	}

	ret = register_restart_handler(&b535_restart_nb);
	if (!ret) {
		registered = true;
		pr_info("B535: normal restart handler registered\n");
		return 0;
	}

	iounmap(reset_reason);
unmap_ctrl:
	iounmap(reset_ctrl);
	return ret;
}
late_initcall(b535_restart_init);
