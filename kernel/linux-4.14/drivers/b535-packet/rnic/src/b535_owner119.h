#ifndef B535_OWNER119_H
#define B535_OWNER119_H
/* One service mutex for RNIC/ADS message, timer, and event bodies and for
 * b535_rnic117_txn_begin. Exported leaves do not take it. */
struct b535119_gate_in {
	int ipf_ops_rc;
	unsigned tasks;
	int snap_rc;
	unsigned abi;
	unsigned complete_mask;
	unsigned running_mask;
	unsigned failed_mask;
	int session_ready;
	int dev_ready;
};
int b535119_gate(const struct b535119_gate_in *in);
void b535119_svc_enter(void);
void b535119_svc_leave(void);
int b535119_svc_held(void);
int b535119_svc_depth(void);
extern unsigned b535117_tasks;
#endif
