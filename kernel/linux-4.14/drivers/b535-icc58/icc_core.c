#include <linux/ratelimit.h>
#include "integration.h"
/*
 * Copyright (C) Huawei Technologies Co., Ltd. 2012-2015. All rights reserved.
 * foss@huawei.com
 *
 * If distributed as part of the Linux kernel, the following license terms
 * apply:
 *
 * * This program is free software; you can redistribute it and/or modify
 * * it under the terms of the GNU General Public License version 2 and 
 * * only version 2 as published by the Free Software Foundation.
 * *
 * * This program is distributed in the hope that it will be useful,
 * * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * * GNU General Public License for more details.
 * *
 * * You should have received a copy of the GNU General Public License
 * * along with this program; if not, write to the Free Software
 * * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307, USA
 *
 * Otherwise, the following license terms apply:
 *
 * * Redistribution and use in source and binary forms, with or without
 * * modification, are permitted provided that the following conditions
 * * are met:
 * * 1) Redistributions of source code must retain the above copyright
 * *    notice, this list of conditions and the following disclaimer.
 * * 2) Redistributions in binary form must reproduce the above copyright
 * *    notice, this list of conditions and the following disclaimer in the
 * *    documentation and/or other materials provided with the distribution.
 * * 3) Neither the name of Huawei nor the names of its contributors may 
 * *    be used to endorse or promote products derived from this software 
 * *    without specific prior written permission.
 * 
 * * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 *
 */
#include <linux/module.h>
#include <linux/atomic.h>
#include "icc_core.h"
#include "icc_ring_gate.h"


struct icc_control g_icc_ctrl = {0};
/* Permanent built-in candidate: failed init cannot yet be unwound safely.
 * In particular a published wakeup_source must not be zeroed by a retry. */
static int icc_prepared;
static int icc_validate_only;
static unsigned int icc_group_seen;
static bool icc_seen[ICC_CHN_ID_MAX];
void b535_ipc_dispatch_publish(int ready);
int b535_mlog_ready(void);
static atomic_t icc_activate_attempted = ATOMIC_INIT(0);
/* Packets for a sub-channel nobody registered are kept for late consumers
 * (bsp_icc_event_register replays) for this long after activation, then
 * discarded so the peer's FIFO (e.g. GUOM4, 128K, no AP consumer) drains. */
#define ICC_UNOWNED_GRACE (120 * HZ)
static unsigned long icc_activated_at;
static atomic_t icc_init_attempted = ATOMIC_INIT(0);
/* Preserve source DT order when deferring activation, including selection of
 * the first shared no-task receive source. The one-attempt gate owns this. */
static u32 icc_channel_order[ICC_CHN_ID_MAX];
static u32 icc_channel_count;
static DEFINE_SPINLOCK(icc_registration_lock);


/* fifo_put_with_header and fifo_get: icc_ring_gate.c */

u32 fifo_get_with_header(struct icc_channel_fifo *fifo, u8 *data_buf, u32 data_buf_len)
{
	u32 read_len = 0;
	u32 read     = fifo->read;
	struct icc_channel_packet packet = {0};

	read_len = fifo_get(fifo, (u8 *)&packet, sizeof(packet), &read);
	if(read_len != sizeof(packet))/*读包头错误*/
	{
		icc_print_error("get packet err, read_len:0x%x, packet_size: 0x%x \n", read_len, sizeof(packet));
		(void)icc_channel_packet_dump(&packet);
		return (u32)ICC_ERR;
	}
	if(data_buf_len < packet.len) /*传入len比实际包的长度小*/
	{
		icc_print_error("invalid data_len:0x%x, packet.len: 0x%x \n", data_buf_len, packet.len);
		return (u32)ICC_ERR;
	}

	if (packet.len > fifo->size || !icc_fifo_cursors_valid(fifo, read)) {
		icc_transport_fault_latch("fifo_payload", fifo->read, fifo->write, fifo->size);
		return (u32)ICC_ERR;
	}

	read_len = fifo_get(fifo, data_buf, packet.len, &read);
	if(read_len != packet.len)   /*读数据错误*/
	{
		icc_print_error("get data err, read_len:0x%x, packet.len: 0x%x \n", read_len, packet.len);
		return (u32)ICC_ERR;
	}

	/*更新读指针*/
	mb();
	fifo->read = read;

	return read_len;
}


/* fifo中还有多少空闲空间 */
static u32 fifo_write_space_get(struct icc_channel_fifo* fifo)
{
    u32 write;
    u32 read;
    u32 buf_len;
    if (!icc_fifo_cursors_valid(fifo, fifo ? fifo->read : 0)) {
        icc_transport_fault_latch("fifo_write_space", fifo ? fifo->read : 0, fifo ? fifo->write : 0, fifo ? fifo->size : 0);
        return 0;
    }
    write   = fifo->write;
    read    = fifo->read;
    buf_len = icc_ring_capacity(fifo);
    if (write >= buf_len || read >= buf_len) {
        icc_transport_fault_latch("space_snapshot", read, write, buf_len);
        return 0;
    }

    /*空闲缓冲区大小*/
    if (read > write)
    {
        return (read - write);
    }
    else
    {
        return (buf_len - write + read);
    }
}


/* fifo中还有多少数据未读取 */
static u32 fifo_read_space_get(struct icc_channel_fifo* fifo)
{
    u32 write;
    u32 read;
    u32 buf_len;
    if (!icc_fifo_cursors_valid(fifo, fifo ? fifo->read : 0)) {
        icc_transport_fault_latch("fifo_read_space", fifo ? fifo->read : 0, fifo ? fifo->write : 0, fifo ? fifo->size : 0);
        return 0;
    }
    write   = fifo->write;
    read    = fifo->read;
    buf_len = icc_ring_capacity(fifo);
    if (write >= buf_len || read >= buf_len) {
        icc_transport_fault_latch("space_snapshot", read, write, buf_len);
        return 0;
    }

    if (read > write)
    {
		return (buf_len + write - read);
    }
    else
    {
		return (write - read);
    }
}


