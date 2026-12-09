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
#include "TTFUtil.h"
#include "PsTypeDef.h"
#include "TTFComm.h"
#include "mdrv.h"
VOS_VOID PSACORE_MEM_CPY_EX(VOS_VOID *Dest, VOS_SIZE_T ulDestSize, const VOS_VOID *Src, VOS_SIZE_T Count,
                                        VOS_UINT32 ulFileNo, VOS_UINT32 ulLineNo)
{
    VOS_VOID                                *pRslt          = VOS_NULL_PTR;
    const VOS_VOID                          *pDestChk       = Dest;
    const VOS_VOID                          *pSrcChk        = Src;
    TTF_ACCORE_MEM_CPY_SOFT_REBOOT_STRU     stAccoreMemCpySoftReboot;

    stAccoreMemCpySoftReboot.pucDest        = (VOS_UINT8 *)Dest;
    stAccoreMemCpySoftReboot.ulDestSize     = ulDestSize;
    stAccoreMemCpySoftReboot.pucSrc         = (VOS_UINT8 *)Src;
    stAccoreMemCpySoftReboot.ulCount        = Count;

    /* 如果源地址为空，并且拷贝长度为0，则不进行下面的操作 */
    if ( (VOS_NULL_PTR == Src) 
      && (0 == Count) )
    {    
        return;
    }

    /*  情况1: 从内存高地址向低地址拷贝，并且是从列表的头部开始拷贝，这种拷贝是允许的。所以，针对这种拷贝直接使用MemMove，这
               样做可以兼容现有代码，目前代码中存在这种内存拷贝情况，且是正常现象，没有必要复位，如果一一排查都改成MemMove，
               难免有遗漏。
        
        情况2: 从内存高地址向低地址拷贝，并且是从列表的尾部开始拷贝，这种拷贝是不允许的，会导致内存数据异常。因为MemCpy函数
               拷贝的实现都是从列表头部开始拷贝的，所以目前代码中这种情况不会出现。*/       
    if (( pSrcChk > pDestChk ) && ( (VOS_VOID *)((VOS_UINT8 *)pDestChk + Count) > pSrcChk ))
    {
        pRslt = V_MemMove_s( Dest, ulDestSize, Src, Count, ulFileNo, (VOS_INT32)ulLineNo );
        if (VOS_NULL_PTR == pRslt)
        {
            /* 内存错误发起软复位 */
            mdrv_om_system_error((VOS_INT32)TTF_MEM_MOVE_FAIL_ERROR, (VOS_INT32)ulFileNo, (VOS_INT32)ulLineNo, (VOS_CHAR *)&stAccoreMemCpySoftReboot, (VOS_INT32)sizeof(TTF_ACCORE_MEM_CPY_SOFT_REBOOT_STRU));
        }

        return;
    }    

    /*  情况3: 从内存低地址向高地址拷贝，并且是从列表的头部开始拷贝，这种拷贝是不允许的，会导致内存数据异常。这种情况返回
               空指针，直接复位单板，暴露现有代码的问题。

        情况4: 从内存低地址向高地址拷贝，并且是从列表的尾部开始拷贝，这种拷贝是允许的，不会导致数据异常。因为MemCpy函数
               拷贝的实现都是从列表头部开始拷贝的，所以目前代码中这种情况不会出现。*/
    pRslt = V_MemCpy_s( Dest, ulDestSize, Src, Count, ulFileNo, (VOS_INT32)ulLineNo );
    if (VOS_NULL_PTR == pRslt)
    {
        /* 内存错误发起软复位 */
        mdrv_om_system_error((VOS_INT32)TTF_MEM_CPY_FAIL_ERROR, (VOS_INT32)ulFileNo, (VOS_INT32)ulLineNo, (VOS_CHAR *)&stAccoreMemCpySoftReboot, (VOS_INT32)sizeof(TTF_ACCORE_MEM_CPY_SOFT_REBOOT_STRU));
    }
}


