#include "b535_owner119.h"
#ifdef __KERNEL__
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/hardirq.h>
#include <linux/export.h>
#include "runtime115.h"
#include "RnicCtx.h"
#include "RnicProcMsg.h"
#include "AdsCtx.h"
#include "mdrv_ipf_comm.h"
#else
#include <pthread.h>
#include <errno.h>
typedef struct MsgBlock { unsigned ulSenderPid; } MsgBlock;
typedef unsigned int VOS_UINT32;
typedef int VOS_INT32;
typedef unsigned int VOS_UINT32_unused;
#define VOS_OK 0
#endif

#define B535119_FID5_BIT (1u << 5)
#define B535119_FID6_BIT (1u << 6)
#define B535119_FID_BOTH (B535119_FID5_BIT | B535119_FID6_BIT)

int b535119_gate(const struct b535119_gate_in *in)
{
	if (!in)
		return -EINVAL;
	if (in->ipf_ops_rc != 0)
		return -EAGAIN;
	if (!in->tasks)
		return -EAGAIN;
	if (in->snap_rc)
		return -EAGAIN;
	if (in->abi != 0x11500001u)
		return -EAGAIN;
	if ((in->complete_mask & B535119_FID_BOTH) != B535119_FID_BOTH)
		return -EAGAIN;
	if ((in->running_mask & B535119_FID_BOTH) != B535119_FID_BOTH)
		return -EAGAIN;
	if (in->failed_mask & B535119_FID_BOTH)
		return -EAGAIN;
	if (!in->session_ready)
		return -EAGAIN;
	if (!in->dev_ready)
		return -EAGAIN;
	return 0;
}

#ifdef __KERNEL__
static DEFINE_MUTEX(b535119_svc);
#else
static pthread_mutex_t b535119_svc = PTHREAD_MUTEX_INITIALIZER;
#endif
static int b535119_depth;
#ifdef __KERNEL__
static struct task_struct *b535119_owner;
static int b535119_same_owner(void)
{
	return b535119_owner == current && b535119_depth > 0;
}
#else
static pthread_t b535119_owner;
static int b535119_owner_valid;
static int b535119_same_owner(void)
{
	return b535119_owner_valid && pthread_equal(b535119_owner, pthread_self()) &&
	       b535119_depth > 0;
}
#endif

int b535119_svc_held(void)
{
	return b535119_same_owner();
}

int b535119_svc_depth(void)
{
	return b535119_same_owner() ? b535119_depth : 0;
}

void b535119_svc_enter(void)
{
	if (b535119_same_owner()) {
		b535119_depth++;
		return;
	}
#ifdef __KERNEL__
	mutex_lock(&b535119_svc);
	b535119_owner = current;
#else
	pthread_mutex_lock(&b535119_svc);
	b535119_owner = pthread_self();
	b535119_owner_valid = 1;
#endif
	b535119_depth = 1;
}

void b535119_svc_leave(void)
{
	if (!b535119_same_owner())
		return;
	if (--b535119_depth)
		return;
#ifdef __KERNEL__
	b535119_owner = NULL;
	mutex_unlock(&b535119_svc);
#else
	b535119_owner_valid = 0;
	pthread_mutex_unlock(&b535119_svc);
#endif
}

#ifdef __KERNEL__
extern int b535_ipf_ops_rc;

static int b535119_dev_ready(void)
{
	RNIC_SPEC_CTX_STRU *spec;

	spec = RNIC_GetSpecNetCardCtxAddr(RNIC_RMNET_ID_0);
	return spec && spec->pstPriv && spec->pstPriv->pstDev;
}

static int b535119_in_irq(void)
{
	return in_interrupt() || irqs_disabled();
}

