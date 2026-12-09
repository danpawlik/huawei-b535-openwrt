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


/******************************************************************************
   1 头文件包含
******************************************************************************/
#include "RnicEntity.h"
#include "RnicDebug.h"
#include "RnicCtx.h"
#include "RnicDev.h"
#include "profile81.h"
#include "runtime115.h"
#include "b535_hostpool.h"
#include "b535_rnic_dormant.h"
#include <linux/errno.h>
#include <linux/moduleparam.h>
#include <linux/capability.h>
#include <linux/cred.h>
#include <linux/uidgid.h>
#include "b535_stage117_gate.h"
#include "b535_owner119.h"


/*****************************************************************************
    协议栈打印打点方式下的.C文件宏定义
*****************************************************************************/

#define THIS_FILE_ID PS_FILE_ID_RNIC_DEV_C

extern int b535_ipf_ops_rc;
extern struct wake_lock rnic_wakelock;
extern int rnic_iface_wake;
void RNIC_ReleaseWakeLock(void);

static int RNIC_IfaceNow(int data)
{
    struct b535_vos115_status st;
    struct b535_rnic_iface_in in;

    if (b535_vos115_snapshot(&st))
        return -EIO;
    in.abi = st.abi;
    in.stage = st.stage;
    in.fault = st.fault;
    in.backend_live = st.backend_live;
    in.rtc_alive = st.rtc_alive;
    in.session_ready = b535_vos115_session_ready();
    in.ipf_ops_rc = b535_ipf_ops_rc;
    in.hostpool_mode = b535_hostpool_mode();
    in.dma_bound = b535_hostpool_resource_bound();
    return data ? b535_rnic_iface_data(&in) : b535_rnic_iface_admin(&in);
}

/******************************************************************************
   2 外部函数变量声明
******************************************************************************/

/******************************************************************************
   3 私有定义
******************************************************************************/

/******************************************************************************
   4 全局变量定义
*****************************************************************************/
/* 将网卡的操作进行静态映射 */
    static const struct net_device_ops rnic_ops = {
           .ndo_stop                = RNIC_StopNetCard,
           .ndo_open                = RNIC_OpenNetCard,
           .ndo_start_xmit          = RNIC_StartXmit,
           .ndo_set_mac_address     = RNIC_SetMacAddress,
           .ndo_change_mtu          = RNIC_ChangeMtu,
           .ndo_tx_timeout          = RNIC_ProcTxTimeout,
           .ndo_do_ioctl            = RNIC_Ioctrl,
           .ndo_get_stats           = RNIC_GetNetCardStats,
    };

#define RNIC_DEV_NAME_PREFIX            "eth_x"
const RNIC_NETCARD_ELEMENT_TAB_STRU           g_astRnicManageTbl[RNIC_NET_ID_MAX_NUM] =
{
    {
      "",
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x06}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x01}, 0x0008, {0, 0}},
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x06}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x01}, 0xDD86, {0, 0}},
      MODEM_ID_0, RNIC_RMNET_ID_0, {0, 0, 0, 0, 0}},

    { "1",
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x07}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x02}, 0x0008, {0, 0}},
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x07}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x02}, 0xDD86, {0, 0}},
      MODEM_ID_0, RNIC_RMNET_ID_1, {0, 0, 0, 0, 0}},

    { "2",
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x08}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x03}, 0x0008, {0, 0}},
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x08}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x03}, 0xDD86, {0, 0}},
      MODEM_ID_0, RNIC_RMNET_ID_2, {0, 0, 0, 0, 0}},
    { "3",
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x09}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x04}, 0x0008, {0, 0}},
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x09}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x04}, 0xDD86, {0, 0}},
      MODEM_ID_0, RNIC_RMNET_ID_3, {0, 0, 0, 0, 0}},

    { "4",
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x0a}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x05}, 0x0008, {0, 0}},
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x0a}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x05}, 0xDD86, {0, 0}},
      MODEM_ID_0, RNIC_RMNET_ID_4, {0, 0, 0, 0, 0}},
    {
      "_ims",
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x0d}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x08}, 0x0008, {0, 0}},
      {{0x58, 0x02, 0x03, 0x04, 0x05, 0x0d}, {0x00, 0x11, 0x09, 0x64, 0x01, 0x08}, 0xDD86, {0, 0}},
      MODEM_ID_0, RNIC_RMNET_ID_VT, {0, 0, 0, 0, 0}},
};


