/* Explicit own-kernel no-SPE policy. Real Linux RX/TX/free fallback is selected
 * by the first callback returning0. No port/ring/DMA callback is fabricated.
 */
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/errno.h>
static bool spe_supported;
static bool spe_enabled;
static int reject_parameter(const char *value, const struct kernel_param *parameter)
{
 return -EOPNOTSUPP;
}
static const struct kernel_param_ops status_parameter_ops = {
 .set = reject_parameter, .get = param_get_bool
};
module_param_cb(spe_supported, &status_parameter_ops, &spe_supported, 0444);
module_param_cb(spe_enabled, &status_parameter_ops, &spe_enabled, 0444);
struct b535_spe_off_table {
 int (*is_enabled)(void);
 const void *unused[20];
};
static int b535_spe_is_disabled(void)
{
 BUILD_BUG_ON(sizeof(struct b535_spe_off_table) != 84);
 return 0;
}
const struct b535_spe_off_table g_spe_hook = {
 .is_enabled = b535_spe_is_disabled
};
EXPORT_SYMBOL(g_spe_hook);
struct spe_port_attr;
int wifi_spe_port_alloc(struct net_device *device, struct spe_port_attr *attributes)
{
 return -EOPNOTSUPP;
}
EXPORT_SYMBOL(wifi_spe_port_alloc);
int spe_port_exist(unsigned int port) { return 0; }
EXPORT_SYMBOL(spe_port_exist);
void wifi_spe_port_free(unsigned int port)
{
 /* No ports can exist in this policy. Native no-match free also only logs. */
 pr_warn_ratelimited("b535-spe: no accelerator port%u exists\n", port);
}
EXPORT_SYMBOL(wifi_spe_port_free);
