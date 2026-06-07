#pragma once

/**
 *

---DataFile存储协议---
位置：<_dbdir>/data/data*.dat
文件命名：
    data00001.dat, data00002.dat, data00003.dat...
    每个文件最多存储 100,000 条记录
    按 seqID 范围分片：
    [1, 100000] → data00001.dat
    [100001, 200000] → data00002.dat
文件内容：
    [FileDataHead][FileDataItem][FileDataItem]...[FileDataItem]
交换文件：
    data00001.dat.swap data00002.dat.swap ...
    内容与原内容完全相同

---tms 事务管理状态 存储协议(redo log时刷新)---
位置：<_dbdir>/data/tms.dat
文件命名：tms.dat
文件内容：记录真实seq&redo的最大id
    maxseq=<xxxx>
    maxredo=<xxxx>

---redo快照文件---
位置：<_dbdir>/data/redosnap.dat
文件命名：redosnap.dat
    仅一个文件，记录所有当前未完成的事务，以及redo刷新点
    与datafile同时生成swap后，同时移动为对应的文件
文件内容：
    [FileRedoSnapHead][TransactionInfo][TransactionInfo]...[TransactionInfo]

---RedoFile 存储协议---
位置：<_dbdir>/redo/redo*.dat
文件命名：
    redo00001.dat, redo00002.dat, redo00003.dat...
    单个文件最大 10MB，最多 10,000 个redo文件，文件满时自动轮转
文件结构：
    [FileRedoItem][FileRedoItem]...[FileRedoItem]
交换文件：无
保障措施：
    1. 实时刷新fsync
    2. 每秒记录RedoCache

---RedoCache 存储协议---
位置：<_dbdir>/redo/redocache.dat
文件结构：
    [FileRedoCache]
存储：
    1. 每秒记录一次（没有更新则不记录）
    2. RedoFile rotate时立即记录
    3. 每个redofile的第一次写入后，立即记录
交换文件：
    redocache.dat.swap

---性能测试（参考数据）---
ARM 虚拟机：
    24413 ms/100000数据op=0.244， 244us/op，4096 op/s
x86 实体机：
    15916/100000=0.15916, 159us/op, 6.282 ops/ms, 6282 op/s
多线程优化：
    4cpu-20线程 效果：4477 ms/100000 ops = 0.04477 ms/ops, 44.77us/ops, 22.33ops/ms, 22336 ops/s
    4cpu-10线程 效果：6400 ms/100000 ops = 0.064 ms/ops, 60us/ops, 15.62ops/ms, 15625 ops/s
    4cpu-30线程 效果：5053 ms/100000 ops
    2025年7月28日16:34:35
    4cpu-10线程 效果：4971 ms/100000 ops = 0.04971 ms/ops, 20116 ops/s
    4cpu-20线程 效果：2922 ms/100000 ops = 0.02922 ms/ops, 34.22ops/ms, 34223 ops/s
    4cpu-30线程 效果：1906 ms/100000 ops = 0.019 ms/ops, 52465 ops/s
    4cpu-50线程 效果：1538 ms/100000 ops = 0.015 ms/ops, 65019 ops/s
    16cpu-50线程x86（磁盘较差） 效果：8384 ms/10w ops
    prepare中fsync改为多线程并发fsync
    即：加锁-多线程write-解锁 - 等待fsync
        fsync线程：swap等待队列 - fsync - 通知等待队列
    优化后效果：
        6000*<线程数> ops/s
    关于数据安全+数据一致性：
        日志顺序是有保障的，一定先write
        读未提交的问题：不会出现，因为prepare还在阻塞，commit还没做，所以读不到未提交内容
进一步优化：
    需要对50us以内耗时操作进行优化

---防篡改与数据安全---
data数据防篡改：
    启动时立即同步检测，阻塞业务；检测异常，立即中止启动步骤
    为什么不需要定期检测：
        有redo检测就够了，有问题可以通过redo恢复；
        如被篡改，运行过程中内存数据无异常，下次启动时异常；
        不会导致用户读取异常数据。
    为什么需要启动时校验：
        防止用户读取异常数据
redo数据防篡改：
    启动后立即异步检测，而后每10小时检测一次，保障每天redo文件均无篡改
    为什么不需要启动时检测：
        检测太慢，导致启动过程太长
        非恢复模式下，数据不会被查询，即使有篡改也不影响
    恢复模式下（data内容整体被删除，才会触发恢复模式）：
        立即检测

 */

