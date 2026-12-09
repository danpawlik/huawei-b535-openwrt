#include "v_lib.h"
#include "v_IO.h"
#include "b535_vos_fault78.h"
VOS_INT VOS_sprintf_s(VOS_CHAR *str, VOS_SIZE_T ulDestSize, const VOS_CHAR *fmt, ...)
{
    /*lint -e530 -e830 */
    va_list arg;
    register VOS_INT nc;

    /* HY17247 */
    if (b535_vos_faulted78() || !ulDestSize || ( VOS_NULL_PTR == str ) || ( VOS_NULL_PTR == fmt ))
    {
        return -1;
    }

    if ( ulDestSize > VOS_SECUREC_MEM_MAX_LEN )
    {
        return -1;
    }

    /*lint -e586*/
    va_start(arg, fmt);
    /*lint +e586*/
    nc = VOS_nvsprintf_s(str,ulDestSize,ulDestSize-1,(const VOS_CHAR*)fmt,arg);
    /*lint -e586*/
    va_end(arg);
    /*lint +e586*/
    return (nc);
    /*lint +e530 +e830 */
}
