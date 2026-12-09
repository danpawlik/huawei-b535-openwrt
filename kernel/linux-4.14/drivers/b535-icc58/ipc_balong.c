#include "integration.h"
#include <linux/ioport.h>
#include <linux/math64.h>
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
/*lint --e{537,607,701,713,718,732,746}*/
#include <linux/hwspinlock.h>
#include <linux/interrupt.h>
#include <linux/errno.h>
#include <linux/mutex.h>

/* Published providers have permanent built-in lifetime; unload is unsupported. */
#ifdef MODULE
#error "B535 IPC requires built-in lifetime; module teardown is not implemented"
#endif
#include <linux/printk.h>
#include <linux/platform_device.h>
#include <linux/syscore_ops.h>
#include <soc_interrupts_app.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>

#define DRIVER_NAME "v7r2_ipc_device"

#include <osl_bio.h>
#include <osl_types.h>
#include <osl_module.h>
#include <soc_clk.h>
#include <bsp_memmap.h>
#include <bsp_trace.h>
#include <bsp_ipc.h>
#include <bsp_slice.h>
#include <bsp_reset.h>
#include "ipc_balong.h"
#include <bsp_pm_om.h>


/*lint --e{129, 63, 64, 409, 49, 52, 502} */
/* Monotonic successful-probe publication for permanent built-in ownership.
 * Driver registration success is NOT probe success. No safe live remove. */
static int b535_probe_complete;
static int b535_dispatch_ready;
void b535_ipc_dispatch_publish(int ready);
int b535_ipc_probe_ready(void)
{
 return smp_load_acquire(&b535_probe_complete);
}

static struct ipc_control		ipc_ctrl = {0};
/* Serial, permanent lifecycle owner; no IRQ starts before dispatch is ready. */
static bool b535_linux_irqs_started;
void b535_ipc_dispatch_publish(int ready)
{
 if (!ready && b535_linux_irqs_started) {
  disable_irq_nosync(ipc_ctrl.irq_int_no);
  disable_irq_nosync(ipc_ctrl.irq_sem_no);
  b535_linux_irqs_started = false;
 }
 smp_store_release(&b535_dispatch_ready, ready);
 if (ready && !b535_linux_irqs_started) {
  b535_linux_irqs_started = true;
  enable_irq(ipc_ctrl.irq_int_no);
  enable_irq(ipc_ctrl.irq_sem_no);
 }
}

/* Protected by ipc_ctrl.lock. Keep a slot reserved while old IRQ readers join. */
static bool b535_ipc_retiring[INTSRC_NUM];

static struct ipc_debug_s		ipc_debug = {0};
#define IPC_CHECK_PARA(para,max) \
    do {\
        if (para >= max)\
        {\
            bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"[%s]Wrong para , line:%d,para = %d\n",__FUNCTION__, __LINE__,para); \
            return MDRV_ERROR; \
        } \
    } while (0)

static u32 ipc_ccore_int_reset_flag=0;
static u8 modem_reset_flag = 0;
static u32 ipc_resume_int_stat = 0;
static phys_addr_t ipc_base_addr_phy = 0;
/*lint -save -e550*/
static s32 bsp_ipc_int_enable_noirq (IPC_INT_LEV_E ulLvl)
{
    u32 u32IntMask = 0;
    IPC_CHECK_PARA(ulLvl,INTSRC_NUM);
    if (b535_ipc_retiring[ulLvl]) return -EBUSY;
    if (!ipc_ctrl.ipc_int_table[ulLvl].routine) return -ENOENT;
    /*写中断屏蔽寄存器*/
    u32IntMask = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));
    u32IntMask |= (u32)1 << ulLvl;/* [false alarm]:误报 */
    writel(u32IntMask,(volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));    
    return MDRV_OK;
}

s32 bsp_ipc_int_enable (IPC_INT_LEV_E ulLvl)
{
    unsigned long flags=0;
    s32 ret = 0;
    if ((unsigned int)ulLvl >= INTSRC_NUM) return -EINVAL;
    if (!b535_ipc_probe_ready()) return -ENODEV;
    /*写中断屏蔽寄存器*/
    spin_lock_irqsave(&ipc_ctrl.lock,flags);
    ret = bsp_ipc_int_enable_noirq(ulLvl);
    spin_unlock_irqrestore(&ipc_ctrl.lock,flags);
    return ret;
}

