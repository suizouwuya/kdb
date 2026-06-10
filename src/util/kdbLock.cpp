/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbLock.h"
#include <pthread.h>

kdbLock::kdbLock()
{
    _lockPthread = PTHREAD_RWLOCK_INITIALIZER;
}
void kdbLock::rlock()
{
    pthread_rwlock_rdlock(&_lockPthread);
}

void kdbLock::wlock()
{
    pthread_rwlock_wrlock(&_lockPthread);
}

void kdbLock::unlock()
{
    pthread_rwlock_unlock(&_lockPthread);
}

kdbAutoLock::kdbAutoLock(kdbLock& lock, LockType type) : _lock(&lock)
{
    _mutex = nullptr;
    _recursive_mutex = nullptr;
    if (type == LockType::WRITE)
        _lock->wlock();
    else
        _lock->rlock();
    _islock = true;
}

kdbAutoLock::kdbAutoLock(kdbLock *plock, LockType type) : _lock(plock)
{
    _mutex = nullptr;
    _recursive_mutex = nullptr;
    if (type == LockType::WRITE)
        _lock->wlock();
    else
        _lock->rlock();
    _islock = true;
}

kdbAutoLock::kdbAutoLock(std::mutex& mutex) : _lock(nullptr)
{
    _recursive_mutex = nullptr;
    _mutex = &mutex;
    _mutex->lock();
    _islock = true;
}

kdbAutoLock::kdbAutoLock(std::recursive_mutex& mutex)
{
    _lock = NULL;
    _mutex = NULL;
    _recursive_mutex = &mutex;
    _recursive_mutex->lock();
    _islock = true;
}

kdbAutoLock::~kdbAutoLock()
{
    unlock();
}
void kdbAutoLock::unlock()
{
    if (_islock)
    {
        if (_lock)
            _lock->unlock();
        else if (_mutex)
            _mutex->unlock();
        else if (_recursive_mutex)
            _recursive_mutex->unlock();
        _islock = false;
    }
}

void kdbAutoLock::lock()
{
    if (_islock)
        return;

    if (_lock)
        _lock->wlock();
    else if (_mutex)
        _mutex->lock();
    else if (_recursive_mutex)
        _recursive_mutex->lock();
    else
        return;
    _islock = true;
}
