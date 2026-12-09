/* SPDX-License-Identifier: GPL-2.0-only */
#include "physical-role.h"
#define RO (-30)
#define INVALID (-22)
static const b535_role_u32 data_start[27]={0xdd80000U,0xdda0000U,0xddc0000U,0xdde0000U,0xde00000U,0xde20000U,0xde40000U,0xde60000U,0xde80000U,0xdea0000U,0xdec0000U,0xe780000U,0xe7a0000U,0xe7c0000U,0xe7e0000U,0xe800000U,0xe820000U,0xe840000U,0xec80000U,0xeca0000U,0xecc0000U,0xece0000U,0xed00000U,0xed20000U,0xed40000U,0xed60000U,0xeda0000U};
/* region0/1 BBT,2/3 intent. Existing BBT gen1+gen2 slots immutable. */
static const b535_role_u32 meta_start[4]={0xee20000U,0xee60000U,0xedc0000U,0xee00000U};
int b535_role_data_page(unsigned index,unsigned page,b535_role_u32*out){
 if(!out)return INVALID;
 if(index>=27||page>=64)return RO;
 *out=data_start[index]+page*2048U;return 0;
}
int b535_role_data_erase(unsigned index,b535_role_u32*out){return b535_role_data_page(index,0,out);}
int b535_role_metadata_page(unsigned region,unsigned slot,int program,b535_role_u32*out){
 if(!out)return INVALID;
 if(region>=4||slot>=64||(program!=0&&program!=1))return RO;
 if(program&&region<2&&slot<2)return RO;
 *out=meta_start[region]+slot*2048U;return 0;
}
int b535_role_metadata_erase(unsigned region,b535_role_u32*out){
 if(!out)return INVALID;
 if(region<2||region>=4)return RO;
 *out=meta_start[region];return 0;
}
