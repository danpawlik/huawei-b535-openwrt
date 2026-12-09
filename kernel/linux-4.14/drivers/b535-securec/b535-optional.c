/* Deliberately unavailable vendor CLAT/HiGame features for the own kernel.
 * Native disabled CLAT semantics: query0, result3/NO_NEED before any packet,
 * DMA or replacement-pointer access. Neither feature has an enable interface.
 */
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/device.h>
static bool vendor_clat_supported;
static bool vendor_clat_enabled;
static bool higame_supported;
static int reject_parameter(const char *value, const struct kernel_param *parameter)
{
 return -EOPNOTSUPP;
}
static const struct kernel_param_ops status_parameter_ops = {
 .set = reject_parameter, .get = param_get_bool
};
module_param_cb(vendor_clat_supported, &status_parameter_ops, &vendor_clat_supported, 0444);
module_param_cb(vendor_clat_enabled, &status_parameter_ops, &vendor_clat_enabled, 0444);
module_param_cb(higame_supported, &status_parameter_ops, &higame_supported, 0444);
int is_clat_transl_enable(void) { return 0; }
EXPORT_SYMBOL(is_clat_transl_enable);
int clat_transl_pkt(struct sk_buff *skb, int direction, int dma,
                   struct device *device, struct sk_buff **replacement)
{
 return 3; /* Native TRANSL_NO_NEED; leave every argument/ownership unchanged. */
}
EXPORT_SYMBOL(clat_transl_pkt);
/* Native is a nullable pointer OBJECT, not a callable exported function. */
void (* const g_higame_filter)(struct sk_buff *, struct net_device *) = NULL;
EXPORT_SYMBOL(g_higame_filter);
