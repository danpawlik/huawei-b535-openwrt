// SPDX-License-Identifier: GPL-2.0-only
/* B535 OpenWrt console logging profile. API/threshold/error codes derived from
 * Huawei drv/log/bsp_om_log.c and .h. Vendor dump/HSO log routing is excluded
 * from this console profile; messages are actually formatted into printk.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <stdarg.h>
#include <bsp_trace.h>
#define LOG_INVALID_MODULE ((u32)(0x80000000 | BSP_DEF_ERR(BSP_MODU_LOG, 0)) + 1)
#define LOG_INVALID_LEVEL (LOG_INVALID_MODULE + 1)
static u32 levels[BSP_MODU_MAX] = {[0 ... BSP_MODU_MAX-1] = BSP_LOG_LEVEL_ERROR};
u32 bsp_mod_level_set(bsp_module_e id, u32 level)
{
 if ((unsigned int)id >= BSP_MODU_MAX) return LOG_INVALID_MODULE;
 if (level > BSP_LOG_LEVEL_MAX) return LOG_INVALID_LEVEL;
 WRITE_ONCE(levels[id], level);
 return 0;
}
EXPORT_SYMBOL_GPL(bsp_mod_level_set);
u32 bsp_log_module_cfg_get(bsp_module_e id)
{
 if ((unsigned int)id >= BSP_MODU_MAX) return LOG_INVALID_MODULE;
 return READ_ONCE(levels[id]);
}
EXPORT_SYMBOL_GPL(bsp_log_module_cfg_get);
void bsp_trace(bsp_log_level_e level, bsp_module_e id, char *fmt, ...)
{
 char buffer[256];
 va_list args;
 if (!fmt || (unsigned int)id >= BSP_MODU_MAX ||
     READ_ONCE(levels[id]) > level) return;
 va_start(args, fmt);
 vsnprintf(buffer, sizeof(buffer), fmt, args);
 va_end(args);
 printk(KERN_ERR "%s", buffer);
}
EXPORT_SYMBOL_GPL(bsp_trace);
int __init b535_log_init(void)
{
 if (!bsp_mod_level_set(BSP_MODU_MAX, 0) ||
     !bsp_mod_level_set(BSP_MODU_ICC, BSP_LOG_LEVEL_MAX+1) ||
     bsp_log_module_cfg_get(BSP_MODU_ICC) != BSP_LOG_LEVEL_ERROR)
  return -EINVAL;
 bsp_trace(BSP_LOG_LEVEL_ERROR, BSP_MODU_ICC,
           "b535_log: console provider selfcheck %u passed; ICC inactive\n", 51);
 return 0;
}
static void __exit b535_log_exit(void) {}


MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 BSP console logging profile, no modem log/dump routing");
