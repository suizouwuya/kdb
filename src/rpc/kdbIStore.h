#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <ByteBuffer32.h>
#include <kdbFormat.h>

/**
 * 状态一旦commit或rollback，则不可再修改；
 * 只有prepared状态可以commit或rollback；
 * WARN：不要改变对应的数值，否则会导致存储紊乱
 */
enum class DBTransactionStatus : uint8_t
{
    NONE = 0,
    PREPARED = 1,
    COMMITTED = 2,
    ROLLBACKED = 3,
    AUTO_COMMIT = 4,
    AUTO_ROLLBACK = 5,
    MANUAL_COMMIT = 6,
    MANUAL_ROLLBACK = 7,
    MAX = 8,
};
inline ByteBuffer32& operator<<(ByteBuffer32& buf, const DBTransactionStatus& status) {
    buf << (uint8_t)status;
    return buf;
}
inline ByteBuffer32& operator>>(ByteBuffer32& buf, DBTransactionStatus& status) {
    uint8_t value;
    buf >> value;
    status = (DBTransactionStatus)value;
    return buf;
}

inline bool isTransactionStatusComplete(DBTransactionStatus status)
{
    return (status != DBTransactionStatus::NONE && status != DBTransactionStatus::PREPARED && status != DBTransactionStatus::MAX);
}
inline bool isTransactionStatusCommit(DBTransactionStatus status)
{
    return (status == DBTransactionStatus::COMMITTED || status == DBTransactionStatus::AUTO_COMMIT || status == DBTransactionStatus::MANUAL_COMMIT);
}


enum class DBOperationType
{
    NONE = 0,
    ADD = 1,
    UPDATE = 2,
    DEL = 3,
};

class DBSeqID
{
public:
    uint64_t id;

    DBSeqID():id(0){}
    explicit DBSeqID(uint64_t id_):id(id_){}
    operator uint64_t() const { return id; }
    bool operator<(const DBSeqID& other) const { return id < other.id; }
    bool operator<=(const DBSeqID& other) const { return id <= other.id; }
    bool operator>(const DBSeqID& other) const { return id > other.id; }
    bool operator>=(const DBSeqID& other) const { return id >= other.id; }
    bool operator==(const DBSeqID& other) const { return id == other.id; }
    bool operator!=(const DBSeqID& other) const { return id != other.id; }
    DBSeqID operator++(int) { auto ret = *this; id++; return ret; }
    DBSeqID operator++() { id++; return *this; }
    DBSeqID& operator=(uint64_t other) { id = other; return *this; }

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const DBSeqID& seq) {
        buf << seq.id;
        return buf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, DBSeqID& seq) {
        buf >> seq.id;
        return buf;
    }
};

// 添加 DBSeqID 哈希专门化
namespace std {
    template<>
    struct hash<DBSeqID> {
        std::size_t operator()(const DBSeqID& seq) const noexcept {
            return std::hash<uint64_t>()(seq.id);
        }
    };
}

class DBRedoID
{
public:
    uint64_t id;

    DBRedoID():id(0){}
    explicit DBRedoID(uint64_t id_):id(id_){}
    operator uint64_t() const { return id; }
    // 右++
    DBRedoID operator++(int) { auto ret = *this; id++; return ret; }
    bool operator<(const DBRedoID& other) const { return id < other.id; }
    bool operator<=(const DBRedoID& other) const { return id <= other.id; }
    bool operator>(const DBRedoID& other) const { return id > other.id; }
    bool operator==(const DBRedoID& other) const { return id == other.id; }
    bool operator!=(const DBRedoID& other) const { return id != other.id; }
    DBRedoID& operator=(uint64_t other) { id = other; return *this; }
    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const DBRedoID& redo) {
        buf << redo.id;
        return buf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, DBRedoID& redo) {
        buf >> redo.id;
        return buf;
    }
};

