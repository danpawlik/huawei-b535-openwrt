/* Resource phase only. No register accesses, descriptors or DMA ownership.
 * Probe gates remain closed until the complete phase is reviewed.
 */
#ifndef B535_RESOURCE_STAGE_H
#define B535_RESOURCE_STAGE_H
#include <linux/mutex.h>
struct b535_resource_stage {
 struct mutex lock;
 bool ready;
 void __iomem *regs;
 void __iomem *idle;
 struct clk *clk;
 int irq;
};
extern int b535_icc58_providers_ready(void);
static void b535_resource_unpublish(void *data)
{
 struct b535_resource_stage *stage = data;
 smp_store_release(&stage->ready, false);
 stage->regs = NULL;
 stage->idle = NULL;
 stage->clk = NULL;
 stage->irq = 0;
}
static void b535_resource_clock_put(void *data)
{
 clk_disable_unprepare(data);
}
static irqreturn_t b535_resource_irq(int irq, void *data)
{
 /* IRQF_NO_AUTOEN: no native handler until descriptors/callbacks exist. */
 return IRQ_NONE;
}
static int b535_resource_acquire(struct platform_device *pdev,
 struct b535_resource_stage *stage, resource_size_t address,
 resource_size_t length, const char *clock, bool psam)
{
 struct resource *res;
 struct clk *clk;
 void __iomem *base, *idle_base = NULL;
 u32 idle[3];
 int irq, ret;

 /* Sole ICC DDR owner publishes with release; no mapping/init here. */
 if (!b535_icc58_providers_ready() || !b535_shm_published())
  return -EPROBE_DEFER;
 res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
 if (!res || res->start != address || resource_size(res) != length)
  return -EINVAL;
 irq = platform_get_irq(pdev, 0);
 if (irq <= 0)
  return irq ? irq : -ENXIO;
 clk = devm_clk_get(&pdev->dev, clock);
 if (IS_ERR(clk))
  return PTR_ERR(clk);
 base = devm_ioremap_resource(&pdev->dev, res);
 if (IS_ERR(base))
  return PTR_ERR(base);
 if (psam) {
  ret = of_property_read_u32_array(pdev->dev.of_node, "idle_ctrl", idle, 3);
  if (ret)
   return ret;
  if (idle[0] != 0x90000000 || idle[1] != 0xa00 || idle[2] != 0x20)
   return -EINVAL;
  /* CRG is shared: map only, never reserve/reset/write it here. */
  idle_base = devm_ioremap(&pdev->dev, idle[0], 0x1000);
  if (!idle_base)
   return -ENOMEM;
 }
 ret = clk_prepare_enable(clk);
 if (ret)
  return ret;
 ret = devm_add_action_or_reset(&pdev->dev, b535_resource_clock_put, clk);
 if (ret)
  return ret;
 ret = devm_request_irq(&pdev->dev, irq, b535_resource_irq,
                       IRQF_NO_AUTOEN | IRQF_NO_SUSPEND,
                       dev_name(&pdev->dev), stage);
 if (ret)
  return ret;
 ret = devm_add_action_or_reset(&pdev->dev, b535_resource_unpublish, stage);
 if (ret)
  return ret;
 stage->regs = base;
 stage->idle = idle_base;
 stage->clk = clk;
 stage->irq = irq;
 /* Resource readiness is deliberately separate from all backend globals. */
 smp_store_release(&stage->ready, true);
 return 0;
}
#endif