#include <string>
#include "kdbLock.h"
#include "kdbIStore.h"
#include <vector>
#include "ByteBuffer32.h"
#include <thread>
#include "kdbStoreFileBackend.h"
#include "ErrorAction.h"
#include <blog.h>
#include <unordered_set>
#include <map>
#include <set>
#include <condition_variable>
#include <kdbValue.h>
#include <kdbSha.h>
#include <kdbEnableSharedFromThis.h>

class DBStoreData
{
public:
    std::string key;
    DBStoreValue value;
    DBStoreData(const std::string& _key, const DBStoreValue& _value)
        : key(_key), value(_value)
    {
    }
};

class kdbStoreFile : public kdbEnableSharedFromThis<kdbStoreFile>
{
public:
    kdbStoreFile();
    ~kdbStoreFile();

    // lock dir filesystem
    // not run thread
    bool Open(const std::string& dbDirPath, bool isAutoCreate);
    // only run thread
    bool Run();
    bool Close();

    bool isEmpty() const;
    // @param   redofileIndexMark   IN: 从0开始
    //                              OUT: >0:获取中，还可能有数据
    //                              OUT: =0:没有数据了，已经完成了
    // @return  false:获取失败
    bool getAllRedoTransaction(std::vector<TransactionInfo>& data,
                               uint32& redofileIndexMark,
                               const DBRedoID& sinceRedoid = DBRedoID(),
                               DBRedoID* batchMaxRedoidOut = nullptr);
    DBRedoID getMaxRedo() const;

    bool addTransactionLog(TransactionInfo& info);
    bool addPreparedTransactionLog(TransactionInfo& info, const kdbConditionString& cond);
    bool addBatchTransactionLog(const std::vector<TransactionInfo>& data, std::vector<DBSeqID>& vecFailed);
    bool isSeqTransactionPrepared(DBSeqID seq) const;
    bool getPreparedTransaction(DBSeqID seq, TransactionInfo& info) const;
    bool readAllUnCompletedTransaction(std::vector<TransactionInfo>& data);

    DBSeqID getMaxSeq() const;
    DBSeqID useNextSeq();

    /** 查数据，配合get接口使用 */
    bool get(const std::string& key, std::string& value) const;
    bool get(const std::string& key, DBStoreValue& value) const;
    bool exist(const std::string& key) const;

    bool getallKeys(std::vector<std::string>& keys) const;
    bool findKeys(const std::string& key, bool isContainChild, std::vector<std::string>& keys) const;

private:
    struct UpdateTransactionCacheItem
    {
        uint32      redofileindex;
        FileRedoItem item;

        void clear() {
            redofileindex = 0;
            item.clear();
        }
    };
    struct RedofileWriteQueueItem
    {
        std::shared_ptr<TransactionInfo> trans;
        RedofileWriteQueueItem(const TransactionInfo& trans_)
            : trans(std::make_shared<TransactionInfo>(trans_))
        {
        }
    };
private:
    // <_dbdir>/kdb.lock
    bool lockFile();
    void unlockFile();

    // thread unsafe
    // need after open
    bool initReadAllData();
    bool initFileData();
    bool initFileRedoSnap();
    bool initFileRedo();
    bool readLastRedoItem(FileRedoItem& item);
    bool readRedoitemFrom(uint32 fromFileIndex, uint32 fromFilePos, std::vector<FileRedoItem>& vitem) const;
    bool checkInvalidFile();

