/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_CLUSTER_KDBRPCPROTOCOL_H_

#define KDB_CLUSTER_KDBRPCPROTOCOL_H_

#include "kdbRpc.h"
#include <kdbIStore.h>
#include <kdbValue.h>
#include <kdbClusterImplDefine.h>


//认证集群ID
//    自动
//心跳维持
//    自动
/**
 * 1.0 获取对端节点状态
 *      --避免出现双主
 */
struct kdbRpcNodeInfo
{
    kdbRpcNodeInfo(){}
    kdbValueWith<bool, false>   isSetMaster;
    kdbValueWith<bool, false>   isDeployMaster;
    kdbValueWith<bool, false>   isJoined;
    kdbValueWith<bool, false>   isKeepSyncing;
    kdbEndpoint endpoint;
    string      nodeid;
    string      clusterid;
    kdbValueWith<emNodeDataState, emNodeDataState::init>    state;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcNodeInfo& node)
    {
        bf << node.isSetMaster << node.isDeployMaster << node.isJoined << node.isKeepSyncing << node.endpoint << node.nodeid << node.clusterid << node.state;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcNodeInfo& node)
    {
        bf >> node.isSetMaster >> node.isDeployMaster >> node.isJoined >> node.isKeepSyncing >> node.endpoint >> node.nodeid >> node.clusterid >> node.state;
        return bf;
    }
};
struct kdbRpcAuthNodeReq : kdbRpcRequestHead, kdbRpcNodeInfo
{
    kdbRpcAuthNodeReq():kdbRpcRequestHead(0x0100){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcAuthNodeReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << static_cast<const kdbRpcNodeInfo&>(req);
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcAuthNodeReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> static_cast<kdbRpcNodeInfo&>(req);
        return bf;
    }
};
struct kdbRpcAuthNodeRes : kdbRpcNodeInfo
{
    kdbValueWith<bool, true>    succ;
    string                      error; // set if succ==false
    bool                        needStop;
    kdbRpcAuthNodeRes():needStop(false){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcAuthNodeRes& res)
    {
        bf << static_cast<const kdbRpcNodeInfo&>(res);
        bf << res.succ << res.error << res.needStop;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcAuthNodeRes& res)
    {
        bf >> static_cast<kdbRpcNodeInfo&>(res);
        bf >> res.succ >> res.error >> res.needStop;
        return bf;
    }
};
/**
 * 1.1 加入集群
 *  反馈：是否同意（只有数据一致才可同意）
 *      如果主节点数据较旧，返回等待
 *      则等待另一个节点主动发起
 *      两个应该协调所有preparedseq均完成
 */
struct kdbRpcJoinClusterReq : kdbRpcRequestHead
{
    kdbRpcJoinClusterReq():kdbRpcRequestHead(0x0101),isSetMaster(false){}

    DBSeqID maxseq;
    bool    isSetMaster;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcJoinClusterReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.maxseq << req.isSetMaster;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcJoinClusterReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.maxseq >> req.isSetMaster;
        return bf;
    }
};
struct kdbRpcJoinClusterRes
{
    bool    isAgree;
    bool    isSetMaster;
    string  error; // set if isAgree==false

    kdbRpcJoinClusterRes():isAgree(false),isSetMaster(false){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcJoinClusterRes& res)
    {
        bf << res.isAgree << res.isSetMaster << res.error;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcJoinClusterRes& res)
    {
        bf >> res.isAgree >> res.isSetMaster >> res.error;
        return bf;
    }
};
/**
 * 1.2 升级为主
 *      反馈：是否同意
 *    处理：只要不是双主，并且对端曾经正式加入过集群，就可以同意
 */
struct kdbRpcChangeToMasterReq : kdbRpcRequestHead
{
    kdbRpcChangeToMasterReq():kdbRpcRequestHead(0x0102){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcChangeToMasterReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcChangeToMasterReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        return bf;
    }
};
struct kdbRpcChangeToMasterRes
{
    bool    isAgree;
    emNodeDataState state;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcChangeToMasterRes& res)
    {
        bf << res.isAgree << res.state;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcChangeToMasterRes& res)
    {
        bf >> res.isAgree >> res.state;
        return bf;
    }
};
/**
 * 1.3 同步节点master状态
 *      不需要反馈
 */
struct kdbRpcNoticeSetMasterChangedReq : kdbRpcRequestHead
{
    kdbRpcNoticeSetMasterChangedReq():kdbRpcRequestHead(0x0103),isSetMaster(false){}
    bool                isSetMaster;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcNoticeSetMasterChangedReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.isSetMaster;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcNoticeSetMasterChangedReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.isSetMaster;
        return bf;
    }
};
struct kdbRpcNoticeSetMasterChangedRes
{
    kdbRpcNoticeSetMasterChangedRes():succ(false){}
    bool    succ;
    string  errorResult; // set if succ==false
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcNoticeSetMasterChangedRes& res)
    {
        bf << res.succ << res.errorResult;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcNoticeSetMasterChangedRes& res)
    {
        bf >> res.succ >> res.errorResult;
        return bf;
    }
};

