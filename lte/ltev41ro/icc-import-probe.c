// SPDX-License-Identifier: GPL-2.0-only
/* Not linked into ltev41ro.ko. Exists so nm/modpost can list the control124
 * ICC imports that v41 Module.symvers does not provide.
 */
#include <linux/types.h>
struct mem_ctrl_probe { void *sv, *sp; u32 ss; void *dv, *dp; u32 ds; };
extern struct mem_ctrl_probe g_mem_ctrl;
extern int b535_icc58_providers_ready(void);
extern int bsp_icc_event_register(u32, int (*)(u32, u32, void *), void *, void *, void *);
extern int bsp_icc_send(u32, u32, u8 *, u32);
extern int bsp_icc_read(u32, u8 *, u32);
extern int mdrv_icc_read(u32, u8 *, u32);
extern int mdrv_icc_write(u32, u8 *, u32);

int ltev41_probe_icc(u8 *buf, u32 n)
{
	int r;

	if (!b535_icc58_providers_ready() || !g_mem_ctrl.dv)
		return -1;
	r = bsp_icc_event_register(0x70000U, 0, 0, 0, 0);
	if (r)
		return r;
	r = bsp_icc_send(1, 0x70000U, buf, n);
	if (r < 0)
		return r;
	r = bsp_icc_read(0x70000U, buf, n);
	if (r < 0)
		return r;
	r = mdrv_icc_write(0x70000U, buf, n);
	if (r < 0)
		return r;
	return mdrv_icc_read(0x70000U, buf, n);
}
