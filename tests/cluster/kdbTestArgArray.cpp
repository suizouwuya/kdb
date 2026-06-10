/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbTestArgArray.h"


ntArgArray::ntArgArray(int argc, const tchar_t* argv[])
    :_argv(argv)
{
    _argc = argc;
    _cursor = 0;
}
string ntArgArray::next(unsigned int jump/*=0*/)
{
    _cursor += jump;
    if (_cursor >= _argc)
        return "";
    return _argv[_cursor++];
}
string ntArgArray::preview(unsigned int jump/*=0*/) const
{
    unsigned int cur = _cursor;
    cur += jump;
    if (cur > _argc)
        return "";
    return _argv[cur];
}
void ntArgArray::previous(unsigned int prevNum/*=1*/)
{
    if (prevNum > _cursor)
        _cursor = 0;
    else
        _cursor -= prevNum;
}
bool ntArgArray::hasNext()
{
    return (_cursor < _argc);
}
void ntArgArray::reset()
{
    _cursor = 0;
}

