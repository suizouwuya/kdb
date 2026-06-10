/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbConfigUtil.h"
#include <blogger.h>
#include <defer.h>
#include <boost/algorithm/string.hpp>
#include <fstream>
#include <kdbFileUtil.h>
#include <kdbString.h>
#include <fcntl.h>

blog* kdbConfigUtil::_log = blogger::getinstance();

kdbConfigUtil::kdbConfigUtil()
{
    _isInit = false;
    _hasError = false;
    _nextSortIndex = 2;
}

kdbConfigUtil::~kdbConfigUtil()
{
}

bool kdbConfigUtil::init(string path)
{
    if (path.empty())
    {
        blogError(_log, "init failed,config path is empty");
        _hasError = true;
        return false;
    }
    _mapkv.clear();
    _mapKeySortIndex.clear();
    _config = path;
    if (!readini())
        return false;
    _isInit = true;
    return true;
}

bool kdbConfigUtil::getString(const string &key, string &v, bool errorOfEmpty)
{
    if (!_isInit)
    {
        blogError(_log, "not init");
        _hasError = true;
        return false;
    }

    v.clear();
    auto it = _mapkv.find(key);
    if (it == _mapkv.end())
    {
        if (errorOfEmpty)
        {
            blogError(_log, "ini read failed of not found key,path=%s,key=%s",
                      _config.c_str(), key.c_str());
            _hasError = true;
            return false;
        }
        return true;
    }

    v = it->second;
    return true;
}

void kdbConfigUtil::updateSortIndex(const string &seckey)
{
    _mapKeySortIndex.emplace(seckey, nextIndex());
}

string kdbConfigUtil::print() const
{
    string str;
    formatWriteIni(str);
    return str;
}

uint kdbConfigUtil::nextIndex()
{
    return _nextSortIndex++;
}

bool kdbConfigUtil::get(const string &key, bool &v, bool errorOfEmpty)
{
    string vstr;
    if (!get(key, vstr, errorOfEmpty))
        return false;

    if (vstr.empty())
    {
        v = false;
        return true;
    }
    std::transform(vstr.begin(), vstr.end(), vstr.begin(),
            [](unsigned char c) { return std::toupper(c); });

    if (vstr == "TRUE" || vstr == "1" || vstr == "YES" || vstr == "Y" || vstr == "ON")
        v = true;
    else
        v = false;
    return true;
}

bool kdbConfigUtil::get(const string& key, string& v, bool errorOfEmpty)
{
    return getString(key, v, errorOfEmpty);
}

bool kdbConfigUtil::save()
{
    if (!_isInit)
    {
        blogError(_log, "not init");
        _hasError = true;
        return false;
    }
    blogDebug(_log, "save config, path=%s", _config.c_str());
    return writeini();
}

kdbConfigUtil::const_iterator kdbConfigUtil::begin() const
{
    return _mapkv.begin();
}

kdbConfigUtil::const_iterator kdbConfigUtil::end() const
{
    return _mapkv.end();
}