int b535119_usable(void)
{
	struct b535_vos115_status st;
	struct b535119_gate_in in;

	in.ipf_ops_rc = b535_ipf_ops_rc;
	in.snap_rc = b535_vos115_snapshot(&st);
	b535117_tasks = !in.snap_rc && !st.fault &&
	 (st.running_mask & B535119_FID_BOTH) == B535119_FID_BOTH;
	in.tasks = b535117_tasks;
	in.abi = st.abi;
	in.complete_mask = st.complete_mask;
	in.running_mask = st.running_mask;
	in.failed_mask = st.failed_mask;
	in.session_ready = b535_vos115_session_ready();
	in.dev_ready = b535119_dev_ready();
	return b535119_gate(&in);
}
#else
int b535119_usable(void);
int b535119_in_irq(void);
void b535119_queue_dl(unsigned ev);
void b535119_queue_ul(unsigned ev);
void b535119_body_rnic(MsgBlock *m);
void b535119_body_ads_ul(MsgBlock *m);
void b535119_body_ads_dl(MsgBlock *m);
void b535119_body_ul_event(unsigned ev);
void b535119_body_dl_event(unsigned ev);
void b535119_body_ti_send(unsigned p, unsigned n);
void b535119_body_ti_adq(unsigned p, unsigned n);
void b535119_body_ipf_rd(void);
void b535119_body_ipf_empty(void);
#endif

#ifdef __KERNEL__
extern VOS_UINT32 __real_RNIC_ProcMsg(MsgBlock *pstMsg);
extern VOS_VOID __real_ADS_UL_ProcMsg(MsgBlock *pMsg);
extern VOS_VOID __real_ADS_DL_ProcMsg(MsgBlock *pMsg);
extern VOS_VOID __real_ADS_UL_ProcEvent(VOS_UINT32 ulEvent);
extern VOS_VOID __real_ADS_DL_ProcEvent(VOS_UINT32 ulEvent);
extern VOS_VOID __real_ADS_UL_RcvTiSendExpired(VOS_UINT32 ulParam, VOS_UINT32 ulTimerName);
extern VOS_VOID __real_ADS_DL_RcvTiAdqEmptyExpired(VOS_UINT32 ulParam, VOS_UINT32 ulTimerName);
extern VOS_VOID ADS_DL_SndEvent(VOS_UINT32 ulEvent);
extern VOS_VOID ADS_UL_SndEvent(VOS_UINT32 ulEvent);

/* Counts IRQ entries that queued and returned without the service mutex. */
unsigned b535119_irq_queued;
unsigned b535119_irq_refused;

static void b535119_queue_dl(unsigned ev)
{
	ADS_DL_SndEvent(ev);
}
static void b535119_queue_ul(unsigned ev)
{
	ADS_UL_SndEvent(ev);
}
#endif

static int b535119_enter_body(void)
{
#ifdef __KERNEL__
	if (b535119_in_irq()) {
		b535119_irq_refused++;
		return -EWOULDBLOCK;
	}
#else
	if (b535119_in_irq())
		return -EWOULDBLOCK;
#endif
	b535119_svc_enter();
	return 0;
}

#ifdef __KERNEL__
VOS_UINT32 __wrap_RNIC_ProcMsg(MsgBlock *pstMsg)
{
	VOS_UINT32 rc;

	if (b535119_enter_body())
		return VOS_ERR;
	rc = __real_RNIC_ProcMsg(pstMsg);
	b535119_svc_leave();
	return rc;
}

VOS_VOID __wrap_ADS_UL_ProcMsg(MsgBlock *pMsg)
{
	if (b535119_enter_body())
		return;
	__real_ADS_UL_ProcMsg(pMsg);
	b535119_svc_leave();
}

VOS_VOID __wrap_ADS_DL_ProcMsg(MsgBlock *pMsg)
{
	if (b535119_enter_body())
		return;
	__real_ADS_DL_ProcMsg(pMsg);
	b535119_svc_leave();
}

VOS_VOID __wrap_ADS_UL_ProcEvent(VOS_UINT32 ulEvent)
{
	if (b535119_enter_body())
		return;
	__real_ADS_UL_ProcEvent(ulEvent);
	b535119_svc_leave();
}

VOS_VOID __wrap_ADS_DL_ProcEvent(VOS_UINT32 ulEvent)
{
	if (b535119_enter_body())
		return;
	__real_ADS_DL_ProcEvent(ulEvent);
	b535119_svc_leave();
}

VOS_VOID __wrap_ADS_UL_RcvTiSendExpired(VOS_UINT32 ulParam, VOS_UINT32 ulTimerName)
{
	if (b535119_in_irq()) {
		b535119_irq_queued++;
		b535119_queue_ul(ADS_UL_EVENT_DATA_PROC);
		return;
	}
	b535119_svc_enter();
	__real_ADS_UL_RcvTiSendExpired(ulParam, ulTimerName);
	b535119_svc_leave();
}