static s32 bsp_ipc_int_disable_noirq(IPC_INT_LEV_E ulLvl)
{
	u32 u32IntMask = 0;
	IPC_CHECK_PARA(ulLvl,INTSRC_NUM);
	/*写中断屏蔽寄存器*/
	u32IntMask = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));
    u32IntMask = u32IntMask & (~((u32)1 << ulLvl));/* [false alarm]:误报 */
	writel(u32IntMask,(volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));
	return MDRV_OK;
}

s32 bsp_ipc_int_disable(IPC_INT_LEV_E ulLvl)
{
	unsigned long flags=0;
	s32 ret = 0;
	if ((unsigned int)ulLvl >= INTSRC_NUM) return -EINVAL;
    if (!b535_ipc_probe_ready()) return -ENODEV;
	/*写中断屏蔽寄存器*/
	spin_lock_irqsave(&ipc_ctrl.lock,flags);
	ret = bsp_ipc_int_disable_noirq(ulLvl);
	spin_unlock_irqrestore(&ipc_ctrl.lock,flags);
	return ret;
}

s32 bsp_ipc_int_connect(IPC_INT_LEV_E ulLvl, voidfuncptr routine, u32 parameter)
{
 unsigned long flags;
 s32 ret = MDRV_OK;
 if ((unsigned int)ulLvl >= INTSRC_NUM || !routine) return -EINVAL;
 if (!b535_ipc_probe_ready()) return -ENODEV;
 spin_lock_irqsave(&ipc_ctrl.lock, flags);
 if (b535_ipc_retiring[ulLvl] || ipc_ctrl.ipc_int_table[ulLvl].routine)
  ret = -EBUSY;
 else {
  /* Permanent first owner: mask delivery but retain pending status/FIFO.
   * Activation replays every worker after attaching the real consumers. */
  bsp_ipc_int_disable_noirq(ulLvl);

  ipc_ctrl.ipc_int_table[ulLvl].arg = parameter;
  ipc_ctrl.ipc_int_table[ulLvl].routine = routine;
 }
 spin_unlock_irqrestore(&ipc_ctrl.lock, flags);
 return ret;
}

/* Process-context teardown only. The matching callback identity owns its slot.
 * Do not join our own IRQ or publish a replacement before old readers finish.
 */
s32 bsp_ipc_int_disconnect(IPC_INT_LEV_E ulLvl, voidfuncptr routine, u32 parameter)
{
 unsigned long flags;
 if ((unsigned int)ulLvl >= INTSRC_NUM || !routine) return -EINVAL;
 if (!b535_ipc_probe_ready()) return -ENODEV;
 if (in_interrupt() || irqs_disabled() || in_atomic()) return -EWOULDBLOCK;
 spin_lock_irqsave(&ipc_ctrl.lock, flags);
 if (b535_ipc_retiring[ulLvl] ||
     ipc_ctrl.ipc_int_table[ulLvl].routine != routine ||
     ipc_ctrl.ipc_int_table[ulLvl].arg != parameter) {
  spin_unlock_irqrestore(&ipc_ctrl.lock, flags);
  return -ENOENT;
 }
 b535_ipc_retiring[ulLvl] = true;
 ipc_ccore_int_reset_flag &= ~((u32)1 << ulLvl);
 bsp_ipc_int_disable_noirq(ulLvl);
 ipc_ctrl.ipc_int_table[ulLvl].routine = NULL;
 spin_unlock_irqrestore(&ipc_ctrl.lock, flags);
 synchronize_irq(ipc_ctrl.irq_int_no);
 spin_lock_irqsave(&ipc_ctrl.lock, flags);
 /* Flush pending work only after all old handler snapshots have joined. */
 writel((u32)1 << ulLvl, ipc_ctrl.ipc_base +
        BSP_IPC_CPU_INT_CLR(ipc_ctrl.core_num));
 readl(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_STAT(ipc_ctrl.core_num));
 ipc_ctrl.ipc_int_table[ulLvl].arg = 0;
 b535_ipc_retiring[ulLvl] = false;
 spin_unlock_irqrestore(&ipc_ctrl.lock, flags);
 return MDRV_OK;
}

void bsp_ipc_int_mask_status_dump(void)
{
	u32 u32IntStat1=readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));
	u32 u32IntStat2=readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_STAT(ipc_ctrl.core_num)));
	bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"bsp_ipc_int_mask = 0x%x\n",u32IntStat1);
	bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"bsp_ipc_int_stat = 0x%x\n",u32IntStat2);
}

