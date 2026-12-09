#ifndef SESSION75_WIRE_H
#define SESSION75_WIRE_H
/* CPU-independent little-endian helpers; exact native baseline, no transmission. */
static inline unsigned session75_u32(const unsigned char *p)
{return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
static inline void session75_put32(unsigned char *p,unsigned v)
{p[0]=v;p[1]=v>>8;p[2]=v>>16;p[3]=v>>24;}
static inline void session75_eps_request(unsigned char out[36],unsigned short client,unsigned char op)
{
 unsigned i;for(i=0;i<36;i++)out[i]=0;
 session75_put32(out+4,152);session75_put32(out+12,157);session75_put32(out+16,16);
 session75_put32(out+20,0x1069);session75_put32(out+24,65549);
 out[28]=client;out[29]=client>>8;out[30]=op;session75_put32(out+32,2);
}
/* h is stable outer32+VOS40 (72B), never a full location-bearing raw export. */
static inline int session75_is_eps_prefix(const unsigned *h,unsigned short client,unsigned char op)
{
 return h[0]==0x70000 && h[1]==92 && h[9]==157 && h[11]==65549 &&
 h[12]==72 && h[13]==0x106a && h[14]==65549 &&
 (h[15]&0x00ffffff)==((unsigned)client|((unsigned)op<<16)) &&
 ((h[17]>>8)&255)<=5;
}
/* These are native HCSQ DISPLAY indices, not physical signal values. Native
 * signed inputs are not divided by2/10/100. Values>=255 map to invalid255. */
static inline unsigned session75_hcsq_rssi(int v)
{return v>=255?255:v>=-25?96:v< -120?0:(unsigned)(v+121);}
static inline unsigned session75_hcsq_rsrp(int v)
{return v>=255?255:v>=-44?97:v< -140?0:(unsigned)(v+141);}
static inline unsigned session75_hcsq_rsrq(int v)
{return v>=255?255:v>=-3?34:v<=-20?0:(unsigned)(2*(v+20));}
static inline unsigned session75_hcsq_sinr(int v)
{return v>=255?255:v>=30?251:v< -20?0:(unsigned)(5*v+101);}
#endif
