#ifndef B535_RNIC_DORMANT_H
#define B535_RNIC_DORMANT_H
/* Interface-only decisions. 0 means the named check passed.
 * admin 0 is not carrier, packet, IPF, or DMA readiness.
 * data never returns 0 in this patch: the handoff stays unwired. */
struct b535_rnic_iface_in {
	unsigned abi;
	unsigned stage;
	unsigned fault;
	unsigned backend_live;
	unsigned rtc_alive;
	int session_ready; /* b535_vos115_session_ready: PIDs 65548/65551/65552 */
	int ipf_ops_rc;
	unsigned hostpool_mode;
	int dma_bound;
};
int b535_rnic_iface_admin(const struct b535_rnic_iface_in *in);
int b535_rnic_iface_data(const struct b535_rnic_iface_in *in);
/* Carrier is forced off for every input. */
int b535_rnic_iface_carrier_on(const struct b535_rnic_iface_in *in);
#endif
