/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_CLUSTER_KDBCLUSTERIMPL_H_

#define KDB_CLUSTER_KDBCLUSTERIMPL_H_

#include <blog.h>
#include <kdbEnableSharedFromThis.h>
#include <kdbLock.h>
#include <kdbServer.h>
#include <kdbClient.h>
#include <kdbRpc.h>
#include <kdbRpcProtocol.h>
#include <kdbStore.h>
#include "kdbClusterImplDefine.h"
#include <kdbValue.h>
#include <kdbCluster.h>


class kdbClusterImpl : public kdbCluster, public kdbRpcNotice
{
    kdbClusterImpl();
public:
    ~kdbClusterImpl() override;
    static kdbClusterImpl* getinstance();

    // init -> registerNotice(可选) -> run -> stop
    // @param   path        the directory path of the kdb db
    // @param   configPath  the path of the config file
    bool init(const string& configPath) override;
    bool registerNotice(std::weak_ptr<kdbClusterNotice> notice) override;
    bool run() override;
    bool stop() override;

    // 是否可以写
    bool isCanWrite() const override;
    // 是否可以读
    bool isCanRead() const override;

    // 插入/修改数据
    kdbReturnBool set(const string& k, const string& v) override;
    // 插入/修改数据，并判断值匹配（如果值不匹配，则修改失败）
    // @param   compare_v   比较的值，可以为空，匹配空值或不存在的值
    // @return  hasError(): can not write
    //          false: not set
    kdbReturnBool setIf(const string& k, const string& v, const string& compare_v) override;

    // 修改数据，如k不存在，则失败
    kdbReturnBool update(const string& k, const string& v) override;
    // 修改数据，并判断值匹配（如果值不匹配，则修改失败）
    // @param   compare_v   比较的值，可以为空，匹配空值或不存在的值
    kdbReturnBool updateIf(const string& k, const string& v, const string& compare_v) override;

    // 插入数据，如k存在，则失败
    kdbReturnBool insert(const string& k, const string& v) override;

    // 判断数据是否存在
    // @return  1:exist
    //          0:not exist
    //          <0:error
    kdbReturnBool ifexist(const string& k) override;
    // 获取数据
    // @param   v    返回的数据，如果k不存在，则v为空
    bool get(const string& k, string& v) override;
    bool getallKeys(std::vector<std::string>& keys) const override;
    bool findKeys(const std::string& key, bool isContainChild, std::vector<std::string>& keys) const override;

private: // 继承
    //////////////////// kdbRpcNotice /////////////
    virtual void onClientConnect(uint64 sid, const kdbEndpoint& endpoint) override;
    virtual void onServerConnect(uint64 sid, const kdbEndpoint& endpoint) override;
    virtual void onServerDisconnect(uint64 sid, const kdbEndpoint& endpoint) override;
    virtual void onClientDisconnect(uint64 sid, const kdbEndpoint& endpoint) override;

private:
    struct NodeInfo
    {
        string      nodeid;
        kdbEndpoint endpoint;
        std::atomic<bool>       isSetMaster;
        bool        isOnline;
        bool        isDeployMaster;
        std::atomic<emNodeDataState> state;
        NodeInfo();
        void clear();
    };
    struct StoreExtraInfo
    {
        StoreExtraInfo():version(0x01){}
        uint8   version;
        string  nodeid;
        friend ByteBuffer32& operator<<(ByteBuffer32& bf, const StoreExtraInfo& info) {
            bf << info.version << info.nodeid;
            return bf;
        }
        friend ByteBuffer32& operator>>(ByteBuffer32& bf, StoreExtraInfo& info) {
            bf >> info.version >> info.nodeid;
            return bf;
        }
    };

    class GlobalWriteContext
    {
    private:
    	std::atomic<uint32>	_count;
    public:
    	GlobalWriteContext():_count(0){}
    	void onStart();
    	void onEnd();
    	uint32 GetCount() const;
    };
    class WriteContextImpl {
    	GlobalWriteContext& _ctx;
    public:
    	WriteContextImpl(GlobalWriteContext& ctx):_ctx(ctx){ _ctx.onStart(); }
    	~WriteContextImpl(){ _ctx.onEnd(); }
    };
    class WriteContext {
    	std::shared_ptr<WriteContextImpl> _ptr;
    public:
    	WriteContext(){}
    	WriteContext(GlobalWriteContext& ctx):_ptr(std::make_shared<WriteContextImpl>(ctx)){}
    	~WriteContext(){}
    	operator bool() const { return (_ptr != nullptr); }
    };

private: // 业务类函数
    bool initConfig();
    bool initClusterFileCache();
    bool readClusterData();
    bool saveClusterData();
    string getClusterDataFilePath() const;
    string getClusterDataSwapFilePath() const;

    uint64 noticeLoopState();
    void waitLoopStateConsumer(uint64 idnotice);
    void loopState();
    void loopCheck();
    void loopSaveData();

    WriteContext acquireWriteGate();

    void setRpcProtocolNodeInfo(kdbRpcNodeInfo& req, const NodeInfo& node);

    /// new node: conect -> auth -> sync all -> joined -> merge prepared -> synced
    /// joined node: connect -> auth -> merge prepared
    // @return  true:changed false:no change
    bool doNodeDataState();
    void changeState(emNodeDataState newstate, bool persistCluster = true);
    bool changeStateNode2(emNodeDataState newstate);
    void doNodeDataStateInit();
    void doNodeDataStateJoining();
    void doNodeDataStateJoined();
    void doNodeDataStateSynced();
    void doNodeDataStateDonor();
    void onNode2Offline();

