#include "mlog_logic.h"

#ifdef __KERNEL__
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/errno.h>
#else
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <stddef.h>
#endif

void b535_mlog_state_init(struct b535_mlog_state *st)
{
	memset(st, 0, sizeof(*st));
	st->therm_now = B535_THERM_MAX;
	st->previous = B535_THERM_MAX;
	st->last_lv = -1;
	st->apr_len = -1;
}

static void copy_field(char *dst, const char *src, unsigned int n)
{
	unsigned int i;

	if (!n)
		return;
	for (i = 0; i < n - 1; i++) {
		unsigned char c = (unsigned char)src[i];
		if (c < 0x20 || c > 0x7e)
			break;
		dst[i] = (char)c;
	}
	dst[i] = '\0';
}

static void close_interval(struct b535_mlog_state *st, uint32_t now)
{
	uint32_t chunks;

	if (st->previous == st->therm_now)
		return;
	if (st->previous == B535_THERM_LIMIT_1) {
		st->one_last += now - st->one_start;
		chunks = st->one_last / B535_MLOG_SIX_MIN_TICKS;
		st->one_last %= B535_MLOG_SIX_MIN_TICKS;
		st->one_time = chunks;
	} else if (st->previous == B535_THERM_LIMIT_2) {
		st->two_last += now - st->two_start;
		chunks = st->two_last / B535_MLOG_SIX_MIN_TICKS;
		st->two_last %= B535_MLOG_SIX_MIN_TICKS;
		/* Native writes this statistic twice with the same quotient. */
		st->two_time = chunks;
		st->two_time_writes += 2;
	} else if (st->previous == B535_THERM_EMERG_1) {
		st->drop_last += now - st->drop_start;
		chunks = st->drop_last / B535_MLOG_SIX_MIN_TICKS;
		st->drop_last %= B535_MLOG_SIX_MIN_TICKS;
		st->drop_time = chunks;
	}
	st->previous = st->therm_now;
}

static void note_class(struct b535_mlog_state *st, const char *cls, uint32_t now)
{
	if (!strncmp(cls, "ONE", B535_MLOG_CLASS_CMP)) {
		st->therm_now = B535_THERM_LIMIT_1;
		if (st->previous != st->therm_now) {
			st->one_count += 1;
			st->one_start = now;
		}
	} else if (!strncmp(cls, "TWO", B535_MLOG_CLASS_CMP)) {
		st->therm_now = B535_THERM_LIMIT_2;
		if (st->previous != st->therm_now) {
			st->two_count += 1;
			st->two_start = now;
		}
	} else if (!strncmp(cls, "DROPLINE", B535_MLOG_CLASS_CMP)) {
		st->therm_now = B535_THERM_EMERG_1;
		if (st->previous != st->therm_now) {
			st->drop_count += 1;
			st->drop_start = now;
		}
	} else if (!strncmp(cls, "NORMAL", B535_MLOG_CLASS_CMP)) {
		st->therm_now = B535_THERM_NORMAL;
	} else if (!strncmp(cls, "POWEROFF", B535_MLOG_CLASS_CMP)) {
		st->therm_now = B535_THERM_EMERG_2;
	}
	close_interval(st, now);
}

int b535_mlog_accept(struct b535_mlog_state *st, const void *raw, uint32_t now_ticks)
{
	struct b535_mlog_record rec;

	if (!st || !raw)
		return -EINVAL;
	memcpy(&rec, raw, B535_MLOG_RECORD_LEN);
	st->accepted += 1;
	st->last_lv = rec.loglv;
	copy_field(st->last_module, rec.module, B535_MLOG_MD_LEN);
	/* Platform side effect looks only at the module prefix, never msg. */
	if (!strncmp(rec.module, "TP_CLASS_", B535_MLOG_PREFIX_LEN)) {
		st->tp_events += 1;
		note_class(st, rec.module + B535_MLOG_PREFIX_LEN, now_ticks);
	}
	return 0;
}

int b535_apr_accept(struct b535_mlog_state *st, const void *raw)
{
	struct b535_apr_record rec;

	if (!st || !raw)
		return -EINVAL;
	memcpy(&rec, raw, B535_APR_RECORD_LEN);
	st->apr_accepted += 1;
	st->apr_len = rec.len_field;
	copy_field(st->apr_module, rec.module, B535_MLOG_MD_LEN);
	copy_field(st->apr_tag, rec.tag, B535_APR_TAG_LEN);
	/* rec.msg is the mlog_print_apr "%s" argument. It is not retained. */
	return 0;
}

int b535_mlog_format_state(const struct b535_mlog_state *st, char *buf, uint32_t cap)
{
	int n;

	if (!st || !buf || cap < 8)
		return -EINVAL;
	n = 0;
	#define APP(fmt, ...) do { \
		int w = snprintf(buf + n, cap - (uint32_t)n, fmt, ##__VA_ARGS__); \
		if (w < 0 || (uint32_t)w >= cap - (uint32_t)n) return -ENOSPC; \
		n += w; \
	} while (0)
	APP("accepted=%u rejected=%u tp=%u therm=%u prev=%u lv=%d module=%s\n",
	    st->accepted, st->rejected, st->tp_events, st->therm_now, st->previous,
	    st->last_lv, st->last_module);
	APP("prot_count one=%u two=%u drop=%u\n", st->one_count, st->two_count, st->drop_count);
	APP("prot_time one=%u two=%u drop=%u two_writes=%u\n",
	    st->one_time, st->two_time, st->drop_time, st->two_time_writes);
	APP("apr_accepted=%u apr_rejected=%u apr_len=%d apr_module=%s apr_tag=%s\n",
	    st->apr_accepted, st->apr_rejected, st->apr_len, st->apr_module, st->apr_tag);
	#undef APP
	return n;
}

int b535_mlog_refuse_detach(struct b535_mlog_pin *pin)
{
	if (!pin)
		return -EINVAL;
	/* Same policy as bsp_icc_event_unregister: ownership stays for boot. */
	return -EOPNOTSUPP;
}
