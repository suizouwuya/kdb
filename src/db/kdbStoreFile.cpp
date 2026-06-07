#include <kdbprec.h>
#include "kdbStoreFile.h"
#include <boost/filesystem.hpp>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <defer.h>
#include <stdio.h>
#include "BufferFormat.h"
#include <blogger.h>
#include <kdbFileUtil.h>
#include <kdbTime.h>
#include <kdbProcess.h>
#include <kdbSha.h>
#include <kdbTimer.h>


#define DATA_FILE_MAX_ITEM_COUNT 100000

#define REDO_FILE_LIMIT_SIZE (10*1024*1024)
#define REDO_FILE_COUNT_LIMIT (10000)

// 刷新缓存时间间隔
#define REFRESH_UPDATE_DATA_TIME_INTERVAL   (5*60)
// 刷新缓存触发条数，如满足条数将在1秒内刷新
#define REFRESH_CACHE_TRIGGER_COUNT (10000)

// 第一个文件索引 redolog data
#define FIRST_FILE_INDEX 1

namespace fs = boost::filesystem;

blog* kdbStoreFile::_log = blogger::getinstance();

ByteBuffer32& operator<<(ByteBuffer32& buf, const FileDataHead& head)
{
    buf << head.seqmin.id;
    buf << head.seqmax.id;
    buf << head.redofrom.id;
    buf << head.redoto.id;
    buf << head.count;
    buf << head.redofromFileIndex;
    buf << head.redofromFilePos;
    buf << head.redotoFileIndex;
    buf << head.redotoFilePos;

    buf << head.lastredo;
    buf << head.lastseq;
    buf << head.lastredofileindex;
    buf << head.lastredoPosBegin;
    return buf;
}

ByteBuffer32& operator>>(ByteBuffer32& buf, FileDataHead& head)
{
    buf >> head.seqmin.id;
    buf >> head.seqmax.id;
    buf >> head.redofrom.id;
    buf >> head.redoto.id;
    buf >> head.count;
    buf >> head.redofromFileIndex;
    buf >> head.redofromFilePos;
    buf >> head.redotoFileIndex;
    buf >> head.redotoFilePos;

    buf >> head.lastredo;
    buf >> head.lastseq;
    buf >> head.lastredofileindex;
    buf >> head.lastredoPosBegin;
    return buf;
}

uint32_t FileDataHead::getMinSize()
{
    ByteBuffer32 buf;
    FileDataHead head;
    buf << head;
    return buf.size();
}

uint32_t FileDataHead::getMaxSize()
{
    ByteBuffer32 buf;
    FileDataHead head;
    buf << head;
    // redofromFile, redotoFile 最大长度255
    return buf.size() + (255 + 255)*2;
}


ByteBuffer32& operator<<(ByteBuffer32& buf, const FileDataItem& item)
{
    buf << item.redoID.id;
    buf << item.seq.id;
    buf << item.key;
    buf << item.value;
    return buf;
}

ByteBuffer32& operator>>(ByteBuffer32& buf, FileDataItem& item)
{
    buf >> item.redoID.id;
    buf >> item.seq.id;
    buf >> item.key;
    buf >> item.value;
    return buf;
}

uint32_t FileDataItem::getMinSize()
{
    ByteBuffer32 buf;
    FileDataItem item;
    buf << item;
    return buf.size();
}

uint32_t FileDataItem::getMaxSize()
{
    ByteBuffer32 buf;
    FileDataItem item;
    buf << item;
    // key, value 最大长度255 （双倍保障）
    return buf.size() + (255 + 255)*2;
}

ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoItemBody& item)
{
    buf << item.redoid.id;
    buf << item.seq.id;
    buf << item.seqPrevious.id;
    buf << item.status;
    buf << item.bfExtra;
    buf << item.timems;
    buf << item.key;
    buf << item.value;
    buf << item.fileBeginPos;
    return buf;
}

ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoItemBody& item)
{
    buf >> item.redoid.id;
    buf >> item.seq.id;
    buf >> item.seqPrevious.id;
    buf >> item.status;
    buf >> item.bfExtra;
    buf >> item.timems;
    buf >> item.key;
    buf >> item.value;
    buf >> item.fileBeginPos;
    return buf;
}

ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoItem& item)
{
    buf << item.bodysize;
    buf << item.body;
    return buf;
}
ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoItem& item)
{
    buf >> item.bodysize;
    buf >> item.body;
    return buf;
}

ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoCache& swap)
{
    buf << swap.fileindex;
    buf << swap.posWriteBegin;
    buf << swap.sizeWrite;
    buf << swap.shaRedo;
    return buf;
}

ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoCache& swap)
{
    buf >> swap.fileindex;
    buf >> swap.posWriteBegin;
    buf >> swap.sizeWrite;
    buf >> swap.shaRedo;
    return buf;
}

ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoSnapHead& head)
{
    buf << head.maxredo;
    buf << head.maxredofileindex;
    buf << head.maxredoposBegin;
    buf << head.maxseq;
    buf << head.countUnCompletedTransaction;
    buf << head.lastredo;
    buf << head.lastseq;
    buf << head.lastredofileindex;
    buf << head.lastredoPosBegin;
    buf << head.nextseq;
    buf << head.nextredo;
    buf << head.shaData;
    return buf;
}
ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoSnapHead& head)
{
    buf >> head.maxredo;
    buf >> head.maxredofileindex;
    buf >> head.maxredoposBegin;
    buf >> head.maxseq;
    buf >> head.countUnCompletedTransaction;
    buf >> head.lastredo;
    buf >> head.lastseq;
    buf >> head.lastredofileindex;
    buf >> head.lastredoPosBegin;
    buf >> head.nextseq;
    buf >> head.nextredo;
    buf >> head.shaData;
    return buf;
}

ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoSnap& redosnap)
{
    buf << redosnap.head;
    buf << redosnap.mapUnCompletedTransaction;
    return buf;
}

ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoSnap& redosnap)
{
    buf >> redosnap.head;
    buf >> redosnap.mapUnCompletedTransaction;
    return buf;
}

kdbStoreFile::kdbStoreFile()
{
    _dbLockfd = -1;
    _isStop = true;
    _currentRedoFileIndex = 0;
    _refreshUpdateDataCache = false;
    _hasRedoCacheNeedWrite = false;
    _currentRedoFileDescriptor = -1;
    _currentRedoFileSize = 0;
    _countWriteRedologCustomerWaitMarkFrom = 1;
    _countWriteRedologCustomerWaitQueue = 0;
    _isAsyncRedofileWriteQueueEmpty = true;
}

kdbStoreFile::~kdbStoreFile()
{
    Close();
}

bool kdbStoreFile::Open(const std::string& dbDirPath, bool isAutoCreate)
{
    //数据防篡改校验（要检查日志是否被篡改）
    // 检测机制：定期检测（每天检测2次）
    //检测方法：md5+sha256，与记录的文件比对
    //  记录的文件：文件index+filepos，放在cache中一起管理，支持追加数据后持续增量计算
    // 日志文件防篡改校验要求：24小时内发现，停止进程
    // data文件防篡改校验要求：启动时立即发现，运行过程中24小时内发现文件变更
    // 其他文件防篡改：暂不需要，因为不是特别重要

    kdbAutoLock lock(_lockAll);

    if (dbDirPath == "")
    {
        blogError(_log, "open failed,dbdirpath is empty");
        return false;
    }
    bool succ = false;
    defer {
        if (!succ)
            _dbdir.clear();
    };

    _dbdir = fs::absolute(dbDirPath).string();
    blogInfo(_log, "open kdb path=%s", _dbdir.c_str());

    if (!fs::exists(_dbdir))
    {
        if (!isAutoCreate)
        {
            blogError(_log, "db dir not exist,path=%s", _dbdir.c_str());
            return false;
        }

        if (!makeSureDir(_dbdir))
        {
            blogError(_log, "create directory failed");
            return false;
        }
    }

    if (!lockFile())
    {
        blogError(_log, "lock file failed");
        return false;
    }
    
    if (!initFileRedo())
        return false;
    if (!initFileData())
        return false;


    // 会改变data内容，需要与 updateToDataFile连用
    if (!initFileRedoSnap())
        return false;
    if (!updateToDataFile())
        return false;

//    if (!initReadAllData())
//        return false;

    // 检查不要有额外的异常文件
    if (!checkInvalidFile())
        return false;

    _isStop = false;

    blogInfo(_log, "open kdb success,path=%s", _dbdir.c_str());
    succ = true;
    return true;
}

bool kdbStoreFile::Run()
{
//    _threadUpdateData = std::thread(&kdbStoreFile::loopUpdateToData, this);
//    _threadRedoCache = std::thread(&kdbStoreFile::loopUpdateRedoCache, this);
//    _threadSyncRedolog = std::thread(&kdbStoreFile::loopSyncRedolog, this);

    kdbAutoLock lock(_lockthread);
    _threads.emplace_back(&kdbStoreFile::loopAsyncWriteRedofile, this);
    _threads.emplace_back(&kdbStoreFile::loopUpdateToData, this);
    _threads.emplace_back(&kdbStoreFile::loopUpdateRedoCache, this);
    _threads.emplace_back(&kdbStoreFile::loopWriteRedolog, this);


    auto& timer = kdbTimer::getinstance();
    auto self = shared_from_this();

    // 1 min
    auto id1 = timer.addRepeateTimer(60, [self, this](uint64 id){
        kdbAutoLock lock(_locksnapcache);
        _setUnUsedSeq2.clear();
        _setUnUsedSeq.swap(_setUnUsedSeq2);
    });
    // 检查redosha是否变更，间隔10 h
    auto id2 = timer.addRepeateTimer(10*60*60, [self, this](uint64 id){
        // data file 不监控，即使出问题也可以通过redofile还原
        if (!checkRedoSha()) {
            kdbProcess::getinstance().terminateSelfProcess("check redo file sha not matched");
        }
    });

    if (id1 == 0 || id2 == 0)
    {
        blogError(_log, "timer add repeate timer failed");
        return false;
    }
    _vecTimer.push_back(id1);
    _vecTimer.push_back(id2);
    if (!timer.run())
    {
        blogError(_log, "timer run failed");
        return false;
    }

    // 立即触发redosha检查
    timer.trigger(id2);
    return true;
}

bool kdbStoreFile::Close()
{
    {
        kdbAutoLock lock(_lockAll);
        if (_isStop)
            return true;
    }

    // 优雅停机：在停止工作线程之前先排空 redo 写队列并做一次最终 checkpoint，
    // 确保最后一批已提交但尚未 checkpoint 的数据进入 data 快照与 redocache，
    // 避免正常关闭丢失数据。此时工作线程仍在运行，队列才能被消费。
    // 仅在 Open 成功（_dbdir 非空）时执行；未 Run 时队列为空会立即返回。
    if (!_dbdir.empty())
    {
        if (!waitWriteRedofileQueueAll())
            blogError(_log, "close: drain redo write queue failed, recent commits may be lost");
        if (!updateToDataFile())
            blogError(_log, "close: final update to data file failed");
        if (!updateRedoCacheFile())
            blogError(_log, "close: final update redo cache failed");
    }

    {
        kdbAutoLock lock(_lockAll);
        if (_isStop)
            return true;
        _isStop = true;
    }
    _condWriteRedolog.notify_all();

    {
        kdbAutoLock lock(_lockthread);
        auto& tm = kdbTimer::getinstance();
        for (auto& id : _vecTimer)
            tm.cancelTimer(id);
        _vecTimer.clear();
    }
    for (auto& thr : _threads)
    {
        if (thr.joinable())
            thr.join();
    }
    _threads.clear();
//    if (_threadUpdateData.joinable())
//        _threadUpdateData.join();
//    if (_threadRedoCache.joinable())
//        _threadRedoCache.join();
//    if (_threadSyncRedolog.joinable())
//        _threadSyncRedolog.join();

    closeRedoFile();

    unlockFile();

    return true;
}