/******************************************************************************
   5 函数实现
******************************************************************************/

VOS_INT RNIC_StopNetCard(
    struct net_device                  *pstNetDev
)
{
    RNIC_NETCARD_DEV_INFO_STRU         *pstPriv = VOS_NULL_PTR;

    /* 获取网卡私有数据 */
    pstPriv = (RNIC_NETCARD_DEV_INFO_STRU *)netdev_priv(pstNetDev);

    /* 使用netif_stop_queue()停止网卡的数据收发 */
    netif_carrier_off(pstNetDev);
    netif_tx_stop_all_queues(pstNetDev);
    pstPriv->enStatus = RNIC_NETCARD_STATUS_CLOSED;

    return 0;
}


VOS_INT RNIC_OpenNetCard(
    struct net_device                  *pstNetDev
)
{
    RNIC_NETCARD_DEV_INFO_STRU         *pstPriv = VOS_NULL_PTR;
    int                                 ready;

    pstPriv = (RNIC_NETCARD_DEV_INFO_STRU *)netdev_priv(pstNetDev);
    netif_carrier_off(pstNetDev);
    netif_tx_stop_all_queues(pstNetDev);
    pstPriv->enStatus = RNIC_NETCARD_STATUS_CLOSED;
    ready = RNIC_IfaceNow(0);
    if (ready)
        return ready;
    /* Admin-up only. Queue stays stopped and carrier stays off. */
    return 0;
}


netdev_tx_t RNIC_StartXmit(
    struct sk_buff                     *pstSkb,
    struct net_device                  *pstNetDev
)
{
    RNIC_SPEC_CTX_STRU                 *pstNetCntxt = VOS_NULL_PTR;
    RNIC_NETCARD_DEV_INFO_STRU         *pstPriv     = VOS_NULL_PTR;

    pstPriv     = (RNIC_NETCARD_DEV_INFO_STRU *)netdev_priv(pstNetDev);
    pstNetCntxt = RNIC_GetNetCntxtByRmNetId(pstPriv->enRmNetId);
    /* No modem, IPF, or DMA handoff. Drop the real skb. */
    IMM_ZcFree(pstSkb);
    pstPriv->stStats.tx_dropped++;
    if (VOS_NULL_PTR == pstNetCntxt)
        RNIC_DBG_NET_TX_RMNETID_ERR_NUM(1);
    else
        (void)RNIC_IfaceNow(1);
    return NETDEV_TX_OK;
}


VOS_INT RNIC_SetMacAddress(
    struct net_device                  *pstNetDev,
    VOS_VOID                           *pMacAddr
)
{
    struct sockaddr                    *pstAddr;
    VOS_INT                             lValid;

    /* 类型转换 */
    pstAddr = (struct sockaddr *)pMacAddr;

    /* MAC地址为无效值 */
    lValid = is_valid_ether_addr((VOS_UINT8 *)pstAddr->sa_data);
    if (VOS_FALSE == lValid)
    {
        RNIC_DEV_ERR_PRINTK("RNIC_SetMacAddress: Ether addr is invalid!");
        return -EINVAL;
    }

    /* 将MAC地址赋值到网卡 */
    memcpy(pstNetDev->dev_addr, pstAddr->sa_data, pstNetDev->addr_len);

    return 0;
}


VOS_INT RNIC_ChangeMtu(
    struct net_device                  *pstNetDev,
    VOS_INT                             lNewMtu
)
{
    /* new_mtu长度不在有效范围内 */
    if (lNewMtu > RNIC_MAX_PACKET)
    {
        RNIC_DEV_ERR_PRINTK("RNIC_ChangeMtu: Mtu out of range!");
        return -EINVAL;
    }

    /* 网卡mtu完成赋值 */
    pstNetDev->mtu = (VOS_UINT)lNewMtu;

    return 0;
}


VOS_VOID RNIC_ProcTxTimeout(
    struct net_device                  *pstNetDev
)
{
    return;
}


VOS_INT RNIC_Ioctrl(
    struct net_device                  *pstNetDev,
    struct ifreq                       *pstIfr,
    VOS_INT                             lCmd
)
{
    return -EOPNOTSUPP;
}


struct net_device_stats *RNIC_GetNetCardStats(
    struct net_device                  *pstNetDev
)

