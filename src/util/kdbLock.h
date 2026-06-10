/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBLOCK_H_
#define KDB_UTIL_KDBLOCK_H_

#include <pthread.h>
#include <mutex>
#include <thread>

class kdbLock
{
public:
    kdbLock();
//    ~kdbLock();
    void rlock();
    void wlock();
    void unlock();
private:
    pthread_rwlock_t    _lockPthread;
};

enum class LockType
{
    WRITE,
    READ,
};

class kdbAutoLock
{
public:
    kdbAutoLock(kdbLock& lock, LockType type = LockType::WRITE);
    kdbAutoLock(kdbLock* plock, LockType type = LockType::WRITE);
    kdbAutoLock(std::mutex& mutex);
    kdbAutoLock(std::recursive_mutex& mutex);
    ~kdbAutoLock();
    void unlock();
    void lock();
private:
    kdbLock* _lock;
    std::mutex* _mutex;
    std::recursive_mutex*   _recursive_mutex;
    bool        _islock;
};


#endif /* KDB_UTIL_KDBLOCK_H_ */
