/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbTimer.h"
#include <defer.h>
#include <kdbProcess.h>

kdbTimer::kdbTimer() : _queTimer(this)
{
    _isRun.store(false);
    _isStop.store(false);
    _idnext = 1;
}

kdbTimer::~kdbTimer()
{
    stop();
}

kdbTimer& kdbTimer::getinstance()
{
    static kdbTimer s_instance;
    return s_instance;
}

bool kdbTimer::run()
{
    std::lock_guard<std::mutex> lock(_lock);
    if (_isStop)
        return false;
    if (_isRun.load())
        return true;
    
    _isRun.store(true);
    _isStop.store(false);

    // 启动主定时器循环线程
    _thrMain = std::thread(&kdbTimer::loopMain, this);
    
    // 启动固定数量的工作线程
    _workerThreads.reserve(WORKER_THREAD_COUNT);
    for (int i = 0; i < WORKER_THREAD_COUNT; ++i) {
        _workerThreads.emplace_back(&kdbTimer::loopWorker, this);
    }
    return true;
}

void kdbTimer::stop()
{
    {
        std::lock_guard<std::mutex> lock(_lock);
        if (!_isRun.load() || _isStop.load())
            return;

        _isStop.store(true);
        _event.notify_all();
        _taskEvent.notify_all();
    }
    
    // 等待主线程结束
    if (_thrMain.joinable())
        _thrMain.join();
        
    // 等待所有工作线程结束
    for (auto& worker : _workerThreads) {
        if (worker.joinable())
            worker.join();
    }
    _workerThreads.clear();
    
    // 清理数据
    {
        std::lock_guard<std::mutex> lock(_lock);
        _mapSidPtrTimer.clear();
        while (!_queTimer.empty()) _queTimer.pop();
        while (!_taskQueue.empty()) _taskQueue.pop();
        _executingTasks.clear();
    }
    
    _isRun.store(false);
}

uint64 kdbTimer::addRepeateTimer(uint32 tmSeconds, std::function<void(uint64)> f)
{
    return addTimerImplement(f, tmSeconds, true);
}

uint64 kdbTimer::addDelayTimer(uint32 tmSeconds, std::function<void(uint64)> f)
{
    return addTimerImplement(f, tmSeconds, false);
}

void kdbTimer::cancelTimer(uint64 id)
{
    std::lock_guard<std::mutex> lock(_lock);
    _mapSidPtrTimer.erase(id);
    _executingTasks.erase(id);
}

bool kdbTimer::activateTimer(uint64 id, uint32 tmSeconds/*=0*/)
{
    std::lock_guard<std::mutex> lock(_lock);
    auto it = _mapSidPtrTimer.find(id);
    if (it == _mapSidPtrTimer.end())
        return false;
    auto ptr = it->second;
    ptr->isActivate = true;
    if (tmSeconds != 0)
        ptr->nSleepSeconds = tmSeconds;
    return true;
}

bool kdbTimer::setRepeateTimer(uint64 id, uint32 tmSeconds)
{
    std::lock_guard<std::mutex> lock(_lock);
    auto it = _mapSidPtrTimer.find(id);
    if (it == _mapSidPtrTimer.end())
        return false;
    auto ptr = it->second;
    ptr->isCycle = true;
    if (tmSeconds != 0)
        ptr->nSleepSeconds = tmSeconds;
    return true;
}

bool kdbTimer::trigger(uint64 id)
{
    if (!activateTimer(id))
        return false;

    {
        kdbAutoLock lock(_lock);
        _taskQueue.push(id);
        _executingTasks.insert(id);
    }
    _taskEvent.notify_one();

    return true;
}

bool kdbTimer::compareQueMin(uint64 b, uint64 a) const
{
    // 此函数实现最小堆比较逻辑：返回true表示a优先级低于b
    auto ita = _mapSidPtrTimer.find(a);
    auto itb = _mapSidPtrTimer.find(b);
    
    // 如果任一定时器不存在，将其排到后面（优先级低）
    if (ita == _mapSidPtrTimer.end() && itb == _mapSidPtrTimer.end())
        return false;
    if (ita == _mapSidPtrTimer.end())
        return true;   // a不存在，a优先级低于b
    if (itb == _mapSidPtrTimer.end())
        return false;  // b不存在，a优先级高于b
        
    // 比较唤醒时间：对于最小堆，时间越晚优先级越低
    return (ita->second->tmWakeup > itb->second->tmWakeup);
}

void kdbTimer::loopMain()
{
    defer {
        if (!_isStop.load()) {
            kdbProcess::getinstance().terminateSelfProcess("timer loop main end error");
        }
    };
    
    while (!_isStop.load())
    {
        {
            std::unique_lock<std::mutex> lock(_lock);
            if (_queTimer.empty()) {
                _event.wait_for(lock, std::chrono::milliseconds(500));
                continue;
            }

            auto tmNext = getNextWakeupTime();
            auto now = std::chrono::steady_clock::now();
            if (tmNext > now) {
                _event.wait_until(lock, tmNext);
            }
        }

        handleTimerExpires();
    }
}

