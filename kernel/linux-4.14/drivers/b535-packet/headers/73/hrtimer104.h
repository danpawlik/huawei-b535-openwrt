#ifndef B535_HRTIMER104_H
#define B535_HRTIMER104_H
/* Explicit software backend selection, never SoC timer ownership. */
#define mdrv_timer_start b535_sw104_start
#define mdrv_timer_stop b535_sw104_stop
#define mdrv_timer_get_rest_time b535_sw104_rest
#define mdrv_timer_get_normal_timestamp b535_sw104_timestamp
#define mdrv_timer_get_hrt_timestamp b535_sw104_hrt_timestamp
struct b535_context_result;
int b535_sw104_context_init(struct b535_context_result *,int *cleanup_error);
int b535_sw104_init(void);
int b535_sw104_quiesce(void);
#endif