VOS_VOID __wrap_ADS_DL_RcvTiAdqEmptyExpired(VOS_UINT32 ulParam, VOS_UINT32 ulTimerName)
{
	if (b535119_in_irq()) {
		b535119_irq_queued++;
		b535119_queue_dl(ADS_DL_EVENT_IPF_ADQ_EMPTY_INT);
		return;
	}
	b535119_svc_enter();
	__real_ADS_DL_RcvTiAdqEmptyExpired(ulParam, ulTimerName);
	b535119_svc_leave();
}

VOS_INT32 __wrap_ADS_DL_IpfIntCB(VOS_VOID)
{
	/* IPF calls this from interrupt context. Queue only. */
	b535119_irq_queued++;
	b535119_queue_dl(ADS_DL_EVENT_IPF_RD_INT);
	return VOS_OK;
}

VOS_INT32 __wrap_ADS_DL_IpfAdqEmptyCB(IPF_ADQ_EMPTY_E eAdqEmpty)
{
	(void)eAdqEmpty;
	b535119_irq_queued++;
	b535119_queue_dl(ADS_DL_EVENT_IPF_ADQ_EMPTY_INT);
	return VOS_OK;
}
#else
VOS_UINT32 __wrap_RNIC_ProcMsg(MsgBlock *pstMsg)
{
	if (b535119_enter_body())
		return 1;
	b535119_body_rnic(pstMsg);
	b535119_svc_leave();
	return 0;
}
void __wrap_ADS_UL_ProcMsg(MsgBlock *pMsg)
{
	if (b535119_enter_body())
		return;
	b535119_body_ads_ul(pMsg);
	b535119_svc_leave();
}
void __wrap_ADS_DL_ProcMsg(MsgBlock *pMsg)
{
	if (b535119_enter_body())
		return;
	b535119_body_ads_dl(pMsg);
	b535119_svc_leave();
}
void __wrap_ADS_UL_ProcEvent(unsigned ulEvent)
{
	if (b535119_enter_body())
		return;
	b535119_body_ul_event(ulEvent);
	b535119_svc_leave();
}
void __wrap_ADS_DL_ProcEvent(unsigned ulEvent)
{
	if (b535119_enter_body())
		return;
	b535119_body_dl_event(ulEvent);
	b535119_svc_leave();
}
void __wrap_ADS_UL_RcvTiSendExpired(unsigned ulParam, unsigned ulTimerName)
{
	if (b535119_in_irq()) {
		b535119_queue_ul(1);
		return;
	}
	b535119_svc_enter();
	b535119_body_ti_send(ulParam, ulTimerName);
	b535119_svc_leave();
}
void __wrap_ADS_DL_RcvTiAdqEmptyExpired(unsigned ulParam, unsigned ulTimerName)
{
	if (b535119_in_irq()) {
		b535119_queue_dl(2);
		return;
	}
	b535119_svc_enter();
	b535119_body_ti_adq(ulParam, ulTimerName);
	b535119_svc_leave();
}
int __wrap_ADS_DL_IpfIntCB(void)
{
	b535119_queue_dl(1);
	return 0;
}
int __wrap_ADS_DL_IpfAdqEmptyCB(int e)
{
	(void)e;
	b535119_queue_dl(2);
	return 0;
}
#endif

#ifdef __KERNEL__
int b535_rnic117_txn_begin(void)
{
	int rc;

	if (b535119_in_irq())
		return -EWOULDBLOCK;
	rc = b535119_usable();
	if (rc)
		return rc;
	b535119_svc_enter();
	rc = b535119_usable();
	if (rc) {
		b535119_svc_leave();
		return rc;
	}
	return 0;
}

void b535_rnic117_txn_end(void)
{
	b535119_svc_leave();
}
EXPORT_SYMBOL_GPL(b535_rnic117_txn_begin);
EXPORT_SYMBOL_GPL(b535_rnic117_txn_end);
#else
int b535_rnic117_txn_begin(void)
{
	int rc;

	if (b535119_in_irq())
		return -EWOULDBLOCK;
	rc = b535119_usable();
	if (rc)
		return rc;
	b535119_svc_enter();
	rc = b535119_usable();
	if (rc) {
		b535119_svc_leave();
		return rc;
	}
	return 0;
}
void b535_rnic117_txn_end(void)
{
	b535119_svc_leave();
}
#endif