/**
 * commit:
 *      采用异步提交（延迟1秒）
 *      为什么不会产生问题：
 *          1.缓存：
 *              对外接口中，只要commit后就可以查到（这是上层实现的）
 *              只要commit后，效果就与commit相同，是通过_redosnap.mapUnCompletedTransaction+_setAsyncCommit实现
 *              _updateDataCache.mapUpdateCache虽然也有记录，但是并未使用(仅初始化时用了一次)
 *          2.文件存储：
 *              保障prepared重要数据先落盘，所以不会丢失
 *          3.文件存储恢复：
 *              启动时检查仅prepared的内容，自动commit
 * prepared、rollback：
 *      同步提交，等待文件sync后才返回
 * 顺序问题：
 *      写磁盘+刷缓存的处理，都在loopWriteRedofile单线程中处理
 */
bool kdbStoreFile::addTransactionLog(TransactionInfo& info)
{
    blogDebug(_log, "begin add transaction,seq=%ld,seqpre=%ld,status=%d,bfsize=%ld,"
            "k=%s,v=%s",
            info.seq.id, info.seqPrevious.id, static_cast<int>(info.status), info.bfExtra.size(),
            info.key.c_str(), info.v.c_str());
    info.timestamp = kdbTime::getNow64();

    {
        kdbAutoLock lock(_locksnapcache);
        if (_setInProgress.count(info.seq) != 0)
        {
            blogError(_log, "transaction conflict,seq in progress,seq=%ld", info.seq.id);
            return false;
        }
        auto unusedCount = _setUnUsedSeq.erase(info.seq) + _setUnUsedSeq2.erase(info.seq);
        if (unusedCount == 0 && _redosnap.head.maxseq > info.seq)
        {
            if (!isTransactionStatusComplete(info.status))
            {
                blogError(_log, "invalid transaction,seq=%ld,status=%d,maxseq=%ld",
                          info.seq.id, static_cast<int>(info.status), _redosnap.head.maxseq.id);
                return false;
            }
            if (_redosnap.mapUnCompletedTransaction.count(info.seq) == 0)
            {
                blogError(_log, "invalid transaction,not found uncomplete,seq=%ld,status=%d,maxseq=%ld",
                          info.seq.id, static_cast<int>(info.status), _redosnap.head.maxseq.id);
                return false;
            }
            if (_setAsyncCommit.count(info.seq) != 0)
            {
                blogError(_log, "invalid transaction,already commit,seq=%ld,status=%d,maxseq=%ld",
                          info.seq.id, static_cast<int>(info.status), _redosnap.head.maxseq.id);
                return false;
            }
        }
        _setInProgress.insert(info.seq);
    }
    defer {
        kdbAutoLock lock(_locksnapcache);
        _setInProgress.erase(info.seq);
    };

    auto nQueueWaitMark = addWriteRedofileQueue(info);
    if (nQueueWaitMark == 0)
        return false;

    blogTrace(_log, "--jia-- waitmark=%ld", nQueueWaitMark);
    if (!waitWriteRedofileQueue(nQueueWaitMark))
        return false;

    blogDebug(_log, "succ add transaction,seq=%ld", info.seq.id);
    return true;
}


bool kdbStoreFile::addPreparedTransactionLog(TransactionInfo& info, const kdbConditionString& cond)
{
    blogDebug(_log, "begin add transaction,seq=%ld,seqpre=%ld,status=%d,bfsize=%ld,"
            "k=%s,v=%s",
            info.seq.id, info.seqPrevious.id, static_cast<int>(info.status), info.bfExtra.size(),
            info.key.c_str(), info.v.c_str());
    info.timestamp = kdbTime::getNow64();

    {
        kdbAutoLock lock(_locksnapcache);
        if (info.status != DBTransactionStatus::PREPARED)
        {
            blogError(_log, "this function only support prepared transacation,key=%s", info.key.c_str());
            return false;
        }

        { // 等待当前所有async+sync队列
            auto it = _mapKeyInProgress.find(info.key);
            if (it != _mapKeyInProgress.end())
            {
                lock.unlock();
                // 尝试等待一下async队列
                doAllAsyncWriteRedoQueue();
                auto condwait = getAllWaitCondMark();
                if (!waitWriteRedofileQueue(condwait))
                    return false;

                lock.lock();
                // 如果还没处理完，则处理失败
                it = _mapKeyInProgress.find(info.key);
                if (it != _mapKeyInProgress.end())
                {
                    blogError(_log, "key in progress,key=%s,seq=%ld", info.key.c_str(), it->second.id);
                    return false;
                }
            }
        }

        const auto it = _mapCacheData.find(info.key);
        bool isMatch = false;
        if (it == _mapCacheData.end())
            isMatch = cond.checkMatch(false);
        else
            isMatch = cond.checkMatch(true, it->second.value);
        if (!isMatch)
            return !cond.isErrorIfNotMatch();

        info.seq = useNextSeq();
        if (it == _mapCacheData.end())
            info.seqPrevious = DBSeqID();
        else
            info.seqPrevious = it->second.seq;

        if (_setInProgress.count(info.seq) != 0)
        {
            blogError(_log, "transaction conflict,seq in progress,seq=%ld", info.seq.id);
            return false;
        }
        // check is seq inprogress
        auto unusedCount = _setUnUsedSeq.erase(info.seq) + _setUnUsedSeq2.erase(info.seq);
        if (unusedCount == 0)
        {
            blogError(_log, "invalid transaction,key=%s,seq=%ld", info.key.c_str(), info.seq.id);
            return false;
        }

        _setInProgress.insert(info.seq);
        _mapKeyInProgress.insert(std::make_pair(info.key, info.seq));
    }
    defer {
        kdbAutoLock lock(_locksnapcache);
        _setInProgress.erase(info.seq);
        if (_redosnap.mapUnCompletedTransaction.count(info.seq) == 0)
            _mapKeyInProgress.erase(info.key);
    };

    auto nQueueWaitMark = addWriteRedofileQueue(info);

    blogTrace(_log, "--jia-- waitmark=%ld,seq=%ld", nQueueWaitMark, info.seq.id);
    if (!waitWriteRedofileQueue(nQueueWaitMark))
        return false;

    blogDebug(_log, "succ add transaction,seq=%ld,waitmark=%ld", info.seq.id, nQueueWaitMark);
    return true;
}

kdbStoreFile::SyncIdempotentAction kdbStoreFile::checkSyncIdempotentLocked(const TransactionInfo& info) const
{
    if (info.status == DBTransactionStatus::PREPARED)
    {
        auto it = _redosnap.mapUnCompletedTransaction.find(info.seq);
        if (it != _redosnap.mapUnCompletedTransaction.end()
            && it->second.key == info.key
            && it->second.v == info.v
            && it->second.status == info.status)
        {
            return SyncIdempotentAction::Skip;
        }
        return SyncIdempotentAction::Apply;
    }

    if (!isTransactionStatusComplete(info.status))
        return SyncIdempotentAction::Apply;

    if (info.seq > _redosnap.head.maxseq)
        return SyncIdempotentAction::Apply;

    if (_redosnap.mapUnCompletedTransaction.count(info.seq) != 0)
        return SyncIdempotentAction::Apply;

    if (_setAsyncCommit.count(info.seq) != 0)
        return SyncIdempotentAction::Apply;

    if (isTransactionStatusCommit(info.status))
    {
        auto it = _mapCacheData.find(info.key);
        if (it == _mapCacheData.end())
        {
            blogError(_log, "sync idempotent conflict,commit missing key,seq=%ld,key=%s",
                      info.seq.id, info.key.c_str());
            return SyncIdempotentAction::Conflict;
        }
        if (it->second.seq > info.seq)
            return SyncIdempotentAction::Skip;
        if (it->second.seq == info.seq)
        {
            if (it->second.value == info.v)
                return SyncIdempotentAction::Skip;
            blogError(_log, "sync idempotent conflict,same seq different value,seq=%ld,key=%s",
                      info.seq.id, info.key.c_str());
            return SyncIdempotentAction::Conflict;
        }
        return SyncIdempotentAction::Apply;
    }

    return SyncIdempotentAction::Skip;
}

bool kdbStoreFile::addBatchTransactionLog(const std::vector<TransactionInfo>& data, std::vector<DBSeqID>& vecFailed)
{
    if (data.empty())
        return true;

    defer {
        kdbAutoLock lock(_locksnapcache);
        for (auto& info : data)
            _setInProgress.erase(info.seq);
    };
    std::unordered_set<DBSeqID> setInProgress;

    uint64 nMaxQueueWaitMark = 0;

    for (auto& info : data)
    {
        blogDebug(_log, "begin add transaction,seq=%ld,seqpre=%ld,status=%d,bfsize=%ld,"
                "k=%s,v=%s",
                info.seq.id, info.seqPrevious.id, static_cast<int>(info.status), info.bfExtra.size(),
                info.key.c_str(), info.v.c_str());

        {
            kdbAutoLock lock(_locksnapcache);
            if (_setInProgress.count(info.seq) != 0 && setInProgress.count(info.seq) == 0)
            {
                blogError(_log, "transaction conflict,seq in progress,seq=%ld", info.seq.id);
                vecFailed.push_back(info.seq);
                continue;
            }

            auto idempotent = checkSyncIdempotentLocked(info);
            if (idempotent == SyncIdempotentAction::Skip)
            {
                blogTrace(_log, "sync idempotent skip,seq=%ld,key=%s,status=%d",
                          info.seq.id, info.key.c_str(), static_cast<int>(info.status));
                continue;
            }
            if (idempotent == SyncIdempotentAction::Conflict)
            {
                vecFailed.push_back(info.seq);
                continue;
            }

            _setInProgress.insert(info.seq);
            setInProgress.insert(info.seq);
        }

        auto nQueueWaitMark = addWriteRedofileQueue(info);
        if (nQueueWaitMark > nMaxQueueWaitMark)
            nMaxQueueWaitMark = nQueueWaitMark;
    }

    blogTrace(_log, "--jia-- waitmark=%ld", nMaxQueueWaitMark);
    if (!waitWriteRedofileQueue(nMaxQueueWaitMark))
        return false;

    for (auto& info : data)
        blogDebug(_log, "succ add transaction,seq=%ld", info.seq.id);
    return true;
}
bool kdbStoreFile::isSeqTransactionPrepared(DBSeqID seq) const
{
    kdbAutoLock lock(_locksnapcache);
    return (_redosnap.mapUnCompletedTransaction.count(seq) > 0 && _setAsyncCommit.count(seq) == 0);
}

bool kdbStoreFile::getPreparedTransaction(DBSeqID seq, TransactionInfo& info) const
{
    kdbAutoLock lock(_locksnapcache);
    auto it = _redosnap.mapUnCompletedTransaction.find(seq);
    if (it == _redosnap.mapUnCompletedTransaction.end())
    {
        blogWarn(_log, "not found prepared transaction,seq=%ld", seq.id);
        return false;
    }
    if (_setAsyncCommit.count(seq) != 0)
    {
        blogWarn(_log, "transaction already commit,seq=%ld", seq.id);
        return false;
    }
    info = it->second;
    return true;
}

bool kdbStoreFile::readAllUnCompletedTransaction(std::vector<TransactionInfo>& data)
{
    if (!waitWriteRedofileQueueAll())
    {
        blogError(_log, "read prepared failed,because of wait write all failed");
        return false;
    }

    kdbAutoLock lock(_locksnapcache);
    for (auto& v : _redosnap.mapUnCompletedTransaction)
    {
        if (_setAsyncCommit.count(v.first) != 0)
            continue;
        data.emplace_back(v.second);
    }
    return true;
}

