#include <kdbprec.h>
#include "kdbStore.h"
#include <boost/filesystem.hpp>

#include <blogger.h>
#include <kdbValue.h>
#include <kdbFileUtil.h>

namespace fs = boost::filesystem;

kdbStore::kdbStore()
{
    _isStop = false;
    _log = blogger::getinstance();
    _fileptr = std::make_shared<kdbStoreFile>();
}

kdbStore::~kdbStore()
{
    close();
}

bool kdbStore::open(const std::string& path, bool isAutoCreate)
{
    if (_isStop)
    {
        blogError(_log, "open failed,already stop");
        return false;
    }

    _path = path;

    if (!_fileptr->Open(path, isAutoCreate))
        return false;

    if (!_fileptr->Run())
    {
        blogError(_log, "kdbfile run failed");
        return false;
    }

    return true;
}

bool kdbStore::close()
{
    if (_isStop)
        return true;

    _isStop = true;
    blogInfo(_log, "begin close kdb");
    _fileptr->Close();
    return true;
}

bool kdbStore::clearLocalDbAndReopen()
{
    if (_path.empty())
    {
        blogError(_log, "clear local db failed,path empty");
        return false;
    }
    string path = _path;
    _fileptr->Close();
    _isStop = false;
    _fileptr = std::make_shared<kdbStoreFile>();

    fs::path root(path);
    auto funcRemoveIfExists = [&](const fs::path& p) {
        boost::system::error_code ec;
        if (fs::exists(p))
            fs::remove_all(p, ec);
    };
    funcRemoveIfExists(root / "redo");
    funcRemoveIfExists(root / "data");
    // 维护提醒：db 运行时若新增持久化文件类型，需在此同步清理，否则 clearLocalDb 会残留脏数据
    const char* runtimeFiles[] = {
        "redosnap.dat", "tms.dat", "redocache.dat", "sha.redo", "sha.data"
    };
    for (const char* name : runtimeFiles)
    {
        boost::system::error_code ec;
        fs::path p = root / name;
        if (fs::exists(p))
            fs::remove(p, ec);
    }

    if (!open(path, true))
    {
        blogError(_log, "clear local db reopen failed,path=%s", path.c_str());
        return false;
    }
    blogInfo(_log, "clear local db and reopen succ,path=%s", path.c_str());
    return true;
}

bool kdbStore::prepare(DBSeqID& id, DBSeqID& seqPrevious, const std::string& key, const std::string& value, const ByteBuffer32& bfExtra)
{
    /**
     * 将事务插入到 _preparedData 中，插入前检查seqid不重复（目前只是尽量检查，并没检查全部）
     */
    if (_fileptr->isSeqTransactionPrepared(id))
    {
        blogError(_log, "seq already prepared,seq=%ld,key=%s", id.id, key.c_str());
        return false;
    }

    TransactionInfo info;
    {
        info.seq = id;
        info.seqPrevious = seqPrevious;
        info.status = DBTransactionStatus::PREPARED;
        info.key = key;
        info.v = value;
        info.bfExtra = bfExtra;
    }
    if (!addTransactionLog(info))
        return false;
    return true;
}

bool kdbStore::commit(DBSeqID& id)
{
    /**
     * 将事务状态改为已提交，并插入到redo log中
     * 将事务从 _preparedData 中删除
     */
    TransactionInfo info;
    if (!_fileptr->getPreparedTransaction(id, info))
    {
        blogError(_log, "commit failed,seq not prepared,seq=%ld", id.id);
        return false;
    }

    info.status = DBTransactionStatus::COMMITTED;
    if (!addTransactionLog(info))
        return false;
    return true;
}

bool kdbStore::rollback(DBSeqID& id)
{
    /**
     * 将事务状态改为已回滚，并插入到redo log中
     * 将事务从 _preparedData 中删除
     */
    TransactionInfo info;
    if (!_fileptr->getPreparedTransaction(id, info))
    {
        blogError(_log, "rollback failed,seq not prepared,seq=%ld", id.id);
        return false;
    }

    info.status = DBTransactionStatus::ROLLBACKED;
    if (!addTransactionLog(info))
        return false;
    return true;
}

bool kdbStore::useNextSeq(DBSeqID& seq)
{
    seq = _fileptr->useNextSeq();
    return true;
}
bool kdbStore::getMaxSeq(DBSeqID& seq) const
{
    seq = _fileptr->getMaxSeq();
    return true;
}


bool kdbStore::get(const std::string& key, std::string& value) const
{
    return _fileptr->get(key, value);
}
bool kdbStore::get(const std::string& key, DBStoreValue& value) const
{
    return _fileptr->get(key, value);
}

bool kdbStore::exist(const std::string& key) const
{
    return _fileptr->exist(key);
}

