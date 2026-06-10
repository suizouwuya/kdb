/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBTIMER_H_
#define KDB_UTIL_KDBTIMER_H_

#include <kdbprec.h>
#include <queue>
#include <kdbLock.h>
#include <condition_variable>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <atomic>
#include <memory>
#include <functional>

class kdbTimer
{
    kdbTimer();
    virtual ~kdbTimer();

public:
    static kdbTimer& getinstance();
    bool run();
    void stop();

public:
    // 添加重复定时器，如函数阻塞一定时间，阻塞期间不记时
    // @return  timer id
    // @param   f   void(uint64 id)
    uint64 addRepeateTimer(uint32 tmSeconds, std::function<void(uint64)> f);
    // 延迟执行，仅执行一次（可通过activateTimer或setRepeateTimer继续执行）
    // @return  timer id
    uint64 addDelayTimer(uint32 tmSeconds, std::function<void(uint64)> f);

    // @param   id  timer id
    void cancelTimer(uint64 id);
    // @param   tmSeconds   0:使用上次间隔设置
    //                      >0:设置新的间隔
    bool activateTimer(uint64 id, uint32 tmSeconds=0);
    // 原一次性timer，修改为循环timer
    bool setRepeateTimer(uint64 id, uint32 tmSeconds=0);

    // 主动触发一次，不影响原计时逻辑
    // @return  false:not found timer
    bool trigger(uint64 id);
private:
    // 定时器信息结构
    struct TimerInfo
    {
        std::function<void(uint64)> functionCallBack;
        uint32 nSleepSeconds;  // 0表示单次定时器
        std::chrono::steady_clock::time_point tmWakeup;
        bool isCycle;
        bool isActivate;
        
        TimerInfo(std::function<void(uint64)> f_, uint32 seconds, std::chrono::steady_clock::time_point wakeup, bool cycle)
                :functionCallBack(f_), nSleepSeconds(seconds), tmWakeup(wakeup), isCycle(cycle),isActivate(false){}
    };
    
    // 最小堆比较器
    struct ComparetorQue
    {
        kdbTimer* _parent;
        ComparetorQue(kdbTimer* p):_parent(p){}
        bool operator()(uint64 a, uint64 b) const {
            return _parent->compareQueMin(b, a);
        }
    };

private:
    // 核心方法
    uint64 addTimerImplement(std::function<void(uint64)> f, uint32 tmSecond, bool isCycle);
    bool compareQueMin(uint64 b, uint64 a) const;
    void loopMain();        // 主定时器循环,负责等待与触发
    void loopWorker();      // 工作线程循环,负责回调
    std::chrono::steady_clock::time_point nextWakeTime(uint32 sleep);
    std::chrono::steady_clock::time_point getNextWakeupTime() const;
    void handleTimerExpires();

private:
    // 主要数据成员
    mutable std::mutex              _lock;
    std::atomic<bool>               _isRun;
    std::atomic<bool>               _isStop;
    uint64                          _idnext;

    // 定时器管理
    std::unordered_map<uint64, std::shared_ptr<TimerInfo>> _mapSidPtrTimer;
    std::priority_queue<uint64, std::vector<uint64>, ComparetorQue> _queTimer;
    std::condition_variable         _event;
    
    // 简化的任务队列（只存储ID，防止重复）
    std::queue<uint64>              _taskQueue;
    std::unordered_set<uint64>      _executingTasks;  // 正在执行的任务ID集合
    std::condition_variable         _taskEvent;
    
    // 固定线程池
    std::thread                     _thrMain;
    std::vector<std::thread>        _workerThreads;
    
    // 配置参数
    static const int                WORKER_THREAD_COUNT = 8;  // 固定8个工作线程
};

#endif /* KDB_UTIL_KDBTIMER_H_ */
