/* Own-kernel read-only snapshot of the native B535 boot version region.
 * Physical extent/cache attributes from the saved B535 native init code;
 * bytes remain opaque. No product/version identity is manufactured.
 * Two equal captures + magic are a filter, not a producer-coherency proof.
 */
#include <linux/module.h>
#include <linux/io.h>
#include <linux/string.h>
#include <linux/errno.h>
#define SHARED_BASE 0xa6180000UL
#define SHARED_SIZE 0x00380000UL
#define VERSION_OFFSET 0x00320ed4UL
#define CAPTURE_SIZE 32U
static union { u32 alignment; u8 bytes[CAPTURE_SIZE]; } version;
static bool ready;
static int reject_parameter(const char *value, const struct kernel_param *parameter)
{
 return -EOPNOTSUPP;
}
static const struct kernel_param_ops status_parameter_ops = {
 .set = reject_parameter, .get = param_get_bool
};
module_param_cb(ready, &status_parameter_ops, &ready, 0444);
static int snapshot_get(char *buffer, const struct kernel_param *parameter)
{
 if (!READ_ONCE(ready))
  return -ENODATA;
 return scnprintf(buffer, PAGE_SIZE, "%*phN\n", CAPTURE_SIZE, version.bytes);
}
static const struct kernel_param_ops snapshot_parameter_ops = {
 .set = reject_parameter, .get = snapshot_get
};
module_param_cb(snapshot_hex, &snapshot_parameter_ops, NULL, 0400);
const void *bsp_get_version_info(void)
{
 return ready ? version.bytes : NULL;
}
EXPORT_SYMBOL_GPL(bsp_get_version_info);
static int __init b535_version_capture(void)
{
 u8 second[CAPTURE_SIZE];
 void __iomem *mapping;
 int error = 0;
 BUILD_BUG_ON(VERSION_OFFSET > SHARED_SIZE - CAPTURE_SIZE);
 mapping = ioremap_wc(SHARED_BASE + VERSION_OFFSET, CAPTURE_SIZE);
 if (!mapping)
  return -ENOMEM;
 memcpy_fromio(version.bytes, mapping, CAPTURE_SIZE);
 rmb();
 memcpy_fromio(second, mapping, CAPTURE_SIZE);
 if (memcmp(version.bytes, second, CAPTURE_SIZE))
  error = -EAGAIN;
 else if (version.bytes[22] != 0x17 || version.bytes[23] != 0x20)
  error = -ENODATA;
 iounmap(mapping);
 if (error) {
  memset(&version, 0, sizeof(version));
  return error;
 }
 ready = true;
 pr_info("b535-version: validated opaque boot snapshot ready\n");
 return 0;
}
void __init b535_early_queue_trace(const char *stage);
static int __init b535_version_init(void)
{
 int ret;
 b535_early_queue_trace("pre-version-init");
 ret = b535_version_capture();
 b535_early_queue_trace("post-version-init");
 return ret;
}
static void __exit b535_version_exit(void)
{
 ready = false;
 memset(&version, 0, sizeof(version));
}
module_init(b535_version_init);
module_exit(b535_version_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 read-only native boot version snapshot, experimental");
