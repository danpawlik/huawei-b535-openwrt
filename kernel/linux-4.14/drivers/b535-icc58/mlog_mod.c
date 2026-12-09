#include <linux/ratelimit.h>
// SPDX-License-Identifier: GPL-2.0-only
/* Permanent built-in func23/25 consumers derived from consumers57.
 * Native probe uses IDs23/25 and NULL contexts. No module object, refcount,
 * exit path, unregister, callback replacement or retry is used. Partial
 * attachment retains all earlier callbacks and inhibits transport activation.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/errno.h>
#include "mlog_logic.h"

typedef int32_t s32;
typedef uint32_t u32;
typedef uint8_t u8;
typedef s32 (*read_cb_func)(u32 channel_id, u32 len, void *context);
typedef s32 (*write_cb_func)(u32 channel_id, void *context);

extern s32 bsp_icc_read(u32 channel_id, u8 *buf, u32 buf_len);
extern s32 bsp_icc_event_register(u32 channel_id, read_cb_func read_cb,
				  void *read_context, write_cb_func write_cb,
				  void *write_context);
extern u32 bsp_icc_channel_status_get(u32 real_channel_id, u32 *channel_stat);

static int consumers_ready;
static int attach_attempted;
int b535_mlog_ready(void) { return smp_load_acquire(&consumers_ready); }
static struct b535_mlog_state g_state;
static struct b535_mlog_pin g_pin;
static char g_state_text[256];

static int retain_unexpected(u32 channel_id, u32 len, uint32_t *rejected)
{
    *rejected += 1;
    pr_err_ratelimited("b535_mlog: retained unexpected packet channel=%u len=%u\n", channel_id, len);
    return -EINVAL;
}

static int mlog_recv(u32 channel_id, u32 len, void *context)
{
	u8 raw[B535_MLOG_RECORD_LEN];
	s32 n;

	/* Native read_context is NULL. Do not replace it. */
	if (context != g_pin.ctx23)
		return -EINVAL;
	if (len != B535_MLOG_RECORD_LEN)
		return retain_unexpected(channel_id, len, &g_state.rejected);
	n = bsp_icc_read(channel_id, raw, len);
	if (n != (s32)len) {
		g_state.rejected += 1;
		pr_err("b535_mlog: func23 read failed read_len=%d len=%u\n", n, len);
		return -1;
	}
	b535_mlog_accept(&g_state, raw, (uint32_t)jiffies);
	pr_info("b535_mlog: func23 module=%s lv=%d read_len=%d len=%u\n",
		g_state.last_module, g_state.last_lv, n, len);
	return 0;
}

static int apr_recv(u32 channel_id, u32 len, void *context)
{
	u8 raw[B535_APR_RECORD_LEN];
	s32 n;

	if (context != g_pin.ctx25)
		return -EINVAL;
	/* Object cleared by native is 136 bytes. Larger lens would overflow it. */
	if (len != B535_APR_RECORD_LEN)
		return retain_unexpected(channel_id, len, &g_state.apr_rejected);
	n = bsp_icc_read(channel_id, raw, len);
	if (n != (s32)len) {
		g_state.apr_rejected += 1;
		pr_err("b535_mlog: func25 read failed read_len=%d len=%u\n", n, len);
		return -1;
	}
	b535_apr_accept(&g_state, raw);
	pr_info("b535_mlog: func25 module=%s tag=%s len_field=%d read_len=%d\n",
		g_state.apr_module, g_state.apr_tag, g_state.apr_len, n);
	return 0;
}

int b535_mlog_attach(void)
{
	s32 ret;

	if (attach_attempted++) return -EBUSY;
	b535_mlog_state_init(&g_state);
	g_pin.cb23 = mlog_recv;
	g_pin.cb25 = apr_recv;
	g_pin.ctx23 = NULL;
	g_pin.ctx25 = NULL;
	ret = bsp_icc_event_register(B535_MLOG_CHANNEL_ID, mlog_recv,
				     g_pin.ctx23, NULL, NULL);
	if (ret) {
		pr_err("b535_mlog: register func 23 failed %d\n", ret);
		return -EIO;
	}
	g_pin.attached23 = 1;
	/* Built-in text, static context and tables live for the entire boot. */
	ret = bsp_icc_event_register(B535_APR_CHANNEL_ID, apr_recv,
				     g_pin.ctx25, NULL, NULL);
	if (ret) {
		pr_err("b535_mlog: register func 25 failed %d; func 23 stays pinned\n",
		       ret);
		return -EIO;
	}
	g_pin.attached25 = 1;
	smp_store_release(&consumers_ready, 1);
	b535_mlog_format_state(&g_state, g_state_text, sizeof(g_state_text));
	pr_info("b535_mlog: func 23 and 25 registered, permanent %s", g_state_text);
	return 0;
}

/* No module_exit. rmmod is unsupported. Refuse still does not clear pins. */
int b535_mlog_detach(void)
{
	return b535_mlog_refuse_detach(&g_pin);
}
EXPORT_SYMBOL(b535_mlog_detach);


MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 permanent MLOG func 23 and APR func 25 consumers");