static s32 data_send(u32 cpuid, u32 channel_id, u8* data, u32 data_len)
{
	s32 ret = ICC_OK;
	unsigned long flags = 0;
	u32 len = 0;
	struct icc_channel *channel = g_icc_ctrl.channels[GET_CHN_ID(channel_id)];
	struct icc_channel_packet packet = {0};

	packet.channel_id = channel_id;
	packet.src_cpu_id = ICC_THIS_CPU;
	packet.seq_num = 0;
	packet.is_responsed= 0;
	packet.need_responsed = 0;
	packet.len = data_len;
	packet.data = 0;

	UNUSED(flags);

	spin_lock_irqsave(&channel->write_lock, flags); /*lint !e123 */

	if (icc_transport_gate(ICC_SEND_ERR)) {
		spin_unlock_irqrestore(&channel->write_lock, flags);
		return ICC_SEND_ERR;
	}

	icc_debug_before_send(&packet);  /* 记录debug信息，将发送任务ID及时间戳放入包头中 */
	
	if((data_len >= icc_ring_capacity(channel->fifo_send) ||
            sizeof(struct icc_channel_packet) >= icc_ring_capacity(channel->fifo_send) - data_len ||
            data_len + sizeof(struct icc_channel_packet) >= fifo_write_space_get(channel->fifo_send)))/*lint !e574 */
	{
		ret = icc_transport_faulted() ? ICC_SEND_ERR : ICC_INVALID_NO_FIFO_SPACE;
		goto err_fifo_full; /*lint !e801 */
	}

    /* 将包头及负载放入fifo */
	len = fifo_put_with_header(channel->fifo_send, (u8*)&packet, sizeof(struct icc_channel_packet), data, data_len);
	if (len < sizeof(struct icc_channel_packet)) {
		ret = ICC_SEND_ERR;
		goto err_send;
	}
	len -= sizeof(struct icc_channel_packet);
	if(data_len != len)
	{
		ret = ICC_SEND_ERR;
		goto err_send; /*lint !e801 */
	}

	ret = bsp_ipc_int_send((IPC_INT_CORE_E)cpuid, (IPC_INT_LEV_E)channel->ipc_send_irq_id);
	if(ret != 0)
	{
		icc_print_error("ipc send fail,ret:0x%x \n", ret);
		goto err_send; /*lint !e801 */
	}
	
	icc_debug_after_send(channel, &packet, data);

	spin_unlock_irqrestore(&channel->write_lock, flags); /*lint !e123 */

	return (s32)len;
	
err_send:	
	spin_unlock_irqrestore(&channel->write_lock, flags); /*lint !e123 */
	return ret;
	
err_fifo_full:
	spin_unlock_irqrestore(&channel->write_lock, flags); /*lint !e123 */
	return ret;
}

void handle_channel_recv_data(struct icc_channel *channel)
{
	struct icc_channel_packet packet = {0};
	struct icc_channel_vector *vector = NULL;
	u32 read_len = 0;
	u32 read     = 0;
	u32 head;
	unsigned long flags = 0;
	
	UNUSED(flags);

	spin_lock_irqsave(&(channel->read_lock), flags); /*lint !e123 */
	read     = channel->fifo_recv->read;
	head     = read;
	read_len = fifo_get(channel->fifo_recv, (u8*)&packet, sizeof(packet), &read);

	if(read_len != sizeof(packet)) 
	{
		icc_print_error("notice: %s[%d], read=0x%x, write=0x%x, read_len=%d, packet_size=%d\n", 
            channel->name, channel->id, channel->fifo_recv->read, channel->fifo_recv->write, read_len, sizeof(packet));
		spin_unlock_irqrestore(&(channel->read_lock), flags); /*lint !e123 */
		(void)icc_channel_packet_dump(&packet);
		return;
	}

	if (GET_CHN_ID(packet.channel_id) != channel->id)
	{
		icc_print_error("invalid packet, unrecovery\n");
		icc_packet_print(&packet);
		spin_unlock_irqrestore(&(channel->read_lock), flags); /*lint !e123 */
		icc_transport_fault_latch("recv_channel", channel->fifo_recv->read, channel->fifo_recv->write, channel->fifo_recv->size);
		return;
	}

	if (GET_FUNC_ID(packet.channel_id) >= channel->func_size ||
            packet.len > icc_ring_capacity(channel->fifo_recv) - sizeof(packet)) {
        icc_transport_fault_latch("packet_bounds", channel->fifo_recv->read,
                                  channel->fifo_recv->write, channel->fifo_recv->size);
        spin_unlock_irqrestore(&channel->read_lock, flags);
        return;
    }

	vector = &channel->vector[GET_FUNC_ID(packet.channel_id)];

	/* Only the real consumer may commit a packet read, including zero len. */

	spin_unlock_irqrestore(&(channel->read_lock), flags); /*lint !e123 */

	if (smp_load_acquire(&vector->read_cb))
	{
		icc_print_debug("cb func:%p id:0x%x\n", vector->read_cb, packet.channel_id);
		icc_debug_before_recv(&packet);
		(void)vector->read_cb(packet.channel_id, packet.len, vector->read_context);
		icc_debug_after_recv(&packet);
	} else if (time_after(jiffies, READ_ONCE(icc_activated_at) + ICC_UNOWNED_GRACE)) {
		u32 cap, write, avail;
		bool dropped = false;

		spin_lock_irqsave(&channel->read_lock, flags);
		cap = icc_ring_capacity(channel->fifo_recv);
		write = READ_ONCE(channel->fifo_recv->write);
		/* Re-check under the lock: same head packet, still unowned, payload fully present. */
		if (!smp_load_acquire(&vector->read_cb) && cap &&
		    READ_ONCE(channel->fifo_recv->read) == head &&
		    icc_fifo_cursors_valid(channel->fifo_recv, read)) {
			avail = write >= read ? write - read : cap - read + write;
			if (packet.len <= avail) {
				mb(); /* finish reading the header before handing space back */
				WRITE_ONCE(channel->fifo_recv->read, (read + packet.len) % cap);
				dropped = true;
			}
		}
		spin_unlock_irqrestore(&channel->read_lock, flags);
		if (dropped)
			pr_warn_ratelimited("b535-icc60: dropped unowned packet channel=0x%x len=%u\n",
					    packet.channel_id, packet.len);
	} else {
        pr_err_ratelimited("b535-icc60: retained unowned service channel=%u len=%u\n", packet.channel_id, packet.len);
    }

	return;

}