bool kdbStoreFile::initReadAllData()
{
    kdbAutoLock lock(_locksnapcache);
    if (_dbdir.empty())
    {
        blogError(_log, "not open db");
        return false;
    }
    if (!_threads.empty())
    {
        blogError(_log, "need use before run");
        return false;
    }
    _mapCacheData.clear();
    // _dataFileView 必须严格等于 data/*.dat 的纯文件内容（不叠加 _updateDataCache），
    // 它是 checkpoint 指纹 shaData 的唯一来源，因此每次重建前先清空。
    _dataFileView.clear();

    // 1. 读取文件内容
    for (uint32 i=1; ; i++)
    {
        auto path = getDataFilePathByIndex(i);
        if (!fs::exists(path))
            break;

        kdbFileData data;
        if (!readFileData(path, data))
            return false;
        for (auto& v : data.mapData)
        {
            // 后续 data 文件覆盖前序同名 key，与 _mapCacheData 的覆盖行为保持一致。
            DBStoreValue sv(v.second.seq, v.second.value);
            _dataFileView[v.first] = sv;

            auto it = _mapCacheData.find(v.first);
            if (it == _mapCacheData.end())
            {
                _mapCacheData.emplace(v.first, sv);
            }
            else
            {
                it->second = sv;
            }
        }
    }

    blogDebug(_log, "read update cache,cachesize=%ld", _updateDataCache.mapUpdateCache.size());

    // 2.读取缓存内容
    for (auto& cacheitem : _updateDataCache.mapUpdateCache)
    {
        auto& item = cacheitem.second.item.body;
        if (isTransactionStatusCommit(item.status))
        {
            _mapCacheData[cacheitem.first] = DBStoreValue(item.seq, item.value);
        }
        else
        {
            _mapCacheData.erase(cacheitem.first);
        }
    }

    for (const auto& v : _mapCacheData)
        _setCacheKeys.insert(v.first);
    return true;
}

// thread unsafe
DBRedoID kdbStoreFile::nextRedoid()
{
    kdbAutoLock lock(_locksnapcache);
    return _redosnap.head.nextredo++;
}

DBRedoID kdbStoreFile::reserveRedoid(uint32 count)
{
    // 一次加锁预留 [base, base+count) 共 count 个连续 redoid。
    // 与逐条调用 nextRedoid() 自增的结果完全等价（base, base+1, ... base+count-1），
    // 仅把 count 次加锁/解锁压缩为 1 次。
    kdbAutoLock lock(_locksnapcache);
    DBRedoID base = _redosnap.head.nextredo;
    _redosnap.head.nextredo.id += count;
    return base;
}

namespace {
// 逐键累计哈希的唯一实现：data 文件防篡改指纹的字节布局由此处统一约定。
// 写入端(dataFileViewToSha)与启动校验端(dataToSha)必须使用同一实现，
// 否则两端字节流不一致会导致校验误判。
inline void shaUpdateKeyValue(kdbSha& sha, const std::string& key, const DBStoreValue& v)
{
    sha.update(key);
    sha.update(v.value);
    sha.update(&v.seq, sizeof(v.seq));
}
} // namespace

void kdbStoreFile::dataToSha(kdbSha& sha) const
{
    sha.reset();
    kdbAutoLock lock(_locksnapcache);

    for (auto& k : _setCacheKeys)
    {
        auto it = _mapCacheData.find(k);
        if (it == _mapCacheData.end())
            continue;
        shaUpdateKeyValue(sha, k, it->second);
    }
    blogTrace(_log, "data sha size=%ld", _setCacheKeys.size());
}

void kdbStoreFile::dataFileViewToSha(kdbSha& sha) const
{
    sha.reset();
    kdbAutoLock lock(_locksnapcache);

    // _dataFileView 已是有序 map，遍历顺序与 dataToSha 遍历有序的 _setCacheKeys 一致。
    for (const auto& kv : _dataFileView)
    {
        shaUpdateKeyValue(sha, kv.first, kv.second);
    }
    blogTrace(_log, "data file view sha size=%ld", _dataFileView.size());
}

DBSeqID kdbStoreFile::getMaxSeq() const
{
    kdbAutoLock lock(_locksnapcache);
    return _redosnap.head.maxseq;
}

//todo 需要优化处理
DBSeqID kdbStoreFile::useNextSeq()
{
    kdbAutoLock lock(_locksnapcache);
    if (_redosnap.head.nextseq <= _redosnap.head.maxseq)
    {
        _redosnap.head.nextseq = _redosnap.head.maxseq;
        _redosnap.head.nextseq++;
    }
    /**
     * 为什么未使用的seq要缓存：禁止使用未申请的<MaxSeq的seq
     * 因为会使用maxseq作为标记，小于maxseq的必须在unused队列中才允许使用
     */
    _setUnUsedSeq.insert(_redosnap.head.nextseq);
    return _redosnap.head.nextseq++;
}

bool kdbStoreFile::lockFile()
{
    _dbLockFile = _dbdir + "/kdb.lock";

    int fd = kdbFileUtil::lockFile(_dbLockFile);
    if (fd < 0)
    {
        blogError(_log, "lock file failed,maybe already lock, or cannot write file,path=%s",
                  _dbLockFile.c_str());
        return false;
    }
    
    _dbLockfd = fd;
    return true;
}

void kdbStoreFile::unlockFile()
{
    if (_dbLockfd == -1)
        return;

    kdbFileUtil::unlockFile(_dbLockfd);
    _dbLockfd = -1;
    // 不删除文件，以免关闭过程中其他进程锁定了该文件
}

bool kdbStoreFile::initFileData()
{
    bool succ = false;
    defer {
        if (!succ)
            blogError(_log, "init data file failed");
        else
            blogDebug(_log, "init data file success");
    };
    kdbAutoLock lock(_lockAll);

    fs::path dataDir = fs::path(_dbdir) / "data";
    if (!makeSureDir(dataDir.string()))
        return false;

    // 遍历所有的 data00001.dat data00001.dat.swap文件
    for (uint32 i=1; ; i++)
    {
        fs::path datafile = getDataFilePathByIndex(i);
        fs::path swapfile = datafile.string() + ".swap";

        if (fs::exists(datafile))
            continue;

        if (fs::exists(swapfile))
        {
            if (!fsrename(swapfile.string(), datafile.string()))
                return false;

            continue;
        }
        break;
    }

    succ = true;
    return succ;
}
bool kdbStoreFile::initFileRedoSnap()
{
    blogDebug(_log, "begin init redo snap file");
    bool succ = false;
    defer {
        if (!succ)
            blogError(_log, "init redo snap failed");
        else
            blogDebug(_log, "init redo snap success");
    };

    kdbAutoLock lock(_lockAll);
    kdbAutoLock lockcache(_locksnapcache);

    // 1. 处理snap内容
    fs::path pathredosnap = getRedoSnapFilePath();
    fs::path pathredosnapswap = pathredosnap.string() + ".swap";

    // 2.读取信息到缓存
    // todo 需要调测验证
//    FileRedoSnap _redosnap;

    do
    {
        if (fs::exists(pathredosnap))
        {
            if (!readFileRedoSnap(_redosnap))
                return false;
            break;
        }

        if (!fs::exists(pathredosnapswap))
            break;

        if (!fsrename(pathredosnapswap.string(), pathredosnap.string()))
            return false;
    } while (0);

    if (!initReadAllData())
        return false;

    // 校验 data
    {
        kdbSha shaNow;
        dataToSha(shaNow);
        kdbSha shaLog(_redosnap.head.shaData);
        if (shaNow.calcuHash() != shaLog.calcuHash())
        {
            blogError(_log, "check data hash changed, check kdb/data/ files");
            return false;
        }
        if (shaNow.checkError() || shaLog.checkError())
        {
            blogError(_log, "sha has error");
            return false;
        }
        blogDebug(_log, "check data sha hash match");
    }

    bool hasChanged = false;
    // read redo to redosnap
    {
        auto fileindex = _redosnap.head.lastredofileindex;
        auto pos = _redosnap.head.lastredoPosBegin;
        if (fileindex == 0) {
            fileindex++;
            pos = 0;
        }
        blogDebug(_log, "redo snap info,fileindex=%d, lastredopos=%d", fileindex, pos);

        for (; ; fileindex++, pos=0)
        {
            auto redopath = getRedoFilePathByIndex(fileindex);
            if (!fs::exists(redopath))
                break;
            ByteBuffer32 bf;
            if (!readFile(redopath, bf, pos, SEEK_SET))
            {
                blogError(_log, "read redofile failed");
                return false;
            }
            if (bf.empty())
                continue;
            blogDebug(_log, "read redo file,index=%d,pos=%d", fileindex, pos);

            while (bf.rpos() < bf.wpos())
            {
                UpdateTransactionCacheItem cacheitem;
                cacheitem.redofileindex = fileindex;
                if (!readBuffer(bf, cacheitem.item, ErrorAction::LogError))
                    return false;

                TransactionInfo info;
                if (!toTransactionByRedoitem(cacheitem.item, info))
                    return false;
                updateSnapCache(info, cacheitem);
                hasChanged = true;
            }
        }
    }

    if (hasChanged)
    {
        // data 恢复场景
        if (_redosnap.head.shaData.empty())
        {
            blogWarn(_log, "check data not exist, will recovery");
            if (!checkRedoSha())
            {
                blogError(_log, "check redo sha changed");
                return false;
            }
        }

        if (!initReadAllData())
            return false;
    }

    succ = true;
    return succ;
}
bool kdbStoreFile::initFileRedo()
{
    blogDebug(_log, "begin init redo file");
    bool succ = false;
    defer {
        if (!succ)
            blogError(_log, "init redo file failed");
        else
            blogDebug(_log, "init redo file success");
    };

    kdbAutoLock lock(_lockAll);

    fs::path redodir = fs::path(_dbdir) / "redo";
    if (!makeSureDir(redodir.string()))
        return false;

    // 1. 如不存在 .swap 但存在 .swap.swap
    //      则rename .swap.swap -> .swap
    //      场景： rename .swap.swap -> .swap时意外终止
    auto redocacheFilePath = getRedoCacheFilePath();
    {
        auto redocacheSwapFilePath = getRedoCacheSwapFilePath();
        if (!fs::exists(redocacheFilePath))
        {
            if (fs::exists(redocacheSwapFilePath))
            {
                if (!fsrename(redocacheSwapFilePath, redocacheFilePath))
                    return false;
            }
        }
    }

    // 2. 读取 .swap内容
    do{
        if (!fs::exists(redocacheFilePath))
            break;
        //repair redolog
        ByteBuffer32 bf;
        if (!readFile(redocacheFilePath, bf))
            return false;

        if (!readBuffer(bf, _redoWritecache, ErrorAction::None))
            break;
        _hasRedoCacheNeedWrite = true;
    } while (0);


    _shaRedo.reset(_redoWritecache.shaRedo);

    // 用途：更新_shaRedo
    auto oldFileIndex = _redoWritecache.fileindex;
    auto oldPosWriteEnd = _redoWritecache.posWriteBegin+_redoWritecache.sizeWrite;

    // 3. 从redolog中读取标记开始的所有内容
    do{
        // 3. 没有swap文件时，初始化redocache
        if (!_hasRedoCacheNeedWrite)
        {
            _redoWritecache.fileindex = FIRST_FILE_INDEX;
            _redoWritecache.posWriteBegin = 0;

            oldFileIndex = _redoWritecache.fileindex;
            oldPosWriteEnd = _redoWritecache.posWriteBegin;

            for (uint32 i=FIRST_FILE_INDEX; ; i++)
            {
                auto pathredo = getRedoFilePathByIndex(i);

                if (!fs::exists(pathredo))
                    break;

                _redoWritecache.fileindex = i;
            }
        }
        else
        {
            while (true)
            {
                // 校验redocache有没有缺失文件
                auto pathredo = getRedoFilePathByIndex(_redoWritecache.fileindex+1);
                if (fs::exists(pathredo))
                {
                    _redoWritecache.fileindex++;
                    _redoWritecache.posWriteBegin = 0;
                }
                else
                {
                    break;
                }
            }
        }

        // 4. 更新 currentRedoFile
        auto redopath = getRedoFilePathByIndex(_redoWritecache.fileindex);
        _currentRedoFile = redopath;
        _currentRedoFileIndex = _redoWritecache.fileindex;
        closeRedoFile();

        // 5. 读取自 redocache 标记起的所有redolog
        if (!fs::exists(redopath))
        {
            if (_redoWritecache.sizeWrite > 0)
            {
                blogError(_log, "check redo log damage,file not exists,path=%s,size=%d",
                          redopath.c_str(), _redoWritecache.sizeWrite);
                return false;
            }
            break;
        }
        std::vector<FileRedoItem> vitem;
        if (!readRedoitemFrom(_redoWritecache.fileindex, _redoWritecache.posWriteBegin, vitem))
            return false;
        // 内容为空 && redocache没有写记录则跳过
        if (vitem.empty())
        {
            if (_redoWritecache.sizeWrite > 0)
            {
                blogError(_log, "check redo log damage,file read failed,path=%s,redocache posbegin=%d,sizewrite=%d",
                          redopath.c_str(), _redoWritecache.posWriteBegin, _redoWritecache.sizeWrite);
                return false;
            }
            break;
        }

        // 6. 更新redocache && _maxredoid && _maxseqid
        auto& itemback = vitem.back();
        _redoWritecache.posWriteBegin = itemback.body.fileBeginPos;
        _redoWritecache.sizeWrite = itemback.bodysize+sizeof(itemback.bodysize);
        _hasRedoCacheNeedWrite = true;

        {
            auto fsize = fsFilesize(redopath);
            if (fsize > _redoWritecache.posWriteBegin+_redoWritecache.sizeWrite)
            {
                auto newsize = _redoWritecache.posWriteBegin+_redoWritecache.sizeWrite;
                blogInfo(_log, "redo file need resize,path=%s,oldsize=%ld,newsize=%d,diffsize=%ld,posbegin=%d,sizewrite=%d",
                         redopath.c_str(), fsize, newsize, fsize-newsize, _redoWritecache.posWriteBegin, _redoWritecache.sizeWrite);

                // 1. 备份redolog数据(永久保留)
                auto bakpath = saveBackupFile(redopath);
                if (bakpath.empty())
                {
                    blogError(_log, "backup redo file failed");
                    return false;
                }
                blogInfo(_log, "backup redo file,redopath=%s,backuppath=%s", redopath.c_str(), bakpath.c_str());
                // 2. 修正redolog数据
                boost::system::error_code ec;
                fs::resize_file(redopath, newsize, ec);
                if (ec)
                {
                    blogError(_log, "resize redo file failed,redopath=%s,resize=%d,error=%s",
                              redopath.c_str(), newsize, ec.message().c_str());
                    return false;
                }
                blogInfo(_log, "resize redolog size,path=%s,from=%ld,to=%d", redopath.c_str(), fsize, newsize);
            }
        }
    } while (0);

    {
        kdbAutoLock lockredo(_lockRedoFile);
        // 7. 更新sha
        auto beginpos = oldPosWriteEnd;
        for (auto i=oldFileIndex; i<=_currentRedoFileIndex; i++)
        {
            std::vector<FileRedoItem> vitem;
            if (!readRedoitemFrom(i, beginpos, vitem))
                return false;
            for (auto& item : vitem)
            {
                updateShaRedo(item.body);
            }
            beginpos = 0;
        }
    }

    if (!makeSureFile(_currentRedoFile))
        return false;

    succ = true;
    return succ;
}

