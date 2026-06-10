/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_NETWORK_KDBSERVER_H_
#define KDB_NETWORK_KDBSERVER_H_

#include "kdbCommon.h"
#include <NetSystem.h>
#include "blog.h"
#include "kdbEpollServer.h"
#include "kdbLock.h"
#include <unordered_map>
#include "SslSystem.h"
#include "kdbSocketHandshake.h"
#include <kdbEnableSharedFromThis.h>

class kdbIServerNotice : virtual public kdbEnableSharedFromThis<kdbIServerNotice>
{
    friend class kdbServer;
private:
    // session如需保存，请使用weak_ptr
    virtual void onServerConnected(std::shared_ptr<kdbSession> session) = 0;
};

class kdbServer : public kdbIEpollEvent, public kdbIHandshakeNotice, public kdbISessionReleaseNotice
{
    kdbServer();
    bool init(std::string ip, uint16 port);
public:
    virtual ~kdbServer();

    // createServer -> registerSocket -> run -> close
    static std::shared_ptr<kdbServer> createServer(std::string ip, uint16 port);

    // void (int fd)
    // 返回已经握手的socket
    // need call before run
    bool registerSessionNotice(std::weak_ptr<kdbIServerNotice> notice);

    bool run();
    void close();

private:
    ////////// kdbIEpollEvent /////////////////
    virtual void onEpollEvent(SOCKET sfd, uint32 events) override;

    ////////// kdbIHandshakeNotice /////////////////
    // some error to close
    virtual void onHandshakeClose(SOCKET sfd) override;
    // success of handshake
    virtual void onHandshake(std::shared_ptr<kdbSession> session) override;

    ////////// kdbISessionReleaseNotice /////////////////
    virtual void onSessionReleaseClose(kdbSession* pSession) override;

private:
    void loopClearTimeout();

    void onAccept(uint32 events);

    uint32 getNow() const;

    void clearTimeoutHandshake();
    void clearTimeoutSession();

private:
    SOCKET  _sfdServer;
    blog*   _log;

    std::thread _threadClearTimeout;
    bool        _isStop;
    uint32      _nTimeout;
    kdbEndpoint _bindaddr;

    std::recursive_mutex    _lockNeedHandshake;
    // 只负责握手，握手完成 ->
    // <SOCKET, last update time>
    std::unordered_map<SOCKET, std::shared_ptr<kdbSocketHandshake>>  _mapNeedHandshake;

    std::recursive_mutex    _lockSession;
    // 慎用for循环，因为会有recursive问题
    // <sid, >
    std::unordered_map<uint64, std::shared_ptr<kdbSession> >    _mapSession;

    std::weak_ptr<kdbIServerNotice> _noticeServer;
};

#endif /* KDB_NETWORK_KDBSERVER_H_ */