    void terminateProcess(const string& what);
    void noticeStateChange(emNodeDataState from, emNodeDataState to);
    kdbClusterState getNoticeState(emNodeDataState state);

private: // 业务类2
    bool requestAuth();
    bool authNode(uint64 sid, kdbRpcNodeInfo& info, string& error, bool& needStop);
    // @return  0: 成功
    //          1: 网络错误
    //          2: 数据不匹配 / 对端不同意 join（需停机处理）
    int requestSyncAll();
    // @return  see:requestSyncAll
    int requestSyncPrepared();
    int requestJoinClusterRpc();
    kdbReturnBool doAfterPrepared(TransactionInfo& info);
    bool requestPrepared(TransactionInfo& info);
    bool requestRollback(DBSeqID seq);
    bool requestCommit(DBSeqID seq);
    bool checkAuth(kdbIRpcRequestCallback* pcb);
    bool checkTransactionState();

    bool onRequestRpcAuthNode(kdbIRpcRequestCallback* pcb, kdbRpcAuthNodeReq& req);
    bool onRequestNoticeSetMasterChanged(kdbIRpcRequestCallback* pcb, kdbRpcNoticeSetMasterChangedReq& req);
    bool onRequestGetAllData(kdbIRpcRequestCallback* pcb, kdbRpcGetAllDataReq& req);
    bool onRequestJoinCluster(kdbIRpcRequestCallback* pcb, kdbRpcJoinClusterReq& req);
    bool onRequestChangeToMaster(kdbIRpcRequestCallback* pcb, kdbRpcChangeToMasterReq& req);
    bool onRequestSyncState(kdbIRpcRequestCallback* pcb, kdbRpcSyncStateReq& req);
    bool onRequestSyncTransaction(kdbIRpcRequestCallback* pcb, kdbRpcSyncTransactionReq& req);
    bool onRequestCompleteTransaction(kdbIRpcRequestCallback* pcb, kdbRpcCompleteTransactionReq& req);
    bool onRequestHandlePreparedTransaction(kdbIRpcRequestCallback* pcb, kdbRpcHandlePreparedTransactionReq& req);

    bool onRequestToolGetClusterStatus(kdbIRpcRequestCallback* pcb, kdbRpcToolGetClusterStatusReq& req);
    bool onRequestToolSetState(kdbIRpcRequestCallback* pcb, kdbRpcToolSetMasterReq& req);
    bool onRequestToolDelNode(kdbIRpcRequestCallback* pcb, kdbRpcToolDelNodeReq& req);

    void changeToSlaver();

private: // 业务类3
    /// 部署主已配置备节点地址，但备尚未认证上线（offline bootstrap）
    bool isDeployMasterOfflineBootstrap() const;
    bool isClientAuthed() const;
    /// 备节点 join 完成：对端 synced 及以上，可逐笔双机复制
    bool isNode2JoinComplete() const;
    template <typename TReq, typename TRes>
    bool requestClient(TReq& req, TRes& res) {
        kdbAutoLock lock(_lock);
        if (!isClientAuthed())
            return false;
        const uint64 sidClient = _sidClient;
        lock.unlock();
        if (_rpc->request(req, res, sidClient))
            return true;
        _rpc->closeSession(sidClient);
        return false;
    }
    template <typename T>
    bool sendClient(T& req) {
        kdbAutoLock lock(_lock);
        if (!isClientAuthed())
            return false;
        auto sidClient = _sidClient;
        lock.unlock();
        if (_rpc->send(req, sidClient))
            return true;
        _rpc->closeSession(sidClient);
        return false;
    }

private: // 工具类函数
    const char* stateToString(emNodeDataState state) const;
    // @return  unknown:false
    emNodeDataState toState(const char* state) const;
    emNodeDataState intToDatastate(uint8 state) const;

    ByteBuffer32 getStoreExtraInfo();
    string rwstateToString(const NodeInfo& node) const;

    string getHaStatePath() const;

private:
    mutable blog*       _log;

    mutable std::recursive_mutex    _lock;
    bool        _isStop;
    std::weak_ptr<kdbClusterNotice> _notice;

    std::thread _threadLoopState;
    std::shared_ptr<kdbEventModel>   _eventLoopState;
    std::shared_ptr<kdbEventModel>	_eventStateConsumerWait;
    std::atomic<uint64>				_idStateConsumerWait;

    std::thread _threadLoopCheck;
    std::thread _threadLoopSaveData;

    string      _configPath;

    std::shared_ptr<kdbRpc> _rpc;
    kdbStore     _db;

    // cluster.dat 内容
    NodeInfo    _node1; // 当前节点
    NodeInfo    _node2; // 另外节点
    string      _clusterid;
    std::atomic<bool>       _isClusterDataChanged;

    // <sid>
    std::unordered_set<uint64>  _setAuthedSession;
    uint64                      _sidClient;
    uint64                      _lastDonorSid;
    // <sid, connect time>
    std::unordered_map<uint64, uint32>  _mapServerSidNotAuthed;

    GlobalWriteContext	_ctx;
};

#endif /* KDB_CLUSTER_KDBCLUSTERIMPL_H_ */
