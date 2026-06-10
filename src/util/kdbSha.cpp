/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
// Defined before any <openssl/...> include so SHA256_Init/Update/Final keep
// working without OpenSSL 3.0 deprecation warnings (see kdbSha.h for rationale).
#ifndef OPENSSL_SUPPRESS_DEPRECATED
#define OPENSSL_SUPPRESS_DEPRECATED
#endif
#include <kdbSha.h>
#include <openssl/sha.h>
#include <blogger.h>
#include <kdbFormat.h>

blog* kdbSha::_log = blogger::getinstance();

kdbSha::kdbSha()
    : _ctx(nullptr)
{
    _hasError = false;
    _ctx = new SHA256_CTX;
    if (_ctx == nullptr)
        _hasError = true;
    SHA256_Init(_ctx);
}

kdbSha::~kdbSha()
{
    if (_ctx != nullptr)
        delete _ctx;
    _ctx = nullptr;
}

kdbSha::kdbSha(const string &data)
    : _ctx(nullptr)
{
    _hasError = false;
    _ctx = new SHA256_CTX;
    if (_ctx == nullptr)
        _hasError = true;

    reset(data);
}

kdbSha::kdbSha(const kdbSha &sha)
    : _ctx(nullptr)
{
    _hasError = false;
    _ctx = new SHA256_CTX;
    if (_ctx == nullptr)
        _hasError = true;
    auto data = sha.save();
    reset(data);
}

bool kdbSha::reset(const string& str)
{
    if (_ctx == nullptr)
    {
        blogError(_log, "check sha256 ctx pointer is null");
        _hasError = true;
        return false;
    }
    if (str.empty())
    {
        reset();
        return true;
    }
    if (str.size() != sizeof(SHA256_CTX))
    {
        blogError(_log, "sha reset error,str size not match,need=%ld,size=%ld",
                  sizeof(SHA256_CTX), str.size());
        _hasError = true;
        return false;
    }
    memcpy(_ctx, str.data(), str.size());
    return true;
}

void kdbSha::reset()
{
    if (_ctx == nullptr)
    {
        _hasError = true;
        return;
    }
    SHA256_Init(_ctx);
}

void kdbSha::update(const void*input, size_t len)
{
    if (_ctx == nullptr)
    {
        _hasError = true;
        return;
    }
    SHA256_Update(_ctx, (const unsigned char*)input, len);
}

void kdbSha::update(const string &str)
{
    update(str.data(), str.size());
}

string kdbSha::calcuHash() const
{
    if (_ctx == nullptr)
    {
        _hasError = true;
        return string();
    }

    SHA256_CTX tmpctx;
    memcpy(&tmpctx, _ctx, sizeof(tmpctx));

    string str(SHA256_DIGEST_LENGTH, '\0');
    if (SHA256_Final((unsigned char*)str.data(), &tmpctx) != 1)
    {
        blogError(_log, "SHA256_Final failed");
        _hasError = true;
        return string();
    }
    return str;
}

string kdbSha::calcuHashHex() const
{
    auto data = calcuHash();
    if (data.empty())
        return data;

    return toHex(data);
}

string kdbSha::toHex(const string &hash)
{
    return kdbFormat::formatHex(hash.data(), hash.size());
}

string kdbSha::save() const
{
    if (_ctx == nullptr)
    {
        _hasError = true;
        blogError(_log, "check sha256 ctx pointer is null");
        return "";
    }
    string str((const char*)_ctx, sizeof(SHA256_CTX));
    return str;
}

bool kdbSha::checkError()
{
    auto hasError = _hasError;
    _hasError = false;
    return hasError;
}