bool kdbStoreFile::readLastRedoItem(FileRedoItem& item)
{
    auto filepath = _currentRedoFile;

    if (fs::exists(filepath))
    {
        boost::system::error_code ec;
        auto fileSize = fsFilesize(filepath);
        if (fileSize < 0)
            return false;
        if (fileSize == 0)
        {
            auto fileindex = getRedoFileIndex(filepath);
            fileindex--;
            if (fileindex == 0)
            {
                return true;
            }
        }
    }
    if (!fs::exists(filepath))
        return true;

    boost::system::error_code ec;
    auto fileSize = fsFilesize(filepath);
    if (fileSize < 0)
        return false;
    if (fileSize == 0)
        return true;


    ByteBuffer32 bf;
    if (!readFile(filepath, bf, -4, SEEK_END))
        return false;
    if (!readBuffer(bf, item.body.fileBeginPos))
        return false;

    bf.clear();
    if (!readFile(filepath, bf, item.body.fileBeginPos))
        return false;
    if (!readBuffer(bf, item))
        return false;
    return true;
}

bool kdbStoreFile::readRedoitemFrom(uint32 fromFileIndex, uint32 fromFilePos, std::vector<FileRedoItem>& vitem) const
{
    vitem.clear();

    auto redopath = getRedoFilePathByIndex(fromFileIndex);
    if (!fs::exists(redopath))
        return true;

    int fd = ::open(redopath.c_str(), O_RDONLY);
    if (fd == -1)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "open redo faile failed,path=%s,error=%s(%d)",
                  redopath.c_str(), ec.message().c_str(), ec.value());
        return false;
    }
    defer {
        ::close(fd);
    };

    auto fsize = fsFilesize(fd, redopath);
    if (fsize < fromFilePos)
    {
        blogError(_log, "redo file invalid,need read from size=%d,but filesize=%ld", fromFilePos, fsize);
        return false;
    }

    while (true)
    {
        FileRedoItem item;
        ByteBuffer32 bf;
        if (!readFile(redopath, fd, bf, fromFilePos, SEEK_SET, sizeof(item.bodysize)))
            break;
        if (bf.size() != sizeof(item.bodysize))
            break;

        fromFilePos += sizeof(item.bodysize);
        if (!readBuffer(bf, item.bodysize))
        {
            blogError(_log, "read redo item bodysize failed,path=%s,pos=%d,bufsize=%ld",
                      redopath.c_str(), fromFilePos, bf.size());
            return false;
        }
        bf.clear();

        // 防御：bodysize 超过文件剩余字节 => 该记录是半写(进程被中断/掉电产生的撕裂尾部)，
        // 或 bodysize 已损坏。停止读取该文件并容忍 torn tail；同时避免用一个被损坏的(可能极大)
        // bodysize 去 readFile 触发巨量内存分配/读越界。
        if (fsize < (int64)fromFilePos
            || (int64)item.bodysize > (fsize - (int64)fromFilePos))
        {
            blogWarn(_log, "redo item torn or corrupt,stop reading,path=%s,pos=%u,bodysize=%u,filesize=%ld",
                     redopath.c_str(), fromFilePos, item.bodysize, (long)fsize);
            break;
        }

        if (!readFile(redopath, fd, bf, fromFilePos, SEEK_SET, item.bodysize))
            break;
        if (bf.size() != item.bodysize)
            break;
        fromFilePos += item.bodysize;
        if (!readBuffer(bf, item.body))
        {
            blogError(_log, "read redo item body failed,path=%s,pos=%d,bufsize=%ld,needsize=%d",
                      redopath.c_str(), fromFilePos, bf.size(), item.bodysize);
            return false;
        }
        vitem.push_back(item);
    }
    return true;
}

bool kdbStoreFile::checkInvalidFile()
{
    // 1. 检查redolog文件
    {
        const string prefix = "redo";
        const string suffix = ".dat";

        fs::path redopath = _currentRedoFile;
        fs::path redodir = redopath.parent_path();
        if (!fs::exists(redodir) || !fs::is_directory(redodir))
        {
            blogError(_log, "check no redo dir or not directory,path=%s", redodir.string().c_str());
            return false;
        }

        std::set<string> setAllRedoPath;
        for (uint32 i=1; i<=_currentRedoFileIndex; i++)
        {
            auto path = getRedoFilePathByIndex(i);
            if (fs::exists(path))
            {
                setAllRedoPath.insert(path);
            }
            else if (i != _currentRedoFileIndex)
            {
                blogError(_log, "not found redo file,path=%s,index=%d", path.c_str(), i);
                return false;
            }
        }

        for (const auto& entry : fs::directory_iterator(redodir))
        {
            auto& path = entry.path();
            auto strpath = path.string();
            auto filename = path.stem().string();

            if (strpath == getRedoCacheFilePath())
                continue;
            if (path.extension() != suffix)
                continue;
            if (filename.substr(0, prefix.length()) != prefix)
                continue;

            if (!fs::is_regular_file(entry.status()))
            {
                blogError(_log, "invalid file status, not regular file,path=%s", strpath.c_str());
                return false;
            }

            if (setAllRedoPath.count(path.string()) != 0)
                continue;
            blogError(_log, "check invalid redo file,path=%s", strpath.c_str());
            return false;
        }
    }

    // 2. 检查data文件
    {
        const string prefix = "data";
        const string suffix = ".dat";

        fs::path dataDir = fs::path(_dbdir) / "data";
        if (!fs::exists(dataDir) || !fs::is_directory(dataDir))
        {
            blogError(_log, "check no data dir or not directory,path=%s", dataDir.string().c_str());
            return false;
        }
        std::set<string> setAllDataPath;
        for (const auto& entry : fs::directory_iterator(dataDir))
        {
            auto& path = entry.path();
            auto strpath = path.string();
            auto filename = path.stem().string();

            if (path.extension() != suffix)
                continue;
            if (filename.substr(0, prefix.length()) != prefix)
                continue;

            if (!fs::is_regular_file(entry.status()))
            {
                blogError(_log, "invalid file status, not regular file,path=%s", strpath.c_str());
                return false;
            }

            setAllDataPath.insert(strpath);
        }
        for (uint32 i=1; i<=setAllDataPath.size(); i++)
        {
            auto filepath = getDataFilePathByIndex(i);
            if (setAllDataPath.count(filepath) != 0)
                continue;

            blogError(_log, "check data file missing,path=%s", filepath.c_str());
            return false;
        }

        for (uint32 i=1; i<=_currentRedoFileIndex; i++)
        {
            auto path = getRedoFilePathByIndex(i);
            if (fs::exists(path))
            {
                setAllDataPath.insert(path);
            }
            else if (i != _currentRedoFileIndex)
            {
                blogError(_log, "not found redo file,path=%s,index=%d", path.c_str(), i);
                return false;
            }
        }
    }
    return true;
}

void kdbStoreFile::loopUpdateToData()
{
    blogDebug(_log, "begin loop of updatetodata");
    defer {
        blogDebug(_log, "end loop of updatetodata");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("db file loop update to data end error");
    };

    while (!_isStop)
    {
        try
        {
            _refreshUpdateDataCache = false;
            updateToDataFile();
            for (int i = 0;
                    i < REFRESH_UPDATE_DATA_TIME_INTERVAL * 2
                            && !_refreshUpdateDataCache && !_isStop; i++)
            {
                ::Sleep(500);
            }
        }
        catch(const std::exception& e)
        {
            blogError(_log, "catch exception,error=%s", e.what());
        }
    }
}

