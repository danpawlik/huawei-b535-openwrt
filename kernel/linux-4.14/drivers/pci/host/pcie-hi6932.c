// SPDX-License-Identifier: GPL-2.0-only
/* RAM-only Hi6932 PCIe host bring-up. Two direct Hi1151 endpoints;
 * clock/reset/GPIO/DBI/CFG0 sequences hardware tested in pcie-link-probe.
 * No NAND, eFuse, USB-boot writes. No old vendor modules force-loaded.
 * INTx plus bounded single-vector MSI; endpoint DMA aperture restricted to current AP RAM. */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pci.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/spinlock.h>
#include <linux/b535-compat-4.14.h>
#include <linux/of_pci.h>
#include <linux/mutex.h>
#include <linux/bitmap.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/msi.h>

struct hi6932_pcie {
 struct pci_host_bridge *bridge;
 void __iomem *cfg, *sc, *wd;
 struct clk_bulk_data clocks[2];
 struct reset_control *ctrl_reset, *phy_reset;
 struct gpio_desc *perst;
 spinlock_t cfg_lock;
 u32 port, cfg_base, sc_base;
 int irqs[4];
 struct msi_controller msi;
 struct irq_domain *msi_domain;
 DECLARE_BITMAP(msi_used, 32);
 u32 msi_enable, msi_mask;
 int msi_irq;
 bool msi_requested;
 void *msi_page;
 dma_addr_t msi_dma;
};
static void hi6932_pcie_rmw(void __iomem *p,u32 mask,u32 value)
{writel((readl(p)&~mask)|(value&mask),p);}
static void hi6932_pcie_dbi(struct hi6932_pcie *h,bool enable)
{
 hi6932_pcie_rmw(h->sc+0xc28+h->sc_base,0x3fffff,enable?0x200000:0);
 hi6932_pcie_rmw(h->sc+0xc2c+h->sc_base,0x3fffff,enable?0x200000:0);
}
/* Pinned 4.14 drivers/pci/dwc/pcie-designware.h, first 32-vector bank. */
#define HI_MSI_LO       0x820
#define HI_MSI_HI       0x824
#define HI_MSI_ENABLE   0x828
#define HI_MSI_MASK     0x82c
#define HI_MSI_STATUS   0x830

/* Caller holds cfg_lock: DBI selection is shared with PCI config accesses. */
static void hi6932_msi_flush(struct hi6932_pcie *h)
{
 writel(h->msi_mask, h->cfg + HI_MSI_MASK);
 writel(h->msi_enable, h->cfg + HI_MSI_ENABLE);
 readl(h->cfg + HI_MSI_ENABLE);
}
static struct hi6932_pcie *hi6932_msi_host(struct irq_data *d)
{
 return container_of(irq_data_get_irq_chip_data(d), struct hi6932_pcie, msi);
}
static void hi6932_msi_mask(struct irq_data *d)
{
 struct hi6932_pcie *h = hi6932_msi_host(d);
 unsigned long flags;
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 h->msi_mask |= BIT(d->hwirq);
 hi6932_msi_flush(h);
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 pci_msi_mask_irq(d);
}
static void hi6932_msi_unmask(struct irq_data *d)
{
 struct hi6932_pcie *h = hi6932_msi_host(d);
 unsigned long flags;
 pci_msi_unmask_irq(d);
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 h->msi_mask &= ~BIT(d->hwirq);
 hi6932_msi_flush(h);
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
}
/* handle_edge_irq requires an ack callback. The parent already performed
 * the only W1C; acknowledging again here could erase a newer event. */
