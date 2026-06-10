/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_DB_KDBSTOREFILEBACKEND_H_
#define KDB_DB_KDBSTOREFILEBACKEND_H_

#include <kdbprec.h>
#include "kdbIStore.h"
#include "ByteBuffer32.h"
#include <unordered_map>
#include <unordered_set>


// -------------数据文件 datafile [data00001.dat] -------------------
// 存储：[FileDataHead][FileDataItem][FileDataItem]...[FileDataItem]
// 管理结构：FileData
struct FileDataHead
{
    DBSeqID     seqmin;
    DBSeqID     seqmax;
    DBRedoID    redofrom;
    DBRedoID    redoto;
    uint32_t    count;

    uint32      redofromFileIndex;
    uint32_t    redofromFilePos;
    uint32      redotoFileIndex;
    uint32_t    redotoFilePos;

    DBRedoID    lastredo; // =redoto
    DBSeqID     lastseq;
    uint32      lastredofileindex;
    uint32      lastredoPosBegin;

    FileDataHead():count(0),redofromFileIndex(0),redofromFilePos(0),redotoFileIndex(0),
            redotoFilePos(0),lastredofileindex(0),lastredoPosBegin(0){}

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileDataHead& head);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileDataHead& head);

    static uint32_t getMinSize();
    static uint32_t getMaxSize();
};
struct FileDataItem
{
    DBRedoID redoID;
    DBSeqID seq;
    std::string key;
    std::string value;

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileDataItem& item);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileDataItem& item);

    static uint32_t getMinSize();
    static uint32_t getMaxSize();
};
struct kdbFileData
{
    FileDataHead head;
    // <key, value>
    std::unordered_map<std::string, FileDataItem> mapData;
};

// ------------- redo文件 [redo00001.dat] -------------------
// redofile存储：[FileRedoItem][FileRedoItem]...[FileRedoItem]
struct FileRedoItemBody
{
    DBRedoID redoid;
    DBSeqID seq;
    DBSeqID seqPrevious;
    DBTransactionStatus status;
    ByteBuffer32 bfExtra; // 客户定制存储信息
    uint64_t timems;
    std::string key;
    std::string value;
    // filebegin + fileBeginPos[0, ...)
    uint32_t fileBeginPos;

    FileRedoItemBody():status(DBTransactionStatus::NONE), timems(0), key(""), value(""), fileBeginPos(0)
    {
    }
    void clear() {
        redoid = 0;
        seq = 0;
        seqPrevious = 0;
        status = DBTransactionStatus::NONE;
        bfExtra.clear();
        timems = 0;
        key.clear();
        value.clear();
        fileBeginPos = 0;
    }

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoItemBody& item);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoItemBody& item);
};

struct FileRedoItem
{
    uint32_t bodysize;

    FileRedoItemBody body;

    FileRedoItem():bodysize(0)
    {
    }
    void clear() {
        bodysize = 0;
        body.clear();
    }

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoItem& item);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoItem& item);
};

struct FileRedoCache
{
    uint32      fileindex;
    uint32      posWriteBegin;
    uint32      sizeWrite;
    // redolog sha: key value seq status(uint8)
    string      shaRedo;

    FileRedoCache():fileindex(0),posWriteBegin(0),sizeWrite(0){}

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoCache& swap);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoCache& swap);
};


// ------------- redosnap.dat -------------------
// 存储：[FileRedoSnapHead][TransactionInfo][TransactionInfo]...[TransactionInfo]
// 管理结构：FileRedoSnap
struct FileRedoSnapHead
{
    // 该快照处理的最大redo
    DBRedoID    maxredo; // 仅保存，未使用
    uint32      maxredofileindex; // 仅保存，未使用
    uint32      maxredoposBegin; // 仅保存，未使用

    DBSeqID     maxseq;

    // 仅写磁盘前更新
    uint32      countUnCompletedTransaction;

    DBRedoID    lastredo;
    DBSeqID     lastseq;
    uint32      lastredofileindex;
    uint32      lastredoPosBegin;

    DBSeqID     nextseq;
    DBRedoID    nextredo;

    // 当前所有data unordered_map<key,value>的sha
    // sha: key value seq
    string      shaData;

    FileRedoSnapHead():maxredofileindex(0),maxredoposBegin(0),countUnCompletedTransaction(0),
            lastredofileindex(0),lastredoPosBegin(0),nextseq(1),nextredo(1)
    {
    }

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoSnapHead& head);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoSnapHead& head);
};
struct FileRedoSnap
{
    FileRedoSnapHead head;
    std::unordered_map<DBSeqID, TransactionInfo> mapUnCompletedTransaction;

    friend ByteBuffer32& operator<<(ByteBuffer32& buf, const FileRedoSnap& redosnap);
    friend ByteBuffer32& operator>>(ByteBuffer32& buf, FileRedoSnap& redosnap);
};


#endif /* KDB_DB_KDBSTOREFILEBACKEND_H_ */
