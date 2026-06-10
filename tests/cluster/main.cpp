/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include <kdbprec.h>

#include <climits>

#include <blogger.h>
#include "kdbTestArgArray.h"
#include <defer.h>
#include <thread>
#include <chrono>
#include <sstream>
#include <random>

#include <kdbClusterImpl.h>
#include <kdbFileUtil.h>

static blog* _log = NULL;

// 当前处理到多数个
std::atomic<int> _lastCount;
static std::atomic<bool> g_stopTest(false);
// 写入完成后填充，只读共享
static std::vector<string> g_readKeys;
// 最大处理多少个（tmain 中按命令行设置）
static int _maxCount = 5000;

static const int kDefaultThreadCount = 10;
static const int kDefaultMaxCount = 5000;
static const int kMaxCountUnit = 1000;

static bool parsePositiveInt(const string& s, int& out)
{
    if (s.empty())
        return false;
    char* end = NULL;
    long v = strtol(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != '\0' || v <= 0 || v > INT_MAX)
        return false;
    out = static_cast<int>(v);
    return true;
}

static void printUsage(const string& procname)
{
    blogError(_log, "argument error,usage: %s [thread_count] [max_count_in_thousands]",
              procname.c_str());
    blogError(_log, "  default: %d threads, %d operations",
              kDefaultThreadCount, kDefaultMaxCount);
    blogError(_log, "  example: %s 20 5   -> 20 threads, 5000 operations",
              procname.c_str());
}


#if 1

