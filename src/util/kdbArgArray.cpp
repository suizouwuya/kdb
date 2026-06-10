/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include <kdbArgArray.h>

kdbArgArray::kdbArgArray(int argc, const tchar_t* argv[])
    :_argv(argv)
{
    _argc = argc;
    _cursor = 0;

    for (int i=1; i<argc; i++)
    {
        string param = argv[i];

        _setParam.emplace(param);
        if (param.size() >= 2 && param[0] == '-')
        {
            int beginpos = 1;
            if (param[1] == '-')
                beginpos = 2;

            auto pos = param.find('=', beginpos);
            if (pos != std::string::npos)
            {
                _mapParam.emplace(param.substr(beginpos, pos-beginpos), param.substr(pos+1));
                _mapParam.emplace(param.substr(0, pos), param.substr(pos+1));
            }
            else
            {
                _mapParam.emplace(param.substr(0), "");
                _mapParam.emplace(param.substr(beginpos), "");
            }
        }
    }
}
string kdbArgArray::next(unsigned int jump/*=0*/)
{
    _cursor += jump;
    if (_cursor >= _argc)
        return "";
    return _argv[_cursor++];
}
string kdbArgArray::preview(unsigned int jump/*=0*/) const
{
    unsigned int cur = _cursor;
    cur += jump;
    if (cur > _argc)
        return "";
    return _argv[cur];
}
void kdbArgArray::previous(unsigned int prevNum/*=1*/)
{
    if (prevNum > _cursor)
        _cursor = 0;
    else
        _cursor -= prevNum;
}
bool kdbArgArray::hasNext()
{
    return (_cursor < _argc);
}
uint kdbArgArray::reset()
{
    auto cur = _cursor;
    _cursor = 0;
    return cur;
}

void kdbArgArray::set(uint cursor)
{
    if (cursor < _argc)
        _cursor = cursor;
    else
        _cursor = _argc;
    return;
}

bool kdbArgArray::hasKey(const string &key)
{
    return ((_setParam.count(key) != 0) || (_mapParam.count(key) != 0));
}

bool kdbArgArray::getValue(const string &k, string &v)
{
    auto it = _mapParam.find(k);
    if (it == _mapParam.end())
        return false;
    v = it->second;
    return true;
}