bool kdbStoreFile::updateToDataFile()
{
    kdbAutoLock lock(_lockWriteDataFile);

    UpdateDataCache ucache;
    FileRedoSnap redosnap;
    {
        kdbAutoLock lock(_locksnapcache);

        if (_updateDataCache.mapUpdateCache.empty())
        {
            blogDebug(_log, "begin update to datafile,cachesize=0");
            return true;
        }

        // 不再用领先的读视图 _mapCacheData 计算 shaData（它含 in-flight，会领先于 data 文件）。
        // shaData 必须等于本次实际落盘后的 data 文件内容，统一在写盘成功后由 _dataFileView
        // （data 文件镜像视图）计算，见本函数末尾。
        _updateDataCache.swap(ucache);
        redosnap = _redosnap;
    }
    blogDebug(_log, "begin update to datafile,cachesize=%ld", ucache.mapUpdateCache.size());

    bool succ = false;
    defer {
        if (!succ)
        {
            // merge back to cache
            kdbAutoLock lock(_locksnapcache);
            if (_updateDataCache.mapUpdateCache.empty())
            {
                _updateDataCache.swap(ucache);
            }
            else
            {
                _updateDataCache.swap(ucache);
                for (auto& v : ucache.mapUpdateCache)
                {
                    _updateDataCache.mapUpdateCache[v.first] = v.second;
                }
            }
        }
    };

    // <fileindex, vector<key> >
    std::map<uint32, std::vector<std::string> > mapDFileKeys;
    uint32 maxFileIndex = 0;
    {
        DBSeqID seqmin, seqmax;
        uint32 fileindex = 0;

        for (const auto& v : ucache.mapUpdateCache)
        {
            if (fileindex == 0 ||
                    (v.second.item.body.seq.id < seqmin.id || v.second.item.body.seq.id > seqmax.id))
            {
                fileindex = getDataFileIndex(v.second.item.body.seq);
                if (!getDataFileSeqRange(fileindex, seqmin, seqmax))
                {
                    blogError(_log, "get file seq file range failed");
                    return false;
                }
            }
            mapDFileKeys[fileindex].push_back(v.first);
            if (fileindex > maxFileIndex)
                maxFileIndex = fileindex;
        }
    }
    // 建立空文件
    for (uint32 i=1; i<=maxFileIndex; i++)
    {
        auto filepath = getDataFilePathByIndex(i);
        if (!makeSureFile(filepath))
            return false;
    }

    // 记录本次真正落盘到 data 文件的 (key,value)，用于写盘成功后同步 _dataFileView，
    // 保证镜像视图与 data 文件逐字节一致（含 readFileData 失败被跳过的文件不计入）。
    std::vector<std::pair<std::string, DBStoreValue> > appliedKV;
    appliedKV.reserve(ucache.mapUpdateCache.size());

    for (const auto& vdata : mapDFileKeys)
    {
        // <key, FileData>
        kdbFileData fdata;
        auto filepath = getDataFilePathByIndex(vdata.first);

        if (!readFileData(filepath, fdata))
        {
            blogError(_log, "read file data failed");
            continue;
        }

        for (const auto& vkey : vdata.second)
        {
            FileDataItem ditem;
            const auto& vcache = ucache.mapUpdateCache[vkey];
            ditem.redoID = vcache.item.body.redoid;
            ditem.seq = vcache.item.body.seq;
            ditem.key = vkey;
            ditem.value = vcache.item.body.value;
            fdata.mapData[vkey] = ditem;

            if (fdata.head.redofrom == 0 || vcache.item.body.redoid < fdata.head.redofrom)
            {
                fdata.head.redofrom = vcache.item.body.redoid;
                fdata.head.redofromFileIndex = vcache.redofileindex;
                fdata.head.redofromFilePos = vcache.item.body.fileBeginPos;
            }
            if (fdata.head.redoto == 0 || vcache.item.body.redoid > fdata.head.redoto)
            {
                fdata.head.redoto = vcache.item.body.redoid;
                fdata.head.redotoFileIndex = vcache.redofileindex;
                fdata.head.redotoFilePos = vcache.item.body.fileBeginPos;

                fdata.head.lastredo = vcache.item.body.redoid;
                fdata.head.lastseq = vcache.item.body.seq;
                fdata.head.lastredofileindex = vcache.redofileindex;
                fdata.head.lastredoPosBegin = vcache.item.body.fileBeginPos;
            }
            if (fdata.head.seqmin == 0 || fdata.head.seqmin > vcache.item.body.seq)
            {
                fdata.head.seqmin = vcache.item.body.seq;
            }
            if (fdata.head.seqmax == 0 || fdata.head.seqmax < vcache.item.body.seq)
            {
                fdata.head.seqmax = vcache.item.body.seq;
            }
        }

        fdata.head.count = fdata.mapData.size();

        if (!writeFileData(filepath, fdata))
        {
            blogError(_log, "write file data failed");
            return false;
        }

        // 该 data 文件已成功落盘，记录其写入内容以便同步 _dataFileView。
        // 取值与上面写入 FileDataItem 的 (seq,value) 完全一致。
        for (const auto& vkey : vdata.second)
        {
            const auto& body = ucache.mapUpdateCache[vkey].item.body;
            appliedKV.emplace_back(vkey, DBStoreValue(body.seq, body.value));
        }
    }

    // 写盘成功后：把本次落盘内容同步到 data 文件镜像视图，并据此计算 shaData，
    // 使 redosnap.shaData 严格等于 data 文件的当前内容，杜绝二次启动校验误判。
    {
        kdbAutoLock lock(_locksnapcache);
        for (const auto& kv : appliedKV)
            _dataFileView[kv.first] = kv.second;

        kdbSha sha;
        dataFileViewToSha(sha);
        redosnap.head.shaData = sha.save();
        // 同步更新内存快照的 shaData，使之与最新 data checkpoint 对应。
        _redosnap.head.shaData = redosnap.head.shaData;
    }

    if (!writeFileRedoSnap(redosnap))
    {
        blogError(_log, "write redosnap failed");
        return false;
    }
    succ = true;
    return succ;
}

void kdbStoreFile::loopUpdateRedoCache()
{
    blogDebug(_log, "begin loop of update redocache");
    defer {
        blogDebug(_log, "end loop of update redocache");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("db file loop update redocache end error");
    };
    while (!_isStop)
    {
        try
        {
            if (_hasRedoCacheNeedWrite)
                updateRedoCacheFile();

            if (_isStop)
                break;
            ::Sleep(500);
            if (_isStop)
                break;
            ::Sleep(500);
        }
        catch(const std::exception& e)
        {
            blogError(_log, "catch exception,error=%s", e.what());
        }
    }
}

bool kdbStoreFile::updateRedoCacheFile()
{
    if (!_hasRedoCacheNeedWrite)
        return true;

    blogTrace(_log, "---jia-- begin update redo cache");
    if (!_hasRedoCacheNeedWrite)
        return true;

    kdbAutoLock lock(_lockAll);
    auto redoCacheSwapFilePath = getRedoCacheSwapFilePath();

    ByteBuffer32 bf;
    {
        kdbAutoLock lockredo(_lockRedoFile);

        _redoWritecache.shaRedo = _shaRedo.save();
        bf << _redoWritecache;
    }

    // 1. 写入.swap文件
    if (!makeSureFile(redoCacheSwapFilePath))
        return false;
    if (!writeFile(redoCacheSwapFilePath, O_CREAT|O_TRUNC|O_WRONLY, bf))
        return false;

    // 2. 删除.swap文件
    auto redoCacheFilePath = getRedoCacheFilePath();
    if (fs::exists(redoCacheFilePath))
    {
        if (!fsremove(redoCacheFilePath))
            return false;
    }
    // 3. .swap.swap 改名 .swap
    if (!fsrename(redoCacheSwapFilePath, redoCacheFilePath))
        return false;

    _hasRedoCacheNeedWrite = false;

    return true;
}

void kdbStoreFile::loopAsyncWriteRedofile()
{
    blogDebug(_log, "begin loop of sync redolog");
    defer {
        blogDebug(_log, "end loop of sync redolog");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("db file loop async write redo file end error");
    };

    while (true)
    {
        doAllAsyncWriteRedoQueue();

        if (_isStop)
            break;
        ::Sleep(500);
        if (_isStop)
            break;
        ::Sleep(500);
    }
}

// @return  wait cond
uint64 kdbStoreFile::doAllAsyncWriteRedoQueue(bool withNotify)
{
    if (_isAsyncRedofileWriteQueueEmpty)
        return 0;

    uint64 nWaitCondCount = 0;

    std::unique_lock<std::mutex> lock(_lockRedologQueue);
    if (_vecAsyncRedofileWriteQueue.empty())
        return 0;

    for (auto& v : _vecAsyncRedofileWriteQueue)
    {
        _vecRedofileWriteQueue.emplace_back(v);
        _countWriteRedologCustomerWaitQueue++;

        nWaitCondCount = _countWriteRedologCustomerWaitMarkFrom + _countWriteRedologCustomerWaitQueue;
    }
    _vecAsyncRedofileWriteQueue.clear();
    _isAsyncRedofileWriteQueueEmpty = true;

    lock.unlock();
    if (withNotify)
        _condWriteRedolog.notify_all();
    return nWaitCondCount;
}

void kdbStoreFile::loopWriteRedolog()
{
    blogDebug(_log, "begin loop write redo log");
    defer {
        closeRedoFile();
        blogDebug(_log, "end loop write redo log");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("db file loop write redo log end error");
    };

//    std::vector<ByteBuffer32> vecBuffer;
    // <data, need sync>
    std::vector<RedofileWriteQueueItem> vecBuffer;

    while (!_isStop)
    {
        vecBuffer.clear();

        {
            std::unique_lock<std::mutex> lock(_lockRedologQueue);
            _condWriteRedolog.wait(lock, [this]{ return (!_vecRedofileWriteQueue.empty() || _isStop); });
            vecBuffer.swap(_vecRedofileWriteQueue);
        }
        if (vecBuffer.empty() && _isStop)
            break;

        if (!writeRedofile(vecBuffer))
            return;

        { // 通知生产者：已经消费
            std::unique_lock<std::mutex> lock(_lockRedologQueue);
            _countWriteRedologCustomerWaitMarkFrom += vecBuffer.size();
            _countWriteRedologCustomerWaitQueue = _vecRedofileWriteQueue.size();
            blogTrace(_log, "---jia-- write notice,notice count=%ld,vecsize=%ld",
                      _countWriteRedologCustomerWaitMarkFrom, vecBuffer.size());
            _condWriteRedologWait.notify_all();
        }
    }
}
bool kdbStoreFile::writeRedofile(std::vector<RedofileWriteQueueItem>& vecBuffer)
{
    blogTrace(_log, "[write redo] lock to update redo before");
    kdbAutoLock lock(_lockRedoFile);
    blogTrace(_log, "[write redo] lock to update redo");

    if (vecBuffer.empty())
        return true;

    if (_currentRedoFileDescriptor == -1)
    {
    	// todo O_DSYNC
    	// 注意磁盘 barrier=1，并且mount时没有加nobarrier
    	// hdparm -W 1默认
        _currentRedoFileDescriptor = ::open(_currentRedoFile.c_str(), O_CREAT|O_APPEND|O_WRONLY, 0600);
        if (_currentRedoFileDescriptor == -1)
        {
            std::error_code ec = std::error_code(errno, std::system_category());
            blogError(_log, "Failed to open file for writing,path=%s,error=%s", _currentRedoFile.c_str(), ec.message().c_str());
            return false;
        }
        auto fsize = fsFilesize(_currentRedoFileDescriptor, _currentRedoFile);
        if (fsize < 0)
        {
            blogError(_log, "get file size filed");
            closeRedoFileImplement();
            return false;
        }
        _currentRedoFileSize = fsize;
    }

    uint32 lastPosWriteBegin = 0;
    uint32 lastWriteSize = 0;
    std::vector<UpdateTransactionCacheItem> vecCache;
    vecCache.reserve(vecBuffer.size());

    DBRedoID redoidBase = reserveRedoid((uint32)vecBuffer.size());

    // 方案1 + 方案2/3：循环外复用两块缓冲，避免每条堆分配；
    //   batchBuf 累积整批序列化结果，循环结束后一次性 write；
    //   bodyBuf  仅对 body 做唯一一次序列化（取 bodysize 后整体 append）。
    // 落盘字节流与逐条 "bufItem << cacheitem.item" 完全一致：[bodysize:uint32][body...] 顺序拼接。
    ByteBuffer32 batchBuf;
    ByteBuffer32 bodyBuf;

    // 运行偏移：本批首条记录在文件中的起始偏移即当前文件大小，随序列化按累计长度推进。
    uint64 runningOffset = _currentRedoFileSize;
    uint32 itemIndex = 0;
    for (auto & v : vecBuffer)
    {
        vecCache.emplace_back();
        UpdateTransactionCacheItem& cacheitem = vecCache.back();

        if (!v.trans)
        {
            blogError(_log, "invalid trans ptr");
            return false;
        }
        cacheitem.clear();
        auto& transinfo = *(v.trans.get());
        // fileBeginPos 必须在序列化前确定（它是 body 的一部分），按累计偏移推进而非写后回填。
        if (!toRedoItemByTransactionWithoutSize(transinfo, (uint32)runningOffset, cacheitem))
        {
            blogError(_log, "to redo item failed");
            return false;
        }
        cacheitem.item.body.redoid = DBRedoID(redoidBase.id + itemIndex);

        // body 仅序列化一次；bodysize 即 body 字节数，回填到 item 供缓存/恢复使用。
        bodyBuf.clear();
        bodyBuf << cacheitem.item.body;

        cacheitem.item.bodysize = bodyBuf.wpos();

        batchBuf << cacheitem.item.bodysize;
        batchBuf.append(bodyBuf);

        auto itemSize = sizeof(cacheitem.item.bodysize) + bodyBuf.wpos();

        blogTrace(_log, "build redolog,seq=%ld,frompos=%lu,itemsize=%lu",
                  cacheitem.item.body.seq.id, runningOffset, itemSize);

        lastPosWriteBegin = (uint32)runningOffset;
        lastWriteSize = itemSize;
        runningOffset += itemSize;
        itemIndex++;

        updateShaRedo(transinfo);
    }

    // 方案1：整批一次性写盘，替代每条一次 write 系统调用。
    auto szwrite = write(_currentRedoFileDescriptor, batchBuf.contents(), batchBuf.size());
    if (szwrite != (ssize_t)batchBuf.size())
    {
        blogError(_log, "write error,path=%s,needwrite=%ld,realwrite=%ld",
                  _currentRedoFile.c_str(), batchBuf.size(), szwrite);
        return false;
    }
    blogTrace(_log, "write ok, size=%ld,count=%ld", szwrite, vecBuffer.size());
    _currentRedoFileSize += (uint64)szwrite;

    syncRedofile();
    blogDebug(_log, "write redolog with fsync,current file size=%ld", _currentRedoFileSize);

    // 写入完成后再更新cache
    {
        // redocache 1秒内异步写入文件
        _redoWritecache.fileindex = _currentRedoFileIndex;
        _redoWritecache.posWriteBegin = lastPosWriteBegin;
        _redoWritecache.sizeWrite = lastWriteSize;
        _hasRedoCacheNeedWrite = true;
    }
    //todo --jia-- 需要排查 seq redoid乱序场景是否有问题
    {
        kdbAutoLock lock(_locksnapcache);
        blogTrace(_log, "[write redo] lock to update snap cache");
        for (uint32 i=0; i<vecBuffer.size(); i++)
        {
            updateSnapCache(*(vecBuffer[i].trans.get()), vecCache[i]);
        }
    }

    if (_currentRedoFileSize >= REDO_FILE_LIMIT_SIZE)
    {
        rotateRedoLog();
    }
    return true;
}

