/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbClient.h"
#include <blogger.h>
#include "kdbNetworkConfig.h"
#include <defer.h>
#include <kdbProcess.h>

kdbClient::kdbClient()
{
    _port = 0;
    _log = blogger::getinstance();
    _nTimeout = 10;
    _nConnectInterval = 2;
    _nLastConnectTime = 0;
    _isStop = false;
    _isConnecting = false;
}

kdbClient::~kdbClient()
{
    stop();
}

bool kdbClient::init(std::string ip, uint16 port)
{
    blogInfo(_log, "init client,ip=%s,port=%d", ip.c_str(), port);
    {
        kdbAutoLock lock(_lock);
        if (!_ip.empty())
        {
            blogError(_log, "already init,ip=%s,port=%d,newip=%s,newport=%d",
                      _ip.c_str(), _port, ip.c_str(), port);
            return false;
        }
        if (_ptrNeedHandshake || _ptrSession)
        {
            blogError(_log, "check already has init");
            return false;
        }
        _nTimeout = kdbNetworkConfig::getinstance().timeout;
        _nConnectInterval = kdbNetworkConfig::getinstance().connect_interval;
        _ip = ip;
        _port = port;
    }
    if (!connect())
    {
        blogError(_log, "connect failed");
        return false;
    }
    return true;
}

bool kdbClient::run()
{
    kdbAutoLock lock(_lock);
    auto ptrnotice = _notice.lock();
    if (!ptrnotice)
    {
        blogError(_log, "not register notice");
        return false;
    }

    if (_isStop)
    {
        blogError(_log, "already stopped");
        return false;
    }
    _thread = std::thread(&kdbClient::loopWorker, this);
    return true;
}

void kdbClient::kickReconnect()
{
    kdbAutoLock lock(_lock);
    _nLastConnectTime = 0;
}

void kdbClient::stop()
{
    {
        kdbAutoLock lock(_lock);
        if (_isStop)
            return;

        blogInfo(_log, "stop kdb client,ip=%s,port=%d", _ip.c_str(), _port);
        _isStop = true;

        auto ptrNeedHandshake = _ptrNeedHandshake;
        if (ptrNeedHandshake)
        {
            ptrNeedHandshake->close();
            _ptrNeedHandshake.reset();
        }
        auto ptrSession = _ptrSession;
        if (ptrSession)
        {
            ptrSession->close();
            _ptrSession.reset();
        }
    }

    if (_thread.joinable())
        _thread.join();
    blogInfo(_log, "close client,ip=%s,port=%d", _ip.c_str(), _port);
}

bool kdbClient::registerNotice(std::weak_ptr<kdbIClientNotice> notice)
{
    kdbAutoLock lock(_lock);
    if (_notice.lock())
    {
        blogError(_log, "already register notice");
        return false;
    }

    _notice = notice;
    return true;
}

uint32 kdbClient::getNow() const
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void kdbClient::onHandshakeClose(int sfd)
{
    kdbAutoLock lock(_lock);
    if (_ptrNeedHandshake)
    {
        if (_ptrNeedHandshake->getSocket() == sfd)
        {
            _ptrNeedHandshake.reset();
        }
    }

    if (_ptrSession || _ptrNeedHandshake)
        return;

    if (!_isStop)
        connect();
}

void kdbClient::onHandshake(std::shared_ptr<kdbSession> ptrSession)
{
    if (!ptrSession)
        return;

    kdbAutoLock lock(_lock);
    _ptrSession = ptrSession;
    auto ptrnotice = _notice.lock();
    if (ptrnotice)
    {
        ptrSession->registerReleaseCloseNotice(kdbISessionReleaseNotice::shared_from_this());
        ptrnotice->onClientConnected(_ptrSession);
    }
    else
    {
        blogDebug(_log, "check notice is empty when handshake ok");
        ptrSession->close();
        _ptrSession.reset();
    }

    if (_ptrNeedHandshake)
    {
        if (ptrSession->getSocket() == _ptrNeedHandshake->getSocket())
            _ptrNeedHandshake.reset();
    }
}

void kdbClient::onSessionReleaseClose(kdbSession *pSession)
{
    if (pSession == NULL)
        return;
    kdbAutoLock lock(_lock);
    if (_ptrSession)
    {
        if (_ptrSession->sid() == pSession->sid())
            _ptrSession.reset();
    }
    if (_ptrSession || _ptrNeedHandshake)
        return;

    if (!_isStop)
        connect();
}

