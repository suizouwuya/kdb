/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_BUFFERFORMAT_H_
#define KDB_UTIL_BUFFERFORMAT_H_

#include "kdbCommonDefine.h"

class kdbBufferFormat
{
public:
    kdbBufferFormat();
    kdbBufferFormat(uint32 size);
    kdbBufferFormat(char* buf, uint32 size);

    // 会自动后移，多次format不会覆盖
    bool format(const char* fmt, ...) ATTR_PRINTF(2, 3);
    bool formatbin(const void* src, uint32 len, const char* fmt="%02x");
    const char* str() const { return _buf; }
    uint32 len() const {return _len;}

    void clear();
    bool isfull() const ;

public: //operator
    template <typename T>
    kdbBufferFormat& operator<<(T n)
    {
        formattype(n);
        return *this;
    }

    //todo unformat

    inline bool formattype(int8 n) { return format("%d", n); }
    inline bool formattype(int16 n) { return format("%d", n); }
    inline bool formattype(int32 n) { return format("%d", n); }
    inline bool formattype(int64 n) { return format("%ld", n); }
    inline bool formattype(uint8 n) { return format("%u", n); }
    inline bool formattype(uint16 n) { return format("%u", n); }
    inline bool formattype(uint32 n) { return format("%u", n); }
    inline bool formattype(uint64 n) { return format("%lu", n); }

    inline bool formattype(const char* sz) { return format("%s", sz); }
    inline bool formattype(std::string& str) { return format("%s", str.c_str()); }
private:
    char                _stackbuf[1024];
    std::vector<char>   _vbuf;
    char*   _buf;
    uint32  _size;
    uint32  _len;
};


#endif /* KDB_UTIL_BUFFERFORMAT_H_ */
