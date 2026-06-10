/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#include "kdbEpollServer.h"
#include <NetSystem.h>
#include <sys/epoll.h>
#include <stdio.h>
#include <unistd.h>

#include <kdbSecureC.h>
#include <blogger.h>
#include <defer.h>
#include <BufferFormat.h>
#include <kdbProcess.h>

#ifdef _UT_KDB_
extern int utkdb_epoll_create(int size);
extern int utkdb_epoll_ctl(int epfd, int op, int fd, struct epoll_event *event);
extern int utkdb_epoll_wait(int epfd, struct epoll_event *events,
                           int maxevents, int timeout);

#define epoll_create utkdb_epoll_create
#define epoll_ctl utkdb_epoll_ctl
#define epoll_wait utkdb_epoll_wait
#endif

kdbEpollServer::kdbEpollServer()
{
    _log = blogger::getinstance();
    _isInit = false;

    _isStop = false;
    _efd = INVALID_SOCKET;
    _isRun = false;
}

kdbEpollServer::~kdbEpollServer()
{
#ifdef _UT_KDB_
    return;
#endif

    stop();
}

kdbEpollServer& kdbEpollServer::getinstance()
{
    static kdbEpollServer s_instance;
    return s_instance;
}


kdbEpollServer::_PtrEpollParam kdbEpollServer::addSocket(_PtrEpollParam edata)
{
    if (!edata)
        return _PtrEpollParam();
    kdbEpollParam *pparam = edata.get();
    SOCKET sfd = INVALID_SOCKET;

    {
        kdbAutoLock lock(_lock);

        {
            auto itOld = _mapEpollParam.find(pparam->sfd);
            if (itOld != _mapEpollParam.end())
            {
                blogError(_log, "epoll add repeate socket,sfd=%d", pparam->sfd);
                return _PtrEpollParam();
            }
        }

        struct epoll_event ev;
        ev.events = pparam->events;
        ev.data.fd = pparam->sfd;
        sfd = pparam->sfd;
        _mapEpollParam.insert(std::make_pair(pparam->sfd, edata));

        if (epoll_ctl(_efd, EPOLL_CTL_ADD, sfd, &ev) != 0)
        {
            _mapEpollParam.erase(sfd);

            std::error_code ec(errno, std::system_category());
            blogError(_log, "epoll_ctrl failed,errno=%s(%d),sfd=%d", ec.message().c_str(), errno, pparam->sfd);
            return _PtrEpollParam();
        }
    }

    blogDebug(_log, "epoll add socket,sfd=%d", sfd);
    return edata;
}

void kdbEpollServer::delSocket(int sfd)
{
    if (_isStop)
        return;
    kdbAutoLock lock(_lock);

    auto it = _mapEpollParam.find(sfd);
    if (it == _mapEpollParam.end())
        return;

    _mapEpollParam.erase(it);
    epoll_ctl(_efd, EPOLL_CTL_DEL, sfd, NULL);

    blogDebug(_log, "epoll delete socket,sfd=%d,count=%ld",
                          sfd, _mapEpollParam.size());
}
kdbEpollServer::_PtrEpollParam kdbEpollServer::getParam(int sfd)
{
    kdbAutoLock lock(_lock);

    auto it = _mapEpollParam.find(sfd);
    if (it == _mapEpollParam.end())
        return _PtrEpollParam();
    return it->second;
}
bool kdbEpollServer::setEvent(_PtrEpollParam ptrParam)
{
    if (!ptrParam)
        return false;
    return setEvent(ptrParam.get());
}

void kdbEpollServer::print()
{
    kdbAutoLock lock(_lock);
    kdbBufferFormat fmt;
    fmt.format("epoll server print,count=%ld", _mapEpollParam.size());
    for (auto& v : _mapEpollParam)
    {
        fmt << v.first << " ";
    }
    blogInfo(_log, "%s", fmt.str());
}
bool kdbEpollServer::setEvent(kdbEpollParam* pparam)
{
    struct epoll_event ev;
    ev.events = pparam->events;
    ev.data.fd = pparam->sfd;
    if (epoll_ctl(_efd, EPOLL_CTL_MOD, pparam->sfd, &ev) != 0)
        return false;
    return true;
}

bool kdbEpollServer::addSocket(SOCKET sfd, uint32 events, std::weak_ptr<kdbIEpollEvent> notice)
{
    if (_isStop)
        return false;
    if (_efd == INVALID_SOCKET)
    {
        blogError(_log, "not init epoll");
        return false;
    }
    _PtrEpollParam ptrParam = std::make_shared<kdbEpollParam>();
    kdbEpollParam* pparam = ptrParam.get();

    pparam->sfd = sfd;
    pparam->events = events;
    pparam->notice = notice;

    return (addSocket(ptrParam).get() != NULL);
}
bool kdbEpollServer::setEvent(SOCKET sfd, uint32 events)
{
    blogTrace(_log, "set event,sfd=%d,events EPOLLOUT=%d events-EPOLLIN=%d",
              sfd, events&EPOLLOUT, events&EPOLLIN);
    kdbAutoLock lock(_lock);
    auto it = _mapEpollParam.find(sfd);
    if (it == _mapEpollParam.end())
        return false;
    it->second->events = events;

    return setEvent(it->second);
}
bool kdbEpollServer::setNotice(SOCKET sfd, std::weak_ptr<kdbIEpollEvent> notice)
{
    kdbAutoLock lock(_lock);
    auto it = _mapEpollParam.find(sfd);
    if (it == _mapEpollParam.end())
        return false;
    it->second->notice = notice;

    return setEvent(it->second);
}
bool kdbEpollServer::isEventError(uint32 events)
{
    if ((events & EPOLLERR) ||
            (events & EPOLLRDHUP)||
            (events & EPOLLHUP))
        return true;
    return false;
}
void kdbEpollServer::addEventError(uint32& events)
{
    events |= (EPOLLERR|EPOLLRDHUP|EPOLLHUP);
}