OSL_IRQ_FUNC(irqreturn_t,ipc_int_handler,irq,dev_id)
{
	u32 i = 0;
	u32 u32IntStat = 0,begin = 0,end = 0;
	u32 u32Date = 0x1;
	u32 u32BitValue = 0;
	unsigned long callback_flags;
	struct ipc_entry callbacks[INTSRC_NUM];
	if (!b535_ipc_probe_ready() || !smp_load_acquire(&b535_dispatch_ready)) return IRQ_NONE;
	/* One locked epoch for status, mask and every callback pair. A handler
	 * delayed on an earlier channel must never pick up a later registration. */
	spin_lock_irqsave(&ipc_ctrl.lock, callback_flags);
	u32IntStat = readl(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_STAT(ipc_ctrl.core_num));
	writel(u32IntStat, ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_CLR(ipc_ctrl.core_num));
	u32IntStat &= readl(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num));
	memcpy(callbacks, ipc_ctrl.ipc_int_table, sizeof(callbacks));
	spin_unlock_irqrestore(&ipc_ctrl.lock, callback_flags);
	/* 遍历32个中断 */
	for (i = 0; i < INTSRC_NUM; i++)
	{
		if(0!=i)
		{
			u32Date <<= 1;   
		} 
		u32BitValue = u32IntStat & u32Date;
		/* 如果有中断 ,则调用对应中断处理函数 */
		if (0 != u32BitValue)
		{  
			/*调用注册的中断处理函数*/
			if (callbacks[i].routine)
			{
				begin = bsp_get_slice_value();
				ipc_ctrl.last_int_cb_addr = (unsigned long)callbacks[i].routine;
				callbacks[i].routine(callbacks[i].arg);
				end = bsp_get_slice_value();
				ipc_debug.u32IntTimeDelta[i] = get_timer_slice_delta(begin,end);
			}
			else
			{
				bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"BSP_DRV_IpcIntHandler:No IntConnect,MDRV_ERROR!.int num =%d\n",i);
			}
			ipc_debug.u32IntHandleTimes[i]++;
		}
	}
	return IRQ_HANDLED;
}


s32 bsp_ipc_int_send(IPC_INT_CORE_E enDstCore, IPC_INT_LEV_E ulLvl)
{
	unsigned long flags = 0;
	if (!b535_ipc_probe_ready()) return -ENODEV;
	IPC_CHECK_PARA(ulLvl,INTSRC_NUM);
	IPC_CHECK_PARA(enDstCore,IPC_CORE_BUTTOM);

 	if(modem_reset_flag && (IPC_INT_LEV_E)IPC_CCPU_INT_SRC_ACPU_RESET != ulLvl) /* 核间信息不可以交互 */
	{
		return IPC_ERR_MODEM_RESETING;
	}
	/*写原始中断寄存器,产生中断*/
	spin_lock_irqsave(&ipc_ctrl.lock,flags);
	writel((u32)1 << ulLvl,(volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_RAW_INT(enDstCore)));
	
	spin_unlock_irqrestore(&ipc_ctrl.lock,flags);
	ipc_debug.u32RecvIntCore = enDstCore;
	ipc_debug.u32IntSendTimes[enDstCore][ulLvl]++;
	return MDRV_OK;
}

