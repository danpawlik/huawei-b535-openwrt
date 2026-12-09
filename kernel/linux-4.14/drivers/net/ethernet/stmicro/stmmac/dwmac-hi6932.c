// SPDX-License-Identifier: GPL-2.0-only
/* Initial Hi6932 GMAC glue backported to Linux 4.14.
 * IRQ layout and interface selection derived from Huawei's released
 * Hi6932 stmmac_avb BSP and the installed WL6B535M device tree.
 * Experimental: not boot-tested; DT must remain disabled until clock/reset
 * providers, switch identity and RAM recovery path have been verified. */
#include <linux/clk.h>
#include <linux/b535-compat-4.14.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/phy.h>
#include <linux/regmap.h>
#include <linux/reset.h>
#include "stmmac_platform.h"
#include "stmmac.h"

/* Identification only, using the upstream realtek-mdio C22 transport.
 * No switch reset, VLAN, forwarding or EEPROM programming. Enable only in
 * the experimental RAM DT; identification results are not a link test. */
static int hi6932_switch_reg(struct mii_bus *bus, int addr, u16 reg, int value)
{
	int ret;

	mutex_lock(&bus->mdio_lock);
	ret = bus->write(bus, addr, 31, 0x000e);
	if (ret)
		goto out;
	ret = bus->write(bus, addr, 23, reg);
	if (ret)
		goto out;
	if (value >= 0) {
		ret = bus->write(bus, addr, 24, value);
		if (ret)
			goto out;
	}
	ret = bus->write(bus, addr, 21, value < 0 ? 1 : 3);
	if (!ret && value < 0)
		ret = bus->read(bus, addr, 25);
out:
	mutex_unlock(&bus->mdio_lock);
	return ret;
}

/* RAM-only uplink experiment, translated from installed kernel functions
 * c09d3fb8 (6642:0030 selects logical port17), c0410458 (extension2,
 * RGMII mode1), c0411c54 (TX delay1/RX delay6), c0410cb8 (force link).
 * No persistent flash/EEPROM accesses; VLAN and PHY configuration omitted.
 */
static int hi6932_switch_rmw(struct mii_bus *bus, u16 reg, u16 mask, u16 bits)
{
	int old = hi6932_switch_reg(bus, 0, reg, -1);

	if (old < 0)
		return old;
	return hi6932_switch_reg(bus, 0, reg, (old & ~mask) | (bits & mask));
}

/* Native RTL8367D OCP transport: c0410248/c0410354. No PHY reset,
 * EEPROM or firmware upload. Bounded status polling, errors propagated. */
static int hi6932_switch_ocp(struct mii_bus *bus, int port, u16 reg, int value)
{
	int ret, selector, i;

	ret = hi6932_switch_reg(bus, 0, 0x1f01, -1);
	if (ret < 0)
		return ret;
	if (ret)
		return -EBUSY;
	selector = hi6932_switch_reg(bus, 0, 0x08e0, -1);
	if (selector < 0)
		return selector;
	ret = hi6932_switch_rmw(bus, 0x1d15, 0x0fc0,
				 selector ? 0 : ((reg >> 10) & 0x3f) << 6);
	if (ret)
		return ret;
	if (value >= 0) {
		ret = hi6932_switch_reg(bus, 0, 0x1f03, value);
		if (ret)
			return ret;
	}
	ret = hi6932_switch_reg(bus, 0, 0x1f02,
			       0x2000 | (port << 5) | ((reg >> 1) & 0x1f) | ((reg << 2) & 0x0f00));
	if (ret)
		return ret;
	ret = hi6932_switch_reg(bus, 0, 0x1f00, value < 0 ? 1 : 3);
	if (ret)
		return ret;
	for (i = 0; i < 100; i++) {
		ret = hi6932_switch_reg(bus, 0, 0x1f01, -1);
		if (ret < 0)
			return ret;
		if (!ret)
			return value < 0 ? hi6932_switch_reg(bus, 0, 0x1f04, -1) : 0;
		usleep_range(10, 20);
	}
	return -ETIMEDOUT;
}

static int hi6932_switch_phy_enable(struct device *dev, struct mii_bus *bus)
{
	int port, old, ret;

	/* Native dal_rtl8367d_port_phyEnableAll_set(1) clears BMCR powerdown
	 * and requests autonegotiation restart at OCP address a400. */
	for (port = 0; port < 5; port++) {
		old = hi6932_switch_ocp(bus, port, 0xa400, -1);
		if (old < 0 || old == 0xffff)
			return old < 0 ? old : -ENODEV;
		ret = hi6932_switch_ocp(bus, port, 0xa400, (old & ~0x0800) | 0x0200);
		if (ret)
			return ret;
		dev_info(dev, "Copper PHY%d BMCR before=%04x after=%04x status=%04x\n",
			 port, old, hi6932_switch_ocp(bus, port, 0xa400, -1),
			 hi6932_switch_reg(bus, 0, 0x12d0 + port, -1));
	}
	return 0;
}

