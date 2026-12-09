// SPDX-License-Identifier: GPL-2.0-only
/* Initial Hi6932 board support for RAM bring-up, not a complete router BSP.
 * GIC, architected timer and AMBA devices are described by the board DT.
 * No boot-mode, efuse or flash programming is performed here.
 * AP watchdog restart is opt-in for RAM validation. */
#include <asm/mach/arch.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/reboot.h>
#include <linux/workqueue.h>

/* Installed fastboot_watchdog_stop, c066c34c, DT watchdog_sre90001000.
 * Only the inherited 60s boot timer is stopped, as the stock kernel does. */
static int __init hi6932_stop_inherited_boot_watchdog(void)
{
 void __iomem *p;
 u32 load, control;
 if (!of_machine_is_compatible("huawei,b535-232a") ||
     !of_property_read_bool(of_root, "hisilicon,stop-inherited-boot-watchdog"))
  return 0;
 p = ioremap(0x90001000, 0x1000);
 if (!p) return -ENOMEM;
 load = readl(p); control = readl(p + 8);
 pr_info("Hi6932 inherited watchdog: load=%08x control=%08x\n", load, control);
 if (load == 0x001e0000) {
  writel(0x1acce551, p + 0xc00);
  if (readl(p) == 0x001e0000) {
   writel(0, p + 0xc);
   writel(0, p + 8);
   pr_info("Hi6932 inherited boot watchdog stopped: control=%08x\n", readl(p + 8));
  }
  writel(0, p + 0xc00);
 }
 iounmap(p);
 return 0;
}
arch_initcall(hi6932_stop_inherited_boot_watchdog);

/* Native stock keepalive (watchdog_keepalive c066c200, bsp_hardtimer request_id 1)
 * reloads hardtimer "acpu wdt" at 0x2001b020 every 15 s (busybox watchdog -t 15)
 * with LOAD = 60 s at 32768 Hz. Its expiry is taken by LPM3 ("wdt acore irq"):
 * LPM3 raises IPC_ACPU_INT_MCU_SRC_DUMP (bit 11, lpm3_agent in stock) and resets
 * the whole SoC 3000 s later. Without this feed the board reset ~3159 s after
 * power-on (last native feed + 60 s + 3000 s). Keep reloading it like stock does. */
#define HI6932_ACPU_WDT_TIMER	0x2001b020
#define HI6932_ACPU_WDT_LOAD	0x001e0000
#define HI6932_ACPU_WDT_PERIOD	(15 * HZ)
static void __iomem *hi6932_acpu_wdt;
static void hi6932_acpu_wdt_feed(struct work_struct *work);
static DECLARE_DELAYED_WORK(hi6932_acpu_wdt_work, hi6932_acpu_wdt_feed);
static void hi6932_acpu_wdt_feed(struct work_struct *work)
{
 /* Writing LOAD restarts the count (verified live: VALUE reloads at once). */
 writel(HI6932_ACPU_WDT_LOAD, hi6932_acpu_wdt);
 queue_delayed_work(system_wq, &hi6932_acpu_wdt_work, HI6932_ACPU_WDT_PERIOD);
}
static int __init hi6932_acpu_wdt_feed_init(void)
{
 u32 load, control;
 if (!of_machine_is_compatible("huawei,b535-232a"))
  return 0;
 hi6932_acpu_wdt = ioremap(HI6932_ACPU_WDT_TIMER, 0x20);
 if (!hi6932_acpu_wdt)
  return -ENOMEM;
 load = readl(hi6932_acpu_wdt);
 control = readl(hi6932_acpu_wdt + 8);
 /* Only feed the timer the native kernel left armed (enable bit 0x80). */
 if (load != HI6932_ACPU_WDT_LOAD || !(control & 0x80)) {
  pr_info("Hi6932 acpu wdt timer not armed: load=%08x control=%08x\n",
          load, control);
  iounmap(hi6932_acpu_wdt);
  hi6932_acpu_wdt = NULL;
  return 0;
 }
 hi6932_acpu_wdt_feed(NULL);
 pr_info("Hi6932 acpu wdt timer feed started: control=%08x period=15s\n",
         control);
 return 0;
}
arch_initcall_sync(hi6932_acpu_wdt_feed_init);
/* The AP watchdog reset path has returned prior RAM diagnostics to USB ROM.
 * Do not touch boot selection, NV counters or modem/TEE memory. Mapping is
 * acquired at init because the restart notifier runs in atomic context. */
static void __iomem *hi6932_restart_wdt;
static int hi6932_watchdog_restart(struct notifier_block *nb,
                                  unsigned long action, void *data)
{
 void __iomem *p = hi6932_restart_wdt;
 int i;
 writel(0x1acce551, p + 0xc00);
 writel(0, p + 8);
 writel(0, p + 0xc);
 /* Observed AP watchdog frequency is 32768Hz; reset occurs on second expiry. */
 writel(32768, p);
 writel(3, p + 8);
 writel(0, p + 0xc00);
 readl(p + 8); /* Complete posted writes before waiting for reset. */
 for (i = 0; i < 10; i++)
  mdelay(1000);
 pr_emerg("Hi6932 watchdog restart did not reset the AP\n");
 return NOTIFY_DONE;
}
static struct notifier_block hi6932_restart_nb = {
 .notifier_call = hi6932_watchdog_restart,
 .priority = 192,
};
static int __init hi6932_init_restart(void)
{
 int ret;
 u32 control;
 if (!of_machine_is_compatible("huawei,b535-232a") ||
     !of_property_read_bool(of_root, "hisilicon,ram-watchdog-restart"))
  return 0;
 hi6932_restart_wdt = ioremap(0x90001000, 0x1000);
 if (!hi6932_restart_wdt)
  return -ENOMEM;
 control = readl(hi6932_restart_wdt + 8);
 if (readl(hi6932_restart_wdt) != 0x001e0000 ||
     (control != 0 && control != 3)) {
  iounmap(hi6932_restart_wdt);
  hi6932_restart_wdt = NULL;
  return -ENODEV;
 }
 ret = register_restart_handler(&hi6932_restart_nb);
 if (ret) {
  iounmap(hi6932_restart_wdt);
  hi6932_restart_wdt = NULL;
 } else {
  pr_info("Hi6932 AP watchdog restart handler registered (RAM test)\n");
 }
 return ret;
}
device_initcall(hi6932_init_restart);
static const char *const hi6932_compat[] __initconst = {
 "huawei,b535-232a", "hisilicon,hi6932", NULL,
};
DT_MACHINE_START(HI6932_DT, "HiSilicon Hi6932 B535 standalone development")
 .dt_compat = hi6932_compat,
MACHINE_END
