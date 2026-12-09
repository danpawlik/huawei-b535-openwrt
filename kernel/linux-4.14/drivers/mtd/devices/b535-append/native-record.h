/* SPDX-License-Identifier: GPL-2.0-only
 * Strict saved-record physical witness. No NAND commands or BCH correction.
 * Caller owns a b535_private_bch_init(14,8,0x4443,true) instance under the controller lock.
 * All corrected spare/BBM and unused tail bytes must remain FF for BBT pages.
 */
#ifndef B535_NATIVE_RECORD_H
#define B535_NATIVE_RECORD_H
#include <linux/b535-bch.h>
/* RAM encoding only; does not issue a flash operation. */
int b535_native_record_encode(struct b535_private_bch_control *, const unsigned char logical[2048],
                              unsigned char physical[2112]);
int b535_native_record_verify(struct b535_private_bch_control *, const unsigned char logical[2048],
                              const unsigned char physical[2112]);

int b535_native_record_encode_buf(struct b535_private_bch_control *,const unsigned char [2048],unsigned char [2112],unsigned char [1040]);
int b535_native_record_verify_buf(struct b535_private_bch_control *,const unsigned char [2048],const unsigned char [2112],unsigned char [1040],unsigned char [2112]);

#endif
