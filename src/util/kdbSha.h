/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBSHA_H_
#define KDB_UTIL_KDBSHA_H_

// Keep the low-level SHA256_CTX API usable on OpenSSL >= 3.0: its serialized
// state (save()/reset) is persisted to disk for redo/snapshot integrity, so we
// must not migrate to the opaque EVP API. Suppress the deprecation attributes
// instead. Must be defined before any <openssl/...> header is included.
#ifndef OPENSSL_SUPPRESS_DEPRECATED
#define OPENSSL_SUPPRESS_DEPRECATED
#endif

#include <kdbprec.h>
#include <openssl/sha.h>
#include <blog.h>

class kdbSha
{
public:
    kdbSha();
    // 预估112字节
    kdbSha(const string& data);
    kdbSha(const kdbSha& sha);
    virtual ~kdbSha();

public:
    void update(const void* input, size_t len);
    void update(const string& str);

    // @return  二进制，32字节，非可见字符
    string calcuHash() const;
    // @return  十六进制，可见字符，64字节
    string calcuHashHex() const;
    static string toHex(const string& hash);

    // 二进制数组，预估112字节
    // 入参仅来自于 save函数返回值
    // @param   data    use from save return
    // @see save
    bool reset(const string& data);
    void reset();
    // 二进制数组，仅用于保存+调用reset使用
    // @return  reset(@return data)
    string save() const;

    // 一般情况下不需要检查错误，除非内存问题才会导致错误
    // get && reset error
    bool checkError();
private:
    static blog*    _log;
    SHA256_CTX*     _ctx;
    mutable bool    _hasError;
};

#endif /* KDB_UTIL_KDBSHA_H_ */