static void hi6932_msi_ack(struct irq_data *d)
{
}
static struct irq_chip hi6932_msi_chip = {
 .irq_ack = hi6932_msi_ack,
 .name = "PCIe-MSI",
 .irq_mask = hi6932_msi_mask,
 .irq_unmask = hi6932_msi_unmask,
 .irq_disable = hi6932_msi_mask,
 .irq_enable = hi6932_msi_unmask,
};
static int hi6932_msi_map(struct irq_domain *domain, unsigned int irq,
                          irq_hw_number_t hw)
{
 struct hi6932_pcie *h = domain->host_data;
 irq_set_chip_and_handler(irq, &hi6932_msi_chip, handle_edge_irq);
 /* Legacy arch_setup_msi_irq also sets this to &h->msi. */
 irq_set_chip_data(irq, &h->msi);
 irq_set_noprobe(irq);
 return 0;
}
static const struct irq_domain_ops hi6932_msi_ops = {
 .map = hi6932_msi_map,
};
static irqreturn_t hi6932_msi_interrupt(int irq, void *data)
{
 struct hi6932_pcie *h = data;
 unsigned long flags;
 u32 pending;
 unsigned int bit;
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 pending = readl(h->cfg + HI_MSI_STATUS) & h->msi_enable & ~h->msi_mask;
 /* W1C only this snapshot, before dispatch. Never RMW a W1C register.
  * A subsequent event remains pending; no second ack in the child chip. */
 if (pending) {
  writel(pending, h->cfg + HI_MSI_STATUS);
  readl(h->cfg + HI_MSI_STATUS);
 }
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 for (bit = 0; bit < 32; bit++)
  if (pending & BIT(bit))
   generic_handle_irq(irq_find_mapping(h->msi_domain, bit));
 return pending ? IRQ_HANDLED : IRQ_NONE;
}
static int hi6932_msi_setup(struct msi_controller *ctrl, struct pci_dev *dev,
                            struct msi_desc *desc)
{
 struct hi6932_pcie *h = container_of(ctrl, struct hi6932_pcie, msi);
 struct msi_msg msg;
 unsigned long flags;
 int bit, irq, ret;
 if (desc->msi_attrib.is_msix)
  return -EINVAL;
 spin_lock_irqsave(&h->cfg_lock, flags);
 bit = bitmap_find_free_region(h->msi_used, 32, 0);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 if (bit < 0)
  return bit;
 irq = irq_find_mapping(h->msi_domain, bit);
 ret = irq_set_msi_desc(irq, desc);
 if (ret) {
  spin_lock_irqsave(&h->cfg_lock, flags);
  bitmap_release_region(h->msi_used, bit, 0);
  spin_unlock_irqrestore(&h->cfg_lock, flags);
  return ret;
 }
 desc->nvec_used = 1;
 desc->msi_attrib.multiple = 0;
 msg.address_lo = lower_32_bits(h->msi_dma);
 msg.address_hi = upper_32_bits(h->msi_dma);
 msg.data = bit;
 pci_write_msi_msg(irq, &msg);
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 writel(BIT(bit), h->cfg + HI_MSI_STATUS);
 h->msi_enable |= BIT(bit);
 /* Remain masked until the IRQ core enables the installed handler. */
 hi6932_msi_flush(h);
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 return 0;
}
static void hi6932_msi_teardown(struct msi_controller *ctrl, unsigned int irq)
{
 struct hi6932_pcie *h = container_of(ctrl, struct hi6932_pcie, msi);
 struct irq_data *d = irq_get_irq_data(irq);
 unsigned int bit = d->hwirq;
 unsigned long flags;
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 h->msi_mask |= BIT(bit);
 h->msi_enable &= ~BIT(bit);
 hi6932_msi_flush(h);
 writel(BIT(bit), h->cfg + HI_MSI_STATUS);
 readl(h->cfg + HI_MSI_STATUS);
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 /* A parent snapshot may still be dispatching this child. */
 synchronize_irq(h->msi_irq);
 irq_set_msi_desc(irq, NULL);
 spin_lock_irqsave(&h->cfg_lock, flags);
 bitmap_release_region(h->msi_used, bit, 0);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
}
static void hi6932_msi_release(void *data)
{
 struct hi6932_pcie *h = data;
 unsigned long flags;
 unsigned int bit, irq;
 /* Runs before clocks/iomaps are released; PCI children already removed. */
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 h->msi_mask = ~0U;
 h->msi_enable = 0;
 hi6932_msi_flush(h);
 writel(~0U, h->cfg + HI_MSI_STATUS);
 writel(0, h->cfg + HI_MSI_LO);
 writel(0, h->cfg + HI_MSI_HI);
 readl(h->cfg + HI_MSI_HI);
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 if (h->msi_requested)
  free_irq(h->msi_irq, h);
 if (h->msi_domain) {
  for (bit = 0; bit < 32; bit++) {
   irq = irq_find_mapping(h->msi_domain, bit);
   if (irq)
    irq_dispose_mapping(irq);
  }
  irq_domain_remove(h->msi_domain);
 }
 if (h->msi_page)
  dma_free_coherent(h->msi.dev, PAGE_SIZE, h->msi_page, h->msi_dma);
}
static int hi6932_msi_init(struct hi6932_pcie *h, struct platform_device *pdev)
{
 struct device *dev = &pdev->dev;
 unsigned long flags;
 unsigned int bit;
 int ret;
 h->msi.dev = dev;
 h->msi.owner = THIS_MODULE;
 h->msi.of_node = dev->of_node;
 h->msi.setup_irq = hi6932_msi_setup;
 h->msi.teardown_irq = hi6932_msi_teardown;
 h->msi_irq = platform_get_irq_byname(pdev, "msi");
 if (h->msi_irq < 0)
  return h->msi_irq;
 /* No msi-parent/msi-map: this is a legacy, nonhierarchical domain. */
 if (of_find_property(dev->of_node, "msi-parent", NULL) ||
     of_find_property(dev->of_node, "msi-map", NULL))
  return -EINVAL;
 ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
 if (ret)
  return ret;
 h->msi_page = dma_alloc_coherent(dev, PAGE_SIZE, &h->msi_dma, GFP_KERNEL);
 if (!h->msi_page)
  return -ENOMEM;
 /* Identity bus/AP aperture is the existing inbound window. Fail closed. */
 if (h->msi_dma < 0xa6c00000ULL ||
     h->msi_dma > 0xaf600000ULL - PAGE_SIZE) {
  dma_free_coherent(dev, PAGE_SIZE, h->msi_page, h->msi_dma);
  h->msi_page = NULL;
  return -ERANGE;
 }
 /* Establish safe hardware state before requesting the parent IRQ. */
 spin_lock_irqsave(&h->cfg_lock, flags);
 hi6932_pcie_dbi(h, true);
 h->msi_mask = ~0U;
 hi6932_msi_flush(h);
 writel(~0U, h->cfg + HI_MSI_STATUS);
 writel(lower_32_bits(h->msi_dma), h->cfg + HI_MSI_LO);
 writel(upper_32_bits(h->msi_dma), h->cfg + HI_MSI_HI);
 readl(h->cfg + HI_MSI_HI);
 hi6932_pcie_dbi(h, false);
 spin_unlock_irqrestore(&h->cfg_lock, flags);
 ret = devm_add_action_or_reset(dev, hi6932_msi_release, h);
 if (ret)
  return ret;
 h->msi_domain = irq_domain_add_linear(NULL, 32, &hi6932_msi_ops, h);
 if (!h->msi_domain)
  return -ENOMEM;
 for (bit = 0; bit < 32; bit++)
  if (!irq_create_mapping(h->msi_domain, bit))
   return -ENOMEM;
 ret = request_irq(h->msi_irq, hi6932_msi_interrupt, 0, dev_name(dev), h);
 if (ret)
  return ret;
 h->msi_requested = true;
 h->bridge->msi = &h->msi;
 return 0;
}

