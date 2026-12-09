#include <linux/module.h>
#include "vos.h"
#include "vos_Id.h"
#include "v_msg.h"
#include "v_timer.h"
#include "v_queue.h"
#include "v_blkMem.h"
#include "b535_vos_fault78.h"
#include "runtime115.h"
extern VOS_UINT32 b535_impl_VOS_CreateEvent( VOS_UINT32 ulTaskID );
VOS_UINT32 VOS_CreateEvent( VOS_UINT32 ulTaskID )
{
 if(!(b535115_task_valid(ulTaskID)))return VOS_ERR;
 return b535_impl_VOS_CreateEvent(ulTaskID);
}
EXPORT_SYMBOL_GPL(VOS_CreateEvent);
extern VOS_UINT32 b535_impl_VOS_EventRead( VOS_UINT32 ulEvents,
                          VOS_UINT32 ulFlags,
                          VOS_UINT32 ulTimeOutInMillSec,
                          VOS_UINT32 *pulRetEvents );
VOS_UINT32 VOS_EventRead( VOS_UINT32 ulEvents,
                          VOS_UINT32 ulFlags,
                          VOS_UINT32 ulTimeOutInMillSec,
                          VOS_UINT32 *pulRetEvents )
{
 if(!(b535115_core_ready() && pulRetEvents && ulEvents && (ulFlags & VOS_EVENT_ANY) && !(ulFlags & VOS_EVENT_NOWAIT)))return VOS_ERR;
 return b535_impl_VOS_EventRead(ulEvents,ulFlags,ulTimeOutInMillSec,pulRetEvents);
}
EXPORT_SYMBOL_GPL(VOS_EventRead);
extern VOS_UINT32 b535_impl_VOS_EventWrite( VOS_UINT32 ulTaskID, VOS_UINT32 ulEvents );
VOS_UINT32 VOS_EventWrite( VOS_UINT32 ulTaskID, VOS_UINT32 ulEvents )
{
 if(!(b535115_task_valid(ulTaskID)))return VOS_ERR;
 return b535_impl_VOS_EventWrite(ulTaskID,ulEvents);
}
EXPORT_SYMBOL_GPL(VOS_EventWrite);
extern VOS_UINT32 b535_impl_VOS_GetCurrentTaskID( VOS_VOID );
VOS_UINT32 VOS_GetCurrentTaskID( VOS_VOID )
{
 if(!(b535115_core_ready()))return VOS_NULL_DWORD;
 return b535_impl_VOS_GetCurrentTaskID();
}
EXPORT_SYMBOL_GPL(VOS_GetCurrentTaskID);
extern VOS_VOID* b535_impl_VOS_GetMsg( VOS_UINT32 ulTaskID );
VOS_VOID* VOS_GetMsg( VOS_UINT32 ulTaskID )
{
 if(!(b535115_task_valid(ulTaskID)))return VOS_NULL_PTR;
 return b535_impl_VOS_GetMsg(ulTaskID);
}
EXPORT_SYMBOL_GPL(VOS_GetMsg);
extern VOS_UINT32 b535_impl_VOS_RegisterMsgTaskEntry( VOS_FID ulFID, VOS_VOIDFUNCPTR pfnMsgTask );
VOS_UINT32 VOS_RegisterMsgTaskEntry( VOS_FID ulFID, VOS_VOIDFUNCPTR pfnMsgTask )
{
 if(!(b535115_registration(ulFID,NULL,(void*)pfnMsgTask,0)))return VOS_ERR;
 return b535_impl_VOS_RegisterMsgTaskEntry(ulFID,pfnMsgTask);
}
EXPORT_SYMBOL_GPL(VOS_RegisterMsgTaskEntry);
extern VOS_UINT32 b535_impl_VOS_RegisterMsgTaskPrio( VOS_FID ulFID,
                                    enum VOS_PRIORITY_DEFINE TaskPrio );
