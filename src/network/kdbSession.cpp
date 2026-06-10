/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbSession.h"
#include <blogger.h>
#include "kdbEpollServer.h"
#include <defer.h>

#define _RECV_BUFFER_TMP_SIZE   (10240)
// 如果非立即消费，最多积累100MB
#define _RECV_BUFFER_MAX_SIZE   (1024*1024*100)

kdbSession::kdbSession()
{
    _log = blogger::getinstance();
    _sfd = INVALID_SOCKET;
    _ssl = NULL;
    _sid = nextSid();
    _isClosed = true;
    _lastUpdateTime = 0;
}

kdbSession::~kdbSession()
{
    close();
}

bool kdbSession::init(int sfd, SSL *ssl, const string& ip, uint16 port)
{
    kdbAutoLock lock(_lockRecursive);
    if (!NetSystem::isSocketValid(sfd))
    {
        blogError(_log, "init sfd is invalid,sfd=%d", sfd);
        return false;
    }
    if (ssl == NULL)
    {
        blogError(_log, "init ssl is null");
        return false;
    }

    blogDebug(_log, "create session after handshake, sid=%lu,ssl=%p,sfd=%d,ip=%s,port=%d",
              _sid, ssl, sfd, ip.c_str(), port);
    _sfd = sfd;
    _isClosed = false;
    _ssl = ssl;
    _endpoint.ip = ip;
    _endpoint.port = port;
    _lastUpdateTime = getNow();

    uint32 events = EPOLLIN | EPOLLET;
    events = NetSystem::addEpollEventError(events);
    _events = events;
    if (!kdbEpollServer::getinstance().setNotice(_sfd, kdbIEpollEvent::shared_from_this()))
        return false;
    if (!kdbEpollServer::getinstance().setEvent(_sfd, _events))
        return false;

    recv();
    return true;
}

SOCKET kdbSession::getSocket() const
{
    return _sfd;
}
uint64 kdbSession::sid() const
{
    return _sid;
}

bool kdbSession::isClosed() const
{
    return _isClosed;
}

const kdbEndpoint& kdbSession::getendpoint() const
{
    return _endpoint;
}

bool kdbSession::send(ByteBuffer32 &bf)
{
    kdbAutoLock lock(_lockRecursive);

    _bfSend.recycle();
    _bfSend.append(bf);

    return send();
}

bool kdbSession::registerNotice(std::weak_ptr<kdbISessionNotice> notice)
{
    kdbAutoLock lock(_lockRecursive);
    {
        if (_noticeNormal.lock())
        {
            blogError(_log, "repeate registe recv");
            return false;
        }

        _noticeNormal = notice;
    }
    if (!_bfRecv.empty())
    {
        lock.unlock();

        noticeRecv();
    }

    return true;
}

bool kdbSession::registerReleaseCloseNotice(std::weak_ptr<kdbISessionReleaseNotice> notice)
{
    kdbAutoLock lock(_lockRecursive);
    for (auto& v : _noticeRelease)
    {
        if (v.lock().get() == notice.lock().get())
        {
            blogError(_log, "already register release");
            return false;
        }
    }
    _noticeRelease.push_back(notice);
    return true;
}

uint64 kdbSession::nextSid()
{
    static uint64 s_sid = 1;
    return s_sid++;
}

void kdbSession::onEpollEvent(int sfd, uint32 events)
{
    {
        kdbAutoLock lock(_lockRecursive);
        if (sfd != _sfd)
            return;
        if (NetSystem::isEpollEventError(events))
        {
            close();
            return;
        }
    }

    if (events & EPOLLIN)
        recv();
    if (events & EPOLLOUT)
        send();
}

void kdbSession::close()
{
    SSL* sslToFree = NULL;
    SOCKET sfdToClose = INVALID_SOCKET;

    {
        kdbAutoLock lock(_lockRecursive);
        if (_isClosed)
            return;
        _isClosed = true;

        blogDebug(_log, "closing session,sid=%lu,ssl=%p,sfd=%d,ip=%s,port=%d",
                  _sid, _ssl, _sfd, _endpoint.ip.c_str(), _endpoint.port);

        sslToFree = _ssl;
        _ssl = NULL;
        sfdToClose = _sfd;
        _sfd = INVALID_SOCKET;
    }

    {
        auto ptr = _noticeNormal.lock();
        if (ptr)
            ptr->onSessionClose(this);
    }
    for (auto& v : _noticeRelease)
    {
        auto ptr = v.lock();
        if (ptr)
            ptr->onSessionReleaseClose(this);
    }

    if (sfdToClose != INVALID_SOCKET)
    {
        kdbEpollServer::getinstance().delSocket(sfdToClose);
        NetSystem::closeSocket(sfdToClose);
    }
    if (sslToFree != NULL)
    {
        SslSystem::destroySsl(sslToFree);
    }
}

