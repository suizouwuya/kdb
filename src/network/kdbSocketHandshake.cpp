/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbSocketHandshake.h"
#include <blogger.h>
#include <defer.h>

kdbSocketHandshake::kdbSocketHandshake(uint32 sfd_, uint32 tmCreate)
        : _sfd(sfd_), _ssl(NULL), _port(0)
{
    nCreateTime = tmCreate;
    _log = blogger::getinstance();
    _isClosed = false;
    _events = 0;
}
kdbSocketHandshake::~kdbSocketHandshake()
{
    close();
}

void kdbSocketHandshake::close()
{
    {
        kdbAutoLock lock(_lock);
        if (_isClosed)
            return;
        _isClosed = true;
    }

    blogDebug(_log, "close handshake,sfd=%d,ip=%s,port=%d,ssl=%p",
              _sfd, _ip.c_str(), _port, _ssl);

    // 先回调，免得内部变量改变
    auto ptr = _notice.lock();
    if (ptr)
        ptr->onHandshakeClose(_sfd);

    if (_ssl)
    {
        SslSystem::destroySsl(_ssl);
        _ssl = NULL;
    }
    if (_sfd != INVALID_SOCKET)
    {
        kdbEpollServer::getinstance().delSocket(_sfd);
        NetSystem::closeSocket(_sfd);
        _sfd = INVALID_SOCKET;
    }
}

bool kdbSocketHandshake::init(SSL_CTX* ctx, std::weak_ptr<kdbIHandshakeNotice> notice, bool isServer)
{
    kdbAutoLock lock(_lock);
    _notice = notice;

    NetSystem::getPeername(_sfd, _ip, _port);

    if (ctx == NULL)
    {
        blogError(_log, "ssl ctx is null");
        return false;
    }

    SSL* ssl = SslSystem::createSsl(ctx, _sfd, isServer);
    if (ssl == NULL)
    {
        blogError(_log, "createSsl failed,sfd=%d", _sfd);
        return false;
    }
    if (_ip.empty())
        blogDebug(_log, "begin handshake,isserver=%d,sfd=%d,ssl=%p", isServer, _sfd, ssl);
    else
        blogDebug(_log, "begin handshake,isserver=%d,sfd=%d,ssl=%p,ip=%s,port=%d",
                  isServer, _sfd, ssl, _ip.c_str(), _port);

    defer {
        if (_ssl != ssl)
        {
            SslSystem::destroySsl(ssl);
            ssl = NULL;
        }
    };

    // SSL_accept or SSL_connect based on isServer
    uint32 events = EPOLLIN | EPOLLOUT | EPOLLET;
    // WARN：注意释放
    events = NetSystem::addEpollEventError(events);
    _events = events;
    if (!kdbEpollServer::getinstance().addSocket(_sfd, events, kdbIEpollEvent::shared_from_this()))
    {
        blogError(_log, "add socket to epoll failed,sfd=%d", _sfd);
        return false;
    }

    _ssl = ssl;
    return true;
}

bool kdbSocketHandshake::isClose() const
{
    return _isClosed;
}

SOCKET kdbSocketHandshake::getSocket()
{
    return _sfd;
}

void kdbSocketHandshake::onEpollEvent(int sfd, uint32 eventsNotice)
{
    kdbAutoLock lock(_lock);
    if (_isClosed)
        return;

    if (NetSystem::isEpollEventError(eventsNotice))
    {
        blogDebug(_log, "socket event error,sfd=%d,events=%x", _sfd, eventsNotice);
        close();
        return;
    }
    if (_ssl == NULL)
    {
        close();
        return;
    }

    int ret = SSL_do_handshake(_ssl);
    if (ret == 1)
    {
        blogDebug(_log, "handshake success,sfd=%d", sfd);

        if (_ip.empty())
        {
            NetSystem::getPeername(_sfd, _ip, _port);
        }
        {
            auto ptr = _notice.lock();
            if (ptr)
            {
                auto ptrSession = toSession();
                if (ptrSession)
                    ptr->onHandshake(ptrSession);
            }
        }

        close();
        return;
    }

    auto events = _events;
    int errssl = SSL_get_error(_ssl, ret);
    if (errssl == SSL_ERROR_WANT_READ)
    {
        events |= EPOLLIN;
        events &= ~EPOLLOUT;
        return setEvent(events);
    }
    else if (errssl == SSL_ERROR_WANT_WRITE)
    {
        events |= EPOLLOUT;
        events &= ~EPOLLIN;
        return setEvent(events);
    }
    else if (errssl == SSL_ERROR_NONE)
    {
        if (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK)
            return;

        std::error_code ec(errno, std::system_category());
        blogWarn(_log, "handshake return error,sfd=%d,ret=%d,err=%d,errno=%s(%d)",
                              _sfd, ret, errssl, ec.message().c_str(), errno);
        close();
        return;
    }
    else if (errssl == SSL_ERROR_SYSCALL)
    {
        if (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK)
            return;

        std::error_code ec(errno, std::system_category());
        blogWarn(_log, "handshake return error,sfd=%d,ret=%d,err=%d,errno=%s(%d)",
                             _sfd, ret, errssl, ec.message().c_str(), errno);
        close();
        return;
    }

    // error
    char buf[256];
    ERR_error_string_n(errssl, buf, sizeof(buf));
    blogWarn(_log, "hand shake return error,sfd=%d,ret=%d,errssl=%d,errno=%d,errstr=%s",
                           _sfd, ret, errssl, errno, buf);

    ERR_print_errors_fp(stdout);

    close();
}

void kdbSocketHandshake::setEvent(uint32 events)
{
    if (events == _events)
        return;
    kdbEpollServer::getinstance().setEvent(_sfd, events);
}

std::shared_ptr<kdbSession> kdbSocketHandshake::toSession()
{
    kdbAutoLock lock(_lock);

    auto ptr = std::shared_ptr<kdbSession>(new kdbSession());
    if (!ptr)
    {
        blogError(_log, "create session failed");
        return ptr;
    }

    bool succ = false;
    do
    {
        if (_ssl == NULL)
            break;
        if (!ptr->init(_sfd, _ssl, _ip, _port))
            break;
        _ssl = NULL;

        succ = true;
    } while (0);

    if (!succ)
    {
        ptr.reset();
        return ptr;
    }

    _isClosed = true;

    return ptr;
}
