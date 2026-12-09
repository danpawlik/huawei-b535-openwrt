/* Native image profile65 evidence; unavailable service callbacks stay NULL. */
FID_Static_Table_Type g_aFidStaticTable[12] = {
{0,"fSYS",VOS_NULL_PTR,0,0,0},
{1,"mspAppDiag",VOS_NULL_PTR,2,16384,0},
{2,"AppDS",VOS_NULL_PTR,2,8192,0},
{3,"AppNdisDipc",VOS_NULL_PTR,2,16384,0},
{4,"ACPU_NFEXT",VOS_NULL_PTR,2,8192,0},
{5,"ADS_UL",VOS_NULL_PTR,2,8192,0},
{6,"ADS_DL",VOS_NULL_PTR,2,5120,0},
{7,"TAF_AGENT",VOS_NULL_PTR,2,16384,0},
{8,"CBT",VOS_NULL_PTR,2,8192,0},
{9,"USIM",VOS_NULL_PTR,2,8192,0},
{10,"PAM_OM",VOS_NULL_PTR,2,8192,0},
{11,"ACPU_PPP",VOS_NULL_PTR,2,16384,0},
};
static int b535_native_pid_known(VOS_UINT32 pid) { switch(pid) {
case 65563u:
case 65564u:
case 65549u:
case 65537u:
case 65558u:
case 65548u:
case 65550u:
case 65551u:
case 65552u:
case 65554u:
case 65565u:
case 65541u:
case 65545u:
case 65566u:
case 65538u:
return 1; default:return 0; }}
static int b535_native_pair(VOS_UINT32 pid,VOS_UINT32 fid) { switch(pid) {
case 65563u:return fid==1u;
case 65564u:return fid==1u;
case 65549u:return fid==2u;
case 65537u:return fid==3u;
case 65558u:return fid==3u;
case 65548u:return fid==5u;
case 65550u:return fid==4u;
case 65551u:return fid==5u;
case 65552u:return fid==6u;
case 65554u:return fid==7u;
case 65565u:return fid==8u;
case 65541u:return fid==9u;
case 65545u:return fid==9u;
case 65566u:return fid==10u;
case 65538u:return fid==11u;
default:return 0; }}
extern VOS_UINT32 MOD_RegFidPidRSP(VOS_UINT32,VOS_UINT32,VOS_INT,MODEM_ID_ENUM_UINT16);
static VOS_UINT32 b535_native_bind_owners(void) { VOS_UINT32 rc;
rc=MOD_RegFidPidRSP(65563u,1u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65564u,1u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65549u,2u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65537u,3u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65558u,3u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65548u,5u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65550u,4u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65551u,5u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65552u,6u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65554u,7u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65565u,8u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65541u,9u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65545u,9u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65566u,10u,0,MODEM_ID_0); if(rc) return rc;
rc=MOD_RegFidPidRSP(65538u,11u,0,MODEM_ID_0); if(rc) return rc;
return VOS_OK; }