static void ipc_sem_irq_enable(u32 signal, bool enable)
{
	void __iomem *reg = ipc_ctrl.ipc_base + BSP_IPC_SEM_INT_MASK(ipc_ctrl.core_num);
	unsigned long flags;
	u32 mask;

	spin_lock_irqsave(&ipc_ctrl.lock, flags);
	mask = readl(reg);
	if (enable)
		mask |= BIT(signal);
	else
		mask &= ~BIT(signal);
	writel(mask, reg);
	spin_unlock_irqrestore(&ipc_ctrl.lock, flags);
}

 s32 bsp_ipc_sem_create(u32 u32SignalNum)
 {
	 IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);
	 if(true != ipc_ctrl.sem_exist[u32SignalNum])/*避免同一个信号量在没有删除的情况下创建多次*/
	 {
	 	osl_sem_init(SEM_EMPTY,&(ipc_ctrl.sem_ipc_task[u32SignalNum]));
		ipc_ctrl.sem_exist[u32SignalNum] = true;
	 	return MDRV_OK;
	 }
	 else
	 {
	 	return MDRV_OK;
	 }
	
 }
 
 s32 bsp_ipc_sem_delete(u32 u32SignalNum)
 {
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);
	if(false == ipc_ctrl.sem_exist[u32SignalNum] )
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"semphore not exists,may be deleted already.\n");
		return MDRV_ERROR;
	}
	else
	{
		if (osl_sema_delete(&(ipc_ctrl.sem_ipc_task[u32SignalNum])))
		{
			bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"Delete semphore failed.\n");
			return MDRV_ERROR;
		}
		ipc_ctrl.sem_exist[u32SignalNum] = false;
		return MDRV_OK;
	}
 }

 int bsp_ipc_sem_take(u32 u32SignalNum, int s32timeout)
 {
	u32 ret;
	/*参数检查*/
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);  
	 /*将申请的信号量对应的释放中断清零*/
	writel((u32)1<<u32SignalNum, (volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_SEM_INT_CLR(ipc_ctrl.core_num)));
	ret =  readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SignalNum)));
	if(0 == ret)
	{
		ipc_sem_irq_enable(u32SignalNum, false);
		ipc_debug.u32SemTakeTimes[u32SignalNum]++;
		ipc_debug.u32SemId = u32SignalNum;
		return MDRV_OK;
	}
	else
	{
		if(false == ipc_ctrl.sem_exist[u32SignalNum])
		{
			bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"need call ipc_sem_create to create this sem before call ipc_sem_take!\n");
			return MDRV_ERROR;
		}
		if(0 != s32timeout)
		{
			/*使能信号量释放中断*/
			ipc_sem_irq_enable(u32SignalNum, true);
			 if (MDRV_OK != osl_sem_downtimeout(&(ipc_ctrl.sem_ipc_task[u32SignalNum]), s32timeout))  
			{
				ipc_sem_irq_enable(u32SignalNum, false);
				bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"semTake timeout!\n");
				ipc_debug.u32SemTakeFailTimes[u32SignalNum]++;
				return MDRV_ERROR;
			}
			 else
			 {
				ipc_sem_irq_enable(u32SignalNum, false);
				ipc_debug.u32SemTakeTimes[u32SignalNum]++;
				ipc_debug.u32SemId = u32SignalNum;
				return MDRV_OK;
			 }
		}
		else
		{
			return MDRV_ERROR;
		}
	}
	
}
 
s32 bsp_ipc_sem_give(u32 u32SignalNum)
{
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);
	ipc_debug.u32SemGiveTimes[u32SignalNum]++;
	/*向信号量请求寄存器写0*/
	writel(0,(volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SignalNum)));
	return MDRV_OK;
 }
 static s32 ffSLsb(s32 args)
 {
	 int num = 0; /*lint !e34 */
	 s32 s32ImpVal = args;
	 if(0 == args)
	 {
	 	return 0;
	}
	 for(;;)
	 {
		 num++;
		 if (0x1 == (s32ImpVal & 0x1))
		 {
			 break;
		 }
		 s32ImpVal = (s32)((u32)s32ImpVal >> 1);
	 }
	 return num;
 }

 /*****************************************************************************
 * 函 数 名      : ipc_sem_int_handler
 *
 * 功能描述  : 信号量释放中断处理函数
 *
 * 输入参数  : 无  
 * 输出参数  : 无
 *
 * 返 回 值      : 无
 *
 * 修改记录  :  2013年1月9日 lixiaojie 
 *****************************************************************************/
OSL_IRQ_FUNC(irqreturn_t,ipc_sem_int_handler,irq,dev_id)
{
	u32 u32IntStat = 0,u32HsCtrl=0,u32SNum=0, i = 32;
	if (!b535_ipc_probe_ready() || !smp_load_acquire(&b535_dispatch_ready)) return IRQ_NONE;
	u32IntStat = readl((const volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_SEM_INT_STAT(ipc_ctrl.core_num)));
	u32SNum = ffSLsb(u32IntStat);
	if( u32SNum != 0)
	{
		do
		{
			 /*如果有信号量释放中断，清除该中断*/
			writel((u32)1<<--u32SNum, (volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_SEM_INT_CLR(ipc_ctrl.core_num)));
			u32HsCtrl = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SNum)));
			if (0 == u32HsCtrl)
			{
				osl_sem_up(&(ipc_ctrl.sem_ipc_task[u32SNum]));
			}
			else
			{
				ipc_debug.u32SemTakeFailTimes[u32SNum]++;
			}
			u32IntStat = readl((const volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_SEM_INT_STAT(ipc_ctrl.core_num)));
			u32SNum = ffSLsb(u32IntStat);
			i--;
		}while((u32SNum != 0) && (i  > 0));
	}
	else
	{
		return  IRQ_NONE;
	}
	return  IRQ_HANDLED;
}

