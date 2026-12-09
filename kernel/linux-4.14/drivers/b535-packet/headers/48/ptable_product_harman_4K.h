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

#ifndef __PTABLE_PRODUCT_HARMAN__4K_H__
#define __PTABLE_PRODUCT_HARMAN__4K_H__

#include "ptable_def.h"
#include "ptable_com.h"

#ifdef __cplusplus
extern "C"
{
#endif

/*----------------------- |  0 byte
 |"pTableHead"            |
 *----------------------- | 16 byte (partition head flag string)
 | the property of table  |
 *----------------------- | 20 byte (partition head flag string)
 |"V7R2_FPGA" (example.)  |
 *----------------------- | 48 byte (partition table version name)
 | <partition info>       |
 |  (size 32byte)         |
 *----------------------- | 96 byte
 | < partition info >     |
 |  (size 32byte)         |
 |------------------------| 144 byte
 :    .............       :
 :    .............       :
 |------------------------| 48 x N byte
 | < partition info >     |
 |  (size 32byte)         |
 |------------------------| 48 x (N+1) byte
 | "T"  (table end flag)  |
 |                        |
 |------------------------| */

//#pragma GCC push_options
//#pragma GCC optimize("O0")

char ptable_tail_4K[PTABLE_TAIL_SIZE] = {PTABLE_TAIL_STR};
/***********************************************************************
 * FLASH空间分配(产品线分区表)
 ***********************************************************************/
/* M3boot */
#define MBB_PTABLE_M3BOOT_START             (0)
#define MBB_PTABLE_M3BOOT_END               (MBB_PTABLE_M3BOOT_START + MBB_PTABLE_M3BOOT_LEN_4K)

/* Fastboot */
#define MBB_PTABLE_FASTBOOT_START           MBB_PTABLE_M3BOOT_END
#define MBB_PTABLE_FASTBOOT_END             (MBB_PTABLE_FASTBOOT_START + MBB_PTABLE_FASTBOOT_LEN_4K)

/* Fastbootbk */
#define MBB_PTABLE_FASTBOOTBK_START         MBB_PTABLE_FASTBOOT_END
#define MBB_PTABLE_FASTBOOTBK_END           (MBB_PTABLE_FASTBOOTBK_START + MBB_PTABLE_FASTBOOTBK_LEN_4K)

/*reserve*/
#define MBB_PTABLE_RESERVE2_START           MBB_PTABLE_FASTBOOTBK_END
#define MBB_PTABLE_RESERVE2_END             (MBB_PTABLE_RESERVE2_START + MBB_PTABLE_RESERVE2_LEN_4K)

/*oeminfo*/
#define MBB_PTABLE_OEMINFO_START            MBB_PTABLE_RESERVE2_END
#define MBB_PTABLE_OEMINFO_END              (MBB_PTABLE_OEMINFO_START + MBB_PTABLE_OEMINFO_LEN_4K)

/*nvback*/
#define MBB_PTABLE_NVBACK_START             MBB_PTABLE_OEMINFO_END
#define MBB_PTABLE_NVBACK_END               (MBB_PTABLE_NVBACK_START + MBB_PTABLE_NVBACK_LEN_4K)

/*nvbackbk*/
#define MBB_PTABLE_NVBACKBK_START             MBB_PTABLE_NVBACK_END
#define MBB_PTABLE_NVBACKBK_END               (MBB_PTABLE_NVBACKBK_START + MBB_PTABLE_NVBACKBK_LEN_4K)

/*nvdefault*/
#define MBB_PTABLE_NVDEFAULT_START          MBB_PTABLE_NVBACKBK_END
#define MBB_PTABLE_NVDEFAULT_END            (MBB_PTABLE_NVDEFAULT_START + MBB_PTABLE_NVDEFAULT_LEN_4K)

/*nvimage*/
#define MBB_PTABLE_NVIMAGE_START            MBB_PTABLE_NVDEFAULT_END
#define MBB_PTABLE_NVIMAGE_END              (MBB_PTABLE_NVIMAGE_START + MBB_PTABLE_NVIMAGE_LEN_4K)

/*nvsys*/
#define MBB_PTABLE_NVSYS_START              MBB_PTABLE_NVIMAGE_END
#define MBB_PTABLE_NVSYS_END                (MBB_PTABLE_NVSYS_START + MBB_PTABLE_NVSYS_LEN_4K)

/*nvdload*/
#define MBB_PTABLE_NVDLOAD_START            MBB_PTABLE_NVSYS_END
#define MBB_PTABLE_NVDLOAD_END              (MBB_PTABLE_NVDLOAD_START + MBB_PTABLE_NVDLOAD_LEN_4K)

/*control*/
#define MBB_PTABLE_CONTROL_START              MBB_PTABLE_NVDLOAD_END
#define MBB_PTABLE_CONTROL_END                (MBB_PTABLE_CONTROL_START + MBB_PTABLE_CONTROL_LEN_4K)

/*security*/
#define MBB_PTABLE_SECURITY_START              MBB_PTABLE_CONTROL_END
#define MBB_PTABLE_SECURITY_END                (MBB_PTABLE_SECURITY_START + MBB_PTABLE_SECURITY_LEN_4K)

/*m3image*/
#define MBB_PTABLE_M3IMAGE_START            MBB_PTABLE_SECURITY_END
#define MBB_PTABLE_M3IMAGE_END              (MBB_PTABLE_M3IMAGE_START + MBB_PTABLE_M3IMAGE_LEN_4K)

/*m3imagebk*/
#define MBB_PTABLE_M3IMAGEBK_START          MBB_PTABLE_M3IMAGE_END
#define MBB_PTABLE_M3IMAGEBK_END            (MBB_PTABLE_M3IMAGEBK_START + MBB_PTABLE_M3IMAGEBK_LEN_4K)

/*teos*/
#define MBB_PTABLE_TEEOS_START             MBB_PTABLE_M3IMAGEBK_END
#define MBB_PTABLE_TEEOS_END               (MBB_PTABLE_TEEOS_START + MBB_PTABLE_TEEOS_LEN_4K)

/*teosbk*/
#define MBB_PTABLE_TEEOSBK_START           MBB_PTABLE_TEEOS_END
#define MBB_PTABLE_TEEOSBK_END             (MBB_PTABLE_TEEOSBK_START + MBB_PTABLE_TEEOSBK_LEN_4K)

/*dts*/
#define MBB_PTABLE_DTIMG_START              MBB_PTABLE_TEEOSBK_END
#define MBB_PTABLE_DTIMG_END                (MBB_PTABLE_DTIMG_START + MBB_PTABLE_DTIMG_LEN_4K)

/*dtsbk*/
#define MBB_PTABLE_DTIMGBK_START            MBB_PTABLE_DTIMG_END
#define MBB_PTABLE_DTIMGBK_END              (MBB_PTABLE_DTIMGBK_START + MBB_PTABLE_DTIMGBK_LEN_4K)

/*hifi*/
#define MBB_PTABLE_HIFI_START               MBB_PTABLE_DTIMGBK_END
#define MBB_PTABLE_HIFI_END                 (MBB_PTABLE_HIFI_START + MBB_PTABLE_HIFI_LEN_4K)

/*modem_fw*/
#define MBB_PTABLE_MODEM_FW_START           MBB_PTABLE_HIFI_END
#define MBB_PTABLE_MODEM_FW_END             (MBB_PTABLE_MODEM_FW_START + MBB_PTABLE_MODEM_FW_LEN_4K)

/*boot*/
#define MBB_PTABLE_KERNEL_START             MBB_PTABLE_MODEM_FW_END
#define MBB_PTABLE_KERNEL_END               (MBB_PTABLE_KERNEL_START + MBB_PTABLE_KERNEL_LEN_4K)

/*bootbk*/
#define MBB_PTABLE_KERNELBK_START           MBB_PTABLE_KERNEL_END
#define MBB_PTABLE_KERNELBK_END             (MBB_PTABLE_KERNELBK_START + MBB_PTABLE_KERNELBK_LEN_4K)

/*nvimagebk*/
#define MBB_PTABLE_NVIMAGEBK_START            MBB_PTABLE_KERNELBK_END
#define MBB_PTABLE_NVIMAGEBK_END              (MBB_PTABLE_NVIMAGEBK_START + MBB_PTABLE_NVIMAGEBK_LEN_4K)

/*nvsysbk*/
#define MBB_PTABLE_NVSYSBK_START              MBB_PTABLE_NVIMAGEBK_END
#define MBB_PTABLE_NVSYSBK_END                (MBB_PTABLE_NVSYSBK_START + MBB_PTABLE_NVSYSBK_LEN_4K)

/*nvdloadbk*/
#define MBB_PTABLE_NVDLOADBK_START            MBB_PTABLE_NVSYSBK_END
#define MBB_PTABLE_NVDLOADBK_END              (MBB_PTABLE_NVDLOADBK_START + MBB_PTABLE_NVDLOADBK_LEN_4K)

/*hifibk*/
#define MBB_PTABLE_HIFIBK_START               MBB_PTABLE_NVDLOADBK_END
#define MBB_PTABLE_HIFIBK_END                 (MBB_PTABLE_HIFIBK_START + MBB_PTABLE_HIFIBK_LEN_4K)

/*modem_fwbk*/
#define MBB_PTABLE_MODEM_FWBK_START           MBB_PTABLE_HIFIBK_END
#define MBB_PTABLE_MODEM_FWBK_END             (MBB_PTABLE_MODEM_FWBK_START + MBB_PTABLE_MODEM_FWBK_LEN_4K)

/*system*/
#define MBB_PTABLE_SYSTEM_START             MBB_PTABLE_MODEM_FWBK_END
#define MBB_PTABLE_SYSTEM_END               (MBB_PTABLE_SYSTEM_START + MBB_PTABLE_SYSTEM_LEN_4K)

/*systembk*/
#define MBB_PTABLE_SYSTEMBK_START             MBB_PTABLE_SYSTEM_END
#define MBB_PTABLE_SYSTEMBK_END               (MBB_PTABLE_SYSTEMBK_START + MBB_PTABLE_SYSTEMBK_LEN_4K)

/*Fota*/
#define MBB_PTABLE_FOTA_START              MBB_PTABLE_SYSTEMBK_END
#define MBB_PTABLE_FOTA_END                (MBB_PTABLE_FOTA_START + MBB_PTABLE_FOTA_LEN_4K)

/*bbou  -- online*/
#define MBB_PTABLE_BBOU_START               MBB_PTABLE_FOTA_END
#define MBB_PTABLE_BBOU_END                 (MBB_PTABLE_BBOU_START + MBB_PTABLE_BBOU_LEN_4K)

/*om*/
#define MBB_PTABLE_OM_START                 MBB_PTABLE_BBOU_END
#define MBB_PTABLE_OM_END                   (MBB_PTABLE_OM_START + MBB_PTABLE_OM_LEN_4K)

/*custapp*/
#define MBB_PTABLE_CUSTAPP_START           MBB_PTABLE_OM_END
#define MBB_PTABLE_CUSTAPP_END             (MBB_PTABLE_CUSTAPP_START + MBB_PTABLE_CUSTAPP_LEN_4K)

/*custappbk*/
#define MBB_PTABLE_CUSTAPPBK_START           MBB_PTABLE_CUSTAPP_END
#define MBB_PTABLE_CUSTAPPBK_END             (MBB_PTABLE_CUSTAPPBK_START + MBB_PTABLE_CUSTAPPBK_LEN_4K)

/*custdata*/
#define MBB_PTABLE_CUSTDATA_START           MBB_PTABLE_CUSTAPPBK_END
#define MBB_PTABLE_CUSTDATA_END             (MBB_PTABLE_CUSTDATA_START + MBB_PTABLE_CUSTDATA_LEN_4K)

/*custdatabk*/
#define MBB_PTABLE_CUSTDATABK_START           MBB_PTABLE_CUSTDATA_END
#define MBB_PTABLE_CUSTDATABK_END             (MBB_PTABLE_CUSTDATABK_START + MBB_PTABLE_CUSTDATABK_LEN_4K)

/*userdata*/
#define MBB_PTABLE_USERDATA_START           MBB_PTABLE_CUSTDATABK_END
#define MBB_PTABLE_USERDATA_END             (MBB_PTABLE_USERDATA_START + MBB_PTABLE_USERDATA_LEN_4K)

/*userdatabk*/
#define MBB_PTABLE_USERDATABK_START           MBB_PTABLE_USERDATA_END
#define MBB_PTABLE_USERDATABK_END             (MBB_PTABLE_USERDATABK_START + MBB_PTABLE_USERDATABK_LEN_4K)

/*reserve1*/
#define MBB_PTABLE_RESERVE1_START           MBB_PTABLE_USERDATABK_END
#define MBB_PTABLE_RESERVE1_END             (MBB_PTABLE_RESERVE1_START + MBB_PTABLE_RESERVE1_LEN_4K)

/*logo*/
#define MBB_PTABLE_LOGO_START               MBB_PTABLE_RESERVE1_END
#define MBB_PTABLE_LOGO_END                 (MBB_PTABLE_LOGO_START + MBB_PTABLE_LOGO_LEN_4K)

/*misc*/
#define MBB_PTABLE_MISC_START               MBB_PTABLE_LOGO_END
#define MBB_PTABLE_MISC_END                 (MBB_PTABLE_MISC_START + MBB_PTABLE_MISC_LEN_4K)

/*reserve3*/
#define MBB_PTABLE_RESERVE3_START           MBB_PTABLE_MISC_END
#define MBB_PTABLE_RESERVE3_END             (MBB_PTABLE_RESERVE3_START + MBB_PTABLE_RESERVE3_LEN_4K)

/*websdk --  app*/
#define MBB_PTABLE_WEBSDK_START             MBB_PTABLE_RESERVE3_END
#define MBB_PTABLE_WEBSDK_END               (MBB_PTABLE_WEBSDK_START + MBB_PTABLE_WEBSDK_LEN_4K)

/*webui*/
#define MBB_PTABLE_WEBUI_START              MBB_PTABLE_WEBSDK_END
#define MBB_PTABLE_WEBUI_END                (MBB_PTABLE_WEBUI_START + MBB_PTABLE_WEBUI_LEN_4K)

/*mmc*/
#define MBB_PTABLE_MMC_START                MBB_PTABLE_WEBUI_END
#define MBB_PTABLE_MMC_END                  (MBB_PTABLE_MMC_START + MBB_PTABLE_MMC_LEN_4K)

/*cache*/
#define MBB_PTABLE_CACHE_START              MBB_PTABLE_MMC_END
#define MBB_PTABLE_CACHE_END                (MBB_PTABLE_CACHE_START + MBB_PTABLE_CACHE_LEN_4K)

/*recovery-a*/
#define MBB_PTABLE_RECVA_START              MBB_PTABLE_CACHE_END
#define MBB_PTABLE_RECVA_END                (MBB_PTABLE_RECVA_START + MBB_PTABLE_RECVA_LEN_4K)

/*recovery-b*/
#define MBB_PTABLE_RECVB_START              MBB_PTABLE_RECVA_END
#define MBB_PTABLE_RECVB_END                (MBB_PTABLE_RECVB_START + MBB_PTABLE_RECVB_LEN_4K)


/*kernel entry Address*/
#define MBB_PTABLE_KERNEL_ENTRY             (PTABLE_FASTBOOT_ENTRY + MBB_PTABLE_FASTBOOT_LEN_4K)
/*table partition begin*/
/*
 * Size of ptable.bin is set 2KB, so max number of partitions is 42, if you have to use more than 42 partitions, you must modify somewhere,
 * e.g. fastboot(load ptable, burn ptable.bin to nand), t32 script(nandwrite.cmm).
 */
struct ST_PART_TBL ptable_product_4K[PTABLE_PARTITION_MAX] =
{
    /*name*/         /*offset*/                 /*loadsize*/ /*capacity*/              /*loadaddr*/                /*entry*/                   /*type*/          /*property*/                                  /*count*/
#if (0 != MBB_PTABLE_M3BOOT_LEN_4K)
    {"m3boot"       ,MBB_PTABLE_M3BOOT_START    ,0x00000000  ,MBB_PTABLE_M3BOOT_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_M3BOOT     ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_FASTBOOT_LEN_4K)
    {"fastboot"     ,MBB_PTABLE_FASTBOOT_START  ,0x00000000  ,MBB_PTABLE_FASTBOOT_LEN_4K  ,PTABLE_FASTBOOT_ENTRY      ,PTABLE_FASTBOOT_ENTRY     ,IMAGE_FASTBOOT   ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_FASTBOOTBK_LEN_4K)
    {"fastbootbk"     ,MBB_PTABLE_FASTBOOTBK_START  ,0x00000000  ,MBB_PTABLE_FASTBOOTBK_LEN_4K  ,PTABLE_FASTBOOT_ENTRY      ,PTABLE_FASTBOOT_ENTRY     ,IMAGE_FASTBOOTBK   ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_RESERVE2_LEN_4K)
    {"reserve"     ,MBB_PTABLE_RESERVE2_START  ,0x00000000  ,MBB_PTABLE_RESERVE2_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_RESERVE2   ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_OEMINFO_LEN_4K)
    {"oeminfo"      ,MBB_PTABLE_OEMINFO_START   ,0x00000000  ,MBB_PTABLE_OEMINFO_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_OEMINFO    ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVBACK_LEN_4K)
    {"nvbacklte"    ,MBB_PTABLE_NVBACK_START    ,0x00000000  ,MBB_PTABLE_NVBACK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_NVBACKLTE  ,DATA_NORMAL | PTABLE_PROTECTED | PTABLE_MOUNT_MTD   ,0},
#endif
#if (0 != MBB_PTABLE_NVBACKBK_LEN_4K)
    {"nvbackltebk"    ,MBB_PTABLE_NVBACKBK_START    ,0x00000000  ,MBB_PTABLE_NVBACKBK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_NVBACKLTEBK  ,DATA_NORMAL | PTABLE_PROTECTED | PTABLE_MOUNT_MTD   ,0},
#endif
#if (0 != MBB_PTABLE_NVDEFAULT_LEN_4K)
    {"nvdefault"    ,MBB_PTABLE_NVDEFAULT_START ,0x00000000  ,MBB_PTABLE_NVDEFAULT_LEN_4K ,0x00000000                 ,0x00000000                ,IMAGE_NVFACTORY  ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVIMAGE_LEN_4K)
    {"nvimg"        ,MBB_PTABLE_NVIMAGE_START   ,0x00000000  ,MBB_PTABLE_NVIMAGE_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_NVIMG      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVSYS_LEN_4K)
    {"nvsys"     ,MBB_PTABLE_NVSYS_START  ,0x00000000  ,MBB_PTABLE_NVSYS_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_NVDLD      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVDLOAD_LEN_4K)
    {"nvdload"      ,MBB_PTABLE_NVDLOAD_START   ,0x00000000  ,MBB_PTABLE_NVDLOAD_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_NVDLD      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_CONTROL_LEN_4K)
    {"control"     ,MBB_PTABLE_CONTROL_START  ,0x00000000  ,MBB_PTABLE_CONTROL_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_CONTROL      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_SECURITY_LEN_4K)
    {"security"     ,MBB_PTABLE_SECURITY_START  ,0x00000000  ,MBB_PTABLE_SECURITY_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_SECURITY      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_M3IMAGE_LEN_4K)
    {"m3image"      ,MBB_PTABLE_M3IMAGE_START   ,0x00000000  ,MBB_PTABLE_M3IMAGE_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_M3IMAGE    ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_M3IMAGEBK_LEN_4K)
    {"m3imagebk"      ,MBB_PTABLE_M3IMAGEBK_START   ,0x00000000  ,MBB_PTABLE_M3IMAGEBK_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_M3IMAGEBK    ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_TEEOS_LEN_4K)
    {"teeos"     ,MBB_PTABLE_TEEOS_START   ,0x00000000   ,MBB_PTABLE_TEEOS_LEN_4K,      0x00000000,  0x00000000   ,IMAGE_TEEOS       ,DATA_NORMAL | PTABLE_MOUNT_MTD       ,   0},
#endif
#if (0 != MBB_PTABLE_TEEOSBK_LEN_4K)
    {"teeosbk"     ,MBB_PTABLE_TEEOSBK_START   ,0x00000000   ,MBB_PTABLE_TEEOSBK_LEN_4K,      0x00000000,  0x00000000   ,IMAGE_TEEOSBK       ,DATA_NORMAL | PTABLE_MOUNT_MTD       ,   0},
#endif
#if (0 != MBB_PTABLE_DTIMG_LEN_4K)
    {"dts"       ,MBB_PTABLE_DTIMG_START    ,0x00000000  ,MBB_PTABLE_DTIMG_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_DTS     ,DATA_NORMAL | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_DTIMGBK_LEN_4K)
    {"dtsbk"       ,MBB_PTABLE_DTIMGBK_START    ,0x00000000  ,MBB_PTABLE_DTIMGBK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_DTSBK     ,DATA_NORMAL | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_HIFI_LEN_4K)
    {"hifi"         ,MBB_PTABLE_HIFI_START     ,0x00000000  ,MBB_PTABLE_HIFI_LEN_4K       ,0x00000000                 ,0x00000000                ,IMAGE_HIFI       ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_MODEM_FW_LEN_4K)
    {"modem_fw"   ,MBB_PTABLE_MODEM_FW_START,0x00000000  ,MBB_PTABLE_MODEM_FW_LEN_4K,   0x00000000,  0x00000000   ,IMAGE_MODEM_FW    ,DATA_YAFFS | PTABLE_MOUNT_MTD       ,   0},
#endif
#if (0 != MBB_PTABLE_KERNEL_LEN_4K)
    {"boot"       ,MBB_PTABLE_KERNEL_START    ,0x00000000  ,MBB_PTABLE_KERNEL_LEN_4K    ,MBB_PTABLE_KERNEL_ENTRY    ,MBB_PTABLE_KERNEL_ENTRY   ,IMAGE_KERNER     ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_KERNELBK_LEN_4K)
    {"bootbk"     ,MBB_PTABLE_KERNELBK_START  ,0x00000000  ,MBB_PTABLE_KERNELBK_LEN_4K  ,MBB_PTABLE_KERNEL_ENTRY    ,MBB_PTABLE_KERNEL_ENTRY   ,IMAGE_KERNELBK   ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVIMAGEBK_LEN_4K)
    {"nvimgbk"        ,MBB_PTABLE_NVIMAGEBK_START   ,0x00000000  ,MBB_PTABLE_NVIMAGEBK_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_NVIMGBK      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVSYSBK_LEN_4K)
    {"nvsysbk"     ,MBB_PTABLE_NVSYSBK_START  ,0x00000000  ,MBB_PTABLE_NVSYSBK_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_NVDLDBK      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_NVDLOADBK_LEN_4K)
    {"nvdloadbk"      ,MBB_PTABLE_NVDLOADBK_START   ,0x00000000  ,MBB_PTABLE_NVDLOADBK_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_NVDLDBK      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_HIFIBK_LEN_4K)
    {"hifibk"         ,MBB_PTABLE_HIFIBK_START     ,0x00000000  ,MBB_PTABLE_HIFIBK_LEN_4K       ,0x00000000                 ,0x00000000                ,IMAGE_HIFIBK       ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_MODEM_FWBK_LEN_4K)
    {"modem_fwbk"   ,MBB_PTABLE_MODEM_FWBK_START,0x00000000  ,MBB_PTABLE_MODEM_FWBK_LEN_4K,   0x00000000,  0x00000000   ,IMAGE_MODEM_FWBK    ,DATA_YAFFS | PTABLE_MOUNT_MTD       ,   0},
#endif
#if (0 != MBB_PTABLE_SYSTEM_LEN_4K)
#if (FEATURE_ON == MBB_DLOAD_JFFS2)
    {"system"       ,MBB_PTABLE_SYSTEM_START    ,0x00000000  ,MBB_PTABLE_SYSTEM_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_SYSTEM     ,DATA_NORMAL | PTABLE_MOUNT_MTD                       ,0},
#else
    {"system"       ,MBB_PTABLE_SYSTEM_START    ,0x00000000  ,MBB_PTABLE_SYSTEM_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_SYSTEM     ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_SYSTEMBK_LEN_4K)
#if (FEATURE_ON == MBB_DLOAD_JFFS2)
    {"systembk"       ,MBB_PTABLE_SYSTEMBK_START    ,0x00000000  ,MBB_PTABLE_SYSTEMBK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_SYSTEMBK     ,DATA_NORMAL | PTABLE_MOUNT_MTD                       ,0},
#else
    {"systembk"       ,MBB_PTABLE_SYSTEMBK_START    ,0x00000000  ,MBB_PTABLE_SYSTEMBK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_SYSTEMBK     ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#endif
#if (0 != MBB_PTABLE_FOTA_LEN_4K)
    {"fota"        ,MBB_PTABLE_FOTA_START   ,0x00000000  ,MBB_PTABLE_FOTA_LEN_4K   ,0x00000000                 ,0x00000000                ,IMAGE_FOTA      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_BBOU_LEN_4K)
    {"online"       ,MBB_PTABLE_BBOU_START      ,0x00000000  ,MBB_PTABLE_BBOU_LEN_4K      ,0x00000000                 ,0x00000000                ,IMAGE_BBOU       ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_OM_LEN_4K)
    {"om"           ,MBB_PTABLE_OM_START        ,0x00000000  ,MBB_PTABLE_OM_LEN_4K        ,0x00000000                 ,0x00000000                ,IMAGE_OM         ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#endif
#if (0 != MBB_PTABLE_CUSTAPP_LEN_4K)
    {"custapp"     ,MBB_PTABLE_CUSTAPP_START  ,0x00000000  ,MBB_PTABLE_CUSTAPP_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_CUSTAPP   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_CUSTAPPBK_LEN_4K)
    {"custappbk"     ,MBB_PTABLE_CUSTAPPBK_START  ,0x00000000  ,MBB_PTABLE_CUSTAPPBK_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_CUSTAPPBK   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_CUSTDATA_LEN_4K)
    {"custdata"     ,MBB_PTABLE_CUSTDATA_START  ,0x00000000  ,MBB_PTABLE_CUSTDATA_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_CUSTDATA   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_CUSTDATABK_LEN_4K)
    {"custdatabk"     ,MBB_PTABLE_CUSTDATABK_START  ,0x00000000  ,MBB_PTABLE_CUSTDATABK_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_CUSTDATABK   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_USERDATA_LEN_4K)
    {"userdata"     ,MBB_PTABLE_USERDATA_START  ,0x00000000  ,MBB_PTABLE_USERDATA_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_USERDATA   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_USERDATABK_LEN_4K)
    {"userdatabk"     ,MBB_PTABLE_USERDATABK_START  ,0x00000000  ,MBB_PTABLE_USERDATABK_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_USERDATABK   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_RESERVE1_LEN_4K)
    {"wbdata"     ,MBB_PTABLE_RESERVE1_START  ,0x00000000  ,MBB_PTABLE_RESERVE1_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_RESERVE1   ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif

#if (0 != MBB_PTABLE_LOGO_LEN_4K)
    {"logo"         ,MBB_PTABLE_LOGO_START      ,0x00000000  ,MBB_PTABLE_LOGO_LEN_4K      ,0x00000000                 ,0x00000000                ,IMAGE_LOGO       ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_MISC_LEN_4K)
    {"misc"         ,MBB_PTABLE_MISC_START      ,0x00000000  ,MBB_PTABLE_MISC_LEN_4K      ,0x00000000                 ,0x00000000                ,IMAGE_MISC       ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_RESERVE3_LEN_4K)
    {"reserve3"     ,MBB_PTABLE_RESERVE3_START  ,0x00000000  ,MBB_PTABLE_RESERVE3_LEN_4K  ,0x00000000                 ,0x00000000                ,IMAGE_RESERVE3   ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_WEBSDK_LEN_4K)
#if (FEATURE_ON == MBB_DLOAD_JFFS2)
    {"app"          ,MBB_PTABLE_WEBSDK_START    ,0x00000000  ,MBB_PTABLE_WEBSDK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_WEBSDK     ,DATA_NORMAL | PTABLE_MOUNT_MTD                       ,0},
#else
    {"app"          ,MBB_PTABLE_WEBSDK_START    ,0x00000000  ,MBB_PTABLE_WEBSDK_LEN_4K    ,0x00000000                 ,0x00000000                ,IMAGE_WEBSDK     ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#endif
#if (0 != MBB_PTABLE_WEBUI_LEN_4K)
#if (FEATURE_ON == MBB_DLOAD_JFFS2)
/*webui partition will suport jffs2 filesystem*/
    {"webui"        ,MBB_PTABLE_WEBUI_START     ,0x00000000  ,MBB_PTABLE_WEBUI_LEN_4K     ,0x00000000                 ,0x00000000                ,IMAGE_WEBUI      ,DATA_NORMAL | PTABLE_MOUNT_MTD                       ,0},
#else
    {"webui"        ,MBB_PTABLE_WEBUI_START     ,0x00000000  ,MBB_PTABLE_WEBUI_LEN_4K     ,0x00000000                 ,0x00000000                ,IMAGE_WEBUI      ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#endif
#if (0 != MBB_PTABLE_MMC_LEN_4K)
    {"cdromiso"     ,MBB_PTABLE_MMC_START       ,0x00000000  ,MBB_PTABLE_MMC_LEN_4K       ,0x00000000                 ,0x00000000                ,IMAGE_MMC        ,DATA_YAFFS | PTABLE_MOUNT_MTD                       ,0},
#endif
#if (0 != MBB_PTABLE_CACHE_LEN_4K)
    {"cache"        ,MBB_PTABLE_CACHE_START     ,0x00000000  ,MBB_PTABLE_CACHE_LEN_4K     ,0x00000000                 ,0x00000000                ,IMAGE_CACHE      ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_RECVA_LEN_4K)
    {"recovery-a"   ,MBB_PTABLE_RECVA_START     ,0x00000000  ,MBB_PTABLE_RECVA_LEN_4K     ,0x00000000                 ,0x00000000                ,IMAGE_RECOVERY_A ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
#if (0 != MBB_PTABLE_RECVB_LEN_4K)
    {"recovery-b"   ,MBB_PTABLE_RECVB_START     ,0x00000000  ,MBB_PTABLE_RECVB_LEN_4K     ,0x00000000                 ,0x00000000                ,IMAGE_RECOVERY_B ,DATA_NORMAL | PTABLE_MOUNT_MTD                      ,0},
#endif
    {PTABLE_END_STR ,0x00000000                 ,0x00000000  ,0x00000000               ,0x00000000                 ,0x00000000                ,IMAGE_PART_TOP   ,DATA_YAFFS                                          ,0}
};

struct ST_PTABLE_HEAD ptable_head_4K =
{
    PTABLE_HEAD_STR,
    0x80000000,
    PTABLE_VER_ID_STR,
    PTABLE_VER_STR
};
//#pragma GCC pop_options

#ifdef __cplusplus
}
#endif

#endif
