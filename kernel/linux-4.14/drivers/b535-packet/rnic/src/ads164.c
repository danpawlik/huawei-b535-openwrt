/* SPDX-License-Identifier: GPL-2.0-only */
/* Adapter compiled against actual OWN kernel ADS headers, never native address
 * ABI. Native ADS_DL_Xmit uses different argument order than reference source. */
#include "AdsCtx.h"
#include "AdsDownLink.h"
#include "dl164.h"
extern int b535_rnic117_txn_begin(void);
extern void b535_rnic117_txn_end(void);
int dl164_ads_copy(struct sk_buff *skb,u16 result,u16 usr)
{
 int r;IPF_RD_DESC_S rd;
 r=b535_rnic117_txn_begin();if(r){kfree_skb(skb);return r;}
 memset(&rd,0,sizeof(rd));rd.u16Result=result;rd.u16UsrField1=usr;
 BUILD_BUG_ON(sizeof(ADS_IMM_MEM_CB_STRU)>sizeof(skb->cb));
 BUILD_BUG_ON(offsetof(struct sk_buff,cb)!=32);
 BUILD_BUG_ON(offsetof(struct sk_buff,b535_opaque_at_120)!=120);
 memset(skb->cb,0,sizeof(skb->cb));
 ADS_DL_SAVE_RD_DESC_TO_IMM(skb,&rd);
 /* Existing ADS holds one skb per bearer, then invokes real registered RNIC
  * callback. NULL flush makes this copied packet ownership transfer bounded. */
 ADS_DL_ProcTxData(skb);
 ADS_DL_ProcTxData(NULL);
 b535_rnic117_txn_end();return 0;
}

/* Explicit builtin-only attach; no initcall or implicit start. */
int dl164_ads_attach_builtin(void)
{return dl164_bind_builtin_ads();}
