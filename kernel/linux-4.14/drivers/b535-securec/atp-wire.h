#ifndef B535_ATP_WIRE_H
#define B535_ATP_WIRE_H
#ifdef __KERNEL__
#include <linux/string.h>
#else
#include <string.h>
#endif
#define B535_ATP_HELLO "B535-OWN-ATP-v1!"
#define B535_ATP_HELLO_LEN 17U /* includes terminating NUL */
#define B535_ATP_DATA_MAX 1024U
static inline unsigned b535_atp_length(const void *data, unsigned length)
{
 return !data ? 0 : (length > B535_ATP_DATA_MAX ? B535_ATP_DATA_MAX : length);
}
static inline unsigned b535_atp_size(const void *data, unsigned length)
{
 return 8U + ((b535_atp_length(data, length) + 3U) & ~3U);
}
static inline void b535_atp_le32(unsigned char *p, unsigned value)
{
 p[0] = value; p[1] = value >> 8; p[2] = value >> 16; p[3] = value >> 24;
}
static inline int b535_atp_encode(unsigned char *out, unsigned capacity,
                                unsigned command, const void *data, unsigned length)
{
 unsigned copied = b535_atp_length(data, length);
 unsigned size = b535_atp_size(data, length);
 if (!out || capacity < size)
  return -1;
 memset(out, 0, size);
 b535_atp_le32(out, copied);
 b535_atp_le32(out + 4, command);
 if (copied)
  memcpy(out + 8, data, copied);
 return size;
}
#endif
