#pragma once

/**
 * 支持多线程读写
 *
 * 备忘：TODO
 *      与其他节点组建集群时，校验所有数据，通过md5+sha一起校验，校验key+value
 *
 */

#include "kdbIStore.h"
#include <unordered_map>
#include <map>
#include <set>
#include "kdbLock.h"
#include "kdbStoreFile.h"
#include <thread>
#include <atomic>
#include <unordered_set>
#include <blog.h>
#include <kdbValue.h>

class kdbSyncTransaction
{
    DBRedoID redo; // 唯一mark
    DBSeqID seq;
    DBSeqID seqpre;
    std::string key;
    std::string value;
    std::string nodeid;
};

class kdbStore
{
public:
    kdbStore();
    ~kdbStore();

    // @param   path            directory of kdb
    // @param   isAutoCreate    是否自动创建文件
    bool open(const std::string& path, bool isAutoCreate = true);
    bool close();
    /** 清空运行时 db 文件并重新 open（join 重入） */
    bool clearLocalDbAndReopen();

    /** 集群管理 */
    bool isEmpty() const;
    // 首次获取，redofileIndexMark要设置为0
    // @param   redofileIndexMark   IN: 从0开始
    //                              OUT: >0:获取中，还可能有数据
    //                              OUT: =0:没有数据了，已经完成了
    // @return  false:获取失败
    bool getAllRedoTransaction(std::vector<TransactionInfo>& data,
                               uint32& redofileIndexMark,
                               const DBRedoID& sinceRedoid = DBRedoID(),
                               DBRedoID* batchMaxRedoidOut = nullptr);
    DBRedoID getMaxRedo() const;
    bool syncTransaction(std::vector<TransactionInfo>& data, std::vector<DBSeqID>& vecFailed);
    bool rollbackBatchTransaction(std::vector<DBSeqID>& data, std::vector<DBSeqID>& vecFailed);

    bool prepareInsert(const string& k, const string& v, const ByteBuffer32& bfExtra, TransactionInfo& info);
    bool prepareUpdate(const string& k, const string& v, const ByteBuffer32& bfExtra, TransactionInfo& info);
    bool prepareUpdateIf(const string& k, const string& v, const string& compare_v, const ByteBuffer32& bfExtra, TransactionInfo& info);
    bool prepareSet(const string& k, const string& v, const ByteBuffer32& bfExtra, TransactionInfo& info);
    bool prepareSetIf(const string& k, const string& v, const string& compare_v, const ByteBuffer32& bfExtra, TransactionInfo& info);

    bool prepareWithCondition(const string &k, const string &v, const kdbConditionString &cond, const ByteBuffer32 &bfExtra, TransactionInfo &info);

    /** 事务接口 */
    // 暂不支持删除数据
    bool prepare(DBSeqID& id, DBSeqID& seqPrevious, const std::string& key, const std::string& value, const ByteBuffer32& bfExtra=ByteBuffer32());
    bool commit(DBSeqID& id);
    bool rollback(DBSeqID& id);
    bool getMaxSeq(DBSeqID& seq) const;
    bool useNextSeq(DBSeqID& seq);

    /** 查数据，配合get接口使用 */
    bool get(const std::string& key, std::string& value) const;
    bool get(const std::string& key, DBStoreValue& value) const;
    bool exist(const std::string& key) const;

    bool getallKeys(std::vector<std::string>& keys) const;
    bool findKeys(const std::string& key, bool isContainChild, std::vector<std::string>& keys) const;

    /** 工具调用：修改事务状态 */
    // [TransactionInfo] getAllPreparedData
    bool getAllPreparedData(std::vector<TransactionInfo>& data);
    // check is in m_autoTransaction or m_manualTransaction or m_preparedData
    bool isSeqTransactionPrepared(DBSeqID& id) const;

private:
    uint64_t getnow64();
    uint32_t getnow32();

    bool addTransactionLog(TransactionInfo& info);

private:
    blog*       _log;
    std::string _path;

    std::shared_ptr<kdbStoreFile>    _fileptr;

    std::atomic<bool> _isStop;
};