/* Warm handoff readiness: caller holds this channel's read_lock.
 * The allocation ledger is local/immutable. Never infer capacity from peer
 * header, clear a FIFO, advance cursors, or consume a packet here. */
static int icc_receive_ready_locked(struct icc_channel *channel)
{
 struct icc_channel_fifo *fifo = channel->fifo_recv;
 u32 cap, magic, size, read, write;
 if (icc_transport_faulted() || !b535_icc58_providers_ready()) {
  WRITE_ONCE(channel->ready_recv, 0);
  return 0;
 }
 cap = icc_ring_capacity(fifo);
 if (!cap) { WRITE_ONCE(channel->ready_recv, 0); return 0; }
 magic = READ_ONCE(fifo->magic);
 if (magic != ICC_CHN_MAGIC_SIGN && magic != ICC_CHN_MAGIC_UNSIGN) {
  WRITE_ONCE(channel->ready_recv, 0);
  return 0;
 }
 rmb();
 size = READ_ONCE(fifo->size);
 read = READ_ONCE(fifo->read);
 write = READ_ONCE(fifo->write);
 if (size != cap || read >= cap || write >= cap) {
  WRITE_ONCE(channel->ready_recv, 0);
  icc_transport_fault_latch("receive_ready", read, write, size);
  return 0;
 }
 rmb();
 if (magic != READ_ONCE(fifo->magic) || size != READ_ONCE(fifo->size)) {
  WRITE_ONCE(channel->ready_recv, 0);
  return 0;
 }
 /* A fresh peer SIGN still receives the native acknowledgment. Already ACKed
  * warm FIFOs need no shared write, just adopt validated local readiness. */
 if (magic == ICC_CHN_MAGIC_SIGN) {
  WRITE_ONCE(fifo->magic, ICC_CHN_MAGIC_UNSIGN);
  wmb();
 }
 WRITE_ONCE(channel->ready_recv, 1);
 return 1;
}

void handle_channel_recv(struct icc_channel *channel)
{
	u32 read = 0;
 unsigned long ready_flags;
 int ready;
 if (!smp_load_acquire(&icc_prepared) ||
     smp_load_acquire(&g_icc_ctrl.state) != ICC_INITIALIZED) return;
 spin_lock_irqsave(&channel->read_lock, ready_flags);
 ready = icc_receive_ready_locked(channel);
 spin_unlock_irqrestore(&channel->read_lock, ready_flags);
 if (!ready) return;

	if (channel->ready_recv)
	{
		/* 把fifo中消息全部读走(需要等对方初始化后才能使用) */
		while(fifo_read_space_get(channel->fifo_recv) >= sizeof(struct icc_channel_packet))
		{
			read = channel->fifo_recv->read;
			handle_channel_recv_data(channel);
			if(channel->fifo_recv->read == read)
			{
				break;
			}
		}

		/*写回调默认使用子通道0 */
		if(fifo_write_space_get(channel->fifo_send) == channel->fifo_send->size && smp_load_acquire(&channel->vector->write_cb))
		{
			(void)channel->vector->write_cb(channel->id, NULL);
		}
	}
}

s32 icc_task_private_func(void *obj)
{
	struct icc_channel *channel = obj;

	/* coverity[INFINITE_LOOP] */
	/* coverity[no_escape] */
	while (!kthread_should_stop())
	{
		if (smp_load_acquire(&g_icc_ctrl.state) == ICC_INITIALIZED)
			handle_channel_recv(channel);
		if (!icc_event_wait(&channel->private_task_sem))
            break;
	}
	return 0;
}

int icc_task_shared_func(void *obj)

{
	struct icc_channel *channel = NULL;
	u32 i = 0;

	/* coverity[INFINITE_LOOP] */
	/* coverity[no_escape] */
	while (!kthread_should_stop())
	{
		for(i = 0; i < ICC_CHN_ID_MAX; i++)
		{
			channel = g_icc_ctrl.channels[i];
			if(!channel)
			{
				continue;
			}
			
			if (channel->mode.union_stru.task_shared &&
			    smp_load_acquire(&g_icc_ctrl.state) == ICC_INITIALIZED)
			{
				handle_channel_recv(channel);
			}
		}
		icc_wake_unlock(&g_icc_ctrl.wake_lock);
		if (!icc_event_wait(&g_icc_ctrl.shared_task_sem))
            break;
	}
	icc_wake_unlock(&g_icc_ctrl.wake_lock);
	return 0;
}

void icc_notask_sharedipc_func(void)
{
	struct icc_channel *channel = NULL;
	u32 i = 0;

	for(i = ICC_CHN_ACORE_CCORE_MIN; i < ICC_CHN_ID_MAX; i++)
	{
		channel = g_icc_ctrl.channels[i];
		if(!channel)
		{
			continue;
		}

		if ((channel->mode.union_stru.ipc_shared) && (channel->mode.union_stru.no_task))
		{
			handle_channel_recv(channel);
		}
	}
}

