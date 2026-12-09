/* B535 logging API port to the own OpenWrt kernel log.
 * Preserves variadic call shape, module prefix, ordinary severity and factory
 * exclusion. Intentionally replaces Huawei SRAM/device/ring readiness policy
 * with the real Linux printk backend; no vendor /dev/mlog ABI is supplied.
 */
#include <linux/kernel.h>
#include <linux/linkage.h>
#include <linux/export.h>
#include <stdarg.h>
asmlinkage void mlog_print(char *module, int level, const char *format, ...)
{
 struct va_format vaf;
 va_list args;
 if (!module || !format || level == 16)
  return;
 va_start(args, format);
 vaf.fmt = format;
 vaf.va = &args;
 switch (level) {
 case 1:
  printk(KERN_CRIT "b535[%s]: %pV\n", module, &vaf);
  break;
 case 2:
  printk(KERN_ERR "b535[%s]: %pV\n", module, &vaf);
  break;
 case 4:
  printk(KERN_WARNING "b535[%s]: %pV\n", module, &vaf);
  break;
 case 8:
  printk(KERN_INFO "b535[%s]: %pV\n", module, &vaf);
  break;
 default:
  printk(KERN_DEBUG "b535[%s:%d]: %pV\n", module, level, &vaf);
  break;
 }
 va_end(args);
}
EXPORT_SYMBOL(mlog_print);