// 对应db data文件内容
class DBStoreValue
{
public:
    DBSeqID seq; // current id
    std::string value;
    DBStoreValue() = default;
    DBStoreValue(const DBSeqID& _seq, const std::string& _value)
        : seq(_seq), value(_value)
    {
    }
    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const DBStoreValue& value) {
        buf << value.seq << value.value;
        return buf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, DBStoreValue& value) {
        buf >> value.seq >> value.value;
        return buf;
    }
};

// 对应redo log内容
class TransactionInfo
{
public:
    DBSeqID seq; // transaction id
    DBSeqID seqPrevious; // 前一个seq
    DBTransactionStatus status;
    std::string key;
    std::string v;
    uint64_t timestamp;
    std::string nodeid;
    ByteBuffer32 bfExtra;

    TransactionInfo():status(DBTransactionStatus::NONE),timestamp(0){}
    TransactionInfo(const TransactionInfo& info)
        : seq(info.seq),
          seqPrevious(info.seqPrevious),
          status(info.status),
          key(info.key),
          v(info.v),
          timestamp(info.timestamp),
          nodeid(info.nodeid),
          bfExtra(info.bfExtra)
    {}
    bool empty() const { return seq.id == 0; }
    string str() const {
        return kdbFormat::format("seq=%lu,seqPrevious=%lu,status=%d,key=%s,value=%s,"
                "timestamp=%lu,nodeid=%s,bfExtra=%s",
            seq.id, seqPrevious.id, (int)status, key.c_str(), v.c_str(),
            timestamp, nodeid.c_str(), kdbFormat::formatHex(bfExtra.contents(), bfExtra.size()).c_str());
    }
    bool operator==(const TransactionInfo& other) const {
        return seq == other.seq && seqPrevious == other.seqPrevious &&
                status == other.status && key == other.key &&
                v == other.v && timestamp == other.timestamp &&
                nodeid == other.nodeid && bfExtra == other.bfExtra;
    }
    bool operator!=(const TransactionInfo& other) const {
        return !(*this == other);
    }

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const TransactionInfo& info) {
        buf << info.seq << info.seqPrevious << info.status << info.key << info.v << info.timestamp << info.bfExtra;
        return buf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, TransactionInfo& info) {
        buf >> info.seq >> info.seqPrevious >> info.status >> info.key >> info.v >> info.timestamp >> info.bfExtra;
        return buf;
    }
};

class kdbIStore
{
public:
    virtual ~kdbIStore() = default;

    virtual bool prepare(DBSeqID& id, DBSeqID& seqPrevious, const std::string& key, const std::string& value, const ByteBuffer32& bfExtra=ByteBuffer32()) = 0;
    virtual bool commit(DBSeqID& id) = 0;
    virtual bool rollback(DBSeqID& id) = 0;
    virtual bool getMaxSeq(DBSeqID& seq) const = 0;
    virtual bool useNextSeq(DBSeqID& seq) = 0;


    virtual bool get(const std::string& key, std::string& value) const = 0;
    virtual bool get(const std::string& key, DBStoreValue& value) const = 0;
    virtual bool exist(const std::string& key) const = 0;

    virtual bool getallKeys(std::vector<std::string>& keys) const = 0;
    virtual bool findKeys(const std::string& key, bool isContainChild, std::vector<std::string>& keys) const = 0;


    virtual bool isEmpty() const;
    // 首次获取，redofileIndexMark要设置为0
    virtual bool getAllRedoTransaction(std::vector<TransactionInfo>& data,
                                       uint32& redofileIndexMark,
                                       const DBRedoID& sinceRedoid = DBRedoID(),
                                       DBRedoID* batchMaxRedoidOut = nullptr);
    virtual bool getAllPreparedData(std::vector<TransactionInfo>& data) const = 0;
    virtual bool isSeqTransactionPrepared(DBSeqID& id) const = 0;
    virtual bool completeSeqTransaction(DBSeqID& id, DBTransactionStatus status) = 0;
};
