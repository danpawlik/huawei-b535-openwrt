#include <linux/module.h>
#include <linux/kernel.h>
#include "AdsCtx.h"
#include "RnicCtx.h"
#include "RnicEntity.h"
#include "RnicProcMsg.h"
#include "RnicTimerMgmt.h"

extern VOS_UINT32 ADS_DL_RegDlDataCallback(VOS_UINT8 ucExRabId, RCV_DL_DATA_FUNC pFunc, VOS_UINT32 ulExParam);
extern int b535_rnic117_txn_begin(void);
extern void b535_rnic117_txn_end(void);

/* Keeps the 12 vendor symbols and the two owner services live for modpost. */
static int __init b535119_consumer_init(void)
{
	unsigned long x = 0;

	x ^= (unsigned long)g_stAdsCtx.astAdsSpecCtx;
	x ^= (unsigned long)&g_stRnicCtx;
	x ^= (unsigned long)ADS_DL_RegDlDataCallback;
	x ^= (unsigned long)RNIC_BuildRabIdByModemId;
	x ^= (unsigned long)RNIC_GetDsflowTimerIdByNetId;
	x ^= (unsigned long)RNIC_GetPdpCtxAddr;
	x ^= (unsigned long)RNIC_GetSpecNetCardCtxAddr;
	x ^= (unsigned long)RNIC_GetTimerAddr;
	x ^= (unsigned long)RNIC_GetTimerStatus;
	x ^= (unsigned long)RNIC_RcvAdsDlData;
	x ^= (unsigned long)RNIC_SaveNetIdByRabId;
	x ^= (unsigned long)RNIC_StartTimer;
	x ^= (unsigned long)b535_rnic117_txn_begin;
	x ^= (unsigned long)b535_rnic117_txn_end;
	return x ? 0 : 0;
}
module_init(b535119_consumer_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("modpost consumer of the 12 RNIC/ADS exports plus the owner transaction");
