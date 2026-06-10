/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbEventPoll.h"

kdbEventPoll::kdbEventPoll()
{
    _isStop = false;
    _nMaxEventId = 1;
}

kdbEventPoll::~kdbEventPoll()
{
    _isStop = true;
    kdbAutoLock lock(_lock);
    _mapEventInfo.clear();
}

kdbEventPoll* kdbEventPoll::getInstance()
{
    static std::shared_ptr<kdbEventPoll> s_instance = std::shared_ptr<kdbEventPoll>(new kdbEventPoll);
    return s_instance.get();
}

std::shared_ptr<kdbEventModel> kdbEventPoll::acquireEventModel()
{
    kdbAutoLock lock(_lock);
    if (_setUnuseEvent.empty())
    {
        for (uint i=0; i<10; i++)
        {
            auto ptr = std::make_shared<EventInfo>();
            auto evid = _nMaxEventId++;
            _mapEventInfo.insert(std::make_pair(evid, ptr));
            _setUnuseEvent.insert(evid);
        }
    }
    std::shared_ptr<kdbEventModelImpl> ptrres;
    auto itSet = _setUnuseEvent.begin();
    if (itSet == _setUnuseEvent.end())
        return ptrres;
    auto evid = *itSet;
    _setUnuseEvent.erase(itSet);
    auto& ptrEvent = _mapEventInfo[evid];
    ptrEvent->reset();

    ptrres = std::make_shared<kdbEventModelImpl>(evid, kdbEventPollNotice::shared_from_this(), ptrEvent);
    return ptrres;
}

void kdbEventPoll::stopAllEvent()
{
    if (_isStop)
        return;
    _isStop = true;
    std::unordered_map<uint64, std::shared_ptr<EventInfo>> mapEventTmp;
    {
        kdbAutoLock lock(_lock);
        mapEventTmp.swap(_mapEventInfo);
    }
    for (auto& v : mapEventTmp)
    {
        v.second->_isStopped = true;
        v.second->notice();
    }
}

void kdbEventPoll::onDestoryEventModel(uint64 evid)
{
    kdbAutoLock lock(_lock);
    auto it = _mapEventInfo.find(evid);
    if (it == _mapEventInfo.end())
        return;
    _setUnuseEvent.insert(evid);
}

uint64 kdbEventPoll::kdbEventModelImpl::wait(uint32 tmSeconds)
{
    auto ptr = _event.lock();
    if (!ptr)
        return false;
    auto noticeid = ptr->wait(tmSeconds);
    if (noticeid > 0)
        return noticeid;

    _isTimeout = true;
    return 0;
}

bool kdbEventPoll::kdbEventModelImpl::isTimeout()
{
    auto ptr = _event.lock();
    if (!ptr)
        return false;

    if (ptr->isStopped())
        return false;

    return _isTimeout;
}

kdbEventPoll::kdbEventModelImpl::kdbEventModelImpl(uint64 evid,
                                                std::shared_ptr<
                                                        kdbEventPollNotice> notice,
                                                std::shared_ptr<EventInfo> event)
{
    _evid = evid;
    _event = event;
    _notice = notice;
    _isTimeout = false;
}

kdbEventPoll::kdbEventModelImpl::~kdbEventModelImpl()
{
    auto ptr = _notice.lock();
    if (ptr)
        ptr->onDestoryEventModel(_evid);
}

uint64 kdbEventPoll::kdbEventModelImpl::notice()
{
    auto ptr = _event.lock();
    if (!ptr)
        return 0;

    return ptr->notice();
}

void kdbEventPoll::kdbEventModelImpl::reset()
{
    auto ptr = _event.lock();
    if (!ptr)
        return;
    ptr->reset();
}

kdbEventPoll::EventInfo::EventInfo()
{
    _isTriggered = false;
    _isStopped = false;
    _maxNoticeId = 0;
}

void kdbEventPoll::EventInfo::reset()
{
    _isTriggered = false;
}

uint64 kdbEventPoll::EventInfo::wait(uint32 tmSeconds)
{
    std::unique_lock<std::mutex> lock(_mutex);
    if (_isStopped)
        return false;
    bool ret = _event.wait_for(lock, std::chrono::seconds(tmSeconds), [this] { return _isTriggered; });
    if (_isStopped || !ret)
        return 0;
    return _maxNoticeId;
}

uint64 kdbEventPoll::EventInfo::notice()
{
	uint64 noticeid = 0;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _isTriggered = true;
        _maxNoticeId++;
        noticeid = _maxNoticeId;
    }
    _event.notify_all();  // 唤醒所有等待线程
    return noticeid;
}
bool kdbEventPoll::EventInfo::isStopped()
{
    return _isStopped;
}