void loopThread()
{
    blogTrace(_log, "begin thread");
    defer {
        blogTrace(_log, "end thread");
    };

    auto pdb = getKdbClusterInstance();

    std::ostringstream os;
    os << "tt-" << std::this_thread::get_id() << "-";
    string keyhead = os.str();

    // 热加入收尾等 HA 切换窗口会短暂不可写（cannot write now），属预期；
    // 此处对单条写入做有限重试，仅在持续失败（疑似真实故障）时才中止测试。
    const int kMaxConsecRetry = 1500; // 约 1500*20ms=30s 持续失败才判异常
    while (true)
    {
        if (g_stopTest.load())
            return;

        auto currentIndex = _lastCount++;
        if ((currentIndex%10000) == 0)
        {
            blogInfo(_log, "setkv %d", currentIndex);
        }
        if (currentIndex >= _maxCount)
            return;

        string str = keyhead + to_string(currentIndex%100);
        string v = keyhead + to_string(currentIndex);

        int retry = 0;
        while (!pdb->set(str, str))
        {
            if (g_stopTest.load())
                return;
            if (++retry >= kMaxConsecRetry)
            {
                blogError(_log, "set kv failed persistently,i=%d", currentIndex);
                g_stopTest = true;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

}

void readLoopThread()
{
    blogTrace(_log, "begin read thread");
    defer {
        blogTrace(_log, "end read thread");
    };

    auto pdb = getKdbClusterInstance();

    thread_local std::mt19937 rng(static_cast<unsigned>(
        std::hash<std::thread::id>()(std::this_thread::get_id())));
    std::uniform_int_distribution<size_t> dist(0, g_readKeys.size() - 1);

    while (true)
    {
        if (g_stopTest.load())
            return;

        auto currentIndex = _lastCount++;
        if ((currentIndex % 10000) == 0)
        {
            blogInfo(_log, "getkv %d", currentIndex);
        }
        if (currentIndex >= _maxCount)
            return;

        const string& key = g_readKeys[dist(rng)];
        string v;
        if (!pdb->get(key, v))
        {
            blogError(_log, "get value failed,key=%s,i=%d", key.c_str(), currentIndex);
            g_stopTest = true;
            return;
        }
        if (v != key)
        {
            blogError(_log, "get value mismatch,key=%s,v=%s,i=%d",
                      key.c_str(), v.c_str(), currentIndex);
            g_stopTest = true;
            return;
        }
    }
}

#endif

static bool collectReadKeys(kdbCluster* pdb)
{
    std::vector<string> allKeys;
    if (!pdb->getallKeys(allKeys))
    {
        blogError(_log, "get all key failed");
        return false;
    }
    g_readKeys.clear();
    for (size_t i = 0; i < allKeys.size(); ++i)
    {
        const string& k = allKeys[i];
        // 仅保留压测写入的 key（set(str,str)，key 以 tt- 开头）
        if (k.size() >= 3 && k.compare(0, 3, "tt-") == 0)
            g_readKeys.push_back(k);
    }
    if (g_readKeys.empty())
    {
        blogError(_log, "read key pool is empty");
        return false;
    }
    blogInfo(_log, "collected read keys, count=%zu", g_readKeys.size());
    return true;
}

void printall()
{
    blogInfo(_log, "---------begin print all--------");
    defer {
        blogInfo(_log, "---------end print all--------");
    };

    auto pdb = getKdbClusterInstance();
    std::vector<string> veckey;
    if (!pdb->getallKeys(veckey))
    {
        blogError(_log, "get all key failed");
        return;
    }
    for (auto& k : veckey)
    {
        string v;
        if (!pdb->get(k, v))
        {
            blogError(_log, "get value failed,key=%s", k.c_str());
            return ;
        }
        blogInfo(_log, "[%s, %s]", k.c_str(), v.c_str());
    }
}

class testClusterNotice : public kdbClusterNotice
{
    testClusterNotice(){}
public:
    static std::shared_ptr<testClusterNotice> getinstance() {
        static std::shared_ptr<testClusterNotice> s_instance(new testClusterNotice());
        return s_instance;
    }
private:
    virtual void onClusterStateChange(kdbClusterState from, kdbClusterState to) override {
        blogInfo(_log, "--jia-- state changed,from=%d,to=%d",
                 static_cast<int>(from), static_cast<int>(to));
    }
};

int tmain(int argc, tchar_t const* argv[])
{
    blogger::getinstance()->setMinShowLevel(blogger::Level::trace);
//    blogger::getinstance()->setMinShowLevel(blogger::Level::info);

    _log = blogger::getinstance();

    blogInfo(_log, "begin");

    ntArgArray arg(argc, argv);
    auto procname = arg.next();

    int threadCount = kDefaultThreadCount;
    int maxCount = kDefaultMaxCount;

    if (arg.hasNext())
    {
        if (!parsePositiveInt(arg.next(), threadCount))
        {
            printUsage(procname);
            return 1;
        }
    }
    if (arg.hasNext())
    {
        int maxK = 0;
        if (!parsePositiveInt(arg.next(), maxK))
        {
            printUsage(procname);
            return 1;
        }
        if (maxK > INT_MAX / kMaxCountUnit)
        {
            printUsage(procname);
            return 1;
        }
        maxCount = maxK * kMaxCountUnit;
    }
    if (arg.hasNext())
    {
        printUsage(procname);
        return 1;
    }

    _maxCount = maxCount;
    if (_maxCount > 5000)
       blogger::getinstance()->setMinShowLevel(blogger::Level::info);

    string configpath = kdbFileUtil::configBesideExecutable();
    if (configpath.empty() || !kdbFileUtil::fsexist(configpath))
    {
        blogError(_log, "kdb.config not found beside executable");
        return 1;
    }

    auto pdb = getKdbClusterInstance();

    if (!pdb->init(configpath))
    {
        blogError(_log, "init failed,configpath=%s", configpath.c_str());
        return 1;
    }
    if (!pdb->registerNotice(testClusterNotice::getinstance()))
    {
        blogError(_log, "register notice failed");
        return 1;
    }
    if (!pdb->run())
    {
        blogError(_log, "kdb run failed");
        return 1;
    }

    blogInfo(_log, "---------kdb run--------");
    while (!pdb->isCanWrite())
    {
        ::Sleep(300);
    }
    blogInfo(_log, "---------check kdb can write--------");

//    printall();

    pdb->set("a1", "112");
    pdb->setIf("a1", "111", "110");
    pdb->set("a2", "111");
    pdb->updateIf("a2", "113", "111");

    pdb->set("a2", "113");
    pdb->set("a3", "114");
#if 1

    blogInfo(_log, "begin write test, threads=%d, maxCount=%d", threadCount, _maxCount);
    std::vector<std::thread> vthread;
    // 20线程：1C*8核 42s 60万=1.4万
    // 50线程：34s 60万=1.7万
    for (int i=0; i<threadCount; i++)
    {
        vthread.emplace_back(&loopThread);
    }
    for (auto& thr : vthread)
    {
        if (thr.joinable())
            thr.join();
    }
    blogInfo(_log, "write test done");
    if (g_stopTest.load())
    {
        blogError(_log, "test aborted due to set failure");
        pdb->stop();
        return 1;
    }

    blogInfo(_log, "---------wait kdb can read--------");
    while (!pdb->isCanRead())
    {
        ::Sleep(300);
    }
    blogInfo(_log, "---------check kdb can read--------");

    if (!collectReadKeys(pdb))
    {
        pdb->stop();
        return 1;
    }

    _lastCount = 0;
    g_stopTest = false;

    auto readBegin = std::chrono::steady_clock::now();
    blogInfo(_log, "begin read test, threads=%d, maxCount=%d, keyPool=%zu",
             threadCount, _maxCount, g_readKeys.size());

    std::vector<std::thread> readThreads;
    for (int i = 0; i < threadCount; ++i)
    {
        readThreads.emplace_back(&readLoopThread);
    }
    for (auto& thr : readThreads)
    {
        if (thr.joinable())
            thr.join();
    }

    auto readEnd = std::chrono::steady_clock::now();
    auto readMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        readEnd - readBegin).count();
    double readOpsPerSec = readMs > 0 ? (_maxCount * 1000.0 / readMs) : 0;
    blogInfo(_log, "read test done, ops=%d, elapsedMs=%lld, opsPerSec=%.1f",
             _maxCount, static_cast<long long>(readMs), readOpsPerSec);

    if (g_stopTest.load())
    {
        blogError(_log, "test aborted due to get failure");
        pdb->stop();
        return 1;
    }
//    for (int i=0; i<1000000; i++)
//    {
//        if ((i%10000) == 0)
//            blogInfo(_log, "setkv %d", i);
//
//        if (!setkv(dbw, "t11", "111"))
//        {
//            blogError(_log, "set kv failed,i=%d", i);
//            break;
//        }
//    }
#endif

    // for (int i=0; i<5; i++)
    // {
    //     ::Sleep(1000);
    // }

//    printall();
    blogInfo(_log, "end test");
    pdb->stop();
    blogInfo(_log, "close kdb");


//    ::Sleep(1000*2);
//    ::Sleep(5*1000);


    blogInfo(_log, "---end---");
}


