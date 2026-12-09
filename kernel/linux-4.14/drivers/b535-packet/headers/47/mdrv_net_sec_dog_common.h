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

#ifndef __MDRV_NET_SEC_DOG_COMMON_H
#define __MDRV_NET_SEC_DOG_COMMON_H

enum sec_file_type
{
    SEC_FILE_IMEI = 0,
    SEC_FILE_DATALOCK,
    SEC_FILE_SIMLOCK,
    SEC_FILE_PLMN_RANGE,
    SEC_FILE_CARDLOCK_STATUS,
    SEC_FILE_SEC_LOG,
    SEC_FILE_MAX
};

#define SEC_PROCESS_OK              0
#define SEC_PROCESS_ERROR           1

#define SEC_DOG_LOG_NR              20
#define SEC_DOG_LOG_LEN             30
#define SEC_DOG_LOG_AT_LEN_MAX      32
#define SEC_DOG_LOG_INFO_LEN_MAX    32

#define NET_SEC_DOG_DATA_MAX_LEN    512
#define NET_SEC_DOG_DATA_SIGN_LEN   256

#define SEC_PROCESS_DATA_LEN_MAX    4096

enum sec_process_type
{
    SEC_PROCESS_AUTH_CHECK,
    SEC_PROCESS_DATA_CHECK,
    SEC_PROCESS_DATA_WRITE,
    SEC_PROCESS_DATA_READ,
    SEC_PROCESS_LOG_UPDATE,
    SEC_PROCESS_MAX
};

typedef int (*sec_process_func)(void *in, unsigned int in_len,
        void **out, unsigned int *out_len);
struct sec_process_handler
{
    int type;
    sec_process_func handler;
};

struct sec_process_struct
{
    int type;
    int result;
    unsigned char content[0];
};

struct sec_data_check_struct
{
    unsigned char data[NET_SEC_DOG_DATA_MAX_LEN];
    unsigned char sign[NET_SEC_DOG_DATA_SIGN_LEN];
};

struct sec_data_write_struct
{
    int file_type;
    unsigned char data[0];
};
struct sec_data_read_struct
{
    int file_type;
    int read_len;
};
struct sec_log_update_struct
{
    unsigned char at_cmd[SEC_DOG_LOG_AT_LEN_MAX];
    unsigned char info[SEC_DOG_LOG_INFO_LEN_MAX];
};


struct sec_log_item
{
    unsigned char at_cmd[SEC_DOG_LOG_AT_LEN_MAX];
    unsigned char info[SEC_DOG_LOG_INFO_LEN_MAX];
};

struct sec_log_struct
{
    unsigned int index;
    struct sec_log_item items[SEC_DOG_LOG_NR];
};

#endif