static bool hi6932_pcie_link_up(struct hi6932_pcie *h)
{
 u32 value=readl(h->sc+0xe38+h->port*0x28);
 return (value&(BIT(5)|BIT(15)))==(BIT(5)|BIT(15));
}
static int hi6932_pcie_cfg_access(struct pci_bus *bus,unsigned int devfn,
                               int where,int size,u32 *value,bool write)
{
 struct hi6932_pcie *h=bus->sysdata;
 unsigned long flags;
 void __iomem *address;
 bool root=!bus->parent;
 if (devfn || where<0 || where>=4096 || (size!=1&&size!=2&&size!=4) ||
     (where&(size-1)) || (!root&&(bus->number!=1||!hi6932_pcie_link_up(h)))) {
  if(!write)*value=0xffffffff;
  return PCIBIOS_DEVICE_NOT_FOUND;
 }
 spin_lock_irqsave(&h->cfg_lock,flags);
 hi6932_pcie_dbi(h,root);
 address=h->cfg+(root?0:0x100000)+where;
 if(write) {
  if(size==1)writeb(*value,address);
  else if(size==2)writew(*value,address);
  else writel(*value,address);
 } else {
  if(size==1)*value=readb(address);
  else if(size==2)*value=readw(address);
  else *value=readl(address);
 }
 hi6932_pcie_dbi(h,false);
 spin_unlock_irqrestore(&h->cfg_lock,flags);
 return PCIBIOS_SUCCESSFUL;
}
static int hi6932_pcie_read(struct pci_bus *bus,unsigned int devfn,int where,int size,u32 *value)
{return hi6932_pcie_cfg_access(bus,devfn,where,size,value,false);}
static int hi6932_pcie_write(struct pci_bus *bus,unsigned int devfn,int where,int size,u32 value)
{return hi6932_pcie_cfg_access(bus,devfn,where,size,&value,true);}
static struct pci_ops hi6932_pcie_ops={.read=hi6932_pcie_read,.write=hi6932_pcie_write};
static int hi6932_pcie_irq(const struct pci_dev *dev,u8 slot,u8 pin)
{
 struct hi6932_pcie *h=dev->bus->sysdata;
 return pin>=1&&pin<=4?h->irqs[pin-1]:0;
}
static void hi6932_pcie_iatu(struct hi6932_pcie *h,u32 index,u32 type,
                            u32 base,u32 limit,u32 target,u32 control)
{
 writel(index,h->cfg+0x900);writel(type,h->cfg+0x904);
 writel(base,h->cfg+0x90c);writel(0,h->cfg+0x910);
 writel(limit,h->cfg+0x914);writel(target,h->cfg+0x918);
 writel(0,h->cfg+0x91c);writel(control,h->cfg+0x908);
}
static bool hi6932_pcie_guard_start(struct hi6932_pcie *h)
{
 if(!h->wd||readl(h->wd)!=0x1e0000||readl(h->wd+8))return false;
 writel(0x1acce551,h->wd+0xc00);writel(0,h->wd+0xc);
 writel(3,h->wd+8);writel(0,h->wd+0xc00);
 return true;
}
static void hi6932_pcie_guard_stop(struct hi6932_pcie *h,bool active)
{
 if(!active)return;
 writel(0x1acce551,h->wd+0xc00);writel(0,h->wd+0xc);
 writel(0,h->wd+8);writel(0,h->wd+0xc00);
}
/* Both root ports share the same three B535 rails. Linux 4.14 has no
 * NONEXCLUSIVE GPIO request flag, so share one real descriptor ownership
 * with reference counting. A failed first probe releases its descriptors;
 * an active second port keeps them owned. Releasing never powers rails off. */
