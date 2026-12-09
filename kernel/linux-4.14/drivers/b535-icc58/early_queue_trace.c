// SPDX-License-Identifier: GPL-2.0-only
/* bt1: bounded observation only; no ownership or atomic-snapshot claim. */
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/string.h>
#include <linux/sched/clock.h>

static bool trace_boot __initdata;
static bool trace_enabled __initdata;

/* Single init thread, fixed capacity matching the thirteen pinned call sites.
 * Stage strings have static lifetime. All records disappear with init memory. */
#define B535_QUEUE_RECORDS 25
enum trace_status { TRACE_OK, TRACE_CRG_MAP, TRACE_CLOCKS,
                    TRACE_ENGINE_MAP, TRACE_VERSION };
struct queue_record {
 const char *stage;
 u64 begin, end;
 u32 v[10], raw;
 enum trace_status status;
};
static struct queue_record records[B535_QUEUE_RECORDS] __initdata;
static unsigned int record_count __initdata;
static bool trace_flushed __initdata;

void __init b535_queue_trace_flush(void)
{
 unsigned int i;
 if (!trace_enabled || trace_flushed)
  return;
 trace_flushed = true;
 for (i = 0; i < record_count; i++) {
  const struct queue_record *r = &records[i];
  const u32 *v = r->v;
  switch (r->status) {
  case TRACE_CRG_MAP:
   pr_info("B535Q bt1 %s skipped=crg-map\n", r->stage);
   break;
  case TRACE_CLOCKS:
   pr_info("B535Q bt1 %s skipped=clocks raw=%08x\n", r->stage, r->raw);
   break;
  case TRACE_ENGINE_MAP:
   pr_info("B535Q bt1 %s skipped=engine-map\n", r->stage);
   break;
  case TRACE_VERSION:
   pr_info("B535Q bt1 %s skipped=ipf-version raw=%08x\n", r->stage, r->raw);
   break;
  case TRACE_OK:
   pr_info("B535Q bt1 %s ns=%llu..%llu raw=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
           r->stage, (unsigned long long)r->begin, (unsigned long long)r->end,
           v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9]);
   break;
  }
 }
}

static int __init b535_queue_option(char *value)
{
 trace_boot = value && !strcmp(value, "1");
 return trace_boot ? 0 : -EINVAL;
}
early_param("b535_queue_trace", b535_queue_option);

void __init b535_early_queue_trace(const char *stage)
{
 void __iomem *crg, *ipf = NULL, *psam = NULL;
 struct queue_record *r;
 u32 *v, clocks, version;
 if (!trace_enabled || trace_flushed || record_count >= B535_QUEUE_RECORDS)
  return;
 r = &records[record_count++];
 r->stage = stage;
 v = r->v;
 crg = ioremap(0x90000000, 0x1000);
 if (!crg) {
  r->status = TRACE_CRG_MAP;
  return;
 }
 /* Same native-proven clock-status prerequisite as b535queuero. */
 clocks = readl(crg + 0x00c);
 if ((clocks & 0x180) != 0x180) {
  r->status = TRACE_CLOCKS;
  r->raw = clocks;
  goto out;
 }
 ipf = ioremap(0x91003000, 0x1000);
 psam = ioremap(0x91040000, 0x1000);
 if (!ipf || !psam) {
  r->status = TRACE_ENGINE_MAP;
  goto out;
 }
 version = readl(ipf + 0x020);
 if (version != 0x31333061) {
  r->status = TRACE_VERSION;
  r->raw = version;
  goto out;
 }
 r->begin = sched_clock();
 /* Identical order and offsets to native pre-jump and b535queuero. */
 v[0] = readl(ipf + 0x008);
 v[1] = readl(psam + 0x284);
 v[2] = readl(ipf + 0x154);
 v[3] = readl(crg + 0xa00);
 v[4] = readl(psam + 0x298);
 v[5] = readl(psam + 0x29c);
 v[6] = readl(psam + 0x2a8);
 v[7] = readl(psam + 0x2ac);
 v[8] = readl(ipf + 0x178);
 v[9] = readl(ipf + 0x17c);
 r->end = sched_clock();
 r->status = TRACE_OK;
out:
 if (psam) iounmap(psam);
 if (ipf) iounmap(ipf);
 iounmap(crg);
}

static int __init b535_queue_early_init(void)
{
 struct device_node *chosen;
 const char *revision;
 int len;
 if (!trace_boot || !of_machine_is_compatible("huawei,b535-232a"))
  return 0;
 chosen = of_find_node_by_path("/chosen");
 if (!chosen)
  return 0;
 revision = of_get_property(chosen, "huawei,b535-early-queue-trace", &len);
 trace_enabled = revision && len == sizeof("bt1") &&
                 !memcmp(revision, "bt1", sizeof("bt1"));
 of_node_put(chosen);
 b535_early_queue_trace("early-initcall");
 return 0;
}
early_initcall(b535_queue_early_init);
