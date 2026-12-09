#include "b535_rnic_dormant.h"
#include "b535_stage117_gate.h"
#include "b535_hostpool.h"
#include <linux/errno.h>

int b535_rnic_iface_admin(const struct b535_rnic_iface_in *in)
{
	int gate;

	if (!in)
		return -EINVAL;
	gate = b535117_accept_core(in->abi, in->stage, in->fault,
				   in->backend_live, in->rtc_alive);
	if (gate)
		return gate;
	/* VOS PID session. Not a CID1 address, bearer, or RAB. */
	if (!in->session_ready)
		return -ENOTCONN;
	return 0;
}

int b535_rnic_iface_data(const struct b535_rnic_iface_in *in)
{
	int admin;

	admin = b535_rnic_iface_admin(in);
	if (admin)
		return admin;
	/* IPF success and a host-DMA selection are recorded only so a later
	 * patch can see them. This unit does not map, program, or send. */
	(void)in->ipf_ops_rc;
	(void)in->hostpool_mode;
	(void)in->dma_bound;
	if (in->ipf_ops_rc != 0)
		return -EAGAIN;
	if (in->hostpool_mode != B535_HOST_DMA_POLICY || !in->dma_bound)
		return -EAGAIN;
	return -EOPNOTSUPP;
}

int b535_rnic_iface_carrier_on(const struct b535_rnic_iface_in *in)
{
	(void)in;
	return 0;
}
