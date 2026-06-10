/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBCONFIGUTIL_H_
#define KDB_UTIL_KDBCONFIGUTIL_H_

#include <kdbprec.h>
#include <blog.h>
#include <sstream>

class kdbConfigUtil
{
public:
    using const_iterator = typename std::unordered_map<string, string>::const_iterator;
public:
    kdbConfigUtil();
    virtual ~kdbConfigUtil();

    bool init(string path);

    bool hasKey(const string& key);

    template <typename T>
    bool get(const string& key, T& v, bool errorOfEmpty=true);
    bool get(const string& key, bool& v, bool errorOfEmpty=true);
    bool get(const string& key, string& v, bool errorOfEmpty=true);

    // without save
    template <typename T>
    bool set(const string& key, T v) {
        return setString(key, std::to_string(v));
    }
    bool set(const string& key, string v);
    bool set(const string& key, const char* v);

    // @return  false: error
    //          true: not exist || delete
    // @see need call save()
    bool delIfExist(const string& key);

    bool save();

    const_iterator begin() const;
    const_iterator end() const;

    string print() const;

    // check && reset error
    // @return  true: hasError
    bool checkError();
private:
    bool readini();
    bool writeini();

    bool formatWriteIni(string& str) const;

    bool setString(const string& key, const string& v);
    bool getString(const string& key, string& v, bool errorOfEmpty=true);

    void updateSortIndex(const string& seckey);
    uint nextIndex();

private:
    static blog*    _log;

private:
    string      _config;

    // <sec key, value>
    std::unordered_map<string, string>  _mapkv;
    bool        _isInit;
    bool        _hasError;

    // [1, ...]
    uint        _nextSortIndex;
    // 插入顺序
    // <seck, index of _nextIndex>
    std::unordered_map<string, uint> _mapKeySortIndex;
};

template <typename T>
bool kdbConfigUtil::get(const string& key, T& v, bool errorOfEmpty/*=true*/) {
    string str;
    if (!getString(key, str, errorOfEmpty))
        return false;
    if (str.empty() && !errorOfEmpty)
        return true;
    std::stringstream ss(str);
    if (ss >> v)
        return true;
    blogError(_log, "config value type not type %s,path=%s,key=%s,value=%s",
              typeid(v).name(),
              _config.c_str(), key.c_str(), str.c_str());
    return false;
}

#endif /* KDB_UTIL_KDBCONFIGUTIL_H_ */
