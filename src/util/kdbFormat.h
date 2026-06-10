/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBFORMAT_H_
#define KDB_UTIL_KDBFORMAT_H_

#include <kdbCommonDefine.h>
#include <sstream>

class kdbFormat
{
public:
    static void checkformat(...) ATTR_PRINTF(1, 2);
    static uint32 formatbin(char *dest,
                            uint32 size,
                            const void *src,
                            uint32 len,
                            const char *fmt/*="%02x"*/);

    static string format(const char* fmt, ...) ATTR_PRINTF(1, 2);
    // format: %02X
    static string formatHex(const void* src, uint32 len);

    template <typename T>
    static string toString(const T& v) {
        std::stringstream ss;
        ss << v;
        return ss.str();
    }
};

#endif /* KDB_UTIL_KDBFORMAT_H_ */
