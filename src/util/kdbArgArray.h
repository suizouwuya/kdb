/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBARGARRAY_H_
#define KDB_UTIL_KDBARGARRAY_H_

#include <kdbprec.h>
#include <unordered_map>
#include <unordered_set>
#include <blog.h>

class kdbArgArray
{
public:
    kdbArgArray(int argc, const tchar_t* argv[]);
    // 向后几个
    string next(unsigned int jump=0);
    // 预览
    string preview(unsigned int jump=0) const;
    // 向前几个
    void previous(unsigned int prevNum=1);

    bool hasNext();
    // @return  cursor
    uint reset();
    void set(uint cursor);

    // --key or key or --key=xxxxx
    bool hasKey(const string& key);
    template <typename T>
    bool getValue(const string& k, T& v);
    bool getValue(const string& k, string& v);
private:
    unsigned int    _argc;
    const tchar_t** _argv;
    unsigned int    _cursor;

    std::unordered_map<string, string>  _mapParam;
    std::unordered_set<string>          _setParam;
};

template <typename T>
bool kdbArgArray::getValue(const string& k, T& v)
{
    string str;
    if (!getValue(k, str))
        return false;

    std::stringstream ss(str);
    if (ss >> v)
        return true;
    return false;
}

#endif /* KDB_UTIL_KDBARGARRAY_H_ */