{
    RNIC_NETCARD_DEV_INFO_STRU         *pstPriv = VOS_NULL_PTR;

    /* 获取私有数据 */
    pstPriv = (RNIC_NETCARD_DEV_INFO_STRU *)netdev_priv(pstNetDev);

    /* 将设备的统计信息返回 */
    return &pstPriv->stStats;
}


VOS_VOID RNIC_DeinitNetCard(
    struct net_device                  *pstNetDev
)
{
    RNIC_NETCARD_DEV_INFO_STRU         *pstPriv     = VOS_NULL_PTR;
    RNIC_SPEC_CTX_STRU                 *pstNetCntxt = VOS_NULL_PTR;

    /* 获取网卡私有数据 */
    pstPriv     = (RNIC_NETCARD_DEV_INFO_STRU *)netdev_priv(pstNetDev);
    pstNetCntxt = RNIC_GET_SPEC_NET_CTX(pstPriv->enRmNetId);

    /* 关闭载波 */
    netif_carrier_off(pstNetDev);

    /* 停止网卡接收数据 */
    netif_stop_queue(pstNetDev);

    /* 去注册网卡设备 */
    unregister_netdev(pstNetDev);

    /* 释放网卡设备 */
    free_netdev(pstNetDev);

    /* 清除网卡设备信息 */
    pstNetCntxt->pstPriv = VOS_NULL_PTR;

    return;
}


VOS_INT RNIC_InitNetCard(VOS_VOID)
{
    struct net_device                  *pstDev      = VOS_NULL_PTR;
    RNIC_NETCARD_DEV_INFO_STRU         *pstPriv     = VOS_NULL_PTR;
    RNIC_SPEC_CTX_STRU                 *pstNetCntxt = VOS_NULL_PTR;
    VOS_INT                             lRegRst;
    VOS_UINT8                           ucIndex;

    VOS_UINT8                           aucAddr[RNIC_NET_ID_MAX_NUM][RNIC_MAC_ADDR_LEN] = {
                                                {0x58,0x02,0x03,0x04,0x05,0x06},
                                                {0x58,0x02,0x03,0x04,0x05,0x07},
                                                {0x58,0x02,0x03,0x04,0x05,0x08},
                                                {0x58,0x02,0x03,0x04,0x05,0x09},
                                                {0x58,0x02,0x03,0x04,0x05,0x0a},
                                                {0x58,0x02,0x03,0x04,0x05,0x0b}
                                               };

    printk("RNIC_InitNetCard: entry, %u", VOS_GetSlice());

    ucIndex = RNIC_RMNET_ID_0;
    if (g_astRnicManageTbl[ucIndex].enRmNetId != RNIC_RMNET_ID_0)
        return -ENODEV;

    pstNetCntxt = RNIC_GET_SPEC_NET_CTX(ucIndex);
    if (pstNetCntxt->pstPriv && pstNetCntxt->pstPriv->pstDev)
        return 0;

    pstDev = alloc_etherdev(sizeof(RNIC_NETCARD_DEV_INFO_STRU));
    if (VOS_NULL_PTR == pstDev)
    {
        RNIC_DEV_ERR_PRINTK("RNIC_InitNetCard: net ptr is Null!");
        return -ENOMEM;
    }

    memcpy(pstDev->dev_addr, RNIC_GET_DST_MAC_ADDR(ucIndex), RNIC_MAC_ADDR_LEN);
    pstDev->mtu = RNIC_DEFAULT_MTU;
    snprintf(pstDev->name, sizeof(pstDev->name), "rmnet0");
    pstDev->netdev_ops = &rnic_ops;

    pstPriv = (RNIC_NETCARD_DEV_INFO_STRU *)netdev_priv(pstDev);
    pstPriv->pstDev    = pstDev;
    pstPriv->enRmNetId = ucIndex;

    netif_carrier_off(pstDev);
    netif_tx_stop_all_queues(pstDev);

    lRegRst = register_netdev(pstDev);
    if (lRegRst != 0)
    {
        RNIC_DEV_ERR_PRINTK("RNIC_InitNetCard:Register netdev failed!");
        free_netdev(pstDev);
        return lRegRst;
    }

    pstNetCntxt->pstPriv = pstPriv;
    netif_carrier_off(pstDev);
    netif_tx_stop_all_queues(pstDev);

    printk("RNIC_InitNetCard: rmnet0 registered carrier off, %u", VOS_GetSlice());

    return 0;
}

