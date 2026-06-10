/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbServer.h"
#include <NetSystem.h>
#include "blogger.h"
#include "kdbEpollServer.h"
#include <defer.h>
#include "kdbNetworkConfig.h"
#include "kdbSocketHandshake.h"
#include <kdbProcess.h>

kdbServer::kdbServer()
{
    _log = blogger::getinstance();
    _sfdServer = INVALID_SOCKET;
    _isStop = false;
    _nTimeout = 10;
}

kdbServer::~kdbServer()
{
    close();
}

bool kdbServer::init(std::string ip, uint16 port)
{
    if (_sfdServer != -1)
    {
        blogError(_log, "already init,sd=%d", _sfdServer);
        return false;
    }
    auto sfd = NetSystem::createServerSocket(ip.c_str(), port);
    if (!NetSystem::isSocketValid(sfd))
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "create socket failed,ip=%s,port=%d,error=%s", ip.c_str(), port, ec.message().c_str());
        return false;
    }

    _bindaddr.ip = ip;
    _bindaddr.port = port;

    _sfdServer = sfd;
    _nTimeout = kdbNetworkConfig::getinstance().timeout;

    return true;
}

bool kdbServer::run()
{
    if (_isStop)
    {
        blogError(_log, "already stopped");
        return false;
    }
    if (_sfdServer == INVALID_SOCKET)
    {
        blogError(_log, "sfd server is invalid");
        return false;
    }

    uint32 events = EPOLLIN | EPOLLET;
    events = NetSystem::addEpollEventError(events);
    if (!kdbEpollServer::getinstance().addSocket(_sfdServer, events, kdbIEpollEvent::shared_from_this()))
    {
        blogError(_log, "add sfd to epoll failed");
        return false;
    }

    _threadClearTimeout = std::thread(&kdbServer::loopClearTimeout, this);
    return true;
}

void kdbServer::close()
{
    {
        kdbAutoLock lock(_lockNeedHandshake);
        if (_isStop)
            return;
        blogInfo(_log, "close kdb server,ip=%s,port=%d", _bindaddr.ip.c_str(), _bindaddr.port);
        _isStop = true;
    }

    kdbEpollServer::getinstance().delSocket(_sfdServer);
    {
        kdbAutoLock lock(_lockNeedHandshake);
        std::unordered_map<SOCKET, std::shared_ptr<kdbSocketHandshake>>  mapNeedHandshake;
        mapNeedHandshake.swap(_mapNeedHandshake);
        for (auto& v : mapNeedHandshake)
        {
            v.second->close();
        }
    }
    {
        kdbAutoLock lock(_lockSession);
        std::unordered_map<uint64, std::shared_ptr<kdbSession> > mapSession;
        mapSession.swap(_mapSession);
        for (auto& v : mapSession)
        {
            v.second->close();
        }
    }

    if (_sfdServer != INVALID_SOCKET)
    {
        NetSystem::closeSocket(_sfdServer);
        _sfdServer = INVALID_SOCKET;
    }

    if (_threadClearTimeout.joinable())
        _threadClearTimeout.join();
}

void kdbServer::onEpollEvent(int sfd, uint32 events)
{
    if (_isStop)
        return;

    if (sfd == _sfdServer)
        return onAccept(events);
}

void kdbServer::loopClearTimeout()
{
    blogDebug(_log, "begin server worker");
    defer {
        blogDebug(_log, "end server worker");
        if (!_isStop)
        {
            blogError(_log, "error of end server worker");
            kdbProcess::getinstance().terminateSelfProcess("thread end error,kdb server - clear timeout");
        }
    };

    while (!_isStop)
    {
        clearTimeoutHandshake();
        clearTimeoutSession();

        // sleep 3s
        for (int i=0; i<3*2 && !_isStop; i++)
        {
            ::Sleep(500);
        }
    }
}

void kdbServer::onAccept(uint32 events)
{
    blogDebug(_log, "on event,events=%d", events);

    if (events & EPOLLIN)
    {
        while (true)
        {
            SOCKET sfdClient = NetSystem::accept(_sfdServer);
            if (!NetSystem::isSocketValid(sfdClient))
                break;
            blogInfo(_log, "accept socket,sfd=%d", sfdClient);
            uint32 now = getNow();
            auto ptrHandshake = std::shared_ptr<kdbSocketHandshake>(new kdbSocketHandshake(sfdClient, now));
            if (!ptrHandshake->init(kdbNetworkConfig::getinstance().getServerSslCtx(), kdbIHandshakeNotice::shared_from_this(), true))
                continue; // 会自动在析构时close
            {
                kdbAutoLock lock(_lockNeedHandshake);
                _mapNeedHandshake[sfdClient] = ptrHandshake;
            }
        }
    }
}