    // 将最近完成的事务，更新到data文件
    void loopUpdateToData();
    bool updateToDataFile();
    void loopUpdateRedoCache();
    bool updateRedoCacheFile();

    void loopAsyncWriteRedofile();
    // @return  wait cond
    uint64 doAllAsyncWriteRedoQueue(bool withNotify=true);
    void loopWriteRedolog();
    bool writeRedofile(std::vector<RedofileWriteQueueItem>& vecWrite);
    // thread unsafe
    DBRedoID nextRedoid();
    // 一次加锁批量预留 count 个连续 redoid，返回起始 redoid。
    // 等价于连续调用 count 次 nextRedoid()，用于消除批量写盘时的逐条加锁开销。
    DBRedoID reserveRedoid(uint32 count);

    void dataToSha(kdbSha& sha) const;
    // 基于 _dataFileView（data 文件镜像视图）计算指纹，算法与 dataToSha 字节级一致。
    void dataFileViewToSha(kdbSha& sha) const;
    bool checkRedoSha() const;
    void updateShaRedo(const FileRedoItemBody& item);
    void updateShaRedo(const TransactionInfo& item);


    bool closeRedoFile();
    // thread unsafe
    void closeRedoFileImplement();

    bool readAllDataHead(std::vector<FileDataHead>& heads);
    bool readFileData(const std::string& filepath, kdbFileData& fileData) const;
    bool writeFileData(const std::string& filepath, const kdbFileData& fileData);
    bool writeFileRedoSnap(FileRedoSnap& redosnap);
    bool readFileRedoSnap(FileRedoSnap& redosnap);

    // @return  <0:error
    //          >=0 : success
    int64 fsFilesize(const std::string& path) const;
    // @param   path    仅作为日志打印用途
    int64 fsFilesize(int fd, const std::string& path) const;
    bool fsrename(const std::string& from, const string& to) const;
    bool fsremove(const std::string& from) const;

private:
    bool makeSureFile(const std::string& filename) const;
    bool makeSureDir(const std::string& dirname) const;

    std::string getDataFileName(const DBSeqID& seq);
    uint32 getDataFileIndex(const DBSeqID& seq) const;
    std::string getDataFilePathByIndex(uint32 index) const;
    // @param   filepath: or filename
    // @return 0:false >0:true
    static uint32 getDataFileIndex(const std::string& filepath);
    bool getDataFileSeqRange(const std::string& filepath, DBSeqID& seqmin, DBSeqID& seqmax) const;
    bool getDataFileSeqRange(uint32 fileindex, DBSeqID& seqmin, DBSeqID& seqmax) const;

    std::string getRedoFilePathByIndex(uint32 index) const;
    // @return 0:false >0:true
    static uint32 getRedoFileIndex(std::string& filepath);

    std::string getRedoCacheFilePath();
    std::string getRedoCacheSwapFilePath();
    std::string getRedoSnapFilePath();

private:
    static bool toTransactionByRedoitem(const FileRedoItem& redoitem, TransactionInfo& info);
    // fileBeginPos: 该条记录在 redo 文件中的起始偏移。
    // 注意：bodysize 不在此处计算，由调用方在序列化 body 时一次性得到并回填，避免对 body 重复序列化。
    bool toRedoItemByTransactionWithoutSize(const TransactionInfo& info, uint32 fileBeginPos, UpdateTransactionCacheItem& cacheitem);
    bool rotateRedoLog();

    // thread unsafe
    void updateSnapCache(const TransactionInfo& info, UpdateTransactionCacheItem& cacheitem);

    enum class SyncIdempotentAction : uint8_t
    {
        Apply,
        Skip,
        Conflict,
    };
    // 批量 sync 幂等判定（调用方已持 _locksnapcache）
    SyncIdempotentAction checkSyncIdempotentLocked(const TransactionInfo& info) const;

