// SPDX-License-Identifier: GPL-2.0-only
/* B535 native g_mem_ctrl DDR layout/provider, isolated from ICC activation.
 * Physical range and offsets from native bsp_shared_mem_init/ICC/version code;
 * live readonly witnesses confirmed version 0x2017 and both FIFO magic words.
 * No shared DDR writes, IOS/mailbox mapping, FIFO reset, IRQ or modem command.
 */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/of.h>
#include <linux/build_bug.h>
#include <linux/stddef.h>
#define SHARED_BASE 0xa6180000UL
#define SHARED_SIZE 0x00380000UL
struct mem_ctrl {
 void *sram_virt_addr;
 void *sram_phy_addr;
 unsigned int sram_mem_size;
 void *sddr_virt_addr;
 void *sddr_phy_addr;
 unsigned int sddr_mem_size;
};
struct mem_ctrl g_mem_ctrl;
EXPORT_SYMBOL_GPL(g_mem_ctrl);
static void __iomem *shared;
static bool mapped;
static unsigned short version_halfword;
static unsigned int sddr_magic, sram_ref_magic;
module_param(mapped, bool, 0444);
module_param(version_halfword, ushort, 0444);
module_param(sddr_magic, uint, 0444);
module_param(sram_ref_magic, uint, 0444);
int __init provider_init(void)
{
 BUILD_BUG_ON(sizeof(struct mem_ctrl) != 24);
 BUILD_BUG_ON(offsetof(struct mem_ctrl, sddr_virt_addr) != 12);
 BUILD_BUG_ON(offsetof(struct mem_ctrl, sddr_phy_addr) != 16);
 BUILD_BUG_ON(offsetof(struct mem_ctrl, sddr_mem_size) != 20);
 if (!of_machine_is_compatible("huawei,b535-232a")) return -ENODEV;
 if (!request_mem_region(SHARED_BASE, SHARED_SIZE, "b535-shared-ddr")) return -EBUSY;
 shared = ioremap_wc(SHARED_BASE, SHARED_SIZE);
 if (!shared) { release_mem_region(SHARED_BASE, SHARED_SIZE); return -ENOMEM; }
 version_halfword = readw(shared + 0x320eea);
 sddr_magic = readl(shared + 0x22a020);
 sram_ref_magic = readl(shared + 0x325428);
 if (version_halfword != 0x2017 || sddr_magic != 0xabcd8765 || sram_ref_magic != 0xabcd8765) {
  pr_err("b535_shared_ddr: native version/FIFO witness mismatch\n");
  iounmap(shared); shared = NULL;
  release_mem_region(SHARED_BASE, SHARED_SIZE);
  return -ENODEV;
 }
 /* Native memset clears all six fields; only these three become initialized. */
 g_mem_ctrl.sddr_phy_addr = (void *)SHARED_BASE;
 g_mem_ctrl.sddr_mem_size = SHARED_SIZE;
 g_mem_ctrl.sddr_virt_addr = (void *)shared;
 mapped = true;
 pr_info("b535_shared_ddr: native DDR provider mapped and witnessed; ICC inactive\n");
 return 0;
}
static void __exit provider_exit(void)
{
 mapped = false;
 memset(&g_mem_ctrl, 0, sizeof(g_mem_ctrl));
 if (shared) iounmap(shared);
 release_mem_region(SHARED_BASE, SHARED_SIZE);
}


MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 native shared DDR mapping provider, no ICC initialization");
