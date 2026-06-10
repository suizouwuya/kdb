/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#include "kdbNetworkConfig.h"
#include <blogger.h>
#include <defer.h>

// 网络超时（连接/消息）
#define _DEFAULT_TIMEOUT    (10)
// 连接间隔
#define _DEFAULT_CONNECT_INTERVAL   (3)

kdbNetworkConfig::kdbNetworkConfig()
{
    timeout = _DEFAULT_TIMEOUT;
    _sslctxClient = NULL;
    _sslctxServer = NULL;
    _log = blogger::getinstance();
    connect_interval = _DEFAULT_CONNECT_INTERVAL;
}

kdbNetworkConfig::~kdbNetworkConfig()
{
    releaseSslCtx();
}

kdbNetworkConfig& kdbNetworkConfig::getinstance()
{
    static kdbNetworkConfig s_instance;
    return s_instance;
}

bool kdbNetworkConfig::initSslCtx()
{
    if (_sslctxClient != NULL && _sslctxServer != NULL)
        return true;

    auto clientctx = SslSystem::createSslCtx(true, sslparam.caFile,
                                             sslparam.certFileClient,
                                             sslparam.keyFileClient,
                                             sslparam.pass, sslparam.ciphers);
    if (clientctx == NULL)
    {
        blogError(_log, "create client ssl ctx failed,cafile=%s,certfile=%s,keyfile=%s,cipher=%s",
                  sslparam.caFile.c_str(),
                  sslparam.certFileClient.c_str(),
                  sslparam.keyFileClient.c_str(),
                  sslparam.ciphers.c_str());
        return false;
    }
    defer {
        if (_sslctxClient != clientctx)
        {
            SslSystem::destroySslCtx(clientctx);
        }
    };

    auto serverctx = SslSystem::createSslCtx(false, sslparam.caFile,
                                             sslparam.certFileServer,
                                             sslparam.keyFileServer,
                                             sslparam.pass, sslparam.ciphers);
    if (serverctx == NULL)
    {
        blogError(_log, "create server ssl ctx failed,cafile=%s,certfile=%s,keyfile=%s,cipher=%s",
                  sslparam.caFile.c_str(),
                  sslparam.certFileServer.c_str(),
                  sslparam.keyFileServer.c_str(),
                  sslparam.ciphers.c_str());
        return false;
    }

    _sslctxClient = clientctx;
    _sslctxServer = serverctx;
    blogDebug(_log, "create ssl ctx success");
    return true;
}

SSL_CTX* kdbNetworkConfig::getServerSslCtx()
{
    if (_sslctxServer == NULL)
        blogError(_log, "ssl ctx server not create");
    return _sslctxServer;
}
SSL_CTX* kdbNetworkConfig::getClientSslCtx()
{
    if (_sslctxClient == NULL)
        blogError(_log, "ssl ctx client not create");
    return _sslctxClient;
}

void kdbNetworkConfig::releaseSslCtx()
{
    if (_sslctxClient != NULL)
    {
        SslSystem::destroySslCtx(_sslctxClient);
        _sslctxClient = NULL;
    }
    if (_sslctxServer != NULL)
    {
        SslSystem::destroySslCtx(_sslctxServer);
        _sslctxServer = NULL;
    }
}