bool kdbClient::connect()
{
    kdbAutoLock lock(_lock);
    if (_isConnecting)
    {
        blogDebug(_log, "is connectting");
        return false;
    }
    _isConnecting = true;
    defer {
        _isConnecting = false;
    };

    if (_isStop)
    {
        blogWarn(_log, "already stopped");
        return false;
    }
    if (_ip.empty())
    {
        blogError(_log, "connect faield,ip is empty");
        return false;
    }

    // already connected or connectting
    if (_ptrSession || _ptrNeedHandshake)
        return true;

    uint32 now = getNow();
    if (_nLastConnectTime > now)
        _nLastConnectTime = now;
    // 连接间隔期间，等会再连接
    if (_nLastConnectTime+_nConnectInterval > now)
    {
        blogDebug(_log, "connect time interval,lastconnect=%d,now=%d,interval=%d",
                  _nLastConnectTime, now, _nConnectInterval);
        return false;
    }

    _nLastConnectTime = now;

    auto sfd = NetSystem::createClientSocket(_ip.c_str(), _port);
    if (!NetSystem::isSocketValid(sfd))
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "create socket failed,ip=%s,port=%d,error=%s", _ip.c_str(), _port, ec.message().c_str());
        return false;
    }
    blogDebug(_log, "begin connect,ip=%s,port=%d,sfd=%d", _ip.c_str(), _port, sfd);

    auto ptrHandshake = std::shared_ptr<kdbSocketHandshake>(new kdbSocketHandshake(sfd, now));
    if (!ptrHandshake->init(kdbNetworkConfig::getinstance().getClientSslCtx(), kdbIHandshakeNotice::shared_from_this(), false))
    {
        blogError(_log, "init handshake failed,ip=%s,port=%d", _ip.c_str(), _port);
        return false; // 会自动在析构时close
    }

    _ptrNeedHandshake = ptrHandshake;
    return true;
}

void kdbClient::loopWorker()
{
    blogDebug(_log, "begin client worker,ip=%s,port=%d", _ip.c_str(), _port);
    defer {
        blogDebug(_log, "end client worker,ip=%s,port=%d", _ip.c_str(), _port);
        if (!_isStop)
        {
            blogError(_log, "exception of end loop worker,ip=%s,port=%d", _ip.c_str(), _port);
            kdbProcess::getinstance().terminateSelfProcess("dbclient loop worker end error");
        }
    };

    while (!_isStop)
    {
        {
            kdbAutoLock lock(_lock);
            uint32 nSessionUpdateTime = 0;
            auto ptrSession = _ptrSession;
            if (ptrSession)
            {
                nSessionUpdateTime = ptrSession->getLastUpdateTime();
            }
            auto now = getNow();
            auto ptrNeedHandshake = _ptrNeedHandshake;
            if (ptrNeedHandshake)
            {
                if (ptrNeedHandshake->nCreateTime > now || ptrNeedHandshake->nCreateTime+_nTimeout < now)
                {
                    blogDebug(_log, "closing handshake due to timeout or invalid time,ip=%s,port=%d,createTime=%u,now=%u,timeout=%u",
                              _ip.c_str(), _port, ptrNeedHandshake->nCreateTime, now, _nTimeout);
                    ptrNeedHandshake->close();
                    _ptrNeedHandshake.reset();
                }
            }
            if (ptrSession)
            {
                if (nSessionUpdateTime > now || nSessionUpdateTime+_nTimeout < now)
                {
                    blogDebug(_log, "closing session due to timeout or invalid time,sid=%ld,ip=%s,port=%d,updateTime=%u,now=%u,timeout=%u",
                              ptrSession->sid(),
                              _ip.c_str(), _port, nSessionUpdateTime, now, _nTimeout);
                    ptrSession->close();
                    _ptrSession.reset();
                }
            }

            if (!_ptrNeedHandshake && !_ptrSession)
            {
                lock.unlock();
                connect();
            }
        }

        for (int i=0; i<2 && !_isStop; i++)
            ::Sleep(500);
    }
}

std::shared_ptr<kdbClient> kdbClient::createClient(std::string ip, uint16 port)
{
    auto ptr = std::shared_ptr<kdbClient>(new kdbClient());
    if (!ptr->init(ip, port))
        ptr.reset();
    return ptr;
}