bool kdbStoreFile::readAllDataHead(std::vector<FileDataHead>& heads)
{
    namespace fs = boost::filesystem;
    fs::path dataDir = fs::path(_dbdir) / "data";
    if (!makeSureDir(dataDir.string()))
    {
        blogError(_log, "read all data head failed");
        return false;
    }

    uint32_t minHeadSize = FileDataHead::getMinSize();
    uint32_t maxHeadSize = FileDataHead::getMaxSize();

    // 遍历dataDir目录下的所有文件
    for (const auto& entry : fs::directory_iterator(dataDir))
    {
        if (!fs::is_regular_file(entry.path()))
            continue;
        auto filename = entry.path().filename().string();

        if (!(filename.rfind("data", 0) == 0 && entry.path().extension() == ".dat"))
            continue;
        
        auto filepath = entry.path().string();
        std::ifstream ifs(filepath, std::ios::binary);
        if (!ifs)
        {
            std::error_code ec(errno, std::system_category());
            blogError(_log, "open faile failed,path=%s,error=%s(%d)",
                      filepath.c_str(), ec.message().c_str(), ec.value());
            return false;
        }
        char bufferRead[maxHeadSize];
        ifs.read(bufferRead, maxHeadSize);
        if (ifs.gcount() < minHeadSize)
        {
            blogError(_log, "read data file invalid,path=%s,need read=%ld,read=%d,maxread=%d",
                      filepath.c_str(), ifs.gcount(), minHeadSize, maxHeadSize);
            return false;
        }

        {
            ByteBuffer32 buf;
            buf.append(bufferRead, ifs.gcount());

            FileDataHead head;
            if (!readBuffer(buf, head))
            {
                blogError(_log, "read data failed,invalid data file,path=%s", filepath.c_str());
                return false;
            }

            heads.push_back(head);
        }
    }
    return true;
}


bool kdbStoreFile::readFileData(const std::string& filepath, kdbFileData& fileData) const
{
    if (!makeSureFile(filepath))
        return false;
    std::ifstream ifs(filepath, std::ios::binary);
    if (!ifs)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "open file failed,path=%s,error=%s(%d)",
                  filepath.c_str(), ec.message().c_str(), ec.value());
        return false;
    }
    // 获取文件大小
    ifs.seekg(0, std::ios::end);
    std::streampos fsize = ifs.tellg();
    ifs.seekg(0, std::ios::beg);

    // 初始化 FileData
    fileData.head = FileDataHead();
    fileData.mapData.clear();
    if (fsize == 0)
        return true;

    std::vector<uint8> buffer((streamoff)(fsize));
    if (!ifs.read(reinterpret_cast<char*>(buffer.data()), fsize))
    {
        blogError(_log, "read file failed,path=%s,fsize=%ld", filepath.c_str(), (streamoff)fsize);
        return false;
    }

    ByteBuffer32 buf;
    buf.swap(buffer);
    if (!readBuffer(buf, fileData.head))
    {
        blogError(_log, "read file failed,filename=%s", filepath.c_str());
        return false;
    }
    for (uint32_t i = 0; i < fileData.head.count; ++i) {
        FileDataItem item;
        if (!readBuffer(buf, item))
        {
            blogError(_log, "read file failed,filename=%s,index=%d",
                      filepath.c_str(), i);
            return false;
        }
        fileData.mapData[item.key] = item;
    }

    return true;
}

bool kdbStoreFile::writeFileData(const std::string& filepath, const kdbFileData& fileData)
{
    std::string swapFilepath = filepath + ".swap";
    // 确保至少有个空文件，以供判断是否需要替换
    if (!makeSureFile(filepath))
        return false;
    if (!makeSureFile(swapFilepath))
        return false;
    // 序列化 FileData
    ByteBuffer32 buf;
    buf << fileData.head;
    for (const auto& kv : fileData.mapData) {
        buf << kv.second;
    }

    if (!writeFile(swapFilepath, O_CREAT|O_TRUNC|O_WRONLY, buf))
        return false;
    // 2. 如果正式文件存在，先删除
    if (fs::exists(filepath)) {
        if (!fsremove(filepath))
            return false;
    }
    // 3. 将 .swap 文件重命名为正式文件
    if (!fsrename(swapFilepath, filepath))
        return false;
    return true;
}
bool kdbStoreFile::writeFileRedoSnap(FileRedoSnap& redosnap)
{
    std::string filepath = getRedoSnapFilePath();
    std::string swapFilepath = filepath + ".swap";
    // 确保至少有个空文件，以供判断是否需要替换
    if (!makeSureFile(filepath))
        return false;
    if (!makeSureFile(swapFilepath))
        return false;

    ByteBuffer32 bf;
    redosnap.head.countUnCompletedTransaction = redosnap.mapUnCompletedTransaction.size();
    bf << redosnap;

    if (!writeFile(swapFilepath, O_CREAT|O_TRUNC|O_WRONLY, bf))
        return false;

    if (fs::exists(filepath)) {
        if (!fsremove(filepath))
            return false;
    }
    if (!fsrename(swapFilepath, filepath))
        return false;
    return true;
}
bool kdbStoreFile::readFileRedoSnap(FileRedoSnap& redosnap)
{
    std::string filepath = getRedoSnapFilePath();
    ByteBuffer32 bf;
    if (!readFile(filepath, bf))
        return false;
    if (bf.empty())
        return true;

    if (!readBuffer(bf, redosnap))
    {
        blogError(_log, "read redo snap file failed,invalid file byte,path=%s", filepath.c_str());
        return false;
    }
    return true;
}

int64 kdbStoreFile::fsFilesize(const std::string& path) const
{
    return kdbFileUtil::fsFilesize(path);
}
int64 kdbStoreFile::fsFilesize(int fd, const std::string& path) const
{
    return kdbFileUtil::fsFilesize(fd, path);
}
bool kdbStoreFile::fsrename(const std::string& from, const std::string& to) const
{
    return kdbFileUtil::fsrename(from, to);
}
bool kdbStoreFile::fsremove(const std::string& from) const
{
    return kdbFileUtil::fsremove(from);
}

bool kdbStoreFile::closeRedoFile()
{
    kdbAutoLock lock(_lockRedoFile);
    closeRedoFileImplement();
    return true;
}

// thread unsafe
void kdbStoreFile::closeRedoFileImplement()
{
    if (_currentRedoFileDescriptor != -1)
    {
        ::close(_currentRedoFileDescriptor);
        _currentRedoFileDescriptor = -1;
    }
    _currentRedoFileSize = 0;
}

bool kdbStoreFile::makeSureFile(const std::string& filepath) const
{
    return kdbFileUtil::makeSureFile(filepath);
}

bool kdbStoreFile::makeSureDir(const std::string& dirpath) const
{
    return kdbFileUtil::makeSureDir(dirpath);
}

uint32 kdbStoreFile::getDataFileIndex(const DBSeqID& seq) const
{
    // [1, 100000]-> data00001.dat
    // [100001, 200000]-> data00002.dat
    // [200001, 300000]-> data00003.dat
    // ...
    uint32_t index = seq.id / DATA_FILE_MAX_ITEM_COUNT;
    if (seq.id % DATA_FILE_MAX_ITEM_COUNT != 0)
        index++;
    return index;
}
std::string kdbStoreFile::getDataFileName(const DBSeqID& seq)
{
    // [1, 100000]-> data00001.dat
    // [100001, 200000]-> data00002.dat
    // [200001, 300000]-> data00003.dat
    // ...
    uint32_t index = seq.id / DATA_FILE_MAX_ITEM_COUNT;
    if (seq.id % DATA_FILE_MAX_ITEM_COUNT != 0)
        index++;
    fs::path p(getDataFilePathByIndex(index));
    return p.filename().string();
}

std::string kdbStoreFile::getDataFilePathByIndex(uint32 index) const
{
    fs::path dataDir = fs::path(_dbdir) / "data";

    kdbBufferFormat fmt;
    fmt.format("data%05u.dat", index);
    return (dataDir / fmt.str()).string();
}
uint32 kdbStoreFile::getDataFileIndex(const std::string& filepath)
{
    fs::path p(filepath);
    uint32 index = 0;
    if (sscanf(p.filename().string().c_str(), "data%u.dat", &index) != 1)
        return 0;
    return index;
}

bool kdbStoreFile::getDataFileSeqRange(uint32 fileindex, DBSeqID& seqmin, DBSeqID& seqmax) const
{
    uint32_t index = fileindex;
    if (index == 0)
    {
        blogError(_log, "filename index invalid,index=%d", fileindex);
        return false;
    }

    seqmin.id = (index - 1) * DATA_FILE_MAX_ITEM_COUNT + 1;
    seqmax.id = index * DATA_FILE_MAX_ITEM_COUNT;
    return true;
}
bool kdbStoreFile::getDataFileSeqRange(const std::string& filepath, DBSeqID& seqmin, DBSeqID& seqmax) const
{
    fs::path p(filepath);

    const std::string prefix = "data";
    const std::string suffix = ".dat";
    // 初始化为0，遇到无效文件名直接返回
    seqmin.id = 0;
    seqmax.id = 0;

    uint32_t index = getDataFileIndex(p.filename().string());
    if (index == 0)
    {
        blogError(_log, "filename index invalid,path=%s", filepath.c_str());
        return false;
    }

    seqmin.id = (index - 1) * DATA_FILE_MAX_ITEM_COUNT + 1;
    seqmax.id = index * DATA_FILE_MAX_ITEM_COUNT;
    return true;
}

