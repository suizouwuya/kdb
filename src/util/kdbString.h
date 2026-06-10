/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBSTRING_H_
#define KDB_UTIL_KDBSTRING_H_

#include <kdbprec.h>
#include <string>
#include <sstream>

class kdbString
{
public:
    // @return  -1: args未完全赋值
    //          =0: 完成
    //          1: str未读完
    template<typename... Args>
    static int split(const std::string& str, char sign, Args&... args);
    template<typename... Args>
    static int splitWithTrim(const std::string& str, char sign, Args&... args);

    static void trim(string& str);
    static string trimCopy(const string& str);

    // 忽略大小写比较字符串
    static bool iequals(const string& a, const string& b);

private:
    template<typename T, typename... Args>
    static int splitStringStream(bool isTrim, std::istringstream& iss, char sign, T& arg, Args&... args);
    template<typename... Args>
    static int splitStringStream(bool isTrim, std::istringstream& iss, char sign, string& arg, Args&... args);
    static int splitStringStreamString(bool isTrim, std::istringstream& iss, char sign, string& arg);
    static int splitStringStream(bool isTrim, std::istringstream& iss, char sign){return 0;}
};

template<typename... Args>
int kdbString::split(const std::string& str, char sign, Args&... args)
{
    std::istringstream iss(str);
    return splitStringStream(false, iss, sign, args...);
}
template<typename... Args>
int kdbString::splitWithTrim(const std::string& str, char sign, Args&... args)
{
    std::istringstream iss(str);
    return splitStringStream(true, iss, sign, args...);
}
template<typename T, typename... Args>
int kdbString::splitStringStream(bool isTrim, std::istringstream& iss, char sign, T& arg, Args&... args)
{
    std::string token;
    if (std::getline(iss, token, sign)) {
        std::istringstream token_stream(token);
        token_stream >> arg;
    }
    if (sizeof...(Args) == 0)
        return (iss.peek() == EOF)?0:1;
    if (iss.peek() == EOF)
        return -1;
    return splitStringStream(isTrim, iss, sign, args...);
}
template<typename... Args>
int kdbString::splitStringStream(bool isTrim, std::istringstream& iss, char sign, string& arg, Args&... args)
{
    if (sizeof...(Args) == 0)
        return splitStringStreamString(isTrim, iss, sign, arg);

    if (std::getline(iss, arg, sign)) {
        if (isTrim)
            trim(arg);
    }
    if (iss.peek() == EOF)
        return -1;
    return splitStringStream(isTrim, iss, sign, args...);
}


#endif /* KDB_UTIL_KDBSTRING_H_ */