static DEFINE_MUTEX(b535_rails_lock);
static struct gpio_desc *b535_rails[3];
static unsigned int b535_rail_users;

static void b535_rails_put(void *unused)
{
	int i;
	mutex_lock(&b535_rails_lock);
	if (!WARN_ON(!b535_rail_users) && !--b535_rail_users) {
		for (i = 0; i < ARRAY_SIZE(b535_rails); i++) {
			gpiod_put(b535_rails[i]);
			b535_rails[i] = NULL;
		}
	}
	mutex_unlock(&b535_rails_lock);
}

static int hi6932_pcie_wifi_power(struct device *dev, bool cold)
{
	static const char *const names[] = { "wifi3v3", "wifi2g", "wifi5g" };
	int i, ret = 0, acquired = 0;
	mutex_lock(&b535_rails_lock);
	/* Power-cycle semantics are intentionally unavailable in this port:
	 * an endpoint on the other root port may already be alive. */
	if (cold) {
		ret = -EOPNOTSUPP;
		goto unlock;
	}
	if (!b535_rail_users) {
		for (i = 0; i < ARRAY_SIZE(names); i++) {
			b535_rails[i] = gpiod_get(dev, names[i], GPIOD_OUT_HIGH);
			if (IS_ERR(b535_rails[i])) {
				ret = PTR_ERR(b535_rails[i]);
				b535_rails[i] = NULL;
				goto release;
			}
			acquired++;
			msleep(100);
		}
	}
	b535_rail_users++;
	mutex_unlock(&b535_rails_lock);
	return devm_add_action_or_reset(dev, b535_rails_put, NULL);
release:
	while (acquired) {
		--acquired;
		gpiod_put(b535_rails[acquired]);
		b535_rails[acquired] = NULL;
	}
unlock:
	mutex_unlock(&b535_rails_lock);
	return ret;
}

