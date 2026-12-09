// SPDX-License-Identifier: GPL-2.0-only
/* Read-only B535 slice provider matching installed-kernel slice_init
 * 0xc047c134, hrt_slice_init 0xc047c31c, bsp_get_slice_value 0xc047be9c,
 * bsp_get_slice_value_hrt 0xc047c090 and bsp_get_slice_freq 0xc047c124.
 * Maps the selected timer and the HRT timer. Reads only. No IRQ, no
 * FIFO, no shared-DDR store, no timer register store.
 */
#include <linux/module.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/build_bug.h>
#include <linux/stddef.h>
#include <linux/math64.h>
#include <linux/string.h>
#include "slice_select.h"

struct b535_timeslice {
	void __iomem *base;
	void *base_phys;
	void __iomem *hrt_base;
	u32 hrt_increase;
	u32 slice_increase;
	u32 hrt_offset[2];
	u32 slice_offset[2];
	u32 hrt_freq;
	u32 slice_freq;
	u64 judge_time;
	u32 version_id;
	u32 ready;
};

static struct b535_timeslice timeslice = {
	.judge_time = 0x50000,
};
static char chosen[48];
static u32 sample;
static int map_error;
static phys_addr_t slice_phys;
static bool native_resources = true;
static bool claimed_slice, claimed_hrt;
static u32 sample_after, hrt_before, hrt_after;
module_param(native_resources, bool, 0400);
module_param(sample_after, uint, 0444);
module_param(hrt_before, uint, 0444);
module_param(hrt_after, uint, 0444);

module_param_string(chosen, chosen, sizeof(chosen), 0444);
module_param(sample, uint, 0444);
module_param(map_error, int, 0444);

const void *bsp_get_version_info(void);

static u32 slice_read(void __iomem *base, u32 offset, u32 increase)
{
	u32 value = readl(base + offset);

	if (!increase)
		value = ~value;
	return value;
}

u32 bsp_get_slice_value(void)
{
	if (!READ_ONCE(timeslice.ready))
		return 0;
	return slice_read(timeslice.base, timeslice.slice_offset[0],
		timeslice.slice_increase);
}
EXPORT_SYMBOL_GPL(bsp_get_slice_value);

u32 bsp_get_slice_value_hrt(void)
{
	if (!READ_ONCE(timeslice.ready))
		return 0;
	return slice_read(timeslice.hrt_base, timeslice.hrt_offset[0],
		timeslice.hrt_increase);
}
EXPORT_SYMBOL_GPL(bsp_get_slice_value_hrt);

u32 bsp_get_slice_freq(void)
{
	return timeslice.slice_freq;
}
EXPORT_SYMBOL_GPL(bsp_get_slice_freq);

u32 bsp_get_elapse_ms(void)
{
	u64 ticks;
	u32 freq;

	if (!READ_ONCE(timeslice.ready))
		return 0;
	freq = timeslice.slice_freq;
	if (!freq)
		return 0;
	ticks = (u64)bsp_get_slice_value() * 1000;
	return (u32)div_u64(ticks, freq);
}
EXPORT_SYMBOL_GPL(bsp_get_elapse_ms);

static void release_maps(void)
{
	if (timeslice.base)
		iounmap(timeslice.base);
	if (timeslice.hrt_base)
		iounmap(timeslice.hrt_base);
	timeslice.base = NULL;
	timeslice.hrt_base = NULL;
 if (claimed_slice) release_mem_region(0x20000000, 0x1000);
 if (claimed_hrt) release_mem_region(0x90052000, 0x2000);
 claimed_slice = claimed_hrt = false;
	timeslice.base_phys = NULL;
	timeslice.ready = 0;
	timeslice.slice_freq = 0;
	timeslice.hrt_freq = 0;
}

static int map_one(struct device_node *node, void __iomem **virt,
	phys_addr_t *phys, u32 *increase, u32 *offset, u32 *freq)
{
	const __be32 *reg;
	u64 size = 0;
	int ret;
	phys_addr_t translated;

	if (!of_device_is_available(node))
		return -ENODEV;
	*virt = of_iomap(node, 0);
	if (!*virt)
		return -ENOMEM;
	if (phys) {
		reg = of_get_address(node, 0, &size, NULL);
		if (!reg) {
			iounmap(*virt);
			*virt = NULL;
			return -EINVAL;
		}
		translated = of_translate_address(node, reg);
		if (translated == OF_BAD_ADDR) {
			iounmap(*virt);
			*virt = NULL;
			return -EINVAL;
		}
		*phys = translated;
		timeslice.base_phys = (void *)(uintptr_t)translated;
	}
	ret = of_property_read_u32(node, "increase_count_flag", increase);
	if (!ret)
		ret = of_property_read_u32_array(node, "offset", offset, 2);
	if (!ret)
		ret = of_property_read_u32(node, "clock-frequency", freq);
	if (ret) {
		iounmap(*virt);
		*virt = NULL;
		return ret;
	}
	return 0;
}