void kdbServer::onHandshakeClose(SOCKET sfd)
{
    kdbAutoLock lock(_lockNeedHandshake);
    auto it = _mapNeedHandshake.find(sfd);
    if (it != _mapNeedHandshake.end())
    {
        _mapNeedHandshake.erase(it);
    }
}

void kdbServer::onHandshake(std::shared_ptr<kdbSession> ptrSession)
{
    if (_isStop)
        return;

    if (!ptrSession)
        return;

    {
        kdbAutoLock lock(_lockNeedHandshake);
        auto it = _mapNeedHandshake.find(ptrSession->getSocket());
        if (it == _mapNeedHandshake.end())
            return;

        _mapNeedHandshake.erase(it);
    }
    {
        kdbAutoLock lock(_lockSession);
        auto it = _mapSession.find(ptrSession->sid());
        if (it != _mapSession.end())
        {
            blogError(_log, "already use this sid,sid=%ld", ptrSession->sid());
            return;
        }

        _mapSession[ptrSession->sid()] = ptrSession;

        auto ptrNotice = _noticeServer.lock();
        if (ptrNotice)
        {
            ptrSession->registerReleaseCloseNotice(kdbISessionReleaseNotice::shared_from_this());
            ptrNotice->onServerConnected(ptrSession);
        }
        else
        {
            blogWarn(_log, "check not register notice, close session,sid=%ld",
                     ptrSession->sid());
            _mapSession.erase(ptrSession->sid());
        }
    }
}

void kdbServer::onSessionReleaseClose(kdbSession* pSession)
{
    kdbAutoLock lock(_lockSession);
    auto it = _mapSession.find(pSession->sid());
    if (it == _mapSession.end())
        return;

    _mapSession.erase(it);
}

uint32 kdbServer::getNow() const
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void kdbServer::clearTimeoutHandshake()
{
    std::vector<std::shared_ptr<kdbSocketHandshake>> vecTimeout;

    {
        kdbAutoLock lock(_lockNeedHandshake);
        auto now = getNow();

        for (auto& v : _mapNeedHandshake)
        {
            auto ptr = v.second;
            if (ptr->nCreateTime > now)
                ptr->nCreateTime = now;
            if (ptr->nCreateTime + _nTimeout >= now)
                continue;

            vecTimeout.push_back(ptr);
        }
        for (auto& v : vecTimeout)
            _mapNeedHandshake.erase(v->getSocket());
    }
    vecTimeout.clear();
}

bool kdbServer::registerSessionNotice(std::weak_ptr<kdbIServerNotice> notice)
{
    kdbAutoLock lock(_lockSession);
    if (_noticeServer.lock())
    {
        blogError(_log, "already register notice");
        return false;
    }
    _noticeServer = notice;
    return true;
}

void kdbServer::clearTimeoutSession()
{
    auto now = getNow();
    // <sid, time>
    std::vector<std::pair<uint64, uint32> > vecTimeout;
    {
        kdbAutoLock lock(_lockSession);
        for (auto& v : _mapSession)
        {
            auto ptr = v.second;
            auto tmLastUpdate = ptr->getLastUpdateTime();
            if (tmLastUpdate > now || tmLastUpdate+_nTimeout < now)
            {
                vecTimeout.push_back(std::make_pair(v.first, tmLastUpdate));
            }
        }
    }
    if (vecTimeout.empty())
        return;
    // 再确定一遍，因为可能有时差（锁的因素）
    {
        kdbAutoLock lock(_lockSession);
        now = getNow();
        for (auto& v : vecTimeout)
        {
            if (v.second > now || v.second+_nTimeout < now)
            {
                _mapSession.erase(v.first);
            }
        }
    }
}

std::shared_ptr<kdbServer> kdbServer::createServer(std::string ip, uint16 port)
{
    auto ptr = std::shared_ptr<kdbServer>(new kdbServer());
    if (!ptr->init(ip, port))
        ptr.reset();
    return ptr;
}