std::chrono::steady_clock::time_point kdbTimer::nextWakeTime(uint32 sleep)
{
    return std::chrono::steady_clock::now() + std::chrono::seconds(sleep);
}

std::chrono::steady_clock::time_point kdbTimer::getNextWakeupTime() const
{
    // 调用此函数时已经持有_lock锁
    if (_queTimer.empty())
        return std::chrono::steady_clock::now();
        
    auto id = _queTimer.top();
    auto it = _mapSidPtrTimer.find(id);
    if (it == _mapSidPtrTimer.end()) {
        return std::chrono::steady_clock::now();
    }
    return it->second->tmWakeup;
}

uint64 kdbTimer::addTimerImplement(std::function<void(uint64)> f, uint32 tmSecond, bool isCycle)
{
    bool needNotice = false;
    uint64 id;
    
    {
        std::lock_guard<std::mutex> lock(_lock);
        id = _idnext++;
        
        auto wakeupTime = nextWakeTime(tmSecond);
        auto ptr = std::make_shared<TimerInfo>(f, tmSecond, wakeupTime, isCycle);
        
        // 检查是否需要唤醒主循环
        if (_queTimer.empty() || ptr->tmWakeup < getNextWakeupTime()) {
            needNotice = true;
        }

        _mapSidPtrTimer.emplace(id, ptr);
        _queTimer.push(id);
    }

    if (needNotice) {
        _event.notify_one();
    }

    return id;
}

void kdbTimer::handleTimerExpires()
{
    if (_isStop.load())
        return;

    while (true)
    {
        uint64 id = 0;
        std::shared_ptr<TimerInfo> ptr;
        bool needNotify = false;
        
        {
            std::lock_guard<std::mutex> lock(_lock);
            if (_queTimer.empty())
                return;
                
            id = _queTimer.top();
            auto it = _mapSidPtrTimer.find(id);
            if (it == _mapSidPtrTimer.end()) {
                _queTimer.pop();
                continue;
            }

            ptr = it->second;
            auto now = std::chrono::steady_clock::now();
            if (ptr->tmWakeup > now)
                return;
                
            _queTimer.pop();
            
            // 检查是否已在执行队列中，避免重复提交
            if (_executingTasks.find(id) == _executingTasks.end()) {
                _taskQueue.push(id);
                _executingTasks.insert(id);
                needNotify = true;
            }

            // 注意：单次定时器的删除移到worker中执行完成后处理
        }
        if (needNotify)
            _taskEvent.notify_one();
    }
}

void kdbTimer::loopWorker()
{
    while (!_isStop.load())
    {
        uint64 timerId = 0;
        
        {
            std::unique_lock<std::mutex> lock(_lock);
            
            // 等待任务或停止信号
            if (_taskQueue.empty()) {
                _taskEvent.wait_for(lock, std::chrono::seconds(30));
                if (_taskQueue.empty()) {
                    continue;
                }
            }
            
            if (_taskQueue.empty() || _isStop.load())
                continue;
                
            timerId = _taskQueue.front();
            _taskQueue.pop();
        }

        do {
            if (timerId == 0)
                break;
            try {
                // 通过ID从映射中获取回调函数并执行
                std::shared_ptr<TimerInfo> timerInfo;
                {
                    std::lock_guard<std::mutex> lock(_lock);
                    auto it = _mapSidPtrTimer.find(timerId);
                    if (it != _mapSidPtrTimer.end()) {
                        timerInfo = it->second;
                    }
                }

                if (timerInfo) {
                    // 执行回调函数
                    timerInfo->functionCallBack(timerId);
                }
            } catch (...) {
                // 捕获异常，防止影响线程池
            }
            
            // 执行完成，处理后续逻辑
            {
                std::lock_guard<std::mutex> lock(_lock);
                _executingTasks.erase(timerId);

                // 检查定时器是否还存在（可能被取消了）
                auto it = _mapSidPtrTimer.find(timerId);
                if (it == _mapSidPtrTimer.end())
                    break;

                auto timerInfo = it->second;

                bool needNext = false;
                if (timerInfo->isActivate)
                {
                    timerInfo->isActivate = false;
                    needNext = true;
                }
                else if (timerInfo->isCycle && timerInfo->nSleepSeconds > 0) {
                    needNext = true;
                }
                if (needNext) {
                    // 循环定时器：重新计算下次唤醒时间并加入队列
                    timerInfo->tmWakeup = nextWakeTime(timerInfo->nSleepSeconds);
                    _queTimer.push(timerId);
                    _event.notify_one();  // 通知主循环重新计算等待时间
                } else {
                    // 单次定时器：从映射中移除
                    _mapSidPtrTimer.erase(timerId);
                }
            }
        } while (0);
    }
}