int __init b535_slice_init(void)
{
	const unsigned char *version;
	const char *compatible;
	struct device_node *slice = NULL;
	struct device_node *hrt = NULL;
	int ret;

	BUILD_BUG_ON(offsetof(struct b535_timeslice, base) != 0);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, base_phys) != 4);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, hrt_base) != 8);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, hrt_increase) != 12);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, slice_increase) != 16);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, hrt_offset) != 20);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, slice_offset) != 28);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, hrt_freq) != 36);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, slice_freq) != 40);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, judge_time) != 48);
	BUILD_BUG_ON(offsetof(struct b535_timeslice, ready) != 60);
	BUILD_BUG_ON(sizeof(struct b535_timeslice) != 64);

	if (!of_machine_is_compatible("huawei,b535-232a"))
		return -ENODEV;
	version = bsp_get_version_info();
	if (!version)
		return -ENODEV;
	compatible = b535_slice_compatible(version);
	if (!compatible)
		return -ENODEV;
	strlcpy(chosen, compatible, sizeof(chosen));
 /* Explicit lab-only resource override, copied exactly from captured native DT.
  * Own DT currently omits both nodes. No register stores or timer activation.
  * Reject hybrid selector; resource reservations prevent overlapping ownership.
  */
 if (native_resources) {
  if (strcmp(compatible, "hisilicon,timer_stamp") &&
      strcmp(compatible, "hisilicon,timer_slice")) return -ENODEV;
  if (!request_mem_region(0x20000000, 0x1000, "b535-slice-readonly"))
   return -EBUSY;
  claimed_slice = true;
  if (!request_mem_region(0x90052000, 0x2000, "b535-hrt-readonly")) {
   release_maps(); return -EBUSY;
  }
  claimed_hrt = true;
  timeslice.base = ioremap(0x20000000, 0x1000);
  timeslice.hrt_base = ioremap(0x90052000, 0x2000);
  if (!timeslice.base || !timeslice.hrt_base) {
   release_maps(); return -ENOMEM;
  }
  slice_phys = 0x20000000;
  timeslice.base_phys = (void *)0x20000000;
  timeslice.slice_offset[0] = 0x614;
  timeslice.slice_offset[1] = 0x618;
  timeslice.hrt_offset[0] = 8; timeslice.hrt_offset[1] = 12;
  timeslice.slice_increase = timeslice.hrt_increase = 1;
  timeslice.slice_freq = 32764; timeslice.hrt_freq = 19200000;
 } else {
	slice = of_find_compatible_node(NULL, NULL, compatible);
	if (!slice) {
		map_error = -ENODEV;
		return -ENODEV;
	}
	ret = map_one(slice, &timeslice.base, &slice_phys,
		&timeslice.slice_increase, timeslice.slice_offset,
		&timeslice.slice_freq);
	of_node_put(slice);
	if (ret) {
		map_error = ret;
		release_maps();
		return ret;
	}
	hrt = of_find_compatible_node(NULL, NULL, "hisilicon,hrttimer_slice");
	if (!hrt) {
		release_maps();
		map_error = -ENODEV;
		return -ENODEV;
	}
	ret = map_one(hrt, &timeslice.hrt_base, NULL,
		&timeslice.hrt_increase, timeslice.hrt_offset,
		&timeslice.hrt_freq);
	of_node_put(hrt);
	if (ret) {
		release_maps();
		map_error = ret;
		return ret;
	}

 }
	smp_wmb();
	WRITE_ONCE(timeslice.ready, 1);
	sample = bsp_get_slice_value();
 hrt_before = bsp_get_slice_value_hrt();
 msleep(20);
 sample_after = bsp_get_slice_value();
 hrt_after = bsp_get_slice_value_hrt();
 if (sample_after == sample || hrt_after == hrt_before) {
  WRITE_ONCE(timeslice.ready, 0);
  release_maps();
  return -EIO;
 }
	pr_info("b535_slice: %s phys=%pap freq=%u offset=%u increase=%u sample=%u hrt_freq=%u; no IRQ, no FIFO\n",
		chosen, &slice_phys, timeslice.slice_freq,
		timeslice.slice_offset[0], timeslice.slice_increase, sample,
		timeslice.hrt_freq);
	return 0;
}

static void __exit b535_slice_exit(void)
{
	WRITE_ONCE(timeslice.ready, 0);
	smp_wmb();
	release_maps();
}



MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 read-only native slice timer provider");