static void hi6932_pcie_clocks_off(void *data)
{
 struct hi6932_pcie *h=data;
 clk_bulk_disable_unprepare(ARRAY_SIZE(h->clocks),h->clocks);
}

static int hi6932_pcie_hardware(struct hi6932_pcie *h,struct device *dev)
{
 u32 state,id;
 int ret;
 ret=clk_bulk_prepare_enable(ARRAY_SIZE(h->clocks),h->clocks);
 if(ret)return ret;
 ret=devm_add_action_or_reset(dev,hi6932_pcie_clocks_off,h);
 if(ret)return ret;
 /* Diagnostic firmware-PHY adoption requires the verified final handoff:
  * both MACs stopped, both MASTER bits cleared, TRPND drained. Never adopt
  * an arbitrary live endpoint or silently fall back to a reset sequence. */
 if (of_property_read_bool(dev->of_node,"hisilicon,keep-quiesced-boot-phy")) {
  u32 ep, command, device_status=0;
  unsigned int cap, tries;
  bool exp_found=false;
  if (!hi6932_pcie_link_up(h)) return -ENOLINK;
  hi6932_pcie_dbi(h,false);
  ep=readl(h->cfg+0x100000);
  command=readl(h->cfg+0x100004);
  cap=readl(h->cfg+0x100034)&0xfc;
  for (tries=0;cap>=0x40 && cap<=0xf4 && tries<48;tries++) {
   u32 value=readl(h->cfg+0x100000+cap);
   if(value==0xffffffff) return -EIO;
   if((value&0xff)==PCI_CAP_ID_EXP) {
    device_status=readl(h->cfg+0x100000+cap+PCI_EXP_DEVCTL);
    exp_found=true;
    break;
   }
   cap=(value>>8)&0xfc;
  }
  if(!exp_found)return -ENODEV;
  dev_info(dev,"Quiesced boot PHY: EP=%08x command=%08x device_status=%08x\n",ep,command,device_status);
  if (ep!=0x000159e7 || (command&PCI_COMMAND_MASTER) ||
      (device_status&((u32)PCI_EXP_DEVSTA_TRPND<<16))) return -EBUSY;
  hi6932_pcie_dbi(h,true);
  id=readl(h->cfg);
  if(id!=0x693219e5){hi6932_pcie_dbi(h,false);return -ENODEV;}
  dev_info(dev,"Preserving verified quiesced firmware PHY on port%u\n",h->port);
  goto setup_windows;
 }
 hi6932_pcie_rmw(h->sc+0xc44+h->sc_base,BIT(11),0);
 hi6932_pcie_rmw(h->sc+0xc1c+h->sc_base,BIT(8)|BIT(9),BIT(9));
 if(!h->port) {
  hi6932_pcie_rmw(h->sc+0xc14,BIT(13)|BIT(8)|BIT(4),BIT(4));
  hi6932_pcie_rmw(h->sc+0xc10,3|BIT(30),3|BIT(30));
  hi6932_pcie_rmw(h->sc+0xc14,BIT(16)|BIT(17)|BIT(12)|BIT(5)|BIT(9),BIT(16)|BIT(17)|BIT(5));
 } else {
  hi6932_pcie_rmw(h->sc+0xc14,BIT(15)|BIT(10)|BIT(6),BIT(6));
  hi6932_pcie_rmw(h->sc+0xc10,3<<16,3<<16);
  hi6932_pcie_rmw(h->sc+0xc14,BIT(18)|BIT(19)|BIT(14)|BIT(7)|BIT(11),BIT(18)|BIT(19)|BIT(7));
 }
 h->perst=devm_gpiod_get(dev,"reset",GPIOD_OUT_HIGH);
 if(IS_ERR(h->perst))return PTR_ERR(h->perst);
 ret=reset_control_assert(h->ctrl_reset);
 if(ret)return ret;
 ret=reset_control_assert(h->phy_reset);
 if(ret)return ret;
 /* Keep endpoint PERST asserted while all shared WiFi rails stabilize.
  * The earlier sequence released PERST before enabling the rails, which
  * can leave the endpoint's MAC/PHY logic in power-on reset despite a
  * responding PCIe configuration block. */
 ret=hi6932_pcie_wifi_power(dev,!h->port && of_property_read_bool(dev->of_node,"hisilicon,ram-wifi-cold-reset"));
 if(ret)return ret;
 msleep(100);
 gpiod_set_value_cansleep(h->perst,0);
 hi6932_pcie_rmw(h->sc+0xc18+h->sc_base,BIT(22),0);
 hi6932_pcie_rmw(h->sc+0xc1c+h->sc_base,BIT(16),0);
 ret=reset_control_deassert(h->phy_reset);
 if(ret)return ret;
 ret=reset_control_deassert(h->ctrl_reset);
 if(ret)return ret;
 ret=readl_poll_timeout(h->sc+(h->port?0xe88:0xe8c),state,!(state&BIT(19)),10,100000);
 if(ret)return ret;
 msleep(20);
 hi6932_pcie_rmw(h->sc+0xc28+h->sc_base,0xf0000000,0x40000000);
 hi6932_pcie_rmw(h->sc+0xc2c+h->sc_base,BIT(23),0);
 hi6932_pcie_rmw(h->sc+0xc44+h->sc_base,BIT(3),BIT(3));
 hi6932_pcie_dbi(h,true);
 id=readl(h->cfg);
 dev_info(dev,"Root controller ID=%08x\n",id);
 if(id!=0x693219e5){hi6932_pcie_dbi(h,false);return -ENODEV;}
 hi6932_pcie_rmw(h->cfg+8,0xffffff00,0x06040000);
 hi6932_pcie_rmw(h->cfg+0x710,0x3f0000,0x10000);
 /* Installed bsp_pcie_ctrl_init c05018a4..c0501c20: x1 in both
  * lane fields, force Gen1 in LinkCap/LinkControl2, and the Hi6932 PHY
  * N_FTS=64 workaround. The former port left the root advertising and
  * negotiating Gen2; native hardware snapshots negotiate Gen1.
  * Program before LTSSM enable, with DBI active; no endpoint DMA changes. */
 hi6932_pcie_rmw(h->cfg+0x80c,0x1ff00,0x10100);
 hi6932_pcie_rmw(h->cfg+0x7c,0xf|0x3f0|0x38000,1|0x10|0x38000);
 hi6932_pcie_rmw(h->cfg+0xa0,0xf,1);
 hi6932_pcie_rmw(h->cfg+0x70c,0xffff00,0x404000);
 dev_info(dev,"Native Gen1/PHY policy: LCAP=%08x LCTL2=%08x FTS=%08x width=%08x\n",
          readl(h->cfg+0x7c),readl(h->cfg+0xa0),readl(h->cfg+0x70c),readl(h->cfg+0x80c));
setup_windows:
 /* Installed bsp_pcie_bar_init c050157c..c0501610: in RC mode,
  * disable all six DBI2 BAR mask registers before Linux sizes resources.
  * Otherwise reset-default RC BARs consume 32MiB of the device aperture.
  * Endpoint BARs and protected AP inbound DMA bounds are unaffected. */
 {
  unsigned int bar;
  for(bar=0;bar<6;bar++)writel(0,h->cfg+0x1010+4*bar);
  dev_info(dev,"RC DBI2 BAR masks disabled: bar0=%08x bar1=%08x\n",
           readl(h->cfg+0x1010),readl(h->cfg+0x1014));
 }
 writel(0x00010100,h->cfg+0x18);
 hi6932_pcie_iatu(h,0,4,h->cfg_base,h->cfg_base+0x1fffff,0,0x90000000);
 hi6932_pcie_iatu(h,3,0,h->cfg_base+0x2000000,h->cfg_base+0x9ffffff,h->cfg_base+0x2000000,0x80000000);
 /* WiFi DMA can only address AP RAM, not modem/TEE or peripheral MMIO. */
 hi6932_pcie_iatu(h,BIT(31)|1,0,0xa6c00000,0xaf5fffff,0xa6c00000,0x80000000);
 hi6932_pcie_dbi(h,false);
 hi6932_pcie_rmw(h->sc+0xc44+h->sc_base,BIT(11),BIT(11));
 ret=readl_poll_timeout(h->sc+0xe38+h->port*0x28,state,
     (state&(BIT(5)|BIT(15)))==(BIT(5)|BIT(15)),1000,5000000);
 dev_info(dev,"PCIe%u link result=%d status=%08x\n",h->port,ret,state);
 return ret;
}
/* Host setup follows drivers/pci/host/pci-host-common.c in 4.14.
 * This board only implements the known non-prefetchable MEM window. */