bool kdbStore::getallKeys(std::vector<std::string>& keys) const
{
    return _fileptr->getallKeys(keys);
}

bool kdbStore::findKeys(const std::string& key, bool isContainChild, std::vector<std::string>& keys) const
{
    return _fileptr->findKeys(key, isContainChild, keys);
}

bool kdbStore::getAllPreparedData(std::vector<TransactionInfo>& data)
{
    return _fileptr->readAllUnCompletedTransaction(data);
}

bool kdbStore::isSeqTransactionPrepared(DBSeqID& id) const
{
    return _fileptr->isSeqTransactionPrepared(id);
}

uint64_t kdbStore::getnow64()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

uint32_t kdbStore::getnow32()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool kdbStore::rollbackBatchTransaction(std::vector<DBSeqID> &data,
                                       std::vector<DBSeqID> &vecFailed)
{
    /**
     * 将事务状态改为已回滚，并插入到redo log中
     * 将事务从 _preparedData 中删除
     */
    std::vector<TransactionInfo> vec;
    for (auto& v : data)
    {
        vec.emplace_back();
        auto& info = vec.back();
        if (!_fileptr->getPreparedTransaction(v, info))
        {
            blogError(_log, "rollback failed,seq not prepared,seq=%ld", v.id);
            vecFailed.push_back(v);
            continue;
        }
        info.status = DBTransactionStatus::ROLLBACKED;
    }
    std::vector<DBSeqID> vecFailedTmp;
    if (!syncTransaction(vec, vecFailedTmp))
    {
        if (!vecFailedTmp.empty())
        {
            vecFailed.insert(vecFailed.end(), std::make_move_iterator(vecFailedTmp.begin()),
                             std::make_move_iterator(vecFailedTmp.end()));
        }
        return false;
    }
    return vecFailed.empty();
}

bool kdbStore::addTransactionLog(TransactionInfo& info)
{
    return _fileptr->addTransactionLog(info);
}

bool kdbStore::isEmpty() const
{
    return _fileptr->isEmpty();
}

bool kdbStore::getAllRedoTransaction(std::vector<TransactionInfo> &data,
                                        uint32 &redofileIndexMark,
                                        const DBRedoID& sinceRedoid,
                                        DBRedoID* batchMaxRedoidOut)
{
    return _fileptr->getAllRedoTransaction(data, redofileIndexMark, sinceRedoid, batchMaxRedoidOut);
}

DBRedoID kdbStore::getMaxRedo() const
{
    return _fileptr->getMaxRedo();
}

bool kdbStore::syncTransaction(std::vector<TransactionInfo> &data, std::vector<DBSeqID>& vecFailed)
{
    return _fileptr->addBatchTransactionLog(data, vecFailed);
}

bool kdbStore::prepareInsert(const string &k,
                            const string &v,
                            const ByteBuffer32 &bfExtra,
                            TransactionInfo &info)
{
    return prepareWithCondition(k, v, kdbConditionString(kdbConditionString::CHECK_NOT_EXIST), bfExtra, info);
}

bool kdbStore::prepareUpdate(const string &k,
                            const string &v,
                            const ByteBuffer32 &bfExtra,
                            TransactionInfo &info)
{
    return prepareWithCondition(k, v, kdbConditionString(kdbConditionString::CHECK_EXIST), bfExtra, info);
}

bool kdbStore::prepareUpdateIf(const string &k,
                              const string &v,
                              const string &compare_v,
                              const ByteBuffer32 &bfExtra,
                              TransactionInfo &info)
{
    return prepareWithCondition(k, v, kdbConditionString(kdbConditionString::CHECK_EXIST_EQUAL, compare_v), bfExtra, info);
}

bool kdbStore::prepareSet(const string &k,
                         const string &v,
                         const ByteBuffer32 &bfExtra,
                         TransactionInfo &info)
{
    return prepareWithCondition(k, v, kdbConditionString(kdbConditionString::CHECK_NO), bfExtra, info);
}

bool kdbStore::prepareSetIf(const string &k,
                           const string &v,
                           const string &compare_v,
                           const ByteBuffer32 &bfExtra,
                           TransactionInfo &info)
{
    return prepareWithCondition(k, v, kdbConditionString(kdbConditionString::CHECK_EQUAL, compare_v), bfExtra, info);
}

bool kdbStore::prepareWithCondition(const string &k,
                      const string &v,
                      const kdbConditionString &cond,
                      const ByteBuffer32 &bfExtra,
                      TransactionInfo &info)
{
    info.status = DBTransactionStatus::PREPARED;
    info.key = k;
    info.v = v;
    info.bfExtra = bfExtra;

    return _fileptr->addPreparedTransactionLog(info, cond);
}

