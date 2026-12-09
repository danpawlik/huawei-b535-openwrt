// SPDX-License-Identifier: GPL-2.0-only
/* Initial GMAC-only clock/reset provider. Addresses and rates are from the
 * installed WL6B535M DT; gate set/clear/status semantics are from Huawei's
 * released clk-balong.c. Stock USB PLL power preparation is opt-in; divider
 * programming and modem clocks are untouched.
 * Experimental and not yet hardware tested. */
#include <linux/clk-provider.h>
#include <linux/b535-compat-4.14.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/reset-controller.h>

#define HI6932_GMAC_CLOCKS 12
struct hi6932_gate {
	struct clk_hw hw;
	void __iomem *base;
	u32 mask;
	u32 gate_offset;
	unsigned long rate;
	struct device *dev;
	bool prepare_usb_pll;
};
struct hi6932_gmac_crg {
	void __iomem *base;
	struct reset_controller_dev reset;
	struct hi6932_gate gates[HI6932_GMAC_CLOCKS];
};
static struct hi6932_gate *to_gate(struct clk_hw *hw)
{
	return container_of(hw, struct hi6932_gate, hw);
}
static int hi6932_gate_prepare(struct clk_hw *hw)
{
	struct hi6932_gate *gate = to_gate(hw);
	u32 before, value;
	int ret;

	if (!gate->prepare_usb_pll)
		return 0;
	/* Exact installed usb_pll_ctrl/mask DT and hisi_ap_dfs_ctrl_prepare.
	 * Frequency/divider registers are untouched. Keep the PLL on at release
	 * because USB and other consumers may share it; never power it down. */
	before = readl(gate->base + 0x244);
	dev_info(gate->dev, "GMAC parent USB PLL before=%08x gates=%08x\n",
		 before, readl(gate->base + gate->gate_offset + 12));
	if (!(before & BIT(0)) && (before & BIT(31)))
		return 0;
	writel(before & ~0x3e00, gate->base + 0x244);
	writel(0x28, gate->base + 0x244);
	ret = readl_poll_timeout(gate->base + 0x244, value,
				value & BIT(31), 100, 20000);
	if (ret) {
		writel(before, gate->base + 0x244);
		return b535_err_probe(gate->dev, ret, "USB PLL did not lock\n");
	}
	writel(value | BIT(9), gate->base + 0x244);
	dev_info(gate->dev, "GMAC parent USB PLL enabled=%08x\n",
		 readl(gate->base + 0x244));
	return 0;
}
static int hi6932_gate_enable(struct clk_hw *hw)
{
	struct hi6932_gate *gate = to_gate(hw);
	writel(gate->mask, gate->base + gate->gate_offset);
	readl(gate->base + gate->gate_offset + 12);
	return 0;
}
static void hi6932_gate_disable(struct clk_hw *hw)
{
	struct hi6932_gate *gate = to_gate(hw);
	writel(gate->mask, gate->base + gate->gate_offset + 4);
	readl(gate->base + gate->gate_offset + 12);
}
static int hi6932_gate_is_enabled(struct clk_hw *hw)
{
	struct hi6932_gate *gate = to_gate(hw);
	return (readl(gate->base + gate->gate_offset + 12) & gate->mask) == gate->mask;
}
static unsigned long hi6932_gate_recalc(struct clk_hw *hw, unsigned long parent)
{
	return to_gate(hw)->rate;
}
static const struct clk_ops hi6932_gate_ops = {
	.prepare = hi6932_gate_prepare,
	.enable = hi6932_gate_enable,
	.disable = hi6932_gate_disable,
	.is_enabled = hi6932_gate_is_enabled,
	.recalc_rate = hi6932_gate_recalc,
};
static const u32 hi6932_reset_masks[] = { BIT(11), BIT(14), BIT(15), BIT(12), BIT(13) };

static int hi6932_gmac_assert(struct reset_controller_dev *rc, unsigned long id)
{
	struct hi6932_gmac_crg *crg = container_of(rc, struct hi6932_gmac_crg, reset);
	if (id >= ARRAY_SIZE(hi6932_reset_masks))
		return -EINVAL;
	writel(hi6932_reset_masks[id], crg->base + 0x6c);
	return 0;
}
static int hi6932_gmac_deassert(struct reset_controller_dev *rc, unsigned long id)
{
	struct hi6932_gmac_crg *crg = container_of(rc, struct hi6932_gmac_crg, reset);
	if (id >= ARRAY_SIZE(hi6932_reset_masks))
		return -EINVAL;
	writel(hi6932_reset_masks[id], crg->base + 0x70);
	return 0;
}
static const struct reset_control_ops hi6932_gmac_reset_ops = {
	.assert = hi6932_gmac_assert,
	.deassert = hi6932_gmac_deassert,
};
static void b535_remove_clk_provider(void *data)
{
	of_clk_del_provider(data);
}

