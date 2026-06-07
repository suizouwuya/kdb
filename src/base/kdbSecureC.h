/***********************************************************************************************
 kdbSecureC.h:
    Minimal bounded-buffer helpers.

 Purpose:
    Replacement for the external "securec" header <securec.h>. Provides only the
    subset used by the kdb sources (memcpy_s / memset_s / sprintf_s / snprintf_s),
    implemented as thin wrappers over the C standard library.

 Notes:
    - The functions return 0 on success (errno_t-like). Call sites generally ignore
      the return value, but invalid arguments are reported as a non-zero result.
    - This is NOT a hardened SafeC implementation; it exists so the project can be
      built and run standalone without the proprietary library.
***********************************************************************************************/
#ifndef KDB_BASE_KDBSECUREC_H_
#define KDB_BASE_KDBSECUREC_H_

#include <cstddef>
#include <cstring>
#include <cstdarg>
#include <cstdio>

#ifndef KDB_SECUREC_ERRNO_T_DEFINED
#define KDB_SECUREC_ERRNO_T_DEFINED
typedef int errno_t;
#endif

inline errno_t memcpy_s(void* dest, size_t destMax, const void* src, size_t count)
{
    if (dest == NULL || src == NULL || count > destMax)
        return -1;
    if (count != 0)
        std::memcpy(dest, src, count);
    return 0;
}

inline errno_t memset_s(void* dest, size_t destMax, int c, size_t count)
{
    if (dest == NULL || count > destMax)
        return -1;
    if (count != 0)
        std::memset(dest, c, count);
    return 0;
}

/* securec: int sprintf_s(char* strDest, size_t destMax, const char* format, ...) */
inline int sprintf_s(char* strDest, size_t destMax, const char* format, ...)
{
    if (strDest == NULL || destMax == 0)
        return -1;

    va_list args;
    va_start(args, format);
    int ret = ::vsnprintf(strDest, destMax, format, args);
    va_end(args);
    return ret;
}

/* securec: int snprintf_s(char* strDest, size_t destMax, size_t count, const char* format, ...) */
inline int snprintf_s(char* strDest, size_t destMax, size_t count, const char* format, ...)
{
    if (strDest == NULL || destMax == 0)
        return -1;

    size_t limit = (count < destMax) ? count : destMax;

    va_list args;
    va_start(args, format);
    int ret = ::vsnprintf(strDest, limit, format, args);
    va_end(args);
    return ret;
}

#endif /* KDB_BASE_KDBSECUREC_H_ */
