/* SPDX-License-Identifier: GPL-2.0-only
 * Allocation-free variants of b535_native_record_encode/verify (PATCH PROPOSAL).
 * Same layout/algorithm as inputs/bch-decoder-review/native-record.c; the two
 * scratch buffers are supplied by the caller (per-controller, lock protected),
 * so a verify inside a mutation transaction can never fail with -ENOMEM and
 * never allocates with GFP_KERNEL while the controller mutex is held.
 */
#include <linux/string.h>
#include <linux/errno.h>
#include "native-record.h"
int b535_native_record_encode_buf(struct b535_private_bch_control *bch,const unsigned char logical[2048],
                                  unsigned char expected[2112],unsigned char data[1040])
{
 unsigned char mask[14]={0},ecc[14];
 unsigned i,n=0,step;
 if(!bch||!logical||!expected||!data||bch->m!=14||bch->t!=8||bch->ecc_bits!=112||bch->ecc_bytes!=14||!bch->swap_bits)return -EINVAL;
 memset(expected,255,2112);
 for(i=0;i<1040;i++)expected[i]=logical[n++];
 for(i=1054;i<2048;i++)expected[i]=logical[n++];
 for(i=2050;i<2064;i++)expected[i]=logical[n++];
 if(n!=2048)return -EINVAL;
 memset(data,255,1040);b535_private_bch_encode(bch,data,1040,mask);
 for(i=0;i<14;i++)mask[i]^=255;
 for(step=0;step<2;step++){
  memset(data,255,1040);
  memcpy(data,logical+step*1040,step?1008:1040);
  memset(ecc,0,sizeof(ecc));b535_private_bch_encode(bch,data,1040,ecc);
  for(i=0;i<14;i++)expected[(step?2064:1040)+i]=ecc[i]^mask[i];
 }
 return 0;
}
int b535_native_record_verify_buf(struct b535_private_bch_control *bch,const unsigned char logical[2048],
                                  const unsigned char physical[2112],
                                  unsigned char data[1040],unsigned char expected[2112])
{
 int ret;
 if(!physical||!expected||logical==expected||physical==expected)return -EINVAL;
 ret=b535_native_record_encode_buf(bch,logical,expected,data);
 if(!ret&&memcmp(expected,physical,2112))ret=-EBADMSG;
 return ret;
}
