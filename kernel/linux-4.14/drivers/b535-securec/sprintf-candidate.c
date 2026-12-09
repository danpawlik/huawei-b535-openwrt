/* Wrapper policy recovered from native B535 ARM vsprintf_s/sprintf_s. */
#include "securec.h"
#include "securecutil.h"
int vsprintf_s(char *dest, size_t max, const char *format, va_list args)
{
 int ret;
 if (!dest || !format) {
  if (dest && max && max <= 0x7fffffffU)
   dest[0] = 0;
  return -1;
 }
 if (!max || max > 0x7fffffffU)
  return -1;
 ret = vsnprintf_helper(dest, max, format, args);
 if (ret < 0) {
  dest[0] = 0;
  return -1;
 }
 return ret;
}
int sprintf_s(char *dest, size_t max, const char *format, ...)
{
 int ret; va_list args;
 va_start(args, format);
 ret = vsprintf_s(dest, max, format, args);
 va_end(args);
 return ret;
}