bool kdbSession::recv()
{
    bool succ = false;
    defer {
        if (!succ)
            close();
    };

    char buf[_RECV_BUFFER_TMP_SIZE];

    {
        kdbAutoLock lock(_lockRecursive);
        if (_ssl == NULL)
            return false;


        uint32 events = _events;

        while (true)
        {
            int ret = SSL_read(_ssl, buf, sizeof(buf));
            if (ret > 0)
            {
                blogTrace(_log, "ssl read %d", ret);
                _bfRecv.append(buf, ret);
                continue;
            }
            if (ret == 0)
            {
                return false;
            }

            int err = SSL_get_error(_ssl, ret);
            if (err == SSL_ERROR_WANT_READ)
            {
                events |= EPOLLIN;
                events &= ~EPOLLOUT;
                break;
            }
            if (err == SSL_ERROR_WANT_WRITE)
            {
                events |= (EPOLLIN | EPOLLOUT);
                break;
            }
            if (err == SSL_ERROR_SYSCALL)
            {
                if (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK)
                {
                    break;
                }
            }
            if (ret == 0)
            {
                if (err == SSL_ERROR_ZERO_RETURN)
                    return false;
            }
        }
        if (events != _events)
        {
            _events = events;
            kdbEpollServer::getinstance().setEvent(_sfd, _events);
        }
        _lastUpdateTime = getNow();
    }

    noticeRecv();

    {
        kdbAutoLock lock(_lockRecursive);
        // 积累数据量超长
        if (_bfRecv.size() > _RECV_BUFFER_MAX_SIZE)
        {
            blogError(_log, "not found recv notice");
            blogError(_log, "recv accumulate exceed %d,recv buf size=%ld", _RECV_BUFFER_MAX_SIZE, _bfRecv.size());
            return false;
        }
    }

    succ = true;
    return true;
}

bool kdbSession::send()
{
    bool succ = false;
    defer {
        if (!succ)
            close();
    };

    kdbAutoLock lock(_lockRecursive);
    auto events = _events;
    do
    {
        if (_ssl == NULL)
            return false;

        int ret = SSL_write(_ssl, _bfSend.contents()+_bfSend.rpos(), _bfSend.size()-_bfSend.rpos());
        if (ret > 0)
        {
            blogTrace(_log, "---jia-- ssl write %d", ret);
            if (ret+_bfSend.rpos() >= _bfSend.size())
            {
                _bfSend.clear();
                break;
            }
            _bfSend.rpos(_bfSend.rpos()+ret);
            events |= (EPOLLOUT);
            break;
        }
        if (ret == 0 && _bfSend.size()-_bfSend.rpos() == 0)
            break;

        int err = SSL_get_error(_ssl, ret);
        if (err == SSL_ERROR_WANT_WRITE || err == SSL_ERROR_WANT_READ)
        {
            events |= (EPOLLOUT);
            break;
        }
        if (err == SSL_ERROR_SYSCALL)
        {
            if (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK)
            {
                events |= (EPOLLOUT);
                break;
            }
        }

        std::error_code ec = std::error_code(errno, std::system_category());
        blogWarn(_log, "error is SSL_ERROR_SYSCALL,errno=%s(%d),needsend=%ld,ret=%d",
                 ec.message().c_str(), errno, _bfSend.size()-_bfSend.rpos(),
                 ret);
        return false;
    } while (0);

    if (events != _events)
    {
        _events = events;
        kdbEpollServer::getinstance().setEvent(_sfd, _events);
    }
    succ = true;
    return true;
}

void kdbSession::noticeRecv()
{
    kdbAutoLock lock(_lockRecursive);
    if (_bfRecv.size() == 0)
        return;

    auto ptr = _noticeNormal.lock();
    if (ptr)
    {
        try
        {
            ByteBuffer32 bftmp;
            bftmp.swap(_bfRecv);

            lock.unlock();

            ptr->onSessionRecv(this, bftmp);
        } catch (std::exception& e)
        {
            blogError(_log, "catch exception on notice session recv,error=%s", e.what());
            close();
        } catch (...)
        {
            blogError(_log, "catch exception on notice session recv,unknown error");
            close();
        }
    }

}

uint32 kdbSession::getNow() const
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

uint32 kdbSession::getLastUpdateTime() const
{
    kdbAutoLock lock(_lockRecursive);
    return _lastUpdateTime;
}
