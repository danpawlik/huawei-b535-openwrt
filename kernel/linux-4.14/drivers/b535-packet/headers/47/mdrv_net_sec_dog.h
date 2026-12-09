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

#ifndef __NET_SEC_DOG_H__
#define __NET_SEC_DOG_H__

#include "mdrv_net_sec_dog_common.h"

#define SEC_AUTH_RANDOM_LEN 16
#define SEC_AUTH_PSN_LEN    64
#define SEC_HUK_LEN         16
#define SEC_FILE_IPK_STR   "Integrity Protection Key"
#define SEC_FILE_SIGN_LEN   32
#define SEC_DATA_SIGN_LEN   256
#define SEC_HASH_LEN        32
#define SEC_HMAC_HASH_LEN   64

extern int sec_file_read_and_check(enum sec_file_type type, unsigned char *buf, unsigned int len);
extern int sec_file_write_and_sign(enum sec_file_type type, unsigned char *buf, unsigned int len);
extern int sec_auth_start(unsigned char *cipher_out, unsigned int *len_out);
extern int sec_auth_confirm(unsigned char *cipher_in, unsigned int len_in);
extern void sec_get_pub_key_ids(unsigned int *ids);
extern int sec_data_integrity_check(void);
//extern void net_sec_dog_init(void);

#endif