bool kdbConfigUtil::hasKey(const string &key)
{
    if (!_isInit)
    {
        blogError(_log, "not init");
        _hasError = true;
        return false;
    }
    return (_mapkv.count(key) != 0);
}
bool kdbConfigUtil::readini()
{
    std::ifstream file(_config);
    if (!file.is_open())
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "read config failed,path=%s,error=%s",
                  _config.c_str(), ec.message().c_str());
        _hasError = true;
        return false;
    }

    defer {
        file.close();
    };

    string section;
    std::string line;

    auto parseSection = [&](const string& line) {
        string trimmed = line.substr(1, line.size()-2);
        boost::trim(trimmed);
        if (!trimmed.empty()) {
            section = trimmed;
        }
    };

    auto parseKv = [&](const string& line) {
        auto pos = line.find('=');
        if (pos == std::string::npos)
            return;
        string k = line.substr(0, pos);
        string v = line.substr(pos+1);
        boost::trim(k);
        boost::trim(v);
        if (k.empty())
            return;

        if (!section.empty())
            k = section+'.'+k;
        _mapkv[k] = v;
        updateSortIndex(k);
    };

    auto parseLine = [&](const string& line) {
        string trimmed = line;
        boost::trim(trimmed);

        // 处理空行
        if (trimmed.empty())
            return;

        // 处理注释行
        if (trimmed.front() == '#')
            return;

        // 处理section行
        if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
            parseSection(trimmed);
            return;
        }

        // 处理键值对行
        parseKv(trimmed);
    };

    while (std::getline(file, line)) {
        parseLine(line);
    }

    return true;
}
#if 1
bool kdbConfigUtil::writeini()
{
    string str;
    if (!formatWriteIni(str))
        return false;

    // 3. 写入
    bool succ = false;
    defer {
        if (!succ)
            _hasError = true;
    };

    {
        auto file = kdbFile::Open(_config, O_CREAT|O_TRUNC|O_WRONLY);
        if (!file)
            return false;
        file->write(str.data(), str.length());
        file->sync();
        if (file->checkError())
            return false;
    }
    succ = true;
    return true;
}
#else // 不支持保留原顺序
bool kdbConfigUtil::writeini()
{
    std::map<string, string> mapSortkv;
    for (auto& v : _mapkv)
    {
        mapSortkv.emplace(v.first, v.second);
    }

    // no section
    std::vector<string> vecline1;
    // with section
    std::vector<string> vecline2;
    // 当前section
    string section;

    auto splitKey = [&](const string& keyWithSection, string& outSection, string& outKey) {
        auto pos = keyWithSection.find('.');
        if (pos == std::string::npos)
        {
            outSection.clear();
            outKey = keyWithSection;
            return;
        }
        outSection = keyWithSection.substr(0, pos);
        outKey = keyWithSection.substr(pos+1);
    };
    auto addkvLine = [&](std::vector<string>& vec, const string& k, const string& v){
        string line = k + '=' + v;
        vec.push_back(line);
    };

    auto addsectionline = [&](const string& sectionName){
        if (!vecline2.empty())
            vecline2.emplace_back();
        string line = '[' + sectionName + ']';
        vecline2.push_back(line);
    };

    for (auto& kv : mapSortkv)
    {
        string sec, k;
        splitKey(kv.first, sec, k);
        if (sec.empty())
        {
            addkvLine(vecline1, k, kv.second);
            continue;
        }

        if (section != sec)
        {
            addsectionline(sec);
            section = sec;
        }
        addkvLine(vecline2, k, kv.second);
    }
    if (!vecline2.empty() && !vecline1.empty())
        vecline1.emplace_back();

    std::ofstream os(_config);
    if (!os)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "open config for write failed,path=%s,error=%s",
                  _config.c_str(), ec.message().c_str());
        _hasError = true;
        return false;
    }

    // 写入无section的键值对
    for (auto& v : vecline1)
    {
        os << v << '\n';
        if (!os)
        {
            std::error_code ec(errno, std::system_category());
            blogError(_log, "write config failed,path=%s,error=%s",
                      _config.c_str(), ec.message().c_str());
            _hasError = true;
            return false;
        }
    }

    // 写入有section的键值对
    for (auto& v : vecline2)
    {
        os << v << '\n';
        if (!os)
        {
            std::error_code ec(errno, std::system_category());
            blogError(_log, "write config failed,path=%s,error=%s",
                      _config.c_str(), ec.message().c_str());
            _hasError = true;
            return false;
        }
    }
    os.close();
    if (os.fail())
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "close config file failed,path=%s,error=%s",
                  _config.c_str(), ec.message().c_str());
        _hasError = true;
        return false;
    }

    if (!kdbFileUtil::fsyncPath(_config))
    {
        _hasError = true;
        return false;
    }
    return true;
}
#endif