static int hi6932_switch_uplink(struct device *dev, struct mii_bus *bus)
{
	static const struct { u16 reg, mask, bits; } setup[] = {
		{ 0x1307, 0x000f, 0x000e }, /* native TX1 RX6 delay */
		{ 0x03f7, 0x0004, 0x0000 }, /* extension2 bypass off */
		{ 0x1303, 0x0200, 0x0200 },
		{ 0x1303, 0x0040, 0x0040 },
		{ 0x1303, 0x0010, 0x0010 },
		{ 0x1303, 0x0002, 0x0002 },
		{ 0x1304, 0x7000, 0x7000 },
		{ 0x1304, 0x0700, 0x0500 },
		{ 0x1d70, 0x2000, 0x2000 }, /* MAC7 external RGMII mux */
		{ 0x1305, 0x00f0, 0x0010 }, /* extension2 RGMII mode1 */
		{ 0x1d78, 0x001f, 0x001f }, /* competing SDS1 disabled */
		{ 0x12c7, 0x3077, 0x0016 }, /* 1G full duplex link, pause off */
	};
	int ret, mux, i;

	mux = hi6932_switch_reg(bus, 0, 0x1d70, -1);
	if (mux < 0)
		return mux;
	/* Native extension2 path rejects port4 RGMII mux selection. */
	if (mux & BIT(12))
		return b535_err_probe(dev, -EINVAL, "Switch port4 mux conflicts with uplink\n");
	for (i = 0; i < ARRAY_SIZE(setup); i++) {
		ret = hi6932_switch_rmw(bus, setup[i].reg, setup[i].mask, setup[i].bits);
		if (ret)
			return b535_err_probe(dev, ret, "Switch uplink reg %04x failed\n", setup[i].reg);
	}
	ret = hi6932_switch_reg(bus, 0, 0x12cf, 0xffff);
	if (ret)
		return ret;
	ret = hi6932_switch_phy_enable(dev, bus);
	if (ret)
		return ret;
	msleep(20);
	dev_info(dev, "RAM uplink configured: mode=%04x delay=%04x force=%04x enable=%04x status=%04x\n",
		 hi6932_switch_reg(bus, 0, 0x1305, -1),
		 hi6932_switch_reg(bus, 0, 0x1307, -1),
		 hi6932_switch_reg(bus, 0, 0x12c7, -1),
		 hi6932_switch_reg(bus, 0, 0x12cf, -1),
		 hi6932_switch_reg(bus, 0, 0x12d7, -1));
	return 0;
}

static int hi6932_switch_identity(struct device *dev, bool configure_uplink)
{
	struct net_device *ndev = dev_get_drvdata(dev);
	struct stmmac_priv *priv;
	int id, version, ret, restore, addr, phyid1, phyid2;

	if (!ndev)
		return -ENODEV;
	priv = netdev_priv(ndev);
	if (!priv->mii) {
		dev_warn(dev, "Switch ID diagnostic: MDIO bus unavailable\n");
		return configure_uplink ? -ENODEV : 0;
	}
	dev_info(dev, "MAC snapshot: config=%08x mdio=%08x data=%08x dma=%08x\n",
		 readl(priv->ioaddr), readl(priv->ioaddr + 0x200),
		 readl(priv->ioaddr + 0x204), readl(priv->ioaddr + 0x1000));
	for (addr = 0; addr < PHY_MAX_ADDR; addr++) {
		phyid1 = mdiobus_read(priv->mii, addr, MII_PHYSID1);
		if (phyid1 < 0)
			continue;
		phyid2 = mdiobus_read(priv->mii, addr, MII_PHYSID2);
		if (phyid2 < 0)
			continue;
		if (phyid1 != 0xffff || phyid2 != 0xffff)
			dev_info(dev, "C22 PHY scan: addr=%d id1=%x id2=%x\n",
				 addr, phyid1, phyid2);
	}
	/* Realtek's released smi.c explicitly documents PHY addresses 0/29. */
	for (addr = 0; addr <= 29; addr += 29) {
		ret = hi6932_switch_reg(priv->mii, addr, 0x13c2, 0x0249);
		id = ret ? ret : hi6932_switch_reg(priv->mii, addr, 0x1300, -1);
		version = ret ? ret : hi6932_switch_reg(priv->mii, addr, 0x1301, -1);
		restore = hi6932_switch_reg(priv->mii, addr, 0x13c2, 0);
		if (id < 0 || version < 0 || restore < 0)
			dev_warn(dev, "Switch ID diagnostic addr=%d failed: id=%d ver=%d restore=%d\n",
				 addr, id, version, restore);
		else
			dev_info(dev, "Switch ID diagnostic addr=%d: id=%04x ver=%04x (identity only)\n",
				 addr, id, version);
		/* The uplink sequence is verified only for this switch at address 0. */
		if (addr == 0 && configure_uplink) {
			if (id < 0)
				return id;
			if (version < 0)
				return version;
			if (restore)
				return restore;
			if (id != 0x6642 || version != 0x0030)
				return -ENODEV;
			ret = hi6932_switch_uplink(dev, priv->mii);
			if (ret)
				return ret;
		}
	}
	return 0;
}

