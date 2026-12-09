/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_SERVICES117_H
#define B535_SERVICES117_H
/* Called once, under owner119, after genuine CONFIG and engine validation.
 * Phase-major ordering mirrors VOS startup; no tasks until BOTH complete. */
static int b535117_services_run(void)
{
 unsigned phase;
 int rc;
 for (phase = VOS_IP_FARMALLOC; phase <= VOS_IP_BROADCAST_STATE; phase++) {
  rc = b535_vos115_service_phase(5, phase, ADS_UL_FidInit, NULL);
  if (rc) return rc;
  rc = b535_vos115_service_phase(6, phase, ADS_DL_FidInit, NULL);
  if (rc) return rc;
 }
 rc = b535_vos115_start_fid(5);
 if (rc) return rc;
 return b535_vos115_start_fid(6);
}
#endif