    // @param   openflags   like:O_CREAT|
    bool writeFile(const string &path,
                   int openflags,
                   ByteBuffer32 &bf,
                   long int seekOffset = 0,
                   int seekWhence = SEEK_CUR);
    // @param   path    仅用于日志打印
    bool writeFileImplement(const string &path,
                   int fd,
                   ByteBuffer32 &bf,
                   long int seekOffset = 0,
                   int seekWhence = SEEK_CUR);
    // @param   seekWhence  default from begin of file
    // @param   maxreadsize 0:read all
    bool readFile(const string& path, ByteBuffer32& bf, long int seekOffset = 0,
                  int seekWhence = SEEK_SET, uint32 maxreadsize=0);
    bool readFile(const string& path, int fd, ByteBuffer32& bf, long int seekOffset = 0,
                  int seekWhence = SEEK_SET, uint32 maxreadsize=0) const;

    // @return  mark, =0:failed
    uint64 addWriteRedofileQueue(const TransactionInfo& info);
    // @return  0:no need wait
    //          >0
    uint64 getAllWaitCondMark();
    // @param   waitCondCount   the return by addWriteRedofileQueue
    bool waitWriteRedofileQueue(uint64 waitCondCount);
    // 等待所有写入完成
    bool waitWriteRedofileQueueAll();
    bool syncRedofile();


    // path copy-> path.bak.0 path.bak.1 path.bak.2 ...
    // 不会覆盖
    // @return  not empty: success save, the backup path
    std::string saveBackupFile(const string& path);

    template <typename T>
    bool readBuffer(ByteBuffer32& bf, T& target, ErrorAction onerr=ErrorAction::LogError) const {
        try {
            bf >> target;
            return true;
        } catch (ByteBufferException32& e)
        {
            if ((onerr & ErrorAction::LogError) != ErrorAction::None )
            {
                blogError(_log, "read ByteBuffer failed,type is [%s],exception=%s",
                          typeid(T).name(), e.what());
            }
            if ((onerr & ErrorAction::Throw_) != ErrorAction::None)
                throw e;
            return false;
        }
    }
private:
    struct UpdateDataCache
    {
        //todo 考虑初始化完成后删除
        // <key, >
        std::unordered_map<std::string, UpdateTransactionCacheItem> mapUpdateCache;

        DBRedoID    lastredo;
        DBSeqID     lastseq;
        uint32      lastredofileindex;
        uint32      lastredoPosBegin;

        void clear()
        {
            mapUpdateCache.clear();
            lastredo = DBRedoID();
            lastseq = DBSeqID();
            lastredofileindex = 0;
            lastredoPosBegin = 0;
        }
        // 仅swap大内存内容
        void swap(UpdateDataCache& other)
        {
            mapUpdateCache.swap(other.mapUpdateCache);
            std::swap(other.lastredo, lastredo);
            std::swap(other.lastseq, lastseq);
            std::swap(other.lastredofileindex, lastredofileindex);
            std::swap(other.lastredoPosBegin, lastredoPosBegin);
        }
    };
private:
    static blog*        _log;

    ///////////////// _lockthread begin   //////
    kdbLock _lockthread;
    std::vector<std::thread>    _threads;

    std::vector<uint64>         _vecTimer;
    ///////////////// _lockthread end     //////

    /////////////////    _lockAll begin   //////
    ////////////////////////////////////////////
    /**
     * write cache file
     */
    std::recursive_mutex    _lockAll; // > _lockRedoFile > _locksnapcache

    bool        _isStop;

    std::string _dbLockFile;
    int         _dbLockfd;
    std::string _dbdir;
    /////////////////    _lockAll end     //////


    ///////////////// _lockRedoFile begin //////
    ////////////////////////////////////////////
    // 有没有内容待sync，用于commit时延迟刷入缓存
    // 修改为true的时候不需要加锁
    // fsync时加锁，减少fsync时间浪费
    // 保护所有write资源
    mutable kdbLock _lockRedoFile; // < _lockAll, >_locksnapcache

