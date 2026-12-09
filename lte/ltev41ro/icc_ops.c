// SPDX-License-Identifier: GPL-2.0-only
/* Real transport adapter. Imports builtin ICC exports after isolated kernel
 * integration. No stub success. Query path in v41-main.c is explicit-only.
 */
#include "ltev41_icc.h"

extern int b535_icc58_providers_ready(void);
extern int bsp_icc_event_register(u32, int (*)(u32, u32, void *), void *, void *, void *);
extern int bsp_icc_send(u32, u32, u8 *, u32);
extern int bsp_icc_read(u32, u8 *, u32);
extern struct mem_ctrl124 g_mem_ctrl;

static const struct ltev41_icc_ops real_ops = {
	.providers_ready = b535_icc58_providers_ready,
	.event_register = bsp_icc_event_register,
	.send = bsp_icc_send,
	.read = bsp_icc_read,
	.mem = &g_mem_ctrl,
};

const struct ltev41_icc_ops *icc_ops = &real_ops;
