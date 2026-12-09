/* Known native472B service payload. No physical value clamps: signed sentinels
 * are genuine native values. Count8 is actual array capacity, RAT<=4 is native
 * AT_RptHcsqInfo c063b33c..344 gate; only RAT2 is decoded as LTE union. */
static inline int rssi112_valid(const unsigned char *p)
{return pending71_payload_rssi(p) && p[44]<=8 && p[45]<=4;}
