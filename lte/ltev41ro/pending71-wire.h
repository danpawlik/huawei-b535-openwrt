/* Shared by target and offline tests. All accesses are little-endian, bounded
 * by the exact classified 472B RSSI or32B SysMode outer payload. */
static unsigned int pending71_u32(const unsigned char *p)
{return (unsigned int)p[0]|((unsigned int)p[1]<<8)|((unsigned int)p[2]<<16)|((unsigned int)p[3]<<24);}
static int pending71_s16(const unsigned char *p)
{unsigned int v=p[0]|((unsigned int)p[1]<<8);return v&0x8000?(int)v-65536:(int)v;}
static int pending71_s32(const unsigned char *p)
{unsigned int v=pending71_u32(p);return (int)v;}
static int pending71_is_rssi(const unsigned int *h)
{return h[0]==0x70000 && h[1]==472 && h[9]==157 && h[11]==65549 && h[12]==452 && h[13]==0x104b;}
static int pending71_is_sysmode(const unsigned int *h)
{return h[0]==0x70000 && h[1]==32 && h[9]==209 && h[11]==65554 && h[12]==12 && h[13]==0x2005;}
static int pending71_payload_rssi(const unsigned char *p)
{return pending71_u32(p+4)==157 && pending71_u32(p+12)==65549 && pending71_u32(p+16)==452 && pending71_u32(p+20)==0x104b;}
