/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_NETWORK_KDBSESSION_H_
#define KDB_NETWORK_KDBSESSION_H_

#include "kdbCommon.h"
#include <ByteBuffer32.h>
#include "SslSystem.h"
#include <blog.h>
#include "kdbEpollServer.h"
#include <kdbLock.h>
#include <kdbEnableSharedFromThis.h>

class kdbSession;
class kdbISessionNotice : public kdbEnableSharedFromThis<kdbISessionNotice>
{
    friend class kdbSession;
private:
    // @param   bfRecv  可以随意使用
    virtual void onSessionRecv(kdbSession*, ByteBuffer32& bfRecv) = 0;
    virtual void onSessionClose(kdbSession*) = 0;
};
class kdbISessionReleaseNotice : public kdbEnableSharedFromThis<kdbISessionReleaseNotice>
{
    friend class kdbSession;
private:
    // 需要释放时调用
    virtual void onSessionReleaseClose(kdbSession*) = 0;
};

class kdbSession : public kdbIEpollEvent
{
    friend class kdbSocketHandshake;
    friend class kdbServer;
    friend class kdbClient;
protected:
    kdbSession();
    bool init(SOCKET sfd, SSL* ssl, const string& ip, uint16 port);
    // 支持多个注册
    bool registerReleaseCloseNotice(std::weak_ptr<kdbISessionReleaseNotice> notice);

public:
    virtual ~kdbSession();

    SOCKET getSocket() const;
    uint64 sid() const;
    bool isClosed() const;
    const kdbEndpoint& getendpoint() const;

    bool send(ByteBuffer32& bf);
    // 仅支持一个注册
    // 注意防止嵌套
    bool registerNotice(std::weak_ptr<kdbISessionNotice> notice);

    void close();

    uint32 getLastUpdateTime() const;

private:
    static uint64 nextSid();
private:
    virtual void onEpollEvent(SOCKET sfd, uint32 events) override;

private:
    bool recv();
    bool send();

    void noticeRecv();

    uint32 getNow() const;

private:
    uint64  _sid;
    SOCKET  _sfd;
    SSL*    _ssl;
    uint32  _events;
    bool    _isClosed;
    kdbEndpoint _endpoint;

    ByteBuffer32    _bfRecv;
    ByteBuffer32    _bfSend;
    blog*   _log;

    mutable std::recursive_mutex        _lockRecursive;
    std::weak_ptr<kdbISessionNotice> _noticeNormal;
    std::vector<std::weak_ptr<kdbISessionReleaseNotice>>    _noticeRelease;

    uint32  _lastUpdateTime;
};

#endif /* KDB_NETWORK_KDBSESSION_H_ */