bool kdbEpollServer::run()
{
    kdbAutoLock lock(_lock);
    if (_isRun)
        return true;

    if (!_isInit)
    {
        blogError(_log, "not init");
        return false;
    }
    if (_isStop)
    {
        blogError(_log, "run failed,already stopped");
        return false;
    }

    //todo 通知线程为10，改为可通过配置文件修改
    _threadEpollWait = std::thread(&kdbEpollServer::loopWait, this);
    for (uint i=0; i<10; i++)
    {
        _vecThreadNotice.emplace_back(&kdbEpollServer::loopNotice, this);
    }

    _isRun = true;
    return true;
}

void kdbEpollServer::stop()
{
    {
        kdbAutoLock lock(_lock);
        if (_isStop)
            return;

        _isStop = true;

    }

    _eventQueueNotice.notify_all();

    if (_efd != INVALID_SOCKET)
        close(_efd);

    if (_threadEpollWait.joinable())
    {
        _threadEpollWait.join();
    }

    for (auto& thr : _vecThreadNotice)
    {
        if (thr.joinable())
            thr.join();
    }
}

bool kdbEpollServer::isInit()
{
    return _isInit;
}
bool kdbEpollServer::hasRun()
{
    return _isRun;
}

void kdbEpollServer::loopWait()
{
    blogDebug(_log, "begin loop epoll");
    defer {
        blogDebug(_log, "end loop epoll");
        if (!_isStop)
        {
            blogError(_log, "error of loop epoll,not stopped");
            kdbProcess::getinstance().terminateSelfProcess("epoll server loop wait end error");
        }
    };

    epoll_event arrWaitEvent[_MAX_EPOLL_EVENT+1];
    int errCount = 0;

    while (!_isStop)
    {
        auto ewaitReturn = epoll_wait(_efd, arrWaitEvent, _MAX_EPOLL_EVENT, 200);
        if (ewaitReturn < 0)
        {
            if (++errCount > 30)
            {
                std::error_code ec(errno, std::system_category());
                blogError(_log, "check epoll wait return error,return=%d,error=%s", ewaitReturn, ec.message().c_str());
                break;
            }
            continue;
        }
        errCount = 0;
        if (ewaitReturn == 0)
        {
            // timeout
            continue;
        }
        if (ewaitReturn > _MAX_EPOLL_EVENT)
        {
            blogError(_log, "invalid return,exceed wait array,max=%d,return=%d", _MAX_EPOLL_EVENT, ewaitReturn);
            break;
        }

        {
            std::unique_lock<std::mutex> lock(_mutexQueue);
            for (int i=0; i<ewaitReturn; i++)
            {
                auto& ev = arrWaitEvent[i];
                int fd = ev.data.fd;
                uint32 events = ev.events;
                _queueNotice.emplace(std::make_pair(fd, events));
            }
        }
        if (ewaitReturn == 1)
            _eventQueueNotice.notify_one();
        else if (ewaitReturn > 1)
            _eventQueueNotice.notify_all();
    }
}

void kdbEpollServer::loopNotice()
{
    blogDebug(_log, "begin loop epoll notice");
    defer {
        if (!_isStop)
        {
            blogError(_log, "error of loop epoll notice,not stopped");
            kdbProcess::getinstance().terminateSelfProcess("epollserver loop notice end error");
        }
        blogDebug(_log, "end loop epoll notice");
    };

    while (!_isStop)
    {
        SOCKET fd = INVALID_SOCKET;
        uint32 events = 0;
        {
            std::unique_lock<std::mutex> lock(_mutexQueue);
            _eventQueueNotice.wait_for(lock, std::chrono::seconds(5), [this] { return (!_queueNotice.empty() || _isStop); });
            if (_isStop)
                break;

            if (_queueNotice.empty())
                continue;

            auto& kv = _queueNotice.front();
            fd = kv.first;
            events = kv.second;
            _queueNotice.pop();
        }

        if (fd == INVALID_SOCKET)
            continue;

        _PtrEpollParam param = getParam(fd);
        if (param)
        {
            auto ptr = param->notice.lock();
            if (ptr)
                ptr->onEpollEvent(fd, events);
            else
                delSocket(fd);
        }
    }
}

bool kdbEpollServer::init()
{
    NetSystem::initPlatform();

    kdbAutoLock lock(_lock);
    if (_isInit)
        return true;

    _efd = epoll_create(10240);
    if (_efd == -1)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "epoll create failed,error=%s", ec.message().c_str());
        return false;
    }

    _isInit = true;
    return true;
}
