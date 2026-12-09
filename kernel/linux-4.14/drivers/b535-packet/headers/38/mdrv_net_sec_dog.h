/*
 * Copyright (C) Huawei Technologies Co., Ltd. 2013-2017. All rights reserved.
 *
 * mobile@huawei.com
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 and
 * only version 2 as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

#ifndef __MDRV_NET_SEC_DOG_H__
#define __MDRV_NET_SEC_DOG_H__

#include "mdrv_net_sec_dog_common.h"

#define SEC_DOG_INIT            1
#define SEC_DOG_NOT_INIT        0

#define SEC_RSP_ABANDON         1
#define SEC_RSP_NOT_ABANDON     0

#define SEC_AUTH_HASH_DIEID_LEN   32
#define SEC_AUTH_PSN_LEN          64

extern int net_sec_dog_get_psn(unsigned char *output);
extern int net_sec_dog_process(enum sec_process_type type, void *in, int in_len, void *out, int *out_len);
#endif