static struct regmap *b535_syscon_args(struct device_node *np,
					    const char *name, u32 *offset)
{
	struct of_phandle_args args;
	struct regmap *map;
	int ret = of_parse_phandle_with_fixed_args(np, name, 1, 0, &args);
	if (ret)
		return ERR_PTR(ret);
	map = syscon_node_to_regmap(args.np);
	*offset = args.args[0];
	of_node_put(args.np);
	return map;
}

struct hi6932_dwmac {
	struct clk_bulk_data clocks[6];
	struct reset_control *reset;
};

static void hi6932_disable_clocks(void *data)
{
	struct hi6932_dwmac *bsp = data;
	clk_bulk_disable_unprepare(ARRAY_SIZE(bsp->clocks), bsp->clocks);
}

static int hi6932_dwmac_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct stmmac_resources res;
	struct plat_stmmacenet_data *plat;
	struct hi6932_dwmac *bsp;
	struct regmap *syscon;
	struct gpio_desc *switch_reset;
	bool configure_uplink;
	u32 syscon_offset;
	int ret;

	bsp = devm_kzalloc(dev, sizeof(*bsp), GFP_KERNEL);
	if (!bsp)
		return -ENOMEM;
	/* Do not silently run with missing board clock or reset support. */
	bsp->clocks[0].id = "stmmaceth";
	bsp->clocks[1].id = "refclk";
	bsp->clocks[2].id = "switch_clk";
	bsp->clocks[3].id = "ptp_ref";
	bsp->clocks[4].id = "rx_clk";
	bsp->clocks[5].id = "pad_clk";
	ret = devm_clk_bulk_get(dev, ARRAY_SIZE(bsp->clocks), bsp->clocks);
	if (ret)
		return b535_err_probe(dev, ret, "GMAC board clocks unavailable\n");
	bsp->reset = devm_reset_control_get_exclusive(dev, "gmac");
	if (IS_ERR(bsp->reset))
		return b535_err_probe(dev, PTR_ERR(bsp->reset), "GMAC reset unavailable\n");
	syscon = b535_syscon_args(dev->of_node,
					"hisilicon,interface-syscon", &syscon_offset);
	if (IS_ERR(syscon))
		return b535_err_probe(dev, PTR_ERR(syscon), "GMAC interface syscon unavailable\n");
	ret = stmmac_get_platform_resources(pdev, &res);
	if (ret)
		return ret;
	/* Installed Huawei stmmac_plat_init asserts MAC reset before setting
	 * interface/clocks, and releases it only after all clocks are enabled. */
	ret = reset_control_assert(bsp->reset);
	if (ret)
		return ret;
	ret = clk_bulk_prepare_enable(ARRAY_SIZE(bsp->clocks), bsp->clocks);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, hi6932_disable_clocks, bsp);
	if (ret)
		return ret;
	/* RGMII=1, RMII oscillator select=1. Preserve unrelated syscon bits. */
	ret = regmap_update_bits(syscon, syscon_offset, 0x17, 0x11);
	if (ret)
		return ret;
	/* GPIO 41 is confirmed in the installed mbb_phy_hw_reset, unlike the
	 * different GPIO number used by the older ME919 reference board. */
	switch_reset = devm_gpiod_get_optional(dev, "switch-reset", GPIOD_OUT_HIGH);
	if (IS_ERR(switch_reset))
		return b535_err_probe(dev, PTR_ERR(switch_reset), "Switch reset GPIO unavailable\n");
	if (switch_reset) {
		msleep(20);
		gpiod_set_value_cansleep(switch_reset, 0);
		msleep(800);
		dev_info(dev, "Switch reset GPIO physical level=%d\n",
			 gpiod_get_raw_value_cansleep(switch_reset));
	}
	ret = reset_control_deassert(bsp->reset);
	if (ret)
		return ret;
	usleep_range(100, 200);
	plat = stmmac_probe_config_dt(pdev, &res.mac);
	if (IS_ERR(plat))
		return PTR_ERR(plat);
	if (plat->interface != PHY_INTERFACE_MODE_RGMII) {
		ret = b535_err_probe(dev, -EINVAL, "Only verified RGMII path supported\n");
		goto remove_dt;
	}
	plat->b535_tx_irq = platform_get_irq_byname(pdev, "mac_ch0_txirq");
	if (plat->b535_tx_irq < 0)
		{ ret = plat->b535_tx_irq; goto remove_dt; }
	plat->b535_rx_irq = platform_get_irq_byname(pdev, "mac_rxirq");
	if (plat->b535_rx_irq < 0)
		{ ret = plat->b535_rx_irq; goto remove_dt; }
	if (!plat->dma_cfg) {
		ret = -EINVAL;
		goto remove_dt;
	}
	/* Require distinct physical IRQs; cleanup below assumes one owner each. */
	if (plat->b535_tx_irq == plat->b535_rx_irq ||
	    plat->b535_tx_irq == res.irq || plat->b535_rx_irq == res.irq ||
	    plat->b535_tx_irq == res.wol_irq || plat->b535_rx_irq == res.wol_irq ||
	    plat->b535_tx_irq == res.lpi_irq || plat->b535_rx_irq == res.lpi_irq) {
		ret = -EINVAL;
		goto remove_dt;
	}
	/* Same channel offsets/INTM=1 as the released Balong AVB DMA engine.
	 * Initially use one TX and RX queue, each with its own wired GIC IRQ.
	 * The modern helper name mentions MSI but also accepts platform IRQs. */
	plat->has_gmac = 0;
	plat->has_gmac4 = 1;
	plat->dma_cfg->b535_split_irq = true;
	plat->tx_queues_to_use = 1;
	plat->rx_queues_to_use = 1;
	plat->bsp_priv = bsp;
	ret = stmmac_dvr_probe(dev, plat, &res);
	if (ret)
		goto remove_dt;
	configure_uplink = of_property_read_bool(dev->of_node, "hisilicon,ram-switch-uplink");
	if (configure_uplink || of_property_read_bool(dev->of_node, "hisilicon,read-switch-id")) {
		ret = hi6932_switch_identity(dev, configure_uplink);
		if (ret) {
			dev_err(dev, "Switch setup failed: %d\n", ret);
			stmmac_pltfr_remove(pdev);
			dev_set_drvdata(dev, NULL);
			return ret;
		}
	}
	return 0;