static int b535_devm_clk_provider(struct device *dev, struct clk_hw_onecell_data *data)
{
	int ret = of_clk_add_hw_provider(dev->of_node, of_clk_hw_onecell_get, data);
	if (ret)
		return ret;
	return devm_add_action_or_reset(dev, b535_remove_clk_provider, dev->of_node);
}

static int hi6932_gmac_crg_probe(struct platform_device *pdev)
{
	static const char *const names[] = {
		"b535-gmac-aclk", "b535-gmac-switch", "b535-gmac-rx",
		"b535-gmac-ref", "b535-gmac-ptp", "b535-gmac-pad",
		"b535-pcie0-ctrl", "b535-pcie0-phy", "b535-pcie1-ctrl", "b535-pcie1-phy",
		"b535-ipf-aclk", "b535-psam-aclk"
	};
	static const unsigned long rates[] = {
		166500000, 250000000, 125000000, 500000000, 50000000, 25000000,
		166500000, 500000000, 166500000, 500000000,
		166500000, 166500000
	};
	static const u32 masks[] = {BIT(22), BIT(21), BIT(18), BIT(17), BIT(16), BIT(20),
		BIT(27)|BIT(28), BIT(29), BIT(15)|BIT(16), BIT(30), BIT(8), BIT(7)};
	struct device *dev = &pdev->dev;
	struct clk_hw_onecell_data *data;
	struct hi6932_gmac_crg *crg;
	int ret, i;

	/* Rates remain bootloader-established. The optional stock prepare only
	 * enables the shared USB PLL; it never changes frequency or shuts it off. */
	if (!of_property_read_bool(dev->of_node, "hisilicon,bootloader-pll-rates"))
		return b535_err_probe(dev, -EINVAL, "PLL rate precondition missing\n");
	crg = devm_kzalloc(dev, sizeof(*crg), GFP_KERNEL);
	data = devm_kzalloc(dev, sizeof(*data) + HI6932_GMAC_CLOCKS * sizeof(data->hws[0]), GFP_KERNEL);
	if (!crg || !data)
		return -ENOMEM;
	crg->base = b535_devm_ioremap_resource(pdev, 0);
	if (IS_ERR(crg->base))
		return PTR_ERR(crg->base);
	BUILD_BUG_ON(ARRAY_SIZE(names) != HI6932_GMAC_CLOCKS);
	BUILD_BUG_ON(ARRAY_SIZE(rates) != HI6932_GMAC_CLOCKS);
	BUILD_BUG_ON(ARRAY_SIZE(masks) != HI6932_GMAC_CLOCKS);
	data->num = HI6932_GMAC_CLOCKS;
	for (i = 0; i < HI6932_GMAC_CLOCKS; i++) {
		struct clk_init_data init = {
			.name = names[i], .ops = &hi6932_gate_ops,
			.flags = CLK_IGNORE_UNUSED,
		};
		crg->gates[i].base = crg->base;
		crg->gates[i].mask = masks[i];
		crg->gates[i].gate_offset = i < 6 ? 0x30 : (i < 10 ? 0x10 : 0x0);
		crg->gates[i].rate = rates[i];
		crg->gates[i].dev = dev;
		crg->gates[i].prepare_usb_pll = i == 3 &&
			of_property_read_bool(dev->of_node, "hisilicon,prepare-stock-usb-pll");
		crg->gates[i].hw.init = &init;
		ret = devm_clk_hw_register(dev, &crg->gates[i].hw);
		if (ret)
			return ret;
		data->hws[i] = &crg->gates[i].hw;
	}
	ret = b535_devm_clk_provider(dev, data);
	if (ret)
		return ret;
	crg->reset.owner = THIS_MODULE;
	crg->reset.of_node = dev->of_node;
	crg->reset.nr_resets = ARRAY_SIZE(hi6932_reset_masks);
	crg->reset.ops = &hi6932_gmac_reset_ops;
	return devm_reset_controller_register(dev, &crg->reset);
}
static const struct of_device_id hi6932_gmac_crg_match[] = {
	{.compatible = "hisilicon,hi6932-gmac-crg"}, {}
};
MODULE_DEVICE_TABLE(of, hi6932_gmac_crg_match);
static struct platform_driver hi6932_gmac_crg_driver = {
	.probe = hi6932_gmac_crg_probe,
	.driver = {.name = "hi6932-gmac-crg", .of_match_table = hi6932_gmac_crg_match},
};
module_platform_driver(hi6932_gmac_crg_driver);
MODULE_DESCRIPTION("Experimental Hi6932 GMAC clock/reset support");
MODULE_LICENSE("GPL");