static int b535_pci_host_probe(struct hi6932_pcie *h, struct device *dev)
{
	struct pci_host_bridge *bridge = h->bridge;
	struct resource_entry *win;
	struct pci_bus *child;
	resource_size_t iobase;
	int ret, mem = 0, buses = 0;
	ret = of_pci_get_host_bridge_resources(dev->of_node, 0, 1,
					       &bridge->windows, &iobase);
	if (ret)
		return ret;
	resource_list_for_each_entry(win, &bridge->windows) {
		switch (resource_type(win->res)) {
		case IORESOURCE_MEM:
			if (win->offset || win->res->start != h->cfg_base + 0x2000000 ||
			    win->res->end != h->cfg_base + 0x9ffffff) {
				ret = -EINVAL;
				goto fail;
			}
			mem++;
			break;
		case IORESOURCE_BUS:
			if (win->res->start || win->res->end != 1) {
				ret = -EINVAL;
				goto fail;
			}
			buses++;
			break;
		default:
			ret = -EINVAL;
			goto fail;
		}
	}
	if (mem != 1 || buses != 1) {
		ret = -EINVAL;
		goto fail;
	}
	ret = devm_request_pci_bus_resources(dev, &bridge->windows);
	if (ret)
		goto fail;
	bridge->dev.parent = dev;
	bridge->busnr = 0;
	ret = pci_scan_root_bus_bridge(bridge);
	if (ret)
		goto fail;
	pci_bus_size_bridges(bridge->bus);
	pci_bus_assign_resources(bridge->bus);
	list_for_each_entry(child, &bridge->bus->children, node)
		pcie_bus_configure_settings(child);
	pci_bus_add_devices(bridge->bus);
	return 0;
fail:
	pci_free_resource_list(&bridge->windows);
	return ret;
}

