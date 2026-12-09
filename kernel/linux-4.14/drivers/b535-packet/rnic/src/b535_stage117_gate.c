#include "b535_stage117_gate.h"

int b535117_accept_core(unsigned abi, unsigned stage, unsigned fault,
			 unsigned backend_live, unsigned rtc_alive)
{
	if (abi != B535117_ABI_EXPECT)
		return -8;
	if (fault)
		return -5;
	if (stage != 10 || !backend_live || !rtc_alive)
		return -11;
	return 0;
}

int b535117_allow_fid_start(int ipf_ops_rc)
{
	return ipf_ops_rc == 0;
}