/**
 * 2.1 获取所有数据（部署从节点加入集群前）
 *
 */
struct kdbRpcGetAllDataReq : kdbRpcRequestHead
{
    kdbRpcGetAllDataReq():kdbRpcRequestHead(0x0201),redoFileIndexMark(0){}

    // 已同步 redo 文件下标（与 sinceRedoid 同时使用，按文件分页）
    uint32  redoFileIndexMark;
    /** 已同步 redoid 水位（0=从头）；与 redoFileIndexMark 同时生效 */
    DBRedoID sinceRedoid;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcGetAllDataReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.redoFileIndexMark << req.sinceRedoid;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcGetAllDataReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.redoFileIndexMark >> req.sinceRedoid;
        return bf;
    }
};
struct kdbRpcGetAllDataRes
{
    kdbRpcGetAllDataRes():isComplete(false),redoFileIndexMark(0){}
    bool    isComplete; // 是否已获取到所有数据
    // 读取到的最新的redofile，每次更新整个redofile
    uint32  redoFileIndexMark;
    /** 库内全局最大 redoid：客户端用作「是否还需追平」的目标 */
    DBRedoID maxRedoid;
    /** 本批实际返回的最大 redoid：客户端据此推进已同步水位 sinceRedoid */
    DBRedoID batchMaxRedoid;
    std::vector<TransactionInfo>    vecTransaction;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcGetAllDataRes& res)
    {
        bf << res.isComplete << res.redoFileIndexMark << res.maxRedoid << res.batchMaxRedoid << res.vecTransaction;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcGetAllDataRes& res)
    {
        bf >> res.isComplete >> res.redoFileIndexMark >> res.maxRedoid >> res.batchMaxRedoid >> res.vecTransaction;
        return bf;
    }
};
/**
 * 2.2 处理Prepared事务
 *  node1 req-> node2
 *      node2 req-> node1
 *          node1 res-> node2
 *      node2 res-> node1
 *      这样两个一起完成，避免一个完成后集群状态扭转失败
 */
struct kdbRpcHandleTransactionInfo
{
    string  key;
    DBSeqID seq;
    kdbRpcHandleTransactionInfo(){}
    kdbRpcHandleTransactionInfo(const string& k, const DBSeqID& id):key(k),seq(id){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcHandleTransactionInfo& info)
    {
        bf << info.key << info.seq;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcHandleTransactionInfo& info)
    {
        bf >> info.key >> info.seq;
        return bf;
    }
};
struct kdbRpcHandlePreparedTransactionReq : kdbRpcRequestHead
{
    kdbRpcHandlePreparedTransactionReq():kdbRpcRequestHead(0x0202){}
    std::unordered_map<DBSeqID, string>         mapPreparedSeqKey;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcHandlePreparedTransactionReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.mapPreparedSeqKey;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcHandlePreparedTransactionReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.mapPreparedSeqKey;
        return bf;
    }
};
struct kdbRpcHandlePreparedTransactionRes
{
    // prepared阶段的事务
    // 仅返回与请求seq & key相同的内容，自己额外多出的不反馈
    std::unordered_map<DBSeqID, string>     mapPreparedSeqKey;
    std::unordered_map<string, DBSeqID>     mapKeySeq; // 当前的<key, seq>，注意seq为0代表无key

    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcHandlePreparedTransactionRes& res)
    {
        bf << res.mapPreparedSeqKey << res.mapKeySeq;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcHandlePreparedTransactionRes& res)
    {
        bf >> res.mapPreparedSeqKey >> res.mapKeySeq;
        return bf;
    }
};
/**
 * 2.3 同步事务
 */
struct kdbRpcSyncTransactionReq : kdbRpcRequestHead
{
    kdbRpcSyncTransactionReq():kdbRpcRequestHead(0x0203){}
    std::vector<TransactionInfo>    vecTransaction;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcSyncTransactionReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.vecTransaction;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcSyncTransactionReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.vecTransaction;
        return bf;
    }
};
struct kdbRpcSyncTransactionRes
{
    // 如果为空，则代表所有seq均完成，
    // 如果有事务异常，在 vecFailedSeq 列出异常的事务
    std::vector<DBSeqID>    vecFailedSeq;
    bool                    hasError;
    kdbRpcSyncTransactionRes():hasError(false){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcSyncTransactionRes& res)
    {
        bf << res.vecFailedSeq << res.hasError;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcSyncTransactionRes& res)
    {
        bf >> res.vecFailedSeq >> res.hasError;
        return bf;
    }
};
/**
 * 2.4 Commit事务
 * (虽然也可使用kdbRpcSyncTransactionReq，但为了高效，所以使用单独协议)
 */