bool kdbConfigUtil::formatWriteIni(string &str) const
{
    // 1. 排序
    struct _Section
    {
        string name;
        // kvidx, <k, v>
        std::map<int, std::pair<string, string>> mapkv;
        void swap(_Section& sec) {
            name.swap(sec.name);
            mapkv.swap(sec.mapkv);
        }
    };
    std::map<uint, _Section> mapSec;
    auto nextIndex = _nextSortIndex+10000;

    {
        std::unordered_map<string, uint> mapSecIndex;
        for (auto& kv : _mapkv)
        {
            string sec, k;
            kdbString::splitWithTrim(kv.first, '.', sec, k);
            if (k.empty())
                sec.swap(k);

            uint kvidx = 0;
            {
                auto it = _mapKeySortIndex.find(kv.first);
                if (it != _mapKeySortIndex.end())
                    kvidx = it->second;
                else
                    kvidx = nextIndex++;
            }

            auto& secIndex = mapSecIndex[sec];
            if (secIndex == 0)
            {
                secIndex = kvidx;
                mapSec[secIndex].name = sec;
            }
            if (secIndex > kvidx)
            {
                _Section& sec1 = mapSec[secIndex];
                _Section& sec2 = mapSec[kvidx];
                sec1.swap(sec2);
                mapSec.erase(secIndex);

                sec2.mapkv[kvidx] = std::make_pair(k, kv.second);
                secIndex = kvidx;
            }
            else
                mapSec[secIndex].mapkv[kvidx] = std::make_pair(k, kv.second);
        }
    }

    // 2. 准备写入数据
    // no section
    std::vector<string> vecline1;
    // with section
    std::vector<string> vecline2;

    auto faddkvLine = [&](std::vector<string>& vec, const string& k, const string& v){
        string line = k + '=' + v;
        vec.push_back(line);
    };
    auto faddsectionline = [&](const string& sectionName){
        if (!vecline2.empty())
            vecline2.emplace_back();
        string line = '[' + sectionName + ']';
        vecline2.push_back(line);
    };

    for (auto& secInfo : mapSec)
    {
        auto& sec = secInfo.second.name;
        if (!sec.empty())
            faddsectionline(sec);
        for (auto& kv : secInfo.second.mapkv)
        {
            auto& k = kv.second.first;
            auto& v = kv.second.second;

            if (sec.empty())
                faddkvLine(vecline1, k, v);
            else
                faddkvLine(vecline2, k, v);
        }
    }
    if (!vecline2.empty() && !vecline1.empty())
        vecline1.emplace_back();
    for (auto& line : vecline1)
    {
        str += line;
        str += "\n";
    }
    for (auto& line : vecline2)
    {
        str += line;
        str += "\n";
    }
    return true;
}

bool kdbConfigUtil::setString(const string& keySrc, const string& valueSrc)
{
    if (!_isInit)
    {
        blogError(_log, "not init");
        _hasError = true;
        return false;
    }
    string k = kdbString::trimCopy(keySrc);
    if (k.empty())
    {
        blogError(_log, "key is empty");
        _hasError = true;
        return false;
    }

    auto v = kdbString::trimCopy(valueSrc);
    blogDebug(_log, "ini set [%s=%s]", k.c_str(), v.c_str());
    _mapkv[k] = v;
    updateSortIndex(k);
    return true;
}

bool kdbConfigUtil::delIfExist(const string &key)
{
    if (!_isInit)
    {
        blogError(_log, "not init");
        _hasError = true;
        return false;
    }

    auto k = kdbString::trimCopy(key);
    blogDebug(_log, "ini delete key [%s]", k.c_str());
    _mapkv.erase(k);
    return true;
}

bool kdbConfigUtil::set(const string& key, string v) {
    return setString(key, v);
}
bool kdbConfigUtil::set(const string& key, const char* v) {
    return setString(key, v);
}

bool kdbConfigUtil::checkError()
{
    auto hasError = _hasError;
    _hasError = false;
    return hasError;
}
