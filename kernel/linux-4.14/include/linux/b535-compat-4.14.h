/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _B535_COMPAT_414_H
#define _B535_COMPAT_414_H

#include <linux/device.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/platform_device.h>
#include <linux/mm.h>

/* Preserve the errno; probe deferral is expected while providers bind. */
static __maybe_unused __printf(3, 4) int
b535_err_probe(struct device *dev, int err, const char *fmt, ...)
{
	struct va_format vaf;
	va_list args;

	va_start(args, fmt);
	vaf.fmt = fmt;
	vaf.va = &args;
	if (err != -EPROBE_DEFER)
		dev_err(dev, "error %d: %pV", err, &vaf);
	else
		dev_dbg(dev, "deferred: %pV", &vaf);
	va_end(args);
	return err;
}

static inline void __iomem *
b535_devm_ioremap_resource(struct platform_device *pdev, unsigned int index)
{
	return devm_ioremap_resource(&pdev->dev,
		platform_get_resource(pdev, IORESOURCE_MEM, index));
}

static __maybe_unused __printf(2, 3) int b535_sysfs_emit(char *buf, const char *fmt, ...)
{
	va_list args;
	int len;

	va_start(args, fmt);
	len = vscnprintf(buf, PAGE_SIZE, fmt, args);
	va_end(args);
	return len;
}

#endif