struct kdbRpcCompleteTransactionReq : kdbRpcRequestHead
{
    kdbRpcCompleteTransactionReq():kdbRpcRequestHead(0x0204){}
    std::vector<DBSeqID>    vecCommit;
    std::vector<DBSeqID>    vecRollback;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcCompleteTransactionReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.vecCommit << req.vecRollback;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcCompleteTransactionReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.vecCommit >> req.vecRollback;
        return bf;
    }
};
struct kdbRpcCompleteTransactionRes
{
    // 如果为空，则代表所有seq均完成，
    // 如果有事务异常，在 vecFailedSeq 列出异常的事务
    std::vector<DBSeqID>    vecFailedSeq;
    bool                    hasError;
    kdbRpcCompleteTransactionRes():hasError(false){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcCompleteTransactionRes& res)
    {
        bf << res.vecFailedSeq << res.hasError;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcCompleteTransactionRes& res)
    {
        bf >> res.vecFailedSeq >> res.hasError;
        return bf;
    }
};

/**
 * 2.5 更新状态
 */
struct kdbRpcSyncStateReq : kdbRpcRequestHead
{
    kdbRpcSyncStateReq():kdbRpcRequestHead(0x0205){}
    kdbValueWith<emNodeDataState, emNodeDataState::init>    datastate;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcSyncStateReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.datastate;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcSyncStateReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.datastate;
        return bf;
    }
};

////////// 3.x hatool ///////////////////////////

/**
 * 3.1 设置主备
 */
struct kdbRpcToolSetMasterReq : kdbRpcRequestHead
{
    kdbRpcToolSetMasterReq():kdbRpcRequestHead(0x0301){}

    kdbValueWith<bool, false>   isSetMaster;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolSetMasterReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.isSetMaster;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolSetMasterReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.isSetMaster;
        return bf;
    }
};
struct kdbRpcToolSetMasterRes
{
    kdbValueWith<bool, false>   isSetSucc;
    string                      errorResult;
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolSetMasterRes& res)
    {
        bf << res.isSetSucc << res.errorResult;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolSetMasterRes& res)
    {
        bf >> res.isSetSucc >> res.errorResult;
        return bf;
    }
};
/**
 * 3.2 查询集群节点状态
 */
struct kdbRpcToolShowNodeInfo
{
    string  nodeid;
    string  ip;
    uint16  port;
    bool    isOnline;
    bool    isDeployMaster;
    bool    isSetMaster;
    string  state;
    string  kdbPath;
    string  rwstate;

    kdbRpcToolShowNodeInfo():port(0),isOnline(false),isDeployMaster(false),isSetMaster(false){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolShowNodeInfo& node)
    {
        bf << node.nodeid << node.ip << node.port << node.isOnline << node.isDeployMaster << node.isSetMaster << node.state << node.kdbPath;
        bf << node.rwstate;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolShowNodeInfo& node)
    {
        bf >> node.nodeid >> node.ip >> node.port >> node.isOnline >> node.isDeployMaster >> node.isSetMaster >> node.state >> node.kdbPath;
        bf >> node.rwstate;
        return bf;
    }
};
struct kdbRpcToolGetClusterStatusReq : kdbRpcRequestHead
{
    kdbRpcToolGetClusterStatusReq():kdbRpcRequestHead(0x0302){}
    string  nodeid; // 自己节点ID

    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolGetClusterStatusReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.nodeid;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolGetClusterStatusReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.nodeid;
        return bf;
    }
};
struct kdbRpcToolGetClusterStatusRes
{
    // 第一个是自己的节点
    std::vector<kdbRpcToolShowNodeInfo>    vecNodes;
    string  clusterid;

    string  errorResult; // 如果有错误，会设置这个；否则无错误

    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolGetClusterStatusRes& res)
    {
        bf << res.vecNodes << res.clusterid << res.errorResult;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolGetClusterStatusRes& res)
    {
        bf >> res.vecNodes >> res.clusterid >> res.errorResult;
        return bf;
    }
};

/**
 * 3.3 删除节点
 */
struct kdbRpcToolDelNodeReq : kdbRpcRequestHead
{
    kdbRpcToolDelNodeReq():kdbRpcRequestHead(0x0303){}
    string nodeid;

    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolDelNodeReq& req)
    {
        bf << static_cast<const kdbRpcRequestHead&>(req);
        bf << req.nodeid;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolDelNodeReq& req)
    {
        bf >> static_cast<kdbRpcRequestHead&>(req);
        bf >> req.nodeid;
        return bf;
    }
};
struct kdbRpcToolDelNodeRes
{
    bool    succ;
    string  errorResult; // !empty() if !succ

    kdbRpcToolDelNodeRes():succ(false){}
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcToolDelNodeRes& res)
    {
        bf << res.succ << res.errorResult;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcToolDelNodeRes& res)
    {
        bf >> res.succ >> res.errorResult;
        return bf;
    }
};

#endif /* KDB_CLUSTER_KDBRPCPROTOCOL_H_ */
