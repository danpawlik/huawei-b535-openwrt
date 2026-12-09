#ifndef B535_STAGE117_GATE_H
#define B535_STAGE117_GATE_H
/* Pure decisions. errno values match Linux: ENOEXEC 8, EIO 5, EAGAIN 11. */
#define B535117_ABI_EXPECT 0x11500001u
int b535117_accept_core(unsigned abi, unsigned stage, unsigned fault,
			 unsigned backend_live, unsigned rtc_alive);
int b535117_allow_fid_start(int ipf_ops_rc);
#endif
