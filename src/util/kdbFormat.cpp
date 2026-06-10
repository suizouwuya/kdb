/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbFormat.h"
#include <stdarg.h>
#include <unistd.h>

void kdbFormat::checkformat(...)
{}



uint32 kdbFormat::formatbin(char *dest,
                 uint32 size,
                 const void *src,
                 uint32 len,
                 const char *fmt/*="%02x"*/)
{
    const unsigned char *csrc = (const unsigned char*) src;
    int sizeWrite = 0;

    for (uint32 i = 0; i < len; i++)
    {
        int res = snprintf(dest + sizeWrite, size - sizeWrite, fmt, csrc[i]);
        if (res <= 0)
            return sizeWrite;
        if ((uint32) res + sizeWrite >= size)
            return size;

        sizeWrite += res;
    }
    return sizeWrite;
}

string kdbFormat::format(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    string str;
    int size = 0;
    {
        va_list apCheck;
        va_copy(apCheck, ap);
        size = vsnprintf(nullptr, 0, fmt, apCheck);
        va_end(apCheck);
    }
    if (size <= 0)
        return string(fmt);

    str.resize(size);
    int ret = vsnprintf((char*)str.data(), size+1, fmt, ap);
    va_end(ap);

    if (ret < 0)
        return string(fmt);
    return str;
}

// format: %02X
string kdbFormat::formatHex(const void* srcOrigin, uint32 len)
{
    const char* src = reinterpret_cast<const char*>(srcOrigin);
    std::string str;
    if (src == NULL || len == 0)
        return str;

    constexpr char HEX_TABLE[] = "0123456789ABCDEF";
    str.resize(len*2+1);
    for (uint32 i=0; i<len; i++)
    {
        const auto byte = static_cast<uint8_t>(src[i]);
        // 高位4位 -> 第一个十六进制字符
        str[i*2] = HEX_TABLE[(byte >> 4) & 0x0F];
        // 低位4位 -> 第二个十六进制字符
        str[i*2+1] = HEX_TABLE[byte & 0x0F];
    }
    return str;
}
