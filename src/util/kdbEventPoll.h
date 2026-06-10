/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBEVENTPOLL_H_
#define KDB_UTIL_KDBEVENTPOLL_H_

#include <kdbprec.h>
#include <kdbEnableSharedFromThis.h>
#include <kdbLock.h>
#include <unordered_set>
#include <unordered_map>
#include <mutex>
#include <condition_variable>

class kdbEventModel
{
public:
    virtual ~kdbEventModel(){}
    // @param   tmSeconds   timeout,单位秒
    // @return  0   		timeout
    // 			>=1			noticeid 递增
    virtual uint64 wait(uint32 tmSeconds) = 0;
    virtual bool isTimeout() = 0;
    // @return  >=1			noticeid 递增
    virtual uint64 notice() = 0;
    // wait后，如需再次wait，需要先reset
    virtual void reset() = 0;
};

class kdbEventPollNotice : public kdbEnableSharedFromThis<kdbEventPollNotice>
{
    friend class kdbEventPoll;
private:
    virtual void onDestoryEventModel(uint64 evid) = 0;
};

class kdbEventPoll : public kdbEventPollNotice
{
    kdbEventPoll();
public:
    virtual ~kdbEventPoll();
    static kdbEventPoll* getInstance();

    std::shared_ptr<kdbEventModel> acquireEventModel();
    void stopAllEvent();

private: // 继承
    virtual void onDestoryEventModel(uint64 evid) override;

private:
    struct EventInfo
    {
        std::mutex  _mutex;
        std::condition_variable _event;
        bool        _isTriggered;
        bool        _isStopped;
        uint64		_maxNoticeId;
        EventInfo();
        void reset();
        uint64 wait(uint32 tmSeconds);
        uint64 notice();
        bool isStopped();
    };
    class kdbEventModelImpl : public kdbEventModel
    {
        uint64  _evid;
        std::weak_ptr<kdbEventPollNotice>    _notice;
        std::weak_ptr<EventInfo>            _event;
        bool    _isTimeout;
    public:
        kdbEventModelImpl(uint64 evid, std::shared_ptr<kdbEventPollNotice> notice, std::shared_ptr<EventInfo> event);
        virtual ~kdbEventModelImpl();
        virtual uint64 wait(uint32 tmSeconds) override;
        virtual bool isTimeout() override;
        virtual uint64 notice() override;
        virtual void reset() override;
    };

private:
    kdbLock     _lock;

    std::unordered_map<uint64, std::shared_ptr<EventInfo>>  _mapEventInfo;
    std::unordered_set<uint64>  _setUnuseEvent;
    uint64  _nMaxEventId;
    bool    _isStop;
};

#endif /* KDB_UTIL_KDBEVENTPOLL_H_ */