std::string kdbStoreFile::getRedoFilePathByIndex(uint32 index) const
{
    fs::path dirpath = fs::path(_dbdir) / "redo";

    kdbBufferFormat fmt;
    fmt.format("redo%05u.dat", index);

    return (dirpath / fmt.str()).string();
}
uint32 kdbStoreFile::getRedoFileIndex(std::string& filepath)
{
    fs::path p(filepath);

    uint32 index = 0;
    if (sscanf(p.filename().string().c_str(), "redo%u.dat", &index) != 1)
        return 0;
    return index;
}
std::string kdbStoreFile::getRedoCacheFilePath()
{
    fs::path p = fs::path(_dbdir) / "redo" / "redocache.dat";
    return p.string();
}
std::string kdbStoreFile::getRedoCacheSwapFilePath()
{
    fs::path p = fs::path(_dbdir) / "redo" / "redocache.dat.swap";
    return p.string();
}
std::string kdbStoreFile::getRedoSnapFilePath()
{
    fs::path p = fs::path(_dbdir) / "data" / "redosnap.dat";
    return p.string();
}

bool kdbStoreFile::toTransactionByRedoitem(const FileRedoItem& redoitem, TransactionInfo& info)
{
    info.seq = redoitem.body.seq;
    info.seqPrevious = redoitem.body.seqPrevious;
    info.status = redoitem.body.status;
    info.bfExtra = redoitem.body.bfExtra;
    info.timestamp = redoitem.body.timems;
    info.key = redoitem.body.key;
    info.v = redoitem.body.value;
    return true;
}

bool kdbStoreFile::toRedoItemByTransactionWithoutSize(const TransactionInfo& info, uint32 fileBeginPos, UpdateTransactionCacheItem& cacheitem)
{
    if (_currentRedoFileIndex == 0)
    {
        blogError(_log, "invalid redo file index");
        return false;
    }
    cacheitem.redofileindex = _currentRedoFileIndex;
    auto& redoitem = cacheitem.item;
    {
        FileRedoItemBody& redobody = redoitem.body;
        redobody.seq = info.seq;
        redobody.seqPrevious = info.seqPrevious;
        redobody.status = info.status;
        redobody.bfExtra = info.bfExtra;
        redobody.timems = info.timestamp;
        redobody.key = info.key;
        redobody.value = info.v;
        redobody.fileBeginPos = fileBeginPos;
    }
    // redoitem.bodysize 由调用方在对 body 做唯一一次序列化时计算并回填，
    // 避免此处再额外序列化一遍 body。
    return true;
}

// thread unsafe
bool kdbStoreFile::rotateRedoLog()
{
    auto fileindex = getRedoFileIndex(_currentRedoFile)+1;
    auto redopath = getRedoFilePathByIndex(fileindex);
    if (fs::exists(redopath))
    {
        boost::system::error_code ec;
        auto filesize = fsFilesize(redopath);
        if (filesize < 0)
        {
            blogError(_log, "rotate redolog failed,getfile size failed");
            return false;
        }
        else if (filesize > 0)
        {
            blogError(_log, "check redolog error, new redo file not empty,path=%s,size=%ld",
                      redopath.c_str(), filesize);
            return false;
        }
    }
    else
    {
        if (!makeSureFile(redopath))
        {
            blogError(_log, "create rotate redo file failed");
            return false;
        }
    }

    closeRedoFileImplement();

    _currentRedoFile = redopath;
    _currentRedoFileIndex = fileindex;

    blogInfo(_log, "rotate redolog, newfile=%s,index=%d", redopath.c_str(), _currentRedoFileIndex);
    return true;
}

// thread unsafe
void kdbStoreFile::updateSnapCache(const TransactionInfo& info, UpdateTransactionCacheItem& cacheitem)
{
    /**
     * 注意：该接口调用时redo为顺序的，顺序与redo文件中一致
     */
    FileRedoItemBody& item = cacheitem.item.body;

    bool isCommit = isTransactionStatusCommit(item.status);
    if (isCommit)
    {
        _updateDataCache.mapUpdateCache[item.key] = cacheitem;
        _updateDataCache.lastredo = item.redoid;
        _updateDataCache.lastseq = item.seq;
        _updateDataCache.lastredofileindex = cacheitem.redofileindex;
        _updateDataCache.lastredoPosBegin = cacheitem.item.body.fileBeginPos;
    }

    if (item.redoid > _redosnap.head.maxredo)
    {
        _redosnap.head.maxredo = item.redoid;
        _redosnap.head.maxredofileindex = cacheitem.redofileindex;
        _redosnap.head.maxredoposBegin = cacheitem.item.body.fileBeginPos;
    }
    if (item.seq > _redosnap.head.maxseq)
    {
        _redosnap.head.maxseq = item.seq;
    }
    _redosnap.head.lastredo = item.redoid;
    _redosnap.head.lastseq = item.seq;
    _redosnap.head.lastredofileindex = cacheitem.redofileindex;
    _redosnap.head.lastredoPosBegin = cacheitem.item.body.fileBeginPos;

    if (_redosnap.head.nextseq <= _redosnap.head.maxseq)
    {
        _redosnap.head.nextseq = _redosnap.head.maxseq;
        _redosnap.head.nextseq++;
    }
    if (_redosnap.head.nextredo <= _redosnap.head.maxredo)
    {
        _redosnap.head.nextredo = _redosnap.head.maxredo;
        _redosnap.head.nextredo++;
    }

    bool isComplete = isTransactionStatusComplete(item.status);
    if (isComplete)
    {
        _setAsyncCommit.erase(item.seq);
        _redosnap.mapUnCompletedTransaction.erase(item.seq);
        _mapKeyInProgress.erase(item.key);
    }
    else
    {
        _redosnap.mapUnCompletedTransaction.emplace(item.seq, info);
    }

    if (_updateDataCache.mapUpdateCache.size() >= REFRESH_CACHE_TRIGGER_COUNT)
        _refreshUpdateDataCache = true;

    blogDebug(_log, "update cache,seq=%ld,redo=%ld,status=%d,key=%s,redosnapCount=%ld,cachesize=%ld",
              item.seq.id, item.redoid.id, static_cast<int>(item.status), item.key.c_str(),
              _redosnap.mapUnCompletedTransaction.size(),
              _updateDataCache.mapUpdateCache.size());
}


bool kdbStoreFile::writeFile(const string &path,
                            int openflags,
                            ByteBuffer32 &bf,
                            long int seekOffset/*=0*/,
                            int seekWhence/*=SEEK_CUR*/)
{
    blogDebug(_log, "write file,path=%s, seek[%d:%ld], size=%ld", path.c_str(), seekWhence, seekOffset, bf.size());

    int fd = ::open(path.c_str(), openflags, 0600);
    if (fd == -1)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to open file for writing: %s, error: %s", path.c_str(), ec.message().c_str());
        return false;
    }

    defer {
        if (fd != -1)
            ::close(fd);
    };

    return writeFileImplement(path, fd, bf, seekOffset, seekWhence);
}

bool kdbStoreFile::writeFileImplement(const string &path,
                            int fd,
                            ByteBuffer32 &bf,
                            long int seekOffset/* = 0*/,
                            int seekWhence/* = SEEK_CUR*/)
{
    blogDebug(_log, "write file,path=%s, seek[%d:%ld], size=%ld", path.c_str(), seekWhence, seekOffset, bf.size());

    if (seekWhence != SEEK_CUR && seekOffset != 0)
    {
        if (lseek(fd, seekOffset, seekWhence) < 0)
        {
            std::error_code ec(errno, std::system_category());
            blogError(_log, "seek file failed,path=%s,seek=(%d:%ld),error=%s(%d)",
                      path.c_str(), seekWhence, seekOffset, ec.message().c_str(), ec.value());
            return false;
        }
    }

    auto written = write(fd, bf.contents(), bf.size());
    if (written != (ssize_t)bf.size()) {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to write swap file: %s, expected: %zu, written: %zu, error: %s",
                  path.c_str(), bf.size(), written, ec.message().c_str());
        return false;
    }

    if (fsync(fd) != 0) {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to sync swap file to disk: %s, error: %s", path.c_str(), ec.message().c_str());
        return false;
    }
    return true;
}

bool kdbStoreFile::get(const std::string &key, std::string &value) const
{
    kdbAutoLock lock(_locksnapcache);
    const auto it = _mapCacheData.find(key);
    if (it == _mapCacheData.end())
        return false;
    value = it->second.value;
    return true;
}

bool kdbStoreFile::get(const std::string &key, DBStoreValue &value) const
{
    kdbAutoLock lock(_locksnapcache);
    const auto it = _mapCacheData.find(key);
    if (it == _mapCacheData.end())
        return false;
    value = it->second;
    return true;
}

bool kdbStoreFile::exist(const std::string &key) const
{
    kdbAutoLock lock(_locksnapcache);
    return (_mapCacheData.count(key) != 0);
}

bool kdbStoreFile::getallKeys(std::vector<std::string> &keys) const
{
    kdbAutoLock lock(_locksnapcache);
    for (auto& v : _setCacheKeys)
        keys.emplace_back(v);
    return true;
}

bool kdbStoreFile::findKeys(const std::string &key,
                           bool isContainChild,
                           std::vector<std::string> &keys) const
{
    if (key.empty() && isContainChild)
        return getallKeys(keys);
    if (key.empty())
        return false;
    kdbAutoLock lock(_locksnapcache);

    if (!isContainChild)
    {
        auto it = _setCacheKeys.find(key);
        if (it != _setCacheKeys.end())
            keys.emplace_back(*it);
        return true;
    }

    auto it = _setCacheKeys.lower_bound(key);

    for (; it != _setCacheKeys.end() && it->compare(0, key.size(), key) == 0; ++it)
    {
        keys.emplace_back(*it);
    }
    return true;
// 下面是一种性能优化方案
//    auto itend = _setCacheKeys.upper_bound(key + static_cast<unsigned char>(0xFF));
//    for (; it != itend; ++it)
//    {
//        keys.emplace_back(*it);
//    }
//    return true;
}

bool kdbStoreFile::checkRedoSha() const
{
    kdbSha sha;

    string hashRedoCache;
    // 防止一个redo文件都没有的场景校验失败
    {
        kdbAutoLock lock(_lockRedoFile);
        hashRedoCache = _shaRedo.calcuHash();
    }

    for (uint32 i=FIRST_FILE_INDEX; ; i++)
    {
        kdbAutoLock lock(_lockRedoFile);
        if (i > _currentRedoFileIndex)
            break;

        std::vector<FileRedoItem> vitem;
        if (!readRedoitemFrom(i, 0, vitem))
            return false;
        // 内容为空 && redocache没有写记录则跳过
        if (vitem.empty())
            continue;

        for (auto& item : vitem)
        {
            sha.update(item.body.key);
            sha.update(item.body.value);
            sha.update(&item.body.seq, sizeof(item.body.seq));
            sha.update(&item.body.status, sizeof(item.body.status));
        }
        hashRedoCache = _shaRedo.calcuHash();
    }

    auto hashRedoFile = sha.calcuHash();
    if (hashRedoCache != hashRedoFile)
    {
        blogError(_log, "check redo sha hash changed, please check kdb/redo/,cache hash=[%s],file hash=[%s]",
                  _shaRedo.calcuHashHex().c_str(), sha.calcuHashHex().c_str());
        return false;
    }
    blogInfo(_log, "check redo sha hash match ok");
    return true;
}

void kdbStoreFile::updateShaRedo(const FileRedoItemBody &item)
{
    // todo 这个可以优化为异步
    _shaRedo.update(item.key);
    _shaRedo.update(item.value);
    _shaRedo.update(&item.seq, sizeof(item.seq));
    _shaRedo.update(&item.status, sizeof(item.status));
}

void kdbStoreFile::updateShaRedo(const TransactionInfo &item)
{
    // todo 这个可以优化为异步
    _shaRedo.update(item.key);
    _shaRedo.update(item.v);
    _shaRedo.update(&item.seq, sizeof(item.seq));
    _shaRedo.update(&item.status, sizeof(item.status));
}