/* Netdev first, then the wake source. g_stRnicCtx, reset sem, and timer
 * slots stay allocated for the builtin lifetime. Not an unload path. */
void RNIC_ReleaseDormantIface(void)
{
    RNIC_SPEC_CTX_STRU *pstNetCntxt;

    pstNetCntxt = RNIC_GET_SPEC_NET_CTX(RNIC_RMNET_ID_0);
    if (pstNetCntxt && pstNetCntxt->pstPriv && pstNetCntxt->pstPriv->pstDev)
        RNIC_DeinitNetCard(pstNetCntxt->pstPriv->pstDev);
    RNIC_ReleaseWakeLock();
}







/* Register-only builtin lifetime. No native PID phases, reset semaphore,
 * wake source, timers, NV, hostpool selection, SPE or ADS initialization.
 * The dormant netdev callbacks need only the permanent zeroed context's
 * pstPriv slot, the management table and alloc_etherdev private storage.
 * Existing admin/session and data gates are deliberately unchanged. */
static int dormant_attempted;
static int dormant_registered;
static int dormant_rc = -EAGAIN;

static int dormant_set(const char *value, const struct kernel_param *kp)
{
    struct b535_vos115_status st;
    RNIC_SPEC_CTX_STRU *ctx;
    unsigned command;
    int rc;

    (void)kp;
    if (!uid_eq(current_euid(), GLOBAL_ROOT_UID) || !capable(CAP_SYS_ADMIN))
        return -EPERM;
    rc = kstrtouint(value, 0, &command);
    if (rc || command != 1)
        return -EINVAL;
#ifdef MODULE
    /* NULL THIS_MODULE is accepted only as explicit permanent builtin text. */
    return -EOPNOTSUPP;
#else
    if (THIS_MODULE)
        return -EOPNOTSUPP;
#endif
    b535119_svc_enter();
    if (dormant_attempted) {
        rc = -EALREADY;
        goto out;
    }
    rc = b535_vos115_snapshot(&st);
    if (rc)
        goto out;
    rc = b535117_accept_core(st.abi, st.stage, st.fault,
                             st.backend_live, st.rtc_alive);
    if (rc)
        goto out;
    if (!b535115_core_ready()) {
        rc = -EAGAIN;
        goto out;
    }
    /* Never share this isolated lifecycle with native ADS service state. */
    if (st.clients || b535117_tasks || st.running_mask || st.complete_mask || st.failed_mask) {
        rc = -EBUSY;
        goto out;
    }
    ctx = RNIC_GET_SPEC_NET_CTX(RNIC_RMNET_ID_0);
    if (ctx->pstPriv || rnic_iface_wake) {
        rc = -EBUSY;
        goto out;
    }
    /* Failed prerequisites are retryable; allocation/registration is one-shot.
     * register_netdev failure frees its allocation in RNIC_InitNetCard. */
    dormant_attempted = 1;
    rc = RNIC_InitNetCard();
    if (!rc) {
        /* A simultaneous core close cannot leave a claimed successful start. */
        if (!b535115_core_ready()) {
            RNIC_ReleaseDormantIface();
            rc = -ESHUTDOWN;
        } else {
            dormant_registered = 1;
        }
    }
out:
    dormant_rc = rc;
    b535119_svc_leave();
    return rc;
}

static int dormant_get(char *buf, const struct kernel_param *kp)
{
    struct b535_vos115_status st;
    int n;

    (void)kp;
    b535119_svc_enter();
    b535_vos115_snapshot(&st);
    n = scnprintf(buf, PAGE_SIZE,
        "owner=builtin attempted=%d registered=%d rc=%d stage=%u core=%d backend=%u rtc=%u fault=%u session=%d running=0x%x complete=0x%x carrier=0 tx=stopped_drop data=disabled\n",
        dormant_attempted, dormant_registered, dormant_rc, st.stage,
        b535115_core_ready(), st.backend_live, st.rtc_alive, st.fault,
        b535_vos115_session_ready(), st.running_mask, st.complete_mask);
    b535119_svc_leave();
    return n;
}

static const struct kernel_param_ops dormant_control_ops = { .set = dormant_set };
static const struct kernel_param_ops dormant_status_ops = { .get = dormant_get };
module_param_cb(dormant_register, &dormant_control_ops, NULL, 0200);
module_param_cb(dormant_status, &dormant_status_ops, NULL, 0400);
