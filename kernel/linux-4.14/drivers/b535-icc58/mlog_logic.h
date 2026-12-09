/* Func 23 record from mbb_common_mlog_recv (c0682ec4): buffer sp+16,
 * loglv sp+32, struct len sp+36, msg sp+40. 16+4+4+100 = 124.
 * Func 25 record from mbb_apr_mlog_recv (c0682d18): memset 136 at sp+12,
 * tag string sp+28, len s32 sp+44, msg sp+48. 16+16+4+100 = 136.
 * IDs are the immediates in mbb_common_probe, not donor IFC enums. */
#ifndef B535_MLOG_LOGIC_H
#define B535_MLOG_LOGIC_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define B535_MLOG_MD_LEN 16
#define B535_MLOG_MSG_LEN 100
#define B535_MLOG_RECORD_LEN 124
#define B535_APR_TAG_LEN 16
#define B535_APR_RECORD_LEN 136
#define B535_MLOG_CHANNEL_ID 23u
#define B535_APR_CHANNEL_ID 25u
/* Packed id 23/25 selects channel 0, func 23/25 (GET_CHN_ID / GET_FUNC_ID). */
#define B535_MLOG_REAL_CHANNEL 0u
#define B535_MLOG_CLASS_CMP 6
#define B535_MLOG_PREFIX_LEN 9
#define B535_MLOG_SIX_MIN_TICKS 36000u
#define B535_ICC_CHN_OPENED 1u

struct b535_mlog_record {
	char module[B535_MLOG_MD_LEN];
	int32_t loglv;
	int32_t len_field;
	char msg[B535_MLOG_MSG_LEN];
};

struct b535_apr_record {
	char module[B535_MLOG_MD_LEN];
	char tag[B535_APR_TAG_LEN];
	int32_t len_field;
	char msg[B535_MLOG_MSG_LEN];
};

enum b535_therm_state {
	B535_THERM_NORMAL = 0,
	B535_THERM_LIMIT_1 = 1,
	B535_THERM_LIMIT_2 = 2,
	B535_THERM_EMERG_1 = 3,
	B535_THERM_EMERG_2 = 4,
	B535_THERM_MAX = 0xffff
};

struct b535_mlog_state {
	uint32_t therm_now;
	uint32_t previous;
	uint32_t one_start;
	uint32_t one_last;
	uint32_t two_start;
	uint32_t two_last;
	uint32_t drop_start;
	uint32_t drop_last;
	uint32_t one_count;
	uint32_t two_count;
	uint32_t drop_count;
	uint32_t one_time;
	uint32_t two_time;
	uint32_t drop_time;
	uint32_t two_time_writes;
	uint32_t accepted;
	uint32_t rejected;
	uint32_t tp_events;
	int32_t last_lv;
	char last_module[B535_MLOG_MD_LEN];
	uint32_t apr_accepted;
	uint32_t apr_rejected;
	int32_t apr_len;
	char apr_module[B535_MLOG_MD_LEN];
	char apr_tag[B535_APR_TAG_LEN];
};

/* Live registration. Dynamic detach must not clear these. */
struct b535_mlog_pin {
	void *cb23;
	void *cb25;
	void *ctx23;
	void *ctx25;
	int attached23;
	int attached25;
};

void b535_mlog_state_init(struct b535_mlog_state *st);
int b535_mlog_accept(struct b535_mlog_state *st, const void *raw, uint32_t now_ticks);
int b535_apr_accept(struct b535_mlog_state *st, const void *raw);
/* Metadata only. Never copies msg. Returns bytes written, or -ENOSPC. */
int b535_mlog_format_state(const struct b535_mlog_state *st, char *buf, uint32_t cap);
/* Permanent ICC: refuse detach and leave the pin unchanged. Returns -EOPNOTSUPP. */
int b535_mlog_refuse_detach(struct b535_mlog_pin *pin);

#endif