void icc_ipc_isr(u32 data)
{
	struct icc_channel *channel = NULL;
	u32 channel_id = data;

	icc_debug_in_isr();

	if(channel_id == ICC_NOTASK_SHAREDIPC_IDX)
	{
		icc_notask_sharedipc_func();
	}
	else if(channel_id == ICC_SHAREDTASK_SHAREDIPC_IDX)
	{
		icc_wake_lock(&g_icc_ctrl.wake_lock);
		icc_event_signal(&g_icc_ctrl.shared_task_sem);
	}
	else
	{
		if(channel_id < ICC_CHN_ID_MAX)
			channel = g_icc_ctrl.channels[channel_id];
		else {
			icc_print_error("err,chan_id=0x%x\n",channel_id);
			return;
		}

		if((!channel->mode.union_stru.task_shared) && (!channel->mode.union_stru.no_task))
		{
			icc_event_signal(&(channel->private_task_sem)); /*lint !e661 */
		}
		else if(channel->mode.union_stru.no_task)
		{
			handle_channel_recv(channel);
		}
	}
}

/* 根据fifo头信息初始化通道 */
/*lint --e{578} */
struct icc_channel *icc_channel_init(struct icc_init_info *info, s32 *ret)
{
	struct icc_channel *channel = NULL;

	BUILD_BUG_ON(sizeof(struct icc_channel_fifo) != 20);
	BUILD_BUG_ON(sizeof(struct icc_channel_packet) != 32);
	*ret = ICC_INVALID_PARA;
	/* IRQ-context callbacks have no serialized replay implementation. */
	if ((info->mode != 0 && info->mode != 3) || !info->func_size ||
	    info->func_size > ~0U / sizeof(struct icc_channel_vector)) return NULL;
	*ret = ICC_OK;

	channel = (struct icc_channel*)osl_malloc(sizeof(struct icc_channel));
	if (!channel)
	{
		*ret = ICC_MALLOC_CHANNEL_FAIL;
		goto error_channel; /*lint !e801 */
	}
	(void)memset_s(channel, sizeof(struct icc_channel), 0, sizeof(struct icc_channel));

	channel->id       = info->real_channel_id; /* 直接使用real channel id */
	channel->name     = info->name;
	channel->mode.val = info->mode;

	/* 发送fifo本侧初始化，接收fifo对侧初始化 */
	channel->fifo_send = (struct icc_channel_fifo*)(info->send_addr);
	channel->fifo_recv = (struct icc_channel_fifo*)(info->recv_addr);
	/* Addresses and size came from the overflow-checked reserved-region walk.
	 * Bind both spans before touching any peer-controlled header. */
	if (icc_ring_bind(channel->fifo_send, info->fifo_size) ||
	    icc_ring_bind(channel->fifo_recv, info->fifo_size)) {
		*ret = ICC_INVALID_PARA;
		goto error_vector;
	}
	icc_restore_recv_channel_flag(channel->fifo_recv);

	(void)memset_s(channel->fifo_send, sizeof(struct icc_channel_fifo), 0, sizeof(struct icc_channel_fifo));
	channel->fifo_send->size  = info->fifo_size;
	channel->fifo_send->magic = ICC_CHN_MAGIC_SIGN; /* 通知对方本核的该fifo是否初始化完成 */

	/* 接收向量初始化 */
	channel->func_size = info->func_size;
	channel->vector = (struct icc_channel_vector*)osl_malloc(sizeof(struct icc_channel_vector) * channel->func_size);
	if (!channel->vector)
	{
		*ret = ICC_MALLOC_VECTOR_FAIL;
		goto error_vector; /*lint !e801 */
	}
	(void)memset_s(channel->vector, sizeof(struct icc_channel_vector) * channel->func_size, 
		0, sizeof(struct icc_channel_vector) * channel->func_size); /*lint !e665 */

	channel->ipc_send_irq_id = info->ipc_send_irq_id;
	channel->ipc_recv_irq_id = info->ipc_recv_irq_id;

	spin_lock_init(&channel->write_lock); /*lint !e123 */
	spin_lock_init(&channel->read_lock);  /*lint !e123 */

	channel->state = ICC_CHN_OPENED;
	channel->ready_recv = 0;
	if((!channel->mode.union_stru.task_shared) && (!channel->mode.union_stru.no_task))
	{
		icc_private_sem_init(&channel->private_task_sem);

	}

	return channel;

error_vector:
	icc_safe_free(channel);
error_channel:
	icc_print_error("chan init errno=0x%x,chan_id=0x%x\n",ret, info->real_channel_id);
	return NULL;
}

/* 获取通道的fifo头信息然后初始化 */
/* Offline candidate: validate provider bounds before address macros/FIFO IO.
 * Mappings are boot-lifetime providers; this is not a concurrent teardown gate. */
static int icc_mapping_covers(void *base, unsigned long size,
                              unsigned long offset, unsigned long length)
{
 unsigned long b = (unsigned long)base;
 if (!b || !size || size > ~0UL - b || offset > size ||
     !length || length > size - offset)
  return ICC_ERR;
 return ICC_OK;
}

static int icc_ddr_ready(void)
{
 BUILD_BUG_ON(sizeof(g_mem_ctrl) != 24);
 BUILD_BUG_ON(offsetof(struct mem_ctrl, sddr_virt_addr) != 12);
 BUILD_BUG_ON(offsetof(struct mem_ctrl, sddr_phy_addr) != 16);
 BUILD_BUG_ON(offsetof(struct mem_ctrl, sddr_mem_size) != 20);
 if ((unsigned long)g_mem_ctrl.sddr_phy_addr != 0xa6180000UL ||
     g_mem_ctrl.sddr_mem_size != 0x380000)
  return ICC_ERR;
 return icc_mapping_covers(g_mem_ctrl.sddr_virt_addr,
                           g_mem_ctrl.sddr_mem_size, 0x22a000, 0x61800);
}
static int icc_sram_ready(void)
{
 if (icc_ddr_ready() != ICC_OK) return ICC_ERR;
 return icc_mapping_covers(g_mem_ctrl.sddr_virt_addr,
                           g_mem_ctrl.sddr_mem_size, 0x324000, 0x2000);
}

