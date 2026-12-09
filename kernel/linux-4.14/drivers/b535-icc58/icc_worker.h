/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_ICC_WORKER_H
#define B535_ICC_WORKER_H
#include <linux/kthread.h>
#include <linux/sched.h>
#include <linux/sched/task.h>
#include <uapi/linux/sched/types.h>
#include <linux/semaphore.h>
#include <linux/wait.h>
#include <linux/err.h>

/* The semaphore retains the original notification count. Only down_trylock
 * consumes it: sleeping is on wait, whose condition also observes stop.
 * Owners must initialize before producers and quiesce producers before free. */
struct icc_event {
    struct semaphore count;
    wait_queue_head_t wait;
};
static inline void icc_event_init(struct icc_event *event, unsigned int count)
{
    sema_init(&event->count, count);
    init_waitqueue_head(&event->wait);
}
static inline void icc_event_signal(struct icc_event *event)
{
    up(&event->count);
    wake_up(&event->wait);
}
static inline bool icc_event_wait(struct icc_event *event)
{
    wait_event(event->wait,
               kthread_should_stop() || down_trylock(&event->count) == 0);
    return !kthread_should_stop();
}

/* Only the two ICC entry points, which return solely after should_stop, use
 * this helper. Caller serializes start/stop and retains the argument until
 * stop returns. Configure the dormant task before publishing or waking it. */
static inline int icc_thread_start(const char *name, unsigned int priority,
                                  int (*entry)(void *), void *arg,
                                  struct task_struct **owner)
{
    struct task_struct *task;
    struct sched_param param = { .sched_priority = priority };
    if (!owner || !name || !entry || *owner)
        return -1;
    task = kthread_create(entry, arg, "%s", name);
    if (IS_ERR(task))
        return -1;
    get_task_struct(task);
    if (sched_setscheduler(task, SCHED_FIFO, &param)) {
        /* Linux4.14 kthread skips entry if stopped before its first wake. */
        kthread_stop(task);
        put_task_struct(task);
        return -1;
    }
    *owner = task;
    wake_up_process(task);
    return 0;
}
static inline void icc_thread_stop(struct task_struct **owner)
{
    struct task_struct *task;
    if (!owner || !*owner)
        return;
    task = *owner;
    kthread_stop(task);
    *owner = NULL;
    put_task_struct(task);
}
#endif