s32 bsp_ipc_spin_lock(u32 u32SignalNum)
{
	u32 u32HsCtrl = 0;
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);
	for(;;)
	{
		u32HsCtrl = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SignalNum)));
		if (0 == u32HsCtrl)
		{
			ipc_debug.u32SemTakeTimes[u32SignalNum]++;
			ipc_debug.u32SemId = u32SignalNum;
			break;
		}
	}
	return MDRV_OK;
}

s32 bsp_ipc_spin_lock_timeout(u32 u32SignalNum, u32 TimeoutMs)
{
	u32 u32HsCtrl = 0;
	u32 previous, now, frequency;
	u64 elapsed = 0, timeout_ticks;
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);

	previous = bsp_get_slice_value();
	frequency = bsp_get_slice_freq();
	timeout_ticks = div_u64((u64)TimeoutMs * frequency, 1000);

	/* coverity[no_escape] */
	for(;;)
	{
		u32HsCtrl = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SignalNum)));
		if (0 == u32HsCtrl)
		{
			ipc_debug.u32SemTakeTimes[u32SignalNum]++;
			ipc_debug.u32SemId = u32SignalNum;
			break;
		}

		now = bsp_get_slice_value();
		/* The counter advances modulo 2^32. A wait can span multiple wraps. */
		elapsed += (u32)(now - previous);
		previous = now;
		if (!frequency || elapsed > timeout_ticks)
		{
			ipc_debug.u32SemCore = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_STAT(ipc_ctrl.core_num, u32SignalNum)));
			return MDRV_ERROR;
		}
	}
	return MDRV_OK;
}

s32 bsp_ipc_spin_lock_timeout_irqsave(unsigned int u32SignalNum, unsigned int TimeoutMs, unsigned long *flags)
{
	int ret = MDRV_OK;

	local_irq_save(*flags);
	ret = bsp_ipc_spin_lock_timeout(u32SignalNum, TimeoutMs);
	if(ret == MDRV_ERROR) {
		local_irq_restore(*flags);
		return ret;
	}
	return ret;
}

s32 bsp_ipc_spin_trylock(u32 u32SignalNum)
{
	u32 u32HsCtrl = 0;
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);
	u32HsCtrl = readl(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SignalNum));
	if (0 == u32HsCtrl)
	{
		ipc_debug.u32SemTakeTimes[u32SignalNum]++;
		ipc_debug.u32SemId = u32SignalNum;
		return MDRV_OK;
	}
	else
		return MDRV_ERROR;
}


s32 bsp_ipc_spin_unlock (u32 u32SignalNum)
{
	IPC_CHECK_PARA(u32SignalNum,IPC_SEM_BUTTOM);
	writel(0,(volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(ipc_ctrl.core_num, u32SignalNum)));
	ipc_debug.u32SemGiveTimes[u32SignalNum]++;
	return MDRV_OK;
}
extern void run_icc_pm_debug_callback(void);
extern void icc_wakeup_flag_set(void);
static void get_ipc_int_stat(void)
{
	u32 temp=0x1;
	pr_info("%s +\n", __func__);
	ipc_resume_int_stat=readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_STAT(ipc_ctrl.core_num)));
	if(ipc_resume_int_stat)
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"[C SR]ipc_resume_int_stat = 0x%x\n",ipc_resume_int_stat);
		if(ipc_resume_int_stat&(temp<<IPC_ACPU_INT_SRC_CCPU_ICC)){
			icc_wakeup_flag_set();
			run_icc_pm_debug_callback();
		}
		else if (ipc_resume_int_stat&(temp<<IPC_ACPU_INT_SRC_CCPU_PM_OM))
		{
			/* Wake/sleep notifiers above stay. Vendor PM OM stat is not called. */
			pr_info("ipc: PM OM wakeup stat excluded, resume_int_stat=0x%x\n", ipc_resume_int_stat);
		}
	}
	pr_info("%s -\n", __func__);
	return ;
}
static struct syscore_ops ipc_dpm_ops = {
	.resume = get_ipc_int_stat,
	};
phys_addr_t bsp_get_ipc_base_addr(void)
{
	return ipc_base_addr_phy;
}