    std::string _currentRedoFile;
    // >0
    uint32      _currentRedoFileIndex;
    // write - _lockWriteRedoFile
    // fsync - _lockSyncRedoFile
    // close - _lockSyncRedoFile+_lockWriteRedoFile
    int         _currentRedoFileDescriptor;
    uint64      _currentRedoFileSize;

    std::atomic<bool>   _hasRedoCacheNeedWrite; // 读取时不需要保护，仅写入时保护
    // 非必须内容，只是为了快速记录
    FileRedoCache       _redoWritecache;
    // key value seq status(uint8)
    kdbSha          _shaRedo;
    ///////////////// _lockRedoFile end  //////

    /////// _lockWriteDataFile begin ///////
    ///////////////////////////////////////
    mutable kdbLock _lockWriteDataFile; // > _locksnapcache

    // 数量超过1万，1秒内刷新(这只是一个trigger的作用)
    std::atomic<bool>   _refreshUpdateDataCache;
    // _locksnapcache
    /////// _lockWriteDataFile end /////////

    ///////////////// _locache begin //////
    ///////////////////////////////////////
    // @see _redosnap _updateDataCache
    // 这是小锁，一定不能在加锁后 为 _lockAll 加锁
    mutable std::recursive_mutex     _locksnapcache; // <_lockAll, <_lockRedoFile, <_lockWriteDataFile, >_lockRedologQueue(可能)
    // _locksnapcache
    FileRedoSnap    _redosnap;
    std::unordered_set<DBSeqID> _setAsyncCommit;

    // 记录处理中的事务，不得同时处理同一个事务
    // 锁seq
    std::unordered_set<DBSeqID> _setInProgress;
    // 锁key
    std::unordered_map<string, DBSeqID> _mapKeyInProgress;

    // 1分钟后转入_setUnUsedSeq2
    std::unordered_set<DBSeqID> _setUnUsedSeq;
    // 1分钟后清空
    std::unordered_set<DBSeqID> _setUnUsedSeq2;

    UpdateDataCache _updateDataCache;

    // 用途：k-v 缓存
    // <key, value>
    std::unordered_map<std::string, DBStoreValue> _mapCacheData;
    std::set<std::string>   _setCacheKeys;

    // 用途：与已落盘 data/*.dat 内容完全一致的逻辑视图，仅用于计算 checkpoint 快照指纹 shaData。
    // 不含 in-flight（已提交但 redo 尚未落盘）的内容，从而保证 shaData 描述的是 data 文件本身，
    // 而非领先的读视图 _mapCacheData。使用有序 map，保证遍历顺序与 dataToSha 遍历 _setCacheKeys 一致。
    std::map<std::string, DBStoreValue> _dataFileView;
    ///////////////// _locache end ///////

    ///////////////// _lockRedologQueue begin //////
    ////////////////////////////////////////////////
    mutable std::mutex _lockRedologQueue; // <_locksnapcache(可能)

    std::vector<RedofileWriteQueueItem> _vecRedofileWriteQueue;
    // 异步队列，存储commit内容
    std::vector<RedofileWriteQueueItem> _vecAsyncRedofileWriteQueue;
    std::atomic<bool>                   _isAsyncRedofileWriteQueueEmpty;

    // 使用方法：
    //      生产者：等待当前_condWriteRedologCustomerCount+插入后的_vecRedofileWriteBuffer.size()
    //      消费者：更新 _condWriteRedologCustomerCount += _vecRedofileWriteBuffer.size()
    // 1:跳过等待 0:出错 >1:需要等待
    uint64                  _countWriteRedologCustomerWaitMarkFrom;
    // 当前queue长度
    uint64                  _countWriteRedologCustomerWaitQueue;

    std::condition_variable _condWriteRedolog; // 消费者
    std::condition_variable _condWriteRedologWait; // 生产者
    ///////////////// _lockRedologQueue end   //////
    
};

