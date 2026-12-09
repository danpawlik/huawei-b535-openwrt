#include <linux/kernel.h>
#include <linux/export.h>
#include "AdsCtx.h"
#include "AdsDownLink.h"
#include "RnicCtx.h"
#include "RnicEntity.h"
#include "RnicProcMsg.h"
#include "RnicTimerMgmt.h"

extern VOS_UINT32 ADS_DL_RegDlDataCallback(VOS_UINT8 ucExRabId, RCV_DL_DATA_FUNC pFunc, VOS_UINT32 ulExParam);

/* Same vendor objects the 118 macros dereference. One definition, in AdsCtx.c / RnicCtx.c. */
typedef char b535119_ads_size_6748[(sizeof(g_stAdsCtx) == 6748) ? 1 : -1];
typedef char b535119_rnic_size_1016[(sizeof(g_stRnicCtx) == 1016) ? 1 : -1];

EXPORT_SYMBOL_GPL(g_stAdsCtx);
EXPORT_SYMBOL_GPL(g_stRnicCtx);
EXPORT_SYMBOL_GPL(ADS_DL_RegDlDataCallback);
EXPORT_SYMBOL_GPL(RNIC_BuildRabIdByModemId);
EXPORT_SYMBOL_GPL(RNIC_GetDsflowTimerIdByNetId);
EXPORT_SYMBOL_GPL(RNIC_GetPdpCtxAddr);
EXPORT_SYMBOL_GPL(RNIC_GetSpecNetCardCtxAddr);
EXPORT_SYMBOL_GPL(RNIC_GetTimerAddr);
EXPORT_SYMBOL_GPL(RNIC_GetTimerStatus);
EXPORT_SYMBOL_GPL(RNIC_RcvAdsDlData);
EXPORT_SYMBOL_GPL(RNIC_SaveNetIdByRabId);
EXPORT_SYMBOL_GPL(RNIC_StartTimer);
