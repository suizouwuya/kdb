/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "BufferFormat.h"
#include "kdbFormat.h"
#include <stdarg.h>
#include <cstdarg>

kdbBufferFormat::kdbBufferFormat()
{
    _buf = _stackbuf;
    _size = sizeof(_stackbuf);
    _len = 0;
}
kdbBufferFormat::kdbBufferFormat(uint32 size)
{
    _vbuf.resize(size);
    _buf = _vbuf.data();
    _size = size;
    _len = 0;
}

kdbBufferFormat::kdbBufferFormat(char* buf, uint32 size):
        _buf(buf),_size(size),_len(0)
{
    _buf[_len] = '\0';
}
bool kdbBufferFormat::format(const char* fmt, ...)
{
    if (_size <= _len+1)
        return false;

    va_list ap;
    va_start(ap, fmt);
    int ret = vsnprintf(_buf+_len, _size-_len, fmt, ap);
    va_end(ap);

    if (ret <= 0)
        return false;
    _len += ret;
    if (_len >= _size)
        _len = _size - 1;
    _buf[_len] = '\0';
    return true;
}
bool kdbBufferFormat::formatbin(const void* src, uint32 len, const char* fmt/*="%02x"*/)
{
    if (_size <= _len+1)
        return false;

    int ret = kdbFormat::formatbin(_buf+_len, _size-_len, src, len, fmt);

    if (ret <= 0)
        return false;
    _len += ret;
    if (_len >= _size)
        _len = _size - 1;
    _buf[_len] = '\0';
    return true;
}
void kdbBufferFormat::clear()
{
    _len = 0;
    if (_buf != NULL)
        _buf[0] = '\0';
}
bool kdbBufferFormat::isfull() const
{
    return (_len+1 >= _size);
}