VOS_UINT32 VOS_RegisterMsgTaskPrio( VOS_FID ulFID,
                                    enum VOS_PRIORITY_DEFINE TaskPrio )
{
 if(!((unsigned)TaskPrio<=VOS_PRIORITY_P6 && b535115_registration(ulFID,NULL,NULL,0)))return VOS_ERR;
 return b535_impl_VOS_RegisterMsgTaskPrio(ulFID,TaskPrio);
}
EXPORT_SYMBOL_GPL(VOS_RegisterMsgTaskPrio);
extern VOS_UINT32 b535_impl_VOS_RegisterPIDInfo( VOS_PID ulPID,
                                Init_Fun_Type pfnInitFun,
                                Msg_Fun_Type pfnMsgFun);
VOS_UINT32 VOS_RegisterPIDInfo( VOS_PID ulPID,
                                Init_Fun_Type pfnInitFun,
                                Msg_Fun_Type pfnMsgFun)
{
 if(!(b535115_registration(ulPID,(void*)pfnInitFun,(void*)pfnMsgFun,1)))return VOS_ERR;
 return b535_impl_VOS_RegisterPIDInfo(ulPID,pfnInitFun,pfnMsgFun);
}
EXPORT_SYMBOL_GPL(VOS_RegisterPIDInfo);
extern VOS_UINT32 b535_impl_VOS_RegisterTaskPrio( VOS_FID ulFID, VOS_UINT32 ulTaskRealPri);
VOS_UINT32 VOS_RegisterTaskPrio( VOS_FID ulFID, VOS_UINT32 ulTaskRealPri)
{
 if(!(ulTaskRealPri>=1 && ulTaskRealPri<=99 && b535115_registration(ulFID,NULL,NULL,0)))return VOS_ERR;
 return b535_impl_VOS_RegisterTaskPrio(ulFID,ulTaskRealPri);
}
EXPORT_SYMBOL_GPL(VOS_RegisterTaskPrio);
extern VOS_UINT32 b535_impl_VOS_SmBCreate( VOS_CHAR Sm_Name[4],
                          VOS_UINT32 Sm_Init,
                          VOS_UINT32 Flags,
                          VOS_SEM * Sm_ID );
