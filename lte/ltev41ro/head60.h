/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef HEAD60_H
#define HEAD60_H
#include "head112.h"
#define H60_WIRE 60U
#define H60_CPU 0x7f000001U
#define H60_SENDER 115U
#define H60_RECEIVER 65549U
#define H60_DECLARED 40U
#define H60_MSG 0x11034U
struct h60_cell { h112_u8 ulConfigured,dlConfigured,actived,rsv; };
struct h60_report {
 h112_u32 cpu_tx,cpu_rx;
 h112_u16 client_id;
 h112_u8 op_id,reserved,values_binary;
 struct h60_cell cell[8];
};
int head60_decode(const h112_u8 *p,h112_u32 n,struct h60_report *out);
#endif