static void ipc_free_sem_taked(u32 core_id)
{
    u32 i = 0;
    u32 ret = 0;

    for(i = 0; i < 32; i++)
    {
        /*判断资源锁占用，如果占用，则释放*/
        ret = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_STAT(core_id, i)));
        if (ret == ((1 << 3) | core_id))
        {
            writel(0, (volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_CTRL(core_id, i)));
        }
    }
}

static int ipc_msg_init(void)
{
    return BSP_OK;
}

static s32 b535_ipc_probe_once(struct platform_device *dev)
{
	s32 ret = 0,i = 0; /*lint !e34 */
	u32 array_size=0;
	void *p_iomap_ret = NULL;
	struct device_node *node = NULL;
	int len = 0;
	int na = 0;
	int ns = 0;
	const __be32 *prop = NULL;
	phys_addr_t ipc_phy_base = 0;
	struct resource resource;
	bool claimed = false;
	if (!b535_icc58_activation_allowed() || !b535_icc58_providers_ready())
		return -EOPNOTSUPP;
	if (BSP_ERROR == ipc_msg_init())
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC, "ipc msg init fail\n");
		return BSP_ERROR;
	}

	node = of_find_compatible_node(NULL, NULL, "hisilicon,ipc_balong_app");
	if (!node)
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC, "ipc of find fail\n");
		return MDRV_ERROR;
	}

	na = of_n_addr_cells(node);
	ns = of_n_size_cells(node);

	prop = of_get_property(node, "reg", &len);
	if (!prop || len < (na + ns) * sizeof(*prop))
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC, "ipc of_get_property reg fail\n");
		goto err_put_node;
	}

	if (of_address_to_resource(node, 0, &resource))
  goto err_put_node;
 ipc_phy_base = resource.start;
 if (!request_mem_region(resource.start, resource_size(&resource), "b535-ipc58"))
  goto err_put_node;
 claimed = true;

	ipc_ctrl.core_num = IPC_CORE_ACORE;

	/* 内存映射，获得基址 */
	p_iomap_ret = of_iomap(node, 0);
	if (NULL == p_iomap_ret)
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC, "acore ipc iomap fail\n");
		goto err_put_node;
	}

	ipc_base_addr_phy = ipc_phy_base;
	
	for(i = 0;i< INTSRC_NUM;i++ )
	{
		ipc_ctrl.sem_exist[i] = false;
		osl_sem_init(SEM_EMPTY, &ipc_ctrl.sem_ipc_task[i]);
	}
	array_size = sizeof(struct ipc_entry)*INTSRC_NUM;
	/* coverity[secure_coding] */
	memset((void*)(ipc_ctrl.ipc_int_table),0x0,array_size);
	ipc_ctrl.ipc_base = p_iomap_ret;

	spin_lock_init(&ipc_ctrl.lock);

	/* 获取中断号 */
	/* IRQ-domain mappings are borrowed; only requested actions are ours. */
	ipc_ctrl.irq_int_no = irq_of_parse_and_map(node, 0);
	if (!ipc_ctrl.irq_int_no)
		goto err_unmap;
	ret = request_irq(ipc_ctrl.irq_int_no, ipc_int_handler, IRQF_NO_SUSPEND | IRQF_NO_AUTOEN, "ipc_irq",(void*) NULL);
	if (ret )
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"ipc int handler error,init failed\n");
		goto err_unmap;
	}

	ipc_ctrl.irq_sem_no = irq_of_parse_and_map(node, 1);
	if (!ipc_ctrl.irq_sem_no)
		goto err_free_int;
	ret = request_irq(ipc_ctrl.irq_sem_no, ipc_sem_int_handler, IRQF_NO_SUSPEND | IRQF_NO_AUTOEN, "ipc_sem",(void*) NULL);
	if (ret )
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"ipc sem handler error,init failed\n");
		goto err_free_int;
	}

	/* Both exclusive IRQ actions and MMIO reservation now belong to us.
  * Until release-publication handlers return IRQ_NONE without any MMIO.
  * No hardware register has been changed on either request_irq failure.
  */
	writel(0x0,(volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));
	writel(0x0,(volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_SEM_INT_MASK(ipc_ctrl.core_num)));
 /* No fallible work follows publication to syscore callbacks. */
	register_syscore_ops(&ipc_dpm_ops);
	smp_store_release(&b535_probe_complete, 1);
	bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"ipc probe success\n");
	of_node_put(node);
	return MDRV_OK;    /*lint !e438*/

