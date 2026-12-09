#include "icc_ring_gate.h"

#ifdef HOST_TEST
#include <stdio.h>
#include <string.h>
unsigned int icc_fault_log_count;
static int icc_transport_fault;
#define KERN_ERR ""
#define printk(fmt, ...)                                                       \
	do {                                                                   \
		icc_fault_log_count++;                                         \
		fprintf(stderr, fmt, ##__VA_ARGS__);                           \
	} while (0)

#else
#include <linux/atomic.h>
#include <linux/printk.h>
static atomic_t icc_transport_fault = ATOMIC_INIT(0);
#endif

/* Local immutable allocation ledger, filled only during single-attempt init.
 * Never trust shared size as evidence of an allocation. Zero-size slots retain
 * their native headers but are not data rings. No rebinding or freeing. */
static struct { struct icc_channel_fifo *fifo; u32 capacity; } rings[68];
static u32 ring_count;
int icc_ring_bind(struct icc_channel_fifo *fifo, u32 capacity)
{
 u32 i;
 if (!fifo || (capacity && capacity <= 32) || ring_count == 68) return -1;
 for (i = 0; i < ring_count; i++) if (rings[i].fifo == fifo) return -1;
 rings[ring_count].fifo = fifo;
 rings[ring_count++].capacity = capacity;
 return 0;
}
u32 icc_ring_capacity(const struct icc_channel_fifo *fifo)
{
 u32 i;
 for (i = 0; i < ring_count; i++)
  if (rings[i].fifo == fifo) return rings[i].capacity;
 return 0;
}
int icc_fifo_cursors_valid(const struct icc_channel_fifo *fifo, u32 cursor)
{
 u32 i, capacity = 0;
 for (i = 0; i < ring_count; i++)
  if (rings[i].fifo == fifo) { capacity = rings[i].capacity; break; }
 if (!capacity || fifo->size != capacity) return 0;
 return fifo->read < capacity && fifo->write < capacity && cursor < capacity;
}

int icc_transport_faulted(void)
{
#ifdef HOST_TEST
	return icc_transport_fault;
#else
	return atomic_read(&icc_transport_fault) != 0;
#endif
}

void icc_transport_fault_latch(const char *where, u32 read, u32 write, u32 size)
{
#ifdef HOST_TEST
	if (icc_transport_fault)
		return;
	icc_transport_fault = 1;
#else
	if (atomic_cmpxchg(&icc_transport_fault, 0, 1) != 0)
		return;
#endif
	printk(KERN_ERR
	       "icc: transport fault latched at %s read=%u write=%u size=%u; new reads and sends stopped; device not reset\n",
	       where ? where : "?", read, write, size);
}

s32 icc_transport_gate(s32 fail_code)
{
	if (icc_transport_faulted())
		return fail_code;
	return 0;
}


/* icc_platform.h aliases memcpy_s to pointer-returning memcpy. Use a local
 * status-returning bounded copy instead of interpreting that pointer as errno. */
static int icc_copy_checked(void *dst, u32 capacity, const void *src, u32 count)
{
 if (count > capacity || (count && (!dst || !src))) return -1;
 if (count) memcpy(dst, src, count);
 return 0;
}

/* Copy fragments with their actual remaining destination bounds. On checked
 * copy failure no shared cursor is committed and all future traffic stops. */
static int ring_copy_out(u8 *base, u32 size, u32 *cursor,
                         const u8 *src, u32 len)
{
 u32 first = len < size - *cursor ? len : size - *cursor;
 if (first && icc_copy_checked(base + *cursor, size - *cursor, src, first)) return -1;
 if (len > first && icc_copy_checked(base, size, src + first, len - first)) return -1;
 *cursor = (*cursor + len) % size;
 return 0;
}
u32 fifo_put_with_header(struct icc_channel_fifo *fifo, u8 *head_buf, u32 head_len,
                         u8 *data_buf, u32 data_len)
{
 u32 write, read, size, free, total;
 if (icc_transport_faulted()) return 0;
 if (!icc_fifo_cursors_valid(fifo, fifo ? fifo->write : 0)) goto bad;
 size = icc_ring_capacity(fifo); write = fifo->write; read = fifo->read;
 if (write >= size || read >= size) goto bad;
 if (!head_buf || (data_len && !data_buf) || head_len > size ||
     data_len > size - head_len) goto bad;
 total = head_len + data_len;
 free = read > write ? read - write : size - write + read;
 if (total >= free) return 0;
 if (ring_copy_out((u8 *)(fifo + 1), size, &write, head_buf, head_len) ||
     ring_copy_out((u8 *)(fifo + 1), size, &write, data_buf, data_len)) goto bad;
#ifndef HOST_TEST
 mb();
#endif
 fifo->write = write;
 return total;
bad:
 icc_transport_fault_latch("fifo_put", fifo ? fifo->read : 0,
                          fifo ? fifo->write : 0, fifo ? fifo->size : 0);
 return 0;
}
u32 fifo_get(struct icc_channel_fifo *fifo, u8 *data_buf, u32 data_len, u32 *read)
{
 u32 write, size, available, count, first;
 u8 *base;
 if (icc_transport_faulted()) return 0;
 if (!data_buf || !read ||
     !icc_fifo_cursors_valid(fifo, read ? *read : 0)) goto bad;
 size = icc_ring_capacity(fifo); write = fifo->write;
 if (write >= size || *read >= size) goto bad;
 if (data_len > size) goto bad;
#ifndef HOST_TEST
 /* Peer publishes payload before write cursor. */
 rmb();
#endif
 available = write >= *read ? write - *read : size - *read + write;
 count = data_len < available ? data_len : available;
 first = count < size - *read ? count : size - *read;
 base = (u8 *)(fifo + 1);
 if (first && icc_copy_checked(data_buf, data_len, base + *read, first)) goto bad;
 if (count > first && icc_copy_checked(data_buf + first, data_len - first,
                              base, count - first)) goto bad;
 *read = (*read + count) % size;
 return count;
bad:
 icc_transport_fault_latch("fifo_get", fifo ? fifo->read : 0,
                          fifo ? fifo->write : 0, fifo ? fifo->size : 0);
 return 0;
}
