/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#ifndef KDB_SSLSYSTEM_H_
#define KDB_SSLSYSTEM_H_

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <string>

#include <NetSystem.h>


namespace SSL_SYS{

struct SslParam
{
    std::string     caFile;
    std::string     certFileServer;
    std::string     keyFileServer;
    std::string     certFileClient;
    std::string     keyFileClient;
    std::string     pass;
    std::string     ciphers;
};

enum ESslHandshakeReturn
{
    _SSLRETURN_HANDSHAKE_SUCC       = 0,
    _SSLRETURN_HANDSHAKE_WANT_READ  = 1,
    _SSLRETURN_HANDSHAKE_WANT_WRITE = 2,
};
}

class SslSystem
{
public:
    SslSystem();
    virtual ~SslSystem();

    // pass 需要保存，否则会溢出
    static SSL_CTX* createSslCtx(bool isClient,
                                 const std::string &caFile,
                                 const std::string &certFile,
                                 const std::string &keyFile,
                                 const std::string &pass,
                                 const std::string &ciphers);
    static void destroySslCtx(SSL_CTX* sslCtx);

    static SSL* createSsl(SSL_CTX* ctx, SOCKET sfd, bool isServer);
    static void destroySsl(SSL* ssl);

private:
    static bool sslSetHandshakeMode(SSL* ssl, bool isServer);

    static int ctxLoadCAFile(SSL_CTX *ctx, const std::string &caFile);

    // key 需要保存，否则会溢出
    static int ctxLoadCerficationFile(SSL_CTX *ctx,
                                   const std::string &certFile,
                                   const std::string &keyFile,
                                   const std::string &key);
    static int setCtxHandShackMode(SSL_CTX *ctx, int mode);
    static int setCtxVerifyMode(SSL_CTX *ctx, int mode);
    static int setCtxCipherList(SSL_CTX *ctx, const std::string &cpList);
};

#endif /* KDB_SSLSYSTEM_H_ */
