#ifndef B535_NATIVE_ICC72_H
#define B535_NATIVE_ICC72_H
int b535_native_icc_logic2phy(unsigned logical,unsigned *physical);
int b535_native_icc_read(unsigned logical,unsigned char *data,int len);
int b535_native_icc_write(unsigned logical,unsigned char *data,int len);
/* Read/write only. No open, callback registration, ownership or activation is
 * claimed by mapping. Root backend errors and exact positive counts survive. */
#endif
