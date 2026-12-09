#ifndef B535_TIMER70_H
#define B535_TIMER70_H
/* Permanent UP native OSA7 backend; init maps/registers IRQ but never starts. */
int b535_native_timer_context_init(void);
int b535_native_timer_is_ready(void);
/* Process context only; disable + synchronize IRQ, terminal lifetime. */
int b535_native_timer_quiesce(void);
struct b535_context_result;
int b535_vos_timed_context_init(struct b535_context_result *,int *cleanup_error);
#endif
