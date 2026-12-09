/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_PDP_DIAG_H
#define B535_PDP_DIAG_H
#include <linux/types.h>
struct b535_pdp_diag { u32 version,rmnet,registration,rab,ipv4; };
int b535_rnic_v41_pdp_diag(unsigned int,struct b535_pdp_diag *);
#endif