err_free_int:
	/* free_irq joins the installed handler before MMIO is unmapped. */
	free_irq(ipc_ctrl.irq_int_no, NULL);
err_unmap:
	iounmap(p_iomap_ret);
	ipc_ctrl.ipc_base = NULL;
	ipc_ctrl.irq_int_no = 0;
	ipc_ctrl.irq_sem_no = 0;
	ipc_base_addr_phy = 0;
err_put_node:
	if (claimed) release_mem_region(resource.start, resource_size(&resource));
	of_node_put(node);
	return MDRV_ERROR;
}
/* Serialize probes of this singleton before any global initialization. Once
 * published, neither callback targets nor the IRQ/MMIO provider may be reset. */
static DEFINE_MUTEX(b535_ipc_probe_lock);
static bool b535_ipc_probe_attempted;
static s32 bsp_ipc_probe(struct platform_device *dev)
{
 s32 ret;
 mutex_lock(&b535_ipc_probe_lock);
 if (b535_ipc_probe_attempted)
  ret = -EBUSY;
 else {
  b535_ipc_probe_attempted = true;
  ret = b535_ipc_probe_once(dev);
 }
 mutex_unlock(&b535_ipc_probe_lock);
 return ret;
}
/*lint -restore +e550*/
void ipc_modem_reset_cb(DRV_RESET_CB_MOMENT_E stage, int userdata)
{
	unsigned long flags=0;
	if (!b535_ipc_probe_ready()) return;
	spin_lock_irqsave(&ipc_ctrl.lock,flags);
	if (MDRV_RESET_CB_BEFORE == stage)
	{
        ipc_free_sem_taked((u32)IPC_CORE_CCORE);
		modem_reset_flag = 1;
	}
	if (MDRV_RESET_RESETTING == stage)
	{
		modem_reset_flag = 0;
	}
	spin_unlock_irqrestore(&ipc_ctrl.lock,flags);
	return;
}
void disable_ipc_irq(void)
{
     if (!b535_ipc_probe_ready()) return;
     disable_irq(ipc_ctrl.irq_int_no);
     disable_irq(ipc_ctrl.irq_sem_no);
     return ;
}
void enable_ipc_irq(void)
{
     if (!b535_ipc_probe_ready()) return;
     enable_irq(ipc_ctrl.irq_int_no);
     enable_irq(ipc_ctrl.irq_sem_no);
     return ;
}
void ccore_ipc_disable(void)
{
	unsigned long flag = 0;
	if (!b535_ipc_probe_ready()) return;
	spin_lock_irqsave(&ipc_ctrl.lock,flag);
	ipc_ccore_int_reset_flag = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));

    writel(0x0,(volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));  
	
	/*单独复位的特殊处理，不屏蔽*/
	(void)bsp_ipc_int_enable_noirq(IPC_ACPU_INT_SRC_CCPU_RESET_IDLE);
	(void)bsp_ipc_int_enable_noirq(IPC_ACPU_INT_SRC_CCPU_RESET_SUCC);

	spin_unlock_irqrestore(&ipc_ctrl.lock ,flag);
}
void ccore_ipc_enable(void)
{
	unsigned long flag = 0;
	if (!b535_ipc_probe_ready()) return;
	spin_lock_irqsave(&ipc_ctrl.lock,flag);
    writel(ipc_ccore_int_reset_flag,(volatile void *)(ipc_ctrl.ipc_base+BSP_IPC_CPU_INT_MASK(ipc_ctrl.core_num)));    
	spin_unlock_irqrestore(&ipc_ctrl.lock,flag);
}


static void ipc_dpm_complete(struct device *dev)
{
	if(ipc_resume_int_stat)
	{
		/* Vendor bsp_pm_log / pm_om_wakeup_log are not called. The counter remains. */
		pr_info("ipc: PM OM resume log excluded, resume_int_stat=0x%x\n", ipc_resume_int_stat);
	}

    return ;
}

