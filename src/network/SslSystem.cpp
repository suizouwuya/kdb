/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#include "SslSystem.h"

#include <stdio.h>
#include <blogger.h>

#define SSL_SUCCESS 0
#define SSL_ERROR -1
#define SSL_BLOCK -2

SslSystem::SslSystem()
{
}

SslSystem::~SslSystem()
{
}

SSL_CTX* SslSystem::createSslCtx(bool isClient,
                                 const std::string &caFile,
                                 const std::string &certFile,
                                 const std::string &keyFile,
                                 const std::string &pass,
                                 const std::string &ciphers)
{
#ifdef _UT_KDB_
    return (SSL_CTX*)0x1;
#endif

    SSL_CTX *ctx = NULL;

    const SSL_METHOD *method = NULL;
#if OPENSSL_VERSION_NUMBER >= 0x10100000L
    method = isClient ? TLS_client_method() : TLS_server_method();
#else
    method = isClient ? TLSv1_2_client_method() : TLSv1_2_server_method();
#endif

    ctx = SSL_CTX_new(method);
#if OPENSSL_VERSION_NUMBER >= 0x10100000L
    if (ctx) {
        SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
        SSL_CTX_set_max_proto_version(ctx, TLS1_2_VERSION);
    }
#endif
    if (ctx == NULL)
    {
        blogError(blogger::getinstance(), "SslSystem::initSSL failed, ctx is NULL");
        return NULL;
    }

    bool succ = false;
    do
    {
        if (ctxLoadCAFile(ctx, caFile) != SSL_SUCCESS)
            break;
        if (ctxLoadCerficationFile(ctx, certFile, keyFile, pass) != SSL_SUCCESS)
            break;
        if (setCtxVerifyMode(ctx,
                          SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT)
                != SSL_SUCCESS)
            break;
        if (setCtxHandShackMode(ctx, SSL_MODE_AUTO_RETRY) != SSL_SUCCESS)
            break;
        if (setCtxCipherList(ctx, ciphers) != SSL_SUCCESS)
            break;

        succ = true;
    } while (0);

    if (!succ)
    {
        SSL_CTX_free(ctx);
        blogError(blogger::getinstance(), "init ssl ctx failed");
        return NULL;
    }

    return ctx;
}
void SslSystem::destroySslCtx(SSL_CTX* sslCtx)
{
#ifdef _UT_KDB_
    return;
#endif
    SSL_CTX_free(sslCtx);
}
SSL* SslSystem::createSsl(SSL_CTX* ctx, SOCKET sfd, bool isServer)
{
#ifdef _UT_KDB_
    return (SSL*)0x1;
#endif
    SSL* ssl = SSL_new(ctx);
    blogDebug(blogger::getinstance(), "create ssl,ssl=%p,isserver=%d", ssl, isServer);

    bool succ = false;
    do
    {
        if (ssl == NULL)
        {
            blogError(blogger::getinstance(), "SSL_new return NULL");
            break;
        }

        SSL_set_fd(ssl, sfd);

        if (!sslSetHandshakeMode(ssl, isServer))
        {
            blogError(blogger::getinstance(), "ssl set hand shake failed,isserver=%d", isServer);
            break;
        }
        succ = true;
    } while (0);

    if (!succ)
    {
        destroySsl(ssl);
        ssl = NULL;
    }

    return ssl;
}
void SslSystem::destroySsl(SSL* ssl)
{
#ifdef _UT_KDB_
    return;
#endif
    blogDebug(blogger::getinstance(), "destroy ssl,ssl=%p", ssl);
    SSL_free(ssl);
}

bool SslSystem::sslSetHandshakeMode(SSL* ssl, bool isServer)
{
    if (isServer)
        SSL_set_accept_state(ssl);
    else
        SSL_set_connect_state(ssl);
    return true;
}
int SslSystem::ctxLoadCAFile(SSL_CTX *ctx, const std::string& caFile)
{
    if (SSL_CTX_load_verify_locations(ctx, caFile.c_str(), 0) != 1)
    {
        blogError(blogger::getinstance(), "SslSystem::SetCipherList, %s, set failed",
                              caFile.c_str());
        return SSL_ERROR;
    }
    if (SSL_CTX_set_default_verify_paths(ctx) != 1)
    {
        blogError(blogger::getinstance(),
                "Call to SSL_CTX_set_default_verify_paths failed");
        return SSL_ERROR;
    }
    blogDebug(blogger::getinstance(), "SslSystem::LoadCAFile, %s, successfule",
                          caFile.c_str());
    return SSL_SUCCESS;
}

int SslSystem::ctxLoadCerficationFile(SSL_CTX *ctx,
                                       const std::string &certFile,
                                       const std::string &keyFile,
                                       const std::string &key)
{
    SSL_CTX_set_default_passwd_cb_userdata(ctx, (void*) key.c_str());
    blogDebug(blogger::getinstance(), "set key passwd successful");


    if (SSL_CTX_use_certificate_file(ctx, certFile.c_str(), SSL_FILETYPE_PEM)
            != 1)
    {
        blogError(blogger::getinstance(),
                "SslSystem::LoadCerficationFile, %s, load failed",
                certFile.c_str());
        return SSL_ERROR;
    }

    if (SSL_CTX_use_PrivateKey_file(ctx, keyFile.c_str(), SSL_FILETYPE_PEM)
            != 1)
    {
        ERR_print_errors_fp(stdout);
        blogError(blogger::getinstance(),
                "SslSystem::LoadCerficationFile, %s, load failed",
                keyFile.c_str());
        return SSL_ERROR;
    }

    if (SSL_CTX_check_private_key(ctx) != 1)
    {
        blogError(blogger::getinstance(),
                "SslSystem::LoadCerficationFile, %s, check failed",
                keyFile.c_str());
        return SSL_ERROR;
    }
    return SSL_SUCCESS;
}

int SslSystem::setCtxHandShackMode(SSL_CTX *ctx, int mode)
{
    SSL_CTX_set_mode(ctx, mode);
    return SSL_SUCCESS;
}

int SslSystem::setCtxVerifyMode(SSL_CTX *ctx, int mode)
{
    SSL_CTX_set_verify(ctx, mode, 0);
    return SSL_SUCCESS;
}

int SslSystem::setCtxCipherList(SSL_CTX *ctx, const std::string& cpList)
{
    if (SSL_CTX_set_cipher_list(ctx, cpList.c_str()) == 0)
    {
        blogError(blogger::getinstance(), "SslSystem::SetCipherList, %s, set failed",
                              cpList.c_str());
        return SSL_ERROR;
    }
    return SSL_SUCCESS;
}


