/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LCACELL_CONFIRM_H
#define LCACELL_CONFIRM_H
#include "head60.h"
#define LCACELL_CONFIRM_WIRE 64U
struct lcacell_route {
 h112_u32 sender_cpu, sender_pid, receiver_cpu, receiver_pid;
 h112_u16 client;
 h112_u8 operation;
};
struct lcacell_confirm {
 h112_u32 modem_error;
 struct h60_cell cells[8];
};
int lcacell_confirm_decode(const h112_u8 *data, h112_u32 size,
 const struct lcacell_route *expected, struct lcacell_confirm *out);
#endif