static s32 ipc_suspend_noirq(struct device *dev)
{
	u32 i = 0,ret = 0;
	pr_info("%s +\n", __func__);
	for(i=0;i<32;i++)
	{
		ret = readl((const volatile void *)(ipc_ctrl.ipc_base + BSP_IPC_HS_STAT(ipc_ctrl.core_num,i)));
		if(ret==0x8)
		{
			bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"signum id = %d is occupied\n",i);
			pr_info("%s -\n", __func__);
			return MDRV_ERROR;
		}
	}
	pr_info("%s -\n", __func__);
	return MDRV_OK;
}
static const struct dev_pm_ops balong_ipc_pm_ops ={
	.suspend_noirq = ipc_suspend_noirq,
	.complete = ipc_dpm_complete,
};

#define BALONG_DEV_PM_OPS (&balong_ipc_pm_ops)


static struct platform_driver balong_ipc_driver = {
	.probe = bsp_ipc_probe,
	.driver = {
		.name = DRIVER_NAME,
		.suppress_bind_attrs = true,
		.owner  = THIS_MODULE,
		.pm     = BALONG_DEV_PM_OPS,
	},
};

static struct platform_device balong_ipc_device =
{
    .name = DRIVER_NAME,
    .id       = -1,
    .num_resources = 0,
};
int b535_ipc_prepare(void)
{
	s32 ret = 0;

	if (!b535_icc58_activation_allowed() || !b535_icc58_providers_ready())
		return -EOPNOTSUPP;

	ret = platform_device_register(&balong_ipc_device);
	if(ret)
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"Platform ipc device register is failed!\n");
        	return ret;
	}
	ret = platform_driver_register(&balong_ipc_driver);
	if (ret)
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"Platform ipc deriver register is failed!\n");
		platform_device_unregister(&balong_ipc_device);
		return ret;
	}
	return ret;
}
void bsp_ipc_debug_show(void)
{
	u32 i = 0;
	bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"\ncurrent sem ID       : \t%d\n", ipc_debug.u32SemId);
	bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"\ncurrent sem core     : \t%d\n", ipc_debug.u32SemCore);
	bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"current recv int coreid: \t%d\n", ipc_debug.u32RecvIntCore);
	for(i = 0; i < INTSRC_NUM; i++)
	{
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"sem%2d take count      : \t%d\n", i,ipc_debug.u32SemTakeTimes[i]);
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"sem%2d give count      : \t%d\n", i,ipc_debug.u32SemGiveTimes[i]);
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"int%2d recv count      : \t%d\n",i, ipc_debug.u32IntHandleTimes[i]);
		bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"int%2d cost time       : \t%d us\n",i, ipc_debug.u32IntTimeDelta[i]*1000000/HI_TCXO_CLK);
	}
}

void bsp_int_send_info(void)
{
	u32 i = 0,j = 0;
	for(i = 0;i <IPC_CORE_BUTTOM;i++)
	{
		for(j=0;j<INTSRC_NUM;j++)
		{
			bsp_trace(BSP_LOG_LEVEL_ERROR,BSP_MODU_IPC,"int%2d send to core%d count: \t%d\n",j,i, ipc_debug.u32IntSendTimes[i][j]);
		}
	}
		
}
/*lint -save -e19*/

EXPORT_SYMBOL(bsp_ipc_int_enable);
EXPORT_SYMBOL(bsp_ipc_int_disable);
EXPORT_SYMBOL(bsp_ipc_int_connect);
EXPORT_SYMBOL(bsp_ipc_int_disconnect);
EXPORT_SYMBOL(bsp_ipc_int_send);
EXPORT_SYMBOL(bsp_ipc_sem_create);
EXPORT_SYMBOL(bsp_ipc_sem_take);
EXPORT_SYMBOL(bsp_ipc_sem_give);
EXPORT_SYMBOL(bsp_ipc_spin_lock);
EXPORT_SYMBOL(bsp_ipc_spin_unlock);
EXPORT_SYMBOL(bsp_ipc_debug_show);
EXPORT_SYMBOL(bsp_int_send_info);
EXPORT_SYMBOL(bsp_ipc_sem_delete);
EXPORT_SYMBOL(bsp_ipc_spin_trylock);
EXPORT_SYMBOL(enable_ipc_irq);
EXPORT_SYMBOL(disable_ipc_irq);
EXPORT_SYMBOL(ccore_ipc_enable);
EXPORT_SYMBOL(ccore_ipc_disable);
EXPORT_SYMBOL(ipc_modem_reset_cb);

/* OFFLINE ONLY: no platform registration/probe on link or load. */
int (*const b535_offline_ipc_entry)(void) = b535_ipc_prepare;
/* No unregister/exit path: successful publication is permanent. */
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Hisilicon Drive Group");
/*lint -restore +e19*/


