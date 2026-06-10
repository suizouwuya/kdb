/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_NETWORK_KDBNETWORKCONFIG_H_
#define KDB_NETWORK_KDBNETWORKCONFIG_H_

#include <string>
#include "kdbCommon.h"
#include "SslSystem.h"
#include <kdbLock.h>
#include <blog.h>

class kdbNetworkConfig
{
    kdbNetworkConfig();
    ~kdbNetworkConfig();

public:
    uint32      timeout; // 网络超时时间，单位秒
    uint32      connect_interval; // 连接间隔时长，单位秒
    SSL_SYS::SslParam   sslparam;

public:
    static kdbNetworkConfig& getinstance();

    // 可以重入, return true
    bool initSslCtx();
    SSL_CTX* getServerSslCtx();
    SSL_CTX* getClientSslCtx();
    void releaseSslCtx();
private:
    kdbLock _lockSslCtx;
    SSL_CTX*    _sslctxServer;
    SSL_CTX*    _sslctxClient;
    blog*       _log;
};



#endif /* KDB_NETWORK_KDBNETWORKCONFIG_H_ */
