/* OpenWrt ICC transport profile — ring gate.
 * Compiled into the kernel objects and into the host boundary test.
 * A latched fault stops later reads and sends. It does not reset the
 * device, free channels, or clear itself.
 */
#ifndef ICC_RING_GATE_H
#define ICC_RING_GATE_H

#ifdef HOST_TEST
#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
struct icc_channel_fifo {
	u32 magic;
	u32 size;
	u32 write;
	u32 read;
	u8 data[4];
};
#else
#include "icc_core.h"
#endif

/* Reject a cursor that is not a byte offset inside the payload.
 * size above 1 MiB is not a channel fifo this port creates. */
u32 icc_ring_capacity(const struct icc_channel_fifo *fifo);
int icc_ring_bind(struct icc_channel_fifo *fifo, u32 capacity);
int icc_fifo_cursors_valid(const struct icc_channel_fifo *fifo, u32 cursor);
int icc_transport_faulted(void);
void icc_transport_fault_latch(const char *where, u32 read, u32 write, u32 size);
/* Returns fail_code once latched, otherwise 0. Send uses ICC_SEND_ERR.
 * Read uses ICC_RECV_ERR. */
s32 icc_transport_gate(s32 fail_code);
u32 fifo_get(struct icc_channel_fifo *fifo, u8 *data_buf, u32 data_len, u32 *read);
u32 fifo_put_with_header(struct icc_channel_fifo *fifo, u8 *head_buf, u32 head_len,
			 u8 *data_buf, u32 data_len);

#ifdef HOST_TEST
extern unsigned int icc_fault_log_count;
#endif

#endif
