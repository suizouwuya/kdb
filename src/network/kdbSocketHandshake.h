/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_NETWORK_KDBSOCKETHANDSHAKE_H_
#define KDB_NETWORK_KDBSOCKETHANDSHAKE_H_

#include "kdbCommon.h"
#include <NetSystem.h>
#include "blog.h"
#include "kdbEpollServer.h"
#include "kdbLock.h"
#include "SslSystem.h"
#include "kdbSession.h"
#include <kdbEnableSharedFromThis.h>

class kdbIHandshakeNotice : public kdbEnableSharedFromThis<kdbIHandshakeNotice>
{
    friend class kdbSocketHandshake;
private:
    // some error to close
    virtual void onHandshakeClose(SOCKET sfd) = 0;
    // success of handshake
    virtual void onHandshake(std::shared_ptr<kdbSession>) = 0;
};

class kdbSocketHandshake : public kdbIEpollEvent
{
    friend class kdbClient;
    friend class kdbServer;
    kdbSocketHandshake() = delete;
    SOCKET  _sfd;
    SSL*    _ssl;
    std::string _ip;
    uint16      _port;
    std::recursive_mutex    _lock;

    kdbSocketHandshake(uint32 sfd_, uint32 tmCreate);
public:
    // 要求超时时间（10s）内握手完成
    uint32  nCreateTime;

    virtual ~kdbSocketHandshake();

    bool init(SSL_CTX* ctx, std::weak_ptr<kdbIHandshakeNotice> notice, bool isServer);

    void close();
    bool isClose() const;

    SOCKET getSocket();

private:
    virtual void onEpollEvent(SOCKET sfd, uint32 events) override;

private:
    void setEvent(uint32 events);
    std::shared_ptr<kdbSession> toSession();

private:
    blog*   _log;
    mutable bool    _isClosed;
    std::weak_ptr<kdbIHandshakeNotice> _notice;
    uint32  _events;
};

#endif /* KDB_NETWORK_KDBSOCKETHANDSHAKE_H_ */
