#include <linux/init.h>
extern int provider_init(void);
extern int b535_slice_init(void);
static int __init packet_shared_init(void)
{
 int rc = provider_init();
 if (rc) return rc;
 return b535_slice_init();
}
late_initcall(packet_shared_init);
