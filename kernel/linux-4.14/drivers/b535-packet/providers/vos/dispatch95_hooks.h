#ifndef B535_DISPATCH95_HOOKS_H
#define B535_DISPATCH95_HOOKS_H
struct task_struct;
int b53595_capture_task(struct task_struct*,unsigned tid);
void b53595_entry_returning(void);
void b535115_entry_entered(void);
int b535115_task_scheduler(unsigned,int*,int*);
int b53595_stop_requested(void);
int b53595_sem_owned(unsigned long id);
void b53595_release_start(void);
int b53595_wake_owned_sem(unsigned long id);
#endif