static int icc_fifo_pair(unsigned long *cursor, unsigned long end,
                         unsigned long size, unsigned long *second)
{
 unsigned long unit;
 if (*cursor > end || size > ~0UL - sizeof(struct icc_channel_fifo))
  return ICC_ERR;
 unit = sizeof(struct icc_channel_fifo) + size;
 if (unit > (end - *cursor) / 2)
  return ICC_ERR;
 *second = *cursor + unit;
 *cursor += 2 * unit;
 return ICC_OK;
}

static int icc_channels_node_init(struct device_node *node)
{
	int ret = ICC_ERR;
	const char *ref_type = NULL;
	struct device_node temp_node = {0};  /* M核上要使用dts必须定义这个变量 */
	struct device_node *child_node = &temp_node;  
	unsigned long last_channel_addr = 0;
	unsigned long second_fifo = 0;
	unsigned long next_fifo = 0;
	struct icc_init_info init_info = {0};
	struct icc_channel *channel = NULL;
	struct channel_cfg dts_cfg = {0};
	char *icc_mem_addr_max = 0;
	u32 skip = 0;
	u32 unused_channel = 0;

	if (of_property_read_string(node, "ref", &ref_type)) 
	{
		icc_print_error("no ref\n");
		return ICC_ERR;
	}

	if (!strcmp(ref_type, "secs"))
	{
		/* No validated provider contract for secs in this candidate. */
		return ICC_ERR;
	}
	else if (!strcmp(ref_type, "sddr"))
	{
		if (icc_ddr_ready() != ICC_OK || (icc_validate_only && (icc_group_seen & 1)))
			return ICC_ERR;
        if (icc_validate_only) icc_group_seen |= 1;
		last_channel_addr = (unsigned long)ICC_SDDR_START_ADDR_ON_THIS_CORE;
		icc_mem_addr_max = ICC_SDDR_ADDR_MAX;
	}
	else if (!strcmp(ref_type, "sram"))
	{
		if (icc_sram_ready() != ICC_OK || (icc_validate_only && (icc_group_seen & 2)))
			return ICC_ERR;
        if (icc_validate_only) icc_group_seen |= 2;
		last_channel_addr = (unsigned long)ICC_SRAM_START_ADDR_ON_THIS_CORE;
		icc_mem_addr_max = ICC_SRAM_ADDR_MAX;
	}
	else
	{
		icc_print_error("invalid ref %s\n", ref_type);
		return ICC_ERR;
	}

	/* 有效的内存类型 */
	for_each_available_child_of_node(node, child_node)
	{
		if (!(of_property_read_u32_array(child_node, "unused", &unused_channel, 1)))
		{
			UNUSED(unused_channel);
			continue;
		}


        if (of_property_count_u32_elems(child_node, "cfg") != 7) { ret = ICC_INVALID_PARA; goto out; }
		ret = of_property_read_string(child_node, "ch_name", &init_info.name);
		ret |= of_property_read_u32_array(child_node, "cfg", (unsigned int*)(&dts_cfg), (unsigned int)(sizeof(struct channel_cfg) / sizeof(unsigned int)));
		if (ret)
		{
			icc_print_error("get args fail\n");
			goto out; /*lint !e801 */
		}

		if (of_property_read_u32_array(child_node, "skip", &skip, 1))
		{
			skip = 0;
		}
		else
		{
			skip = 1;
		}
		
		
		init_info.real_channel_id = dts_cfg.id;
		init_info.fifo_size = dts_cfg.size;
		init_info.mode = dts_cfg.mode;
		init_info.ipc_send_irq_id = dts_cfg.tx_ipc;
		init_info.ipc_recv_irq_id = dts_cfg.rx_ipc;
		init_info.func_size = dts_cfg.func_size;



        next_fifo = last_channel_addr;
        if (icc_fifo_pair(&next_fifo, (unsigned long)icc_mem_addr_max,
                          init_info.fifo_size, &second_fifo) != ICC_OK) {
            ret = ICC_INIT_ADDR_TOO_BIG;
            goto out;
        }
        init_info.recv_addr = (char *)(dts_cfg.rx_fifo_first == 1 ?
                                     last_channel_addr : second_fifo);
        init_info.send_addr = (char *)(dts_cfg.rx_fifo_first == 1 ?
                                     second_fifo : last_channel_addr);
        last_channel_addr = next_fifo;

		icc_print_notice("========== channel cfg start============\n");
		icc_print_notice("ch_name %s\n", init_info.name);
		icc_print_notice("id 0x%x size 0x%x mode 0x%x\n", init_info.real_channel_id, init_info.fifo_size, init_info.mode);
		icc_print_notice("tx_ipc %d rx_ipc %d\n", init_info.ipc_send_irq_id, init_info.ipc_recv_irq_id);
		icc_print_notice("func_size 0x%x\n", init_info.func_size);
		icc_print_notice("fifo_send addr 0x%x fifo_recv addr 0x%x\n", init_info.send_addr, init_info.recv_addr);
		icc_print_notice("skip %d\n", skip);
		icc_print_notice("========== channel cfg end============\n");

		if (1 == skip)  /* 只需要地址信息，此通道不初始化 */
		{
			continue ;
		}

		/* 初始化通道 */
		/* Reject invalid/duplicate slots before publishing any new object. */
		if (init_info.real_channel_id >= ICC_CHN_ID_MAX ||
		    g_icc_ctrl.channels[init_info.real_channel_id])
		{
			ret = ICC_INVALID_PARA;
			goto out;
		}
        if (init_info.mode != 0 && init_info.mode != 3) { ret = ICC_INVALID_PARA; goto out; }
        if (!init_info.func_size || init_info.func_size > ~0U / sizeof(struct icc_channel_vector) ||
            (init_info.fifo_size && init_info.fifo_size <= 32) || init_info.ipc_send_irq_id >= 32 || init_info.ipc_recv_irq_id >= 32 ||
            (init_info.mode == 3 && init_info.ipc_recv_irq_id != ICC_RECV_IPC_SHARED) ||
            dts_cfg.rx_fifo_first > 1 || (icc_validate_only && icc_seen[init_info.real_channel_id])) {
            ret = ICC_INVALID_PARA; goto out;
        }
        if (icc_validate_only) { icc_seen[init_info.real_channel_id] = true; ret = ICC_OK; continue; }
		channel = icc_channel_init(&init_info, &ret);
		if(NULL == channel)
		{
			ret = ICC_CHN_INIT_FAIL;
			goto out; /*lint !e801 */
		}

		g_icc_ctrl.channels[init_info.real_channel_id] = channel;
		icc_channel_order[icc_channel_count++] = init_info.real_channel_id;
	}
out:
	return ret;
}

