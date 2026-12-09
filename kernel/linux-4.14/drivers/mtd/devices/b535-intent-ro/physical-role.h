/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_PHYSICAL_ROLE_H
#define B535_PHYSICAL_ROLE_H
#ifdef __KERNEL__
#include <linux/types.h>
typedef u32 b535_role_u32;
#else
#include <stdint.h>
typedef uint32_t b535_role_u32;
#endif
/* Pure address policy. No MMIO, MTD callback or hardware authorization. */
int b535_role_data_page(unsigned index,unsigned page,b535_role_u32 *offset);
int b535_role_data_erase(unsigned index,b535_role_u32 *offset);
int b535_role_metadata_page(unsigned region,unsigned slot,int program,b535_role_u32 *offset);
int b535_role_metadata_erase(unsigned region,b535_role_u32 *offset);
#endif