remove_dt:
	/* The core takes over both clock enables after a successful probe. */
	clk_disable_unprepare(plat->pclk);
	clk_disable_unprepare(plat->stmmac_clk);
	stmmac_remove_config_dt(pdev, plat);
	return ret;
}

#ifdef B535_DWMAC_EXPLICIT_BIND
static int hi6932_dwmac_explicit_probe(struct platform_device *pdev)
{
	int ret;

	dev_info(&pdev->dev, "Starting explicit Ethernet probe\n");
	ret = hi6932_dwmac_probe(pdev);
	if (ret)
		dev_err(&pdev->dev, "Explicit Ethernet probe failed: %d\n", ret);
	return ret;
}
#else
static const struct of_device_id hi6932_dwmac_match[] = {
	{ .compatible = "hisilicon,hi6932-dwmac" },
	{}
};
MODULE_DEVICE_TABLE(of, hi6932_dwmac_match);
#endif

static struct platform_driver hi6932_dwmac_driver = {
#ifdef B535_DWMAC_EXPLICIT_BIND
	.probe = hi6932_dwmac_explicit_probe,
#else
	.probe = hi6932_dwmac_probe,
#endif
	.remove = stmmac_pltfr_remove,
	.driver = {
#ifdef B535_DWMAC_EXPLICIT_BIND
		/* Bind only when the operator explicitly selects this driver. */
		.name = "hi6932-dwmac-r3",
#else
		.name = "hi6932-dwmac",
		.of_match_table = hi6932_dwmac_match,
#endif
	},
};
module_platform_driver(hi6932_dwmac_driver);
MODULE_DESCRIPTION("Experimental Hi6932 GMAC platform glue");
MODULE_LICENSE("GPL");
