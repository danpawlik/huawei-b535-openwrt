/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DL164_H
#define DL164_H
#include <linux/types.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/skbuff.h>
#include <linux/module.h>
enum dl164_resource_phase {
 DL164_PHASE_CLOSED=0, DL164_PHASE_PREPARED=1, DL164_PHASE_ARMING=2,
 DL164_PHASE_RUN=3, DL164_PHASE_FAULT=4
};
/* No engine lock or manager callback: safe inside genuine gate callbacks. */
int dl164_resource_phase(void);
int dl164_check_arming(void);
#define DL164_POOL 256
#define DL164_QUARANTINE 512
struct dl164_gate {
 struct module *owner; /* actual LIVE proof-manager module, permanently pinned */
 /* Real retained-DT/boot/census verifier supplied by integrator; not a flag.
  * Rechecked before allocation/publication/start. Missing verifier is CLOSED. */
 int (*validate_resources)(void *);
 int (*validate_start)(void *); /* actual FID6/RAB/IP; NEVER required for CONFIG */
 int (*new_span)(void *,phys_addr_t,size_t); /* rejects retained overlap */
 /* Optional exact native CD consumer baseline. Called only during PREPARE;
  * actual immutable retention/frozen-CDRP verifier, never a caller flag. */
 int (*cd_state)(void *,u32 *initial_rptr);
 void *context;
};
struct dl164_config {
 struct device *dev;
 void __iomem *ipf,*psam;
 void __iomem *rd_ring; /* MUST be own g_mem_ctrl alias, verified by prepare */
 void __iomem *ad_ring[2]; /* caller MUST leave NULL; prepare maps no-map RAM */
 u32 rd_phys,ad_phys[2];
 u16 capacity[2]; /* genuine HW maxlen per ADQ, bounded by backing map */
 struct dl164_gate gate;
};
/* No initcall or automatic admission/start. All functions process-context.
 * Binding never resets/rebases any queue, touches CPBD/CD/UL or enables IRQ. */
int dl164_prepare(const struct dl164_config *);
int dl164_prepare_live(const struct dl164_gate *);
struct dl164_status {
 u32 version,prepared,claimed,ops_registered,receiver_bound,started,fault;
 u32 allocated,posted,ready,quarantined,quarantine_records;
 u64 completed,receiver_calls,receiver_rejects,copy_drops;
};
int dl164_query(struct dl164_status *);
int dl164_service(void);
int dl164_attach(void);
int dl164_start(void);
void dl164_notify(void); /* actual registered IRQ callback may schedule this */
int dl164_rx_complete(void);
int dl164_adq_empty(unsigned int);
/* Own-kernel ADS source adapter, not the native-kernel address ABI. Consumes skb. */
int dl164_ads_copy(struct sk_buff *,u16,u16);
int dl164_bind_receiver(int (*)(struct sk_buff *,u16,u16),struct module *);
int dl164_ads_attach_builtin(void);
int dl164_bind_builtin_ads(void);
int dl164_validate_owned(void);
#endif

int dl164_lab_stop(void); /* process-only terminal containment; no DMA idle claim */

/* Optional one-shot consumer: 0 handled, -ENOENT unknown (opaque quarantine),
 * any other negative terminal engine containment. Callback consumes new copy
 * through exact supplied receiver; no engine calls from inside callback. */
int dl164_bind_foreign_finish(int (*)(const u8 *,int (*)(struct sk_buff *,u16,u16)),struct module *);

/* Process context only; never call under an engine callback. */
struct dl164_cd_status {u32 ready,rptr,released,chains;};
int dl164_cd_query(struct dl164_cd_status *);