static int hi6932_pcie_probe(struct platform_device *pdev)
{
 struct device *dev=&pdev->dev;
 struct hi6932_pcie *h;
 struct resource *resource;
 static const char *const irq_names[]={"inta","intb","intc","intd"};
 int ret,i;
 bool guarded;
 if (of_property_read_bool(dev->of_node, "hisilicon,native-takeover") ||
     of_property_read_bool(dev->of_node, "linux,pci-probe-only"))
  return -EOPNOTSUPP;
 h=devm_kzalloc(dev,sizeof(*h),GFP_KERNEL);
 if(!h)return -ENOMEM;
 ret=of_property_read_u32(dev->of_node,"hisilicon,port-id",&h->port);
 if(ret||h->port>1)return -EINVAL;
 h->sc_base=h->port*0x60;
 resource=platform_get_resource(pdev,IORESOURCE_MEM,0);
 if(!resource)return -ENODEV;
 h->cfg_base=resource->start;
 h->cfg=b535_devm_ioremap_resource(pdev,0);
 if(IS_ERR(h->cfg))return PTR_ERR(h->cfg);
 h->sc=devm_ioremap(dev,0x90100000,0x1000);
 if(!h->sc)return -ENOMEM;
 h->clocks[0].id="ctrl";h->clocks[1].id="phy";
 ret=devm_clk_bulk_get(dev,ARRAY_SIZE(h->clocks),h->clocks);
 if(ret)return b535_err_probe(dev,ret,"PCIe clocks unavailable\n");
 h->ctrl_reset=devm_reset_control_get_exclusive(dev,"ctrl");
 if(IS_ERR(h->ctrl_reset))return PTR_ERR(h->ctrl_reset);
 h->phy_reset=devm_reset_control_get_exclusive(dev,"phy");
 if(IS_ERR(h->phy_reset))return PTR_ERR(h->phy_reset);
 for(i=0;i<ARRAY_SIZE(irq_names);i++) {
  h->irqs[i]=platform_get_irq_byname(pdev,irq_names[i]);
  /* B535 exposes one combined endpoint INTx line, not four PCI pins. */
  if (i && h->irqs[i] == -ENXIO) h->irqs[i] = 0;
  else if (h->irqs[i]<0) return h->irqs[i];
 }
 spin_lock_init(&h->cfg_lock);
 if(of_property_read_bool(dev->of_node,"hisilicon,ram-watchdog-guard")) {
  h->wd=devm_ioremap(dev,0x90001000,0x1000);
  if(!h->wd)return -ENOMEM;
 }
 guarded=hi6932_pcie_guard_start(h);
 ret=hi6932_pcie_hardware(h,dev);
 if(ret)goto out;
 h->bridge=devm_pci_alloc_host_bridge(dev,0);
 if(!h->bridge){ret=-ENOMEM;goto out;}
 h->bridge->sysdata=h;
 h->bridge->ops=&hi6932_pcie_ops;
 h->bridge->map_irq=hi6932_pcie_irq;
 h->bridge->swizzle_irq=pci_common_swizzle;
 platform_set_drvdata(pdev,h);
 ret=hi6932_msi_init(h,pdev);
 if(ret)goto out;
 ret=b535_pci_host_probe(h,dev);
out:
 hi6932_pcie_guard_stop(h,guarded);
 return ret;
}
static int hi6932_pcie_remove(struct platform_device *pdev)
{
 struct hi6932_pcie *h=platform_get_drvdata(pdev);
 pci_lock_rescan_remove();
 pci_stop_root_bus(h->bridge->bus);pci_remove_root_bus(h->bridge->bus);
 pci_unlock_rescan_remove();
 devm_remove_action(&pdev->dev, hi6932_msi_release, h);
 hi6932_msi_release(h);
 hi6932_pcie_rmw(h->sc+0xc44+h->sc_base,BIT(11),0);
 return 0;
}
static const struct of_device_id hi6932_pcie_match[]={
 {.compatible="hisilicon,hi6932-pcie"},{}
};
MODULE_DEVICE_TABLE(of,hi6932_pcie_match);
static struct platform_driver hi6932_pcie_driver={
 .probe=hi6932_pcie_probe,.remove=hi6932_pcie_remove,
 .driver={.name="hi6932-pcie",.of_match_table=hi6932_pcie_match,.suppress_bind_attrs=true},
};
module_platform_driver(hi6932_pcie_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Experimental Hi6932 PCIe host for direct Hi1151 endpoints");