/* 本核相关所有通道初始化 */
int icc_channels_init(void)
{
	int ret = 0;
	struct device_node *node = NULL;
	struct device_node temp_node = {0};
	struct device_node *child_node = &temp_node;

	node = of_find_compatible_node(NULL, NULL, ICC_CHANNEL_INIT_COMPITABLE);
	if (!node)  /* 找不到节点 */
	{
		icc_print_error("find node err\n");
		return ICC_ERR;
	}

	for_each_available_child_of_node(node, child_node)
	{
		ret = icc_channels_node_init(child_node);
		if (ret)
		{
			icc_print_error("chan setup err\n");
			return ICC_ERR;
		}
	}
	
	return ICC_OK;
}

/* Public callers may only observe the fully published permanent transport.
 * Channels never disappear after this acquire pairs with successful init. */
static bool icc_public_channel_ready(u32 channel_id)
{
 u32 id = GET_CHN_ID(channel_id);
 if (smp_load_acquire(&g_icc_ctrl.state) != ICC_INITIALIZED ||
     id >= ICC_CHN_ID_MAX || !g_icc_ctrl.channels[id])
  return false;
 return GET_FUNC_ID(channel_id) < g_icc_ctrl.channels[id]->func_size;
}

s32 icc_channel_empty(u32 channel_id)
{
	unsigned long flags = 0;
	u32 real_channel_id = GET_CHN_ID(channel_id);

	UNUSED(flags);
	if (icc_transport_gate(ICC_RECV_ERR)) return ICC_RECV_ERR;
	if (!icc_public_channel_ready(channel_id))
	{
		return ICC_INVALID_PARA;
	}

	if (!icc_ring_capacity(g_icc_ctrl.channels[real_channel_id]->fifo_recv)) return ICC_OK;
	spin_lock_irqsave(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
	/*fifo中消息是否为空*/
	if(fifo_read_space_get(g_icc_ctrl.channels[real_channel_id]->fifo_recv) >= sizeof(struct icc_channel_packet))
	{
		spin_unlock_irqrestore(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
		return ICC_ERR;
	}
	spin_unlock_irqrestore(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);

	return icc_transport_faulted() ? ICC_RECV_ERR : ICC_OK;
}

/* All channel pointers and debug statistics exist before any worker starts.
 * These helpers do not make the legacy provider's IRQ lifetime safe. */
static s32 icc_private_tasks_start(void)
{
	u32 i;
	struct icc_channel *channel;

	for (i = 0; i < icc_channel_count; i++) {
		channel = g_icc_ctrl.channels[icc_channel_order[i]];
		if (!channel || channel->mode.union_stru.task_shared ||
		    channel->mode.union_stru.no_task)
			continue;
		if (icc_thread_start(channel->name, ICC_TASK_PRIVATE_PRI,
				     icc_task_private_func, channel,
				     &channel->private_task_id) != ICC_OK)
			return ICC_CREATE_TASK_FAIL;
	}
	return ICC_OK;
}

/* Permanent single-attempt ownership. Connect during preparation, then
 * enable only after consumer attachment and ready publication. Never free
 * callback targets or stop live workers on a later activation failure. */
struct b535_icc_irq_claim {
 u32 level, arg;
 bool connected, enabled;
};
static struct b535_icc_irq_claim b535_icc_claims[32];
static u32 b535_icc_claim_count;
static s32 icc_irq_attach_owned(u32 level, u32 arg)
{
 struct b535_icc_irq_claim *claim;
 if (b535_icc_claim_count >= ARRAY_SIZE(b535_icc_claims)) return ICC_ERR;
 if (bsp_ipc_int_connect((IPC_INT_LEV_E)level,
     (voidfuncptr)icc_ipc_isr, arg) != ICC_OK) return ICC_ERR;
 claim = &b535_icc_claims[b535_icc_claim_count++];
 claim->level = level; claim->arg = arg; claim->connected = true;

 return ICC_OK;
}


static s32 icc_receive_irqs_activate(void)
{
	u32 i;
	int shared_notask_connected = 0;
	struct icc_channel *channel;

	for (i = 0; i < icc_channel_count; i++) {
		channel = g_icc_ctrl.channels[icc_channel_order[i]];
		if (!channel)
			continue;
		if (!channel->mode.union_stru.ipc_shared) {
			if (icc_irq_attach_owned(channel->ipc_recv_irq_id, channel->id) != ICC_OK)
				return ICC_REGISTER_INT_FAIL;
		} else if (channel->mode.union_stru.no_task && !shared_notask_connected) {
			if (icc_irq_attach_owned(channel->ipc_recv_irq_id, ICC_NOTASK_SHAREDIPC_IDX) != ICC_OK)
				return ICC_REGISTER_INT_FAIL;
			shared_notask_connected = 1;
		}
	}
	g_icc_ctrl.shared_recv_ipc_irq_id = ICC_RECV_IPC_SHARED;
	if (icc_irq_attach_owned(g_icc_ctrl.shared_recv_ipc_irq_id,
		ICC_SHAREDTASK_SHAREDIPC_IDX) != ICC_OK)
		return ICC_REGISTER_INT_FAIL;
	return ICC_OK;
}



static void icc_replay_worker(struct icc_channel *channel)
{
 if (channel->mode.union_stru.task_shared) {
  icc_wake_lock(&g_icc_ctrl.wake_lock);
  icc_event_signal(&g_icc_ctrl.shared_task_sem);
 } else {
  icc_event_signal(&channel->private_task_sem);
 }
}

s32 b535_icc_prepare(void)
{
	s32 ret;

	if (!b535_icc58_activation_allowed() || !b535_icc58_providers_ready())
		return ICC_ERR;


	/* No allocation, FIFO writes or workers until both real providers ready.
	 * Provider lifetime must cover permanent built-in ICC lifetime. */
	if (icc_ddr_ready() != ICC_OK || !b535_ipc_probe_ready())
		return ICC_ERR;
	if (atomic_xchg(&icc_init_attempted, 1))
		return ICC_ERR;
	(void)memset_s(&g_icc_ctrl, sizeof(struct icc_control), 0,
		       sizeof(struct icc_control));
	g_icc_ctrl.cpu_id = ICC_THIS_CPU;
	g_icc_ctrl.channel_size = ICC_CHN_ID_MAX;
	icc_shared_sem_init();
	icc_wake_lock_init(&g_icc_ctrl.wake_lock, WAKE_LOCK_SUSPEND, "icc_wake");

	/* Debug setup also uses the DDR ICC reservation. */
	if (icc_ddr_ready() != ICC_OK)
		return ICC_ERR;

	/* Prepare and publish every channel before readers can start. */
	icc_validate_only = 1; icc_group_seen = 0; memset(icc_seen, 0, sizeof(icc_seen));
	ret = icc_channels_init();
	icc_validate_only = 0;
	if (ret != ICC_OK) goto failed_retained;
	ret = icc_channels_init();
	if (ret != ICC_OK)
		goto failed_retained;
	ret = icc_debug_init(ICC_CHN_ID_MAX);
	if (ret != ICC_OK)
		goto failed_retained;

    ret = icc_receive_irqs_activate();
    if (ret != ICC_OK) goto failed_retained;
    smp_store_release(&icc_prepared, 1);
    icc_print_notice("b535-icc60: PREPARED; consumers may attach; dispatch gated\n");
    return ICC_OK;
failed_retained:
    icc_print_error("b535-icc60: prepare failed %d; retained; no retry\n", ret);
    return ret;
}

s32 b535_icc_activate(void)
{
    s32 ret;
    u32 claim_index;
    if (!smp_load_acquire(&icc_prepared) || !b535_mlog_ready() || atomic_xchg(&icc_activate_attempted, 1)) return ICC_ERR;
	ret = icc_private_tasks_start();
	if (ret != ICC_OK)
		goto failed_retained;
	if (icc_shared_task_init() != ICC_OK) {
		ret = ICC_CREATE_TASK_FAIL;
		goto failed_retained;
	}
	/* This notifier can traverse channels and signal workers immediately. */
	ret = icc_pm_init();
	if (ret != ICC_OK)
		goto failed_retained;
	WRITE_ONCE(icc_activated_at, jiffies);
	smp_store_release(&g_icc_ctrl.state, ICC_INITIALIZED);
    b535_ipc_dispatch_publish(1);
    for (claim_index = 0; claim_index < b535_icc_claim_count; claim_index++) {
        struct b535_icc_irq_claim *claim = &b535_icc_claims[claim_index];
        if (bsp_ipc_int_enable((IPC_INT_LEV_E)claim->level) != ICC_OK) {
            smp_store_release(&g_icc_ctrl.state, 0);
            ret = ICC_REGISTER_INT_FAIL; goto failed_retained;
        }
        claim->enabled = true;
    }
	{ u32 i; for (i = 0; i < icc_channel_count; i++)
		icc_replay_worker(g_icc_ctrl.channels[icc_channel_order[i]]); }
	icc_print_error("ok\n");
	return ICC_OK;

failed_retained:
 b535_ipc_dispatch_publish(0);
 for (claim_index = 0; claim_index < b535_icc_claim_count; claim_index++) {
  struct b535_icc_irq_claim *claim = &b535_icc_claims[claim_index];
  if (claim->enabled && bsp_ipc_int_disable((IPC_INT_LEV_E)claim->level) == ICC_OK)
   claim->enabled = false;
 }
 smp_store_release(&g_icc_ctrl.state, 0);
 icc_print_error("b535-icc60: activation failed %d; callbacks/IRQs/workers retained, no retry\n", ret);
 return ret;
}

s32 bsp_icc_event_register(u32 channel_id, read_cb_func read_cb,   void *read_context,
	                                            write_cb_func write_cb, void *write_context)
{
	struct icc_channel_vector *vector = NULL;
	unsigned long reg_flags;

	if ((!read_cb && !write_cb) || !(smp_load_acquire(&icc_prepared) &&
          GET_CHN_ID(channel_id) < ICC_CHN_ID_MAX && g_icc_ctrl.channels[GET_CHN_ID(channel_id)] &&
          GET_FUNC_ID(channel_id) < g_icc_ctrl.channels[GET_CHN_ID(channel_id)]->func_size))
	{
		icc_print_error("wrong para chan_id=0x%x\n", channel_id);
		return ICC_INVALID_PARA;
	}
	/*lint --e{409} */
	vector = &(g_icc_ctrl.channels[GET_CHN_ID(channel_id)]->vector[GET_FUNC_ID(channel_id)]);
	spin_lock_irqsave(&icc_registration_lock, reg_flags);
	if(vector->read_cb != NULL || vector->write_cb != NULL)
	{
		icc_print_error("%p reged\n", read_cb);
		spin_unlock_irqrestore(&icc_registration_lock, reg_flags);
		return ICC_REGISTER_CB_FAIL;
	}

	vector->read_context = read_context;
	vector->write_context = write_context;
	smp_store_release(&vector->write_cb, write_cb);
	smp_store_release(&vector->read_cb, read_cb);
	spin_unlock_irqrestore(&icc_registration_lock, reg_flags);
	
	if (smp_load_acquire(&g_icc_ctrl.state) == ICC_INITIALIZED)
		icc_replay_worker(g_icc_ctrl.channels[GET_CHN_ID(channel_id)]);

	return ICC_OK;
}

s32 bsp_icc_event_unregister(u32 channel_id)
{
 /* Permanent callback/context ownership: caller must retain both for boot. */
 return ICC_ERR;
}

s32 bsp_icc_send(u32 cpuid, u32 channel_id, u8* data, u32 data_len)
{
	if (icc_transport_gate(ICC_SEND_ERR)) return ICC_SEND_ERR;
	if (!icc_public_channel_ready(channel_id))
		return ICC_INVALID_PARA;
	if(((cpuid >= ICC_CPU_MAX) || (cpuid == ICC_THIS_CPU)) || (GET_CHN_ID(channel_id) >= ICC_CHN_ID_MAX) || (!g_icc_ctrl.channels[GET_CHN_ID(channel_id)])
	   || (GET_FUNC_ID(channel_id) >= g_icc_ctrl.channels[GET_CHN_ID(channel_id)]->func_size) ||
	   (data_len >= icc_ring_capacity(g_icc_ctrl.channels[GET_CHN_ID(channel_id)]->fifo_send) ||
            sizeof(struct icc_channel_packet) >= icc_ring_capacity(g_icc_ctrl.channels[GET_CHN_ID(channel_id)]->fifo_send) - data_len) )
	{
		icc_print_error("para err,cpuid=0x%x, chan_id=0x%x, data=%p, data_len=0x%x\n", cpuid, channel_id, data, data_len);
		return ICC_INVALID_PARA;
	}

	if (1 == (icc_ccore_is_reseting(cpuid)))
	{
	    return BSP_ERR_ICC_CCORE_RESETTING;
	}

	return data_send(cpuid, channel_id, data,data_len);
}

s32 bsp_icc_read(u32 channel_id, u8 *buf, u32 buf_len)
{
	u32 read_len = 0;
	s32 ret = ICC_OK;/*lint !e14 */
	unsigned long flags = 0;
	u32 real_channel_id = GET_CHN_ID(channel_id);

	UNUSED(flags);
	if (icc_transport_gate(ICC_RECV_ERR)) return ICC_RECV_ERR;
	if ((!buf) || !icc_public_channel_ready(channel_id))
	{
		ret = ICC_INVALID_PARA;
		goto out; /*lint !e801 */
	}

 spin_lock_irqsave(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
 if (!icc_receive_ready_locked(g_icc_ctrl.channels[real_channel_id])) {
  spin_unlock_irqrestore(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
  return icc_transport_faulted() ? ICC_RECV_ERR : 0;
 }
	/*fifo中消息不完整*/
	if(fifo_read_space_get(g_icc_ctrl.channels[real_channel_id]->fifo_recv) >= sizeof(struct icc_channel_packet))
	{
		read_len = fifo_get_with_header(g_icc_ctrl.channels[real_channel_id]->fifo_recv, buf, buf_len);
		if (icc_transport_faulted()) {
			ret = ICC_RECV_ERR;
			spin_unlock_irqrestore(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
			goto out;
		}
		icc_debug_in_read_cb(channel_id, buf, buf_len, g_icc_ctrl.channels[real_channel_id]->fifo_recv->read, g_icc_ctrl.channels[real_channel_id]->fifo_recv->write);
		if((u32)ICC_ERR == read_len)
		{
			ret = ICC_INVALID_PARA;
			spin_unlock_irqrestore(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
			goto out; /*lint !e801 */
		}
	}
	spin_unlock_irqrestore(&(g_icc_ctrl.channels[real_channel_id]->read_lock), flags);
	ret = icc_transport_faulted() ? ICC_RECV_ERR : (s32)read_len;

	return ret;

out:
	icc_print_error("errno=0x%x,buffer=%p,len%d,read_len%d\n", ret, buf, buf_len, read_len);

	return ret;
}

EXPORT_SYMBOL(bsp_icc_read);            /*lint !e19 */
EXPORT_SYMBOL(bsp_icc_send);            /*lint !e19 */
EXPORT_SYMBOL(bsp_icc_event_register);  /*lint !e19 */
EXPORT_SYMBOL(bsp_icc_event_unregister);/*lint !e19 */
/* OFFLINE ONLY: no automatic activation registration. */
s32 bsp_icc_init(void) { return ICC_ERR; }
s32 (*const b535_offline_icc_entry)(void) = bsp_icc_init;            /*lint !e19 !e132 !e578*/


int b535_icc_prepared_status(void) { return smp_load_acquire(&icc_prepared); }
int b535_icc_active_status(void) { return smp_load_acquire(&g_icc_ctrl.state) == ICC_INITIALIZED; }