std::string kdbStoreFile::saveBackupFile(const string& path)
{
    if (!fs::exists(path))
    {
        blogError(_log, "backup file not exist,path=%s", path.c_str());
        return "";
    }

    for (uint32 i=0; ; i++)
    {
        string bakpath = path + ".bak." + std::to_string(i);
        if (fs::exists(bakpath))
            continue;

        boost::system::error_code ec;
        fs::copy_file(path, bakpath, ec);
        if (ec)
        {
            blogError(_log, "backup file failed,path=%s,backuppath=%s,error=%s(%d)",
                      path.c_str(), bakpath.c_str(), ec.message().c_str(), ec.value());
            return "";
        }
        return bakpath;
    }
    return "";
}


uint64 kdbStoreFile::addWriteRedofileQueue(const TransactionInfo& info)
{
    blogTrace(_log, "--jia-- begin add redofile queue,seq=%ld", info.seq.id);

    if (isTransactionStatusCommit(info.status))
    {
        {
            kdbAutoLock lock(_locksnapcache);
            _setAsyncCommit.insert(info.seq);
            auto it = _mapCacheData.find(info.key);
            if (it == _mapCacheData.end())
            {
                _mapCacheData.emplace(info.key, DBStoreValue(info.seq, info.v));
                blogTrace(_log, "--jia-- data insert [%s, %s]", info.key.c_str(), info.v.c_str());
                _setCacheKeys.insert(info.key);
            }
            else
            {
                it->second = DBStoreValue(info.seq, info.v);
                blogTrace(_log, "--jia-- data set [%s, %s]", info.key.c_str(), info.v.c_str());
            }
        }
        {
            std::unique_lock<std::mutex> lock(_lockRedologQueue);
            _vecAsyncRedofileWriteQueue.emplace_back(info);
            _isAsyncRedofileWriteQueueEmpty = false;
        }
        return 1;
    }

    doAllAsyncWriteRedoQueue(false);

    // 3个变量用于printf
    uint64 nWaitCondCount = 0;
    uint64 countWaitQueue = 0;
    ssize_t szRedoWriteBuffer = 0;
    {
        std::unique_lock<std::mutex> lock(_lockRedologQueue);

        _vecRedofileWriteQueue.emplace_back(info);
        _countWriteRedologCustomerWaitQueue++;

        nWaitCondCount = _countWriteRedologCustomerWaitMarkFrom + _countWriteRedologCustomerWaitQueue;
        countWaitQueue = _countWriteRedologCustomerWaitQueue;
        szRedoWriteBuffer = _vecRedofileWriteQueue.size();
        lock.unlock();

        _condWriteRedolog.notify_all();
    }

    blogTrace(_log, "--jia-- end add redofile queue,seq=%ld,queue=%ld,wait=%ld,wait=%ld",
              info.seq.id, szRedoWriteBuffer, countWaitQueue, nWaitCondCount);
    return nWaitCondCount;
}
uint64 kdbStoreFile::getAllWaitCondMark()
{
    std::unique_lock<std::mutex> lock(_lockRedologQueue);
    if (_countWriteRedologCustomerWaitQueue == 0)
        return 0;
    return _countWriteRedologCustomerWaitMarkFrom + _countWriteRedologCustomerWaitQueue;
}
// @param   waitCondCount   the return by addWriteRedofileQueue
bool kdbStoreFile::waitWriteRedofileQueue(uint64 nWaitCondCount)
{
    if (nWaitCondCount == 0)
        return true;

    if (nWaitCondCount == 1)
        return true;


    blogTrace(_log, "--jia-- begin wait write redofile,count=%ld", nWaitCondCount);

    std::unique_lock<std::mutex> lock(_lockRedologQueue);
    _condWriteRedologWait.wait(lock, [this, nWaitCondCount]{ return (_countWriteRedologCustomerWaitMarkFrom>=nWaitCondCount || _isStop); });

    blogTrace(_log, "--jia-- end write redofile,wait=%ld,curCount=%ld", nWaitCondCount, _countWriteRedologCustomerWaitMarkFrom);
    if (_countWriteRedologCustomerWaitMarkFrom>=nWaitCondCount)
        return true;

    blogError(_log, "wait write redo file failed, isstop=%d", _isStop);
    return false;
}
bool kdbStoreFile::waitWriteRedofileQueueAll()
{
    blogTrace(_log, "--jia-- begin wait all write redofile");
    for (int i=0; i<1000; i++)
    {
        doAllAsyncWriteRedoQueue();

        uint64 nWaitCondCount = getAllWaitCondMark();

        {
            std::unique_lock<std::mutex> lock(_lockRedologQueue);
            _condWriteRedologWait.wait(lock, [this, nWaitCondCount]{ return (_countWriteRedologCustomerWaitMarkFrom>=nWaitCondCount || _isStop); });

            blogTrace(_log, "--jia-- end write redofile,wait=%ld,curCount=%ld", nWaitCondCount, _countWriteRedologCustomerWaitMarkFrom);
            if (_countWriteRedologCustomerWaitMarkFrom>=nWaitCondCount && _countWriteRedologCustomerWaitQueue == 0)
            {
                return true;
            }
        }
    }

    blogDebug(_log, "wait all write redo file failed, isstop=%d", _isStop);
    return false;
}

// thread unsafe
bool kdbStoreFile::syncRedofile()
{
    if (_currentRedoFileDescriptor == -1)
    {
        blogError(_log, "sync redo file failed,fd is -1");
        return false;
    }
    if (fsync(_currentRedoFileDescriptor) != 0)
    {
        std::error_code ec = std::error_code(errno, std::system_category());
        blogError(_log, "Failed to sync swap file to disk: %s, error: %s", _currentRedoFile.c_str(), ec.message().c_str());
        return false;
    }

    return true;
}

bool kdbStoreFile::readFile(const string& path, int fd, ByteBuffer32& bf, long int seekOffset/* = 0*/,
                           int seekWhence/* = SEEK_SET*/, uint32 maxreadsize/*=0*/) const
{
    off_t fsize = 0;
    if (maxreadsize != 0)
    {
        auto endpos = lseek(fd, 0, SEEK_END);
        auto beginpos = lseek(fd, seekOffset, seekWhence);
        if (endpos < 0 || beginpos < 0)
        {
            blogError(_log, "seek file failed,path=%s,seekoffset=%ld,seekwhence=%d",
                      path.c_str(), seekOffset, seekWhence);
            return false;
        }
        fsize = endpos - beginpos;
        if (fsize < 0)
        {
            blogError(_log, "seek file error,path=%s,seekoffset=%ld,seekwhence=%d,endpos=%ld",
                      path.c_str(), seekOffset, seekWhence, endpos);
            return false;
        }
    }

    // 清空ByteBuffer32
    bf.clear();

    // 如果文件为空，直接返回成功
    if (fsize == 0)
        return true;
    if (maxreadsize != 0 && maxreadsize < fsize)
        fsize = maxreadsize;

    try {
        // 创建缓冲区并读取文件内容
        std::vector<uint8> buffer(static_cast<size_t>(fsize));
        auto rsize = read(fd, reinterpret_cast<char*>(buffer.data()), fsize);
        if (rsize != fsize)
        {
            blogError(_log, "read file failed,path=%s,readsize=%ld,seekoffset=%ld,seekwhence=%d,readsize=%ld",
                      path.c_str(), (streamoff)fsize, seekOffset, seekWhence, rsize);
            return false;
        }

        // 将数据交换到ByteBuffer32中
        bf.swap(buffer);
        return true;
    } catch (const std::exception& e) {
        // 异常处理：清空ByteBuffer32并返回失败
        bf.clear();
        blogError(_log, "read file failed,path=%s,exception=%s", path.c_str(), e.what());
        return false;
    }
}
bool kdbStoreFile::readFile(const string& path, ByteBuffer32& bf, long int seekOffset/* = 0*/,
                           int seekWhence/* = SEEK_SET*/, uint32 maxreadsize/*=0*/)
{
    // 检查文件是否存在
    if (!fs::exists(path) || !fs::is_regular_file(path))
    {
        blogError(_log, "file not exist or not regular file,path=%s", path.c_str());
        return false;
    }
    
    // 打开文件为二进制模式
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs)
    {
        std::error_code ec(errno, std::system_category());
        blogError(_log, "open file failed,path=%s,error=%s", path.c_str(), ec.message().c_str());
        return false;
    }

    auto seekfrom = std::ios::beg;
    if (seekWhence == SEEK_END)
        seekfrom = std::ios::end;

    // 获取剩余大小 && 文件游标偏移
    std::streampos fsize;
    {
        ifs.seekg(0, std::ios::end);
        auto end = ifs.tellg();
        ifs.seekg(seekOffset, seekfrom);
        auto begin = ifs.tellg();

        if (end < begin)
        {
            blogError(_log, "seek file failed,path=%s,seekoffset=%ld,seekwhence=%d,end=%ld,begin=%ld",
                      path.c_str(), seekOffset, seekWhence, (streamoff)end, (streamoff)begin);
            return false;
        }
        fsize = end-begin;

        if (ifs.fail())
        {
            blogError(_log, "seek file failed,path=%s,seekoffset=%ld,seekwhence=%d",
                      path.c_str(), seekOffset, seekWhence);
            return false;
        }
    }
    
    // 清空ByteBuffer32
    bf.clear();
    
    // 如果文件为空，直接返回成功
    if (fsize == 0)
        return true;
    if (maxreadsize != 0 && maxreadsize < fsize)
        fsize = maxreadsize;
    
    try {
        // 创建缓冲区并读取文件内容
        std::vector<uint8> buffer(static_cast<size_t>(fsize));
        if (!ifs.read(reinterpret_cast<char*>(buffer.data()), fsize))
        {
            blogError(_log, "read file failed,path=%s,readsize=%ld,seekoffset=%ld,seekwhence=%d",
                      path.c_str(), (streamoff)fsize, seekOffset, seekWhence);
            return false;
        }
        
        // 将数据交换到ByteBuffer32中
        bf.swap(buffer);
        return true;
    } catch (const std::exception& e) {
        // 异常处理：清空ByteBuffer32并返回失败
        bf.clear();
        blogError(_log, "read file failed,path=%s,exception=%s", path.c_str(), e.what());
        return false;
    }
}

bool kdbStoreFile::isEmpty() const
{
    kdbAutoLock lock(_lockRedoFile);
    if (_redoWritecache.posWriteBegin == 0 && _redoWritecache.fileindex == FIRST_FILE_INDEX)
        return true;
    return false;
}

bool kdbStoreFile::getAllRedoTransaction(std::vector<TransactionInfo> &data,
                                        uint32 &redofileIndexMark,
                                        const DBRedoID& sinceRedoid,
                                        DBRedoID* batchMaxRedoidOut)
{
    if (!waitWriteRedofileQueueAll())
        return false;

    kdbAutoLock lock(_lockRedoFile);
    const bool filterSince = (sinceRedoid.id > 0);
    DBRedoID batchMaxRedoid;

    for (uint32 i = redofileIndexMark + 1; ; i++)
    {
        auto pathredo = getRedoFilePathByIndex(i);

        if (!fs::exists(pathredo))
            break;

        std::vector<FileRedoItem> vitem;
        if (!readRedoitemFrom(i, 0, vitem))
            return false;

        for (auto& item : vitem)
        {
            if (filterSince && item.body.redoid <= sinceRedoid)
                continue;
            if (item.body.redoid > batchMaxRedoid)
                batchMaxRedoid = item.body.redoid;
            data.emplace_back();
            if (!toTransactionByRedoitem(item, data.back()))
                return false;
        }
        redofileIndexMark = i;
        if (!data.empty())
        {
            if (batchMaxRedoidOut)
                *batchMaxRedoidOut = batchMaxRedoid;
            return true;
        }
    }

    redofileIndexMark = 0;
    if (batchMaxRedoidOut)
        *batchMaxRedoidOut = batchMaxRedoid;
    return true;
}

DBRedoID kdbStoreFile::getMaxRedo() const
{
    kdbAutoLock lock(_locksnapcache);
    return _redosnap.head.maxredo;
}
