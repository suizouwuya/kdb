/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_NETWORK_KDBCLIENT_H_
#define KDB_NETWORK_KDBCLIENT_H_
#include "kdbSession.h"
#include "kdbSocketHandshake.h"
#include <blog.h>
#include "kdbCommon.h"
#include <kdbEnableSharedFromThis.h>

class kdbIClientNotice : public kdbEnableSharedFromThis<kdbIClientNotice>
{
    friend class kdbClient;
private:
    // session如需保存，请使用weak_ptr
    virtual void onClientConnected(std::shared_ptr<kdbSession> session) = 0;
};

class kdbClient : public kdbIHandshakeNotice, public kdbISessionReleaseNotice
{
    kdbClient();
    bool init(std::string ip, uint16 port);
public:
    virtual ~kdbClient();

    // createClient -> registerNotice -> run -> stop
    static std::shared_ptr<kdbClient> createClient(std::string ip, uint16 port);
    bool registerNotice(std::weak_ptr<kdbIClientNotice> notice);
    bool run();
    void stop();
    /// Reset connect backoff so loopWorker retries outbound connect immediately.
    void kickReconnect();

private: // event notice
    /////////// kdbIHandshakeNotice ///////////////
    // some error to close
    virtual void onHandshakeClose(SOCKET sfd) override;
    // success of handshake
    virtual void onHandshake(std::shared_ptr<kdbSession>) override;

    ////////// kdbISessionReleaseNotice /////////////////
    virtual void onSessionReleaseClose(kdbSession* pSession) override;

private:
    uint32 getNow() const;
    bool connect();
    void loopWorker();

private:
    std::recursive_mutex        _lock;
    std::shared_ptr<kdbSession> _ptrSession;
    std::shared_ptr<kdbSocketHandshake> _ptrNeedHandshake;
    std::weak_ptr<kdbIClientNotice> _notice;

    std::thread     _thread;
    bool            _isStop;
    bool            _isConnecting;

    uint32          _nTimeout;
    // 连接间隔
    uint32          _nConnectInterval;

    uint32          _nLastConnectTime;

    std::string     _ip;
    uint16          _port;
    blog*           _log;
};

#endif /* KDB_NETWORK_KDBCLIENT_H_ */