VOS_UINT32 VOS_SmBCreate( VOS_CHAR Sm_Name[4],
                          VOS_UINT32 Sm_Init,
                          VOS_UINT32 Flags,
                          VOS_SEM * Sm_ID )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_VOS_SmBCreate(Sm_Name,Sm_Init,Flags,Sm_ID);
}
EXPORT_SYMBOL_GPL(VOS_SmBCreate);
extern VOS_UINT32 b535_impl_VOS_SmP( VOS_SEM Sm_ID, VOS_UINT32 ulTimeOutInMillSec );
VOS_UINT32 VOS_SmP( VOS_SEM Sm_ID, VOS_UINT32 ulTimeOutInMillSec )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_VOS_SmP(Sm_ID,ulTimeOutInMillSec);
}
EXPORT_SYMBOL_GPL(VOS_SmP);
extern VOS_UINT32 b535_impl_VOS_SmV( VOS_SEM Sm_ID );
VOS_UINT32 VOS_SmV( VOS_SEM Sm_ID )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_VOS_SmV(Sm_ID);
}
EXPORT_SYMBOL_GPL(VOS_SmV);
extern MsgBlock * b535_impl_V_AllocMsg(VOS_PID Pid, VOS_UINT32 ulLength,
                       VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
MsgBlock * V_AllocMsg(VOS_PID Pid, VOS_UINT32 ulLength,
                       VOS_UINT32 ulFileID, VOS_INT32 usLineNo )
{
 if(!(b535115_core_ready() && b535115_profile_pid(Pid)))return VOS_NULL_PTR;
 return b535_impl_V_AllocMsg(Pid,ulLength,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_AllocMsg);
extern VOS_UINT32 b535_impl_V_FreeMsg(VOS_PID Pid, VOS_VOID **ppMsg,
                            VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
VOS_UINT32 V_FreeMsg(VOS_PID Pid, VOS_VOID **ppMsg,
                            VOS_UINT32 ulFileID, VOS_INT32 usLineNo )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_V_FreeMsg(Pid,ppMsg,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_FreeMsg);
extern VOS_UINT32 b535_impl_V_GetRelTmRemainTime( HTIMER * phTm, VOS_UINT32 * pulTick,
                                 VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
VOS_UINT32 V_GetRelTmRemainTime( HTIMER * phTm, VOS_UINT32 * pulTick,
                                 VOS_UINT32 ulFileID, VOS_INT32 usLineNo )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_V_GetRelTmRemainTime(phTm,pulTick,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_GetRelTmRemainTime);
extern VOS_VOID * b535_impl_V_MemAlloc( VOS_UINT32 ulInfo, VOS_UINT8  ucPtNo, VOS_UINT32 ulSize,
                        VOS_UINT32 ulRebootFlag, VOS_UINT32 ulFileID, VOS_INT32 usLineNo  );
VOS_VOID * V_MemAlloc( VOS_UINT32 ulInfo, VOS_UINT8  ucPtNo, VOS_UINT32 ulSize,
                        VOS_UINT32 ulRebootFlag, VOS_UINT32 ulFileID, VOS_INT32 usLineNo  )
{
 if(!(b535115_core_ready()))return VOS_NULL_PTR;
 return b535_impl_V_MemAlloc(ulInfo,ucPtNo,ulSize,ulRebootFlag,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_MemAlloc);
extern VOS_UINT32 b535_impl_V_MemFree( VOS_UINT32 ulInfo, VOS_VOID **ppAddr,
                          VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
VOS_UINT32 V_MemFree( VOS_UINT32 ulInfo, VOS_VOID **ppAddr,
                          VOS_UINT32 ulFileID, VOS_INT32 usLineNo )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_V_MemFree(ulInfo,ppAddr,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_MemFree);
extern VOS_UINT32 b535_impl_V_SendMsg(VOS_PID Pid, VOS_VOID **ppMsg,
                            VOS_UINT32 ulFileID, VOS_INT32 lLineNo);
VOS_UINT32 V_SendMsg(VOS_PID Pid, VOS_VOID **ppMsg,
                            VOS_UINT32 ulFileID, VOS_INT32 lLineNo)
{
 if(!(b535115_core_ready() && ppMsg && *ppMsg && b535115_pid_ready(((MsgBlock*)*ppMsg)->ulReceiverPid)))return VOS_ERR;
 return b535_impl_V_SendMsg(Pid,ppMsg,ulFileID,lLineNo);
}
EXPORT_SYMBOL_GPL(V_SendMsg);
extern VOS_UINT32 b535_impl_V_StartCallBackRelTimer( HTIMER *phTm, VOS_PID Pid,
    VOS_UINT32 ulLength, VOS_UINT32 ulName, VOS_UINT32 ulParam,
    VOS_UINT8 ucMode, REL_TIMER_FUNC TimeOutRoutine, VOS_TIMER_PRECISION_ENUM_UINT32 enPrecision,
    VOS_UINT32 ulFileID, VOS_INT32 usLineNo);
VOS_UINT32 V_StartCallBackRelTimer( HTIMER *phTm, VOS_PID Pid,
    VOS_UINT32 ulLength, VOS_UINT32 ulName, VOS_UINT32 ulParam,
    VOS_UINT8 ucMode, REL_TIMER_FUNC TimeOutRoutine, VOS_TIMER_PRECISION_ENUM_UINT32 enPrecision,
    VOS_UINT32 ulFileID, VOS_INT32 usLineNo)
{
 if(!(b535115_pid_ready(Pid) && b535115_callback_owner(Pid,(void*)TimeOutRoutine)))return VOS_ERR;
 return b535_impl_V_StartCallBackRelTimer(phTm,Pid,ulLength,ulName,ulParam,ucMode,TimeOutRoutine,enPrecision,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_StartCallBackRelTimer);
extern VOS_UINT32 b535_impl_V_StartRelTimer( HTIMER *phTm, VOS_PID Pid, VOS_UINT32 ulLength,
    VOS_UINT32 ulName, VOS_UINT32 ulParam, VOS_UINT8 ucMode, VOS_TIMER_PRECISION_ENUM_UINT32 enPrecision,
    VOS_UINT32 ulFileID, VOS_INT32 usLineNo);
VOS_UINT32 V_StartRelTimer( HTIMER *phTm, VOS_PID Pid, VOS_UINT32 ulLength,
    VOS_UINT32 ulName, VOS_UINT32 ulParam, VOS_UINT8 ucMode, VOS_TIMER_PRECISION_ENUM_UINT32 enPrecision,
    VOS_UINT32 ulFileID, VOS_INT32 usLineNo)
{
 if(!(b535115_pid_ready(Pid)))return VOS_ERR;
 return b535_impl_V_StartRelTimer(phTm,Pid,ulLength,ulName,ulParam,ucMode,enPrecision,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_StartRelTimer);
extern VOS_UINT32 b535_impl_V_StopRelTimer( HTIMER *phTm, VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
VOS_UINT32 V_StopRelTimer( HTIMER *phTm, VOS_UINT32 ulFileID, VOS_INT32 usLineNo )
{
 if(!(b535115_core_ready()))return VOS_ERR;
 return b535_impl_V_StopRelTimer(phTm,ulFileID,usLineNo);
}
EXPORT_SYMBOL_GPL(V_StopRelTimer);
extern VOS_UINT32 VOS_GetSlice(VOS_VOID);
EXPORT_SYMBOL_GPL(VOS_GetSlice);
extern VOS_UINT32 VOS_StrLen( VOS_CHAR * Str );
EXPORT_SYMBOL_GPL(VOS_StrLen);
extern VOS_INT VOS_nvsprintf_s(VOS_CHAR * str, VOS_SIZE_T ulMaxStrLen, VOS_SIZE_T ulCount, const VOS_CHAR *format, va_list arguments);
EXPORT_SYMBOL_GPL(VOS_nvsprintf_s);
extern VOS_VOID * V_MemCpy_s( VOS_VOID * Dest, VOS_SIZE_T ulDestSize, const VOS_VOID * Src, VOS_SIZE_T Count,
                       VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
EXPORT_SYMBOL_GPL(V_MemCpy_s);
extern VOS_VOID * V_MemMove_s( VOS_VOID * Dest, VOS_SIZE_T ulDestSize, const VOS_VOID * Src, VOS_SIZE_T Count,
                        VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
EXPORT_SYMBOL_GPL(V_MemMove_s);
extern VOS_VOID * V_MemSet( VOS_VOID * ToSet, VOS_CHAR Char, VOS_SIZE_T Count,
                     VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
EXPORT_SYMBOL_GPL(V_MemSet);
extern VOS_VOID * V_MemSet_s( VOS_VOID * ToSet, VOS_SIZE_T ulDestSize, VOS_CHAR Char, VOS_SIZE_T Count,
                     VOS_UINT32 ulFileID, VOS_INT32 usLineNo );
EXPORT_SYMBOL_GPL(V_MemSet_s);
extern int b535_vos_faulted78(void);
EXPORT_SYMBOL_GPL(b535_vos_faulted78);
extern void mdrv_om_system_error(int mod_id, int arg1, int arg2, char * arg3, int arg3_len);
EXPORT_SYMBOL_GPL(mdrv_om_system_error);
extern VOS_INT32 vos_printf( const VOS_CHAR * format, ... );
EXPORT_SYMBOL_GPL(vos_printf);
EXPORT_SYMBOL_GPL(b535_vos115_snapshot);
EXPORT_SYMBOL_GPL(b535_vos115_service_phase);
EXPORT_SYMBOL_GPL(b535_vos115_start_fid);
EXPORT_SYMBOL_GPL(b535_vos115_session_ready);

EXPORT_SYMBOL_GPL(b535_vos115_start_core);
EXPORT_SYMBOL_GPL(b535_vos115_close);
