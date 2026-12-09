/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef B535_RX_RESULT_POLICY_H
#define B535_RX_RESULT_POLICY_H
/* ADS native result: errors bits10..14; IPv6 bit9; low6 filter match ID,
 * 63 means ordinary unfiltered packet. This is packet classification only.
 * CALL ONLY after actual completed lease/cookie/CD/len and modem/RAB checks. */
static inline bool b535_rx_unsupported_result(u16 result)
{return (result & 0x7c00) || (result & 0x200) || (result & 0x3f)!=0x3f;}
#endif
