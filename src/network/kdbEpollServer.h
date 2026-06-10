/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#ifndef KDB_NETWORK_EPOLLSERVER_H_
#define KDB_NETWORK_EPOLLSERVER_H_

#include <kdbprec.h>
#include <sys/epoll.h>
#include <map>
#include "kdbCommon.h"
#include "blog.h"
#include <kdbLock.h>
#include <NetSystem.h>
#include <kdbEnableSharedFromThis.h>
#include <condition_variable>
#include <queue>

#define _MAX_EPOLL_EVENT 1000


class kdbIEpollEvent : public kdbEnableSharedFromThis<kdbIEpollEvent>
{
    friend class kdbEpollServer;
private:
    virtual void onEpollEvent(SOCKET sfd, uint32 events) = 0;
};

struct kdbEpollParam
{
    int     sfd;
    uint32  events;
    std::weak_ptr<kdbIEpollEvent>    notice;

    kdbEpollParam():sfd(-1),events(0){}
};

class kdbEpollServer
{
public:
    typedef std::shared_ptr<kdbEpollParam> _PtrEpollParam;
    struct _EpollWait
    {
        epoll_event*    pev;

        _MAC_SHARED_VAR(kdbEpollParam, Param)

        _EpollWait():pev(NULL){}
    };

    kdbEpollServer();
    virtual ~kdbEpollServer();
public:
    static kdbEpollServer& getinstance();

    bool init();
    bool run();
    void stop();

    bool isInit();
    bool hasRun();

    bool addSocket(SOCKET sfd, uint32 events, std::weak_ptr<kdbIEpollEvent> notice);
    void delSocket(int sfd);

    _PtrEpollParam getParam(int sfd);

    bool setEvent(SOCKET sfd, uint32 events);
    bool setNotice(SOCKET sfd, std::weak_ptr<kdbIEpollEvent> notice);
    // @param   通过返回值获取的
    bool setEvent(_PtrEpollParam ptrParam);

    void print();

public:
    static bool isEventError(uint32 events);
    static void addEventError(uint32& events);

private:
    bool setEvent(kdbEpollParam* pparam);
    // 只会读取edata
    _PtrEpollParam addSocket(_PtrEpollParam edata);

private:
    void loopWait();
    void loopNotice();

private:
    blog*       _log;
    kdbLock     _lock;
    bool        _isInit;
    std::thread _threadEpollWait;
    bool        _isRun;
    bool        _isStop;
    int         _efd;

    // 将来优化：以uint64 id 作为存储key : epoll_event::<epoll_data_t>data::<uint64_t>u64
    typedef std::unordered_map<int, _PtrEpollParam> _MapEpollParam;
    _MapEpollParam  _mapEpollParam;

    // <fd, events>
    std::queue<std::pair<SOCKET, uint32>> _queueNotice;
    std::mutex  _mutexQueue;
    std::condition_variable _eventQueueNotice;
    std::vector<std::thread>    _vecThreadNotice;
};

#endif /* KDB_NETWORK_EPOLLSERVER_H_ */
