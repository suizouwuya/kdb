/******************************************************************************
 * Copyright (c) 2026 kdb. All rights reserved.
 *
 * For learning and communication only.
 ******************************************************************************/
#include <blogger.h>
#include "kdbClusterConfig.h"
#include <kdbNetworkConfig.h>
#include <kdbSslCert.h>
#include <boost/filesystem.hpp>
#include <kdbConfigUtil.h>
#include <BufferFormat.h>
#include <kdbFileUtil.h>
#include <defer.h>
#include <kdbTime.h>
#include "kdbRpcProtocol.h"
#include <kdbFormat.h>
#include <kdbProcess.h>
#include <kdbDebug.h>
#include "kdbClusterImpl.h"

#include <thread>
#include <chrono>

namespace fs = boost::filesystem;

///////////////////////////////
#define _KEY_CONFIG_CLUSTER_CLUSTERID   "cluster.clusterid"
#define _KEY_CONFIG_CLUSTER_NODEID      "cluster.nodeid"
#define _KEY_CONFIG_CLUSTER_ISDEPLOYMASTER  "cluster.is_deploy_master"
#define _KEY_CONFIG_CLUSTER_MASTERIP    "cluster.masterip"
#define _KEY_CONFIG_CLUSTER_MASTERPORT  "cluster.masterport"
#define _KEY_CONFIG_CLUSTER_SLAVEIP     "cluster.slaveip"
#define _KEY_CONFIG_CLUSTER_SLAVEPORT   "cluster.slaveport"

#define _KEY_CONFIG_KDB_DBPATH          "kdb.dbpath"
#define _KEY_CONFIG_KDB_CERTDIR         "kdb.certdir"

#define _KEY_CONFIG_NETWORK_CONNECT_INTERVAL    "network.connect_interval"
#define _KEY_CONFIG_NETWORK_TIMEOUT             "network.timeout"

#define _HASTATE_CONFIG_NAME    "hastate.config"

///////////////////////////////

KDB_CDLLEXPORT kdbCluster* getKdbClusterInstance()
{
    return kdbClusterImpl::getinstance();
}
///////////////////////////////

kdbClusterImpl::kdbClusterImpl()
{
    _log = blogger::getinstance();
    _isStop = false;
    _sidClient = 0;
    _lastDonorSid = 0;
    _idStateConsumerWait = 0;
}

kdbClusterImpl::~kdbClusterImpl()
{
    {
        kdbAutoLock lock(_lock);
        if (!_isStop)
        {
            lock.unlock();
            stop();
        }
    }
}

bool kdbClusterImpl::init(const string &configPath)
{
    try
    {
        kdbAutoLock lock(_lock);
        _configPath = kdbFileUtil::toAbsolutePath(configPath);

        if (!initConfig())
        {
            blogError(_log, "init config failed");
            return false;
        }
        if (!initClusterFileCache())
        {
            blogError(_log, "init cluster file cache failed");
            return false;
        }

        auto& cfg = kdbClusterConfig::getinstance();
        if (!_db.open(cfg.dbpath, true))
        {
            blogError(_log, "open kdb db failed,path=%s", cfg.dbpath.c_str());
            return false;
        }
        if (!kdbEpollServer::getinstance().init())
        {
            blogError(_log, "init epoll failed");
            return false;
        }

        _rpc = kdbRpc::createRpc();
        if (!_rpc)
        {
            blogError(_log, "create rpc failed");
            return false;
        }
        if (!_rpc->init(cfg.clusterid, cfg.nodeid, cfg.bindEndpoint, cfg.connectEndpoint))
            return false;
        if (!_rpc->registeRpcNotice(kdbRpcNotice::shared_from_this()))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestRpcAuthNode, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestNoticeSetMasterChanged, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestGetAllData, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestJoinCluster, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestChangeToMaster, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestSyncState, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestSyncTransaction, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestCompleteTransaction, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestHandlePreparedTransaction, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestToolGetClusterStatus, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestToolSetState, this))
            return false;
        if (!_rpc->registeRequest(&kdbClusterImpl::onRequestToolDelNode, this))
            return false;

        if (!_node2.endpoint.empty() && !_rpc->hasSetClient())
        {
            if (!_rpc->setClient(_node2.endpoint))
                return false;
        }
        _eventLoopState = kdbEventPoll::getInstance()->acquireEventModel();
        if (!_eventLoopState)
            return false;
        _eventStateConsumerWait = kdbEventPoll::getInstance()->acquireEventModel();
        if (!_eventStateConsumerWait)
            return false;

        if (_node1.state > emNodeDataState::joined)
            changeState(emNodeDataState::joined);
        // 刚启动后先流转一次，如果是单节点先把事务处理完成，免得由于其他节点的影响导致commit未能正确提交
        doNodeDataState();
    } catch (std::exception& e)
    {
        blogError(_log, "catch exception,error=%s", e.what());
        return false;
    }

    return true;
}

bool kdbClusterImpl::registerNotice(std::weak_ptr<kdbClusterNotice> notice)
{
    kdbAutoLock lock(_lock);
    if (_notice.lock())
    {
        blogError(_log, "already register notice");
        return false;
    }
    _notice = notice;
    return true;
}

bool kdbClusterImpl::run()
{
    kdbAutoLock lock(_lock);
    if (!kdbEpollServer::getinstance().run())
    {
        blogError(_log, "epoll server run failed");
        return false;
    }

    if (!_rpc)
    {
        blogError(_log, "rpc not init");
        return false;
    }
    if (!_rpc->run())
        return false;

    _threadLoopState = std::thread(&kdbClusterImpl::loopState, this);
    _threadLoopCheck = std::thread(&kdbClusterImpl::loopCheck, this);
    _threadLoopSaveData = std::thread(&kdbClusterImpl::loopSaveData, this);

    return true;
}

bool kdbClusterImpl::stop()
{
    {
        kdbAutoLock lock(_lock);
        if (_isStop)
        {
            blogWarn(_log, "already stopped");
            return false;
        }

        _isStop = true;
    }

    {
        if (_eventLoopState)
            _eventLoopState->notice();
        if (_eventStateConsumerWait)
        	_eventStateConsumerWait->notice();

        kdbEpollServer::getinstance().stop();
        if (_rpc)
            _rpc->stop();

        if (!_db.close())
        {
            blogError(_log, "db close failed");
        }
    }

    if (_threadLoopState.joinable())
        _threadLoopState.join();
    if (_threadLoopCheck.joinable())
        _threadLoopCheck.join();
    if (_threadLoopSaveData.joinable())
        _threadLoopSaveData.join();

    kdbEventPoll::getInstance()->stopAllEvent();
    return true;
}

bool kdbClusterImpl::isCanWrite() const
{
    if (_isStop)
        return false;
    if (!_node1.isSetMaster)
        return false;
    return (_node1.state == emNodeDataState::donor);
}

bool kdbClusterImpl::isCanRead() const
{
    if (!_node1.isSetMaster)
        return false;
    return (_node1.state >= emNodeDataState::joined);
}

kdbReturnBool kdbClusterImpl::set(const string &k, const string &v)
{
    blogDebug(_log, "begin set,k=%s", k.c_str());
//    kdbAutoLock lock(_lock);
    auto gate = acquireWriteGate();
    if (!gate)
    {
        blogWarn(_log, "cannot write now,state=%s", stateToString(_node1.state));
        return kdbError("cannot write now");
    }
    blogTrace(_log, "---jia-- state=%s", stateToString(_node1.state));

    TransactionInfo info;
    if (!_db.prepareSet(k, v, getStoreExtraInfo(), info))
        return false;

    return doAfterPrepared(info);
}

kdbReturnBool kdbClusterImpl::setIf(const string &k,
                       const string &v,
                       const string &compare_v)
{
    blogDebug(_log, "begin setIf,k=%s", k.c_str());
//    kdbAutoLock lock(_lock);
    auto gate = acquireWriteGate();
    if (!gate)
    {
        blogWarn(_log, "cannot write now,state=%s", stateToString(_node1.state));
        return kdbError("cannot write now");
    }

    TransactionInfo info;
    if (!_db.prepareSetIf(k, v, compare_v, getStoreExtraInfo(), info))
        return false;

    return doAfterPrepared(info);
}

kdbReturnBool kdbClusterImpl::update(const string &k, const string &v)
{
    blogDebug(_log, "begin update,k=%s", k.c_str());
//    kdbAutoLock lock(_lock);
    auto gate = acquireWriteGate();
    if (!gate)
    {
        blogWarn(_log, "cannot write now,state=%s", stateToString(_node1.state));
        return kdbError("cannot write now");
    }

    TransactionInfo info;
    if (!_db.prepareUpdate(k, v, getStoreExtraInfo(), info))
        return false;

    return doAfterPrepared(info);

}

kdbReturnBool kdbClusterImpl::updateIf(const string &k,
                          const string &v,
                          const string &compare_v)
{
    blogDebug(_log, "begin updateIf,k=%s", k.c_str());
//    kdbAutoLock lock(_lock);
    auto gate = acquireWriteGate();
    if (!gate)
    {
        blogWarn(_log, "cannot write now,state=%s", stateToString(_node1.state));
        return kdbError("cannot write now");
    }

    TransactionInfo info;
    if (!_db.prepareUpdateIf(k, v, compare_v, getStoreExtraInfo(), info))
        return false;

    return doAfterPrepared(info);
}

kdbReturnBool kdbClusterImpl::insert(const string &k, const string &v)
{
    blogDebug(_log, "begin insert,k=%s", k.c_str());
//    kdbAutoLock lock(_lock);
    auto gate = acquireWriteGate();
    if (!gate)
    {
        blogWarn(_log, "cannot write now,state=%s", stateToString(_node1.state));
        return kdbError("cannot write now");
    }

    TransactionInfo info;
    if (!_db.prepareInsert(k, v, getStoreExtraInfo(), info))
        return false;

    return doAfterPrepared(info);
}

kdbReturnBool kdbClusterImpl::ifexist(const string &k)
{
//    kdbAutoLock lock(_lock);
    if (!isCanRead())
        return kdbError("cannot read");

    return _db.exist(k);
}

bool kdbClusterImpl::get(const string &k, string &v)
{
    if (!isCanRead())
        return false;

    v.clear();
//    kdbAutoLock lock(_lock);
    if (!_db.exist(k))
        return false;
    return _db.get(k, v);
}

bool kdbClusterImpl::getallKeys(std::vector<std::string> &keys) const
{
//    kdbAutoLock lock(_lock);
    if (!isCanRead())
        return false;
    return _db.getallKeys(keys);
}

bool kdbClusterImpl::findKeys(const std::string &key,
                          bool isContainChild,
                          std::vector<std::string> &keys) const
{
//    kdbAutoLock lock(_lock);
    if (!isCanRead())
        return false;
    return _db.findKeys(key, isContainChild, keys);
}


void kdbClusterImpl::GlobalWriteContext::onStart()
{
	_count++;
}
void kdbClusterImpl::GlobalWriteContext::onEnd()
{
	_count--;
}
uint32 kdbClusterImpl::GlobalWriteContext::GetCount() const
{
	return _count;
}

/**
 *
[cluster]
clusterid=
nodeid=
is_deploy_master=1

[network]
connect_interval=3
timeout=10

[kdb]
dbpath=
certdir=
 */
bool kdbClusterImpl::initConfig()
{
    blogDebug(_log, "begin read config, from: %s", _configPath.c_str());
    kdbConfigUtil ini;
    if (!ini.init(_configPath))
        return false;
    {
        auto& cfg = kdbClusterConfig::getinstance();
        if (!ini.get(_KEY_CONFIG_CLUSTER_CLUSTERID, cfg.clusterid))
            return false;
        if (!ini.get(_KEY_CONFIG_CLUSTER_NODEID, cfg.nodeid))
            return false;
        if (!ini.get(_KEY_CONFIG_CLUSTER_ISDEPLOYMASTER, cfg.isDeployMaster))
            return false;
        blogDebug(_log, "read config,is deploy master=%d", cfg.isDeployMaster);
        if (cfg.isDeployMaster)
        {
            if (!ini.get(_KEY_CONFIG_CLUSTER_MASTERIP, cfg.bindEndpoint.ip))
                return false;
            if (!ini.get(_KEY_CONFIG_CLUSTER_MASTERPORT, cfg.bindEndpoint.port))
                return false;
            if (!ini.get(_KEY_CONFIG_CLUSTER_SLAVEIP, cfg.connectEndpoint.ip, false))
                return false;
            if (!ini.get(_KEY_CONFIG_CLUSTER_SLAVEPORT, cfg.connectEndpoint.port, false))
                return false;
        }
        else
        {
            if (!ini.get(_KEY_CONFIG_CLUSTER_MASTERIP, cfg.connectEndpoint.ip))
                return false;
            if (!ini.get(_KEY_CONFIG_CLUSTER_MASTERPORT, cfg.connectEndpoint.port))
                return false;
            if (!ini.get(_KEY_CONFIG_CLUSTER_SLAVEIP, cfg.bindEndpoint.ip))
            {
                blogError(_log, "config is not deploy master,need config key=%s", _KEY_CONFIG_CLUSTER_SLAVEIP);
                return false;
            }
            if (!ini.get(_KEY_CONFIG_CLUSTER_SLAVEPORT, cfg.bindEndpoint.port))
            {
                blogError(_log, "config is not deploy master,need config key=%s", _KEY_CONFIG_CLUSTER_SLAVEPORT);
                return false;
            }
        }
        if (!ini.get(_KEY_CONFIG_KDB_DBPATH, cfg.dbpath))
            return false;
        cfg.dbpath = kdbFileUtil::resolveRelativePath(_configPath, cfg.dbpath);
        if (!cfg.connectEndpoint.empty() && cfg.connectEndpoint == cfg.bindEndpoint)
        {
            blogError(_log, "invalid config,path=%s,connect ip is same with bind ip %s",
                      _configPath.c_str(), cfg.bindEndpoint.ip.c_str());
            return false;
        }
        blogInfo(_log, "read config, from: %s, content: [%s]", _configPath.c_str(), cfg.str().c_str());
    }
    {
        auto& cfg = kdbNetworkConfig::getinstance();
        if (!ini.get(_KEY_CONFIG_NETWORK_CONNECT_INTERVAL, cfg.connect_interval))
            return false;
        if (!ini.get(_KEY_CONFIG_NETWORK_TIMEOUT, cfg.timeout))
            return false;
        {
            string certdir;
            ini.get(_KEY_CONFIG_KDB_CERTDIR, certdir, false);
            if (certdir.empty())
                certdir = "./cert";
            kdb::SslCert::setCertDir(kdbFileUtil::resolveRelativePath(_configPath, certdir));
        }
        auto& sp = cfg.sslparam;
        sp.caFile = kdb::SslCert::caPath();
        sp.certFileServer = kdb::SslCert::certPath(false);
        sp.certFileClient = kdb::SslCert::certPath(true);
        sp.keyFileServer = kdb::SslCert::keyPath(false);
        sp.keyFileClient = kdb::SslCert::keyPath(true);
        sp.ciphers = kdb::SslCert::cipher();
        sp.pass = kdb::SslCert::password();

        if (sp.caFile.empty() || sp.certFileServer.empty()
                || sp.certFileClient.empty() || sp.keyFileServer.empty()
                || sp.keyFileClient.empty())
        {
            blogError(
                    _log,
                    "ssl param set failed,caFile=%s,certFileServer=%s,certFileClient=%s,keyFileServer=%s,keyFileClient=%s",
                    sp.caFile.c_str(), sp.certFileServer.c_str(),
                    sp.certFileClient.c_str(), sp.keyFileServer.c_str(),
                    sp.keyFileClient.c_str());
            return false;
        }

        if (!cfg.initSslCtx())
        {
            blogError(_log, "init ssl ctx failed");
            return false;
        }
    }

    return true;
}

kdbClusterImpl* kdbClusterImpl::getinstance()
{
    static std::shared_ptr<kdbClusterImpl> s_instance = std::shared_ptr<kdbClusterImpl>(new kdbClusterImpl());
    return s_instance.get();
}

void kdbClusterImpl::onClientConnect(uint64 sid, const kdbEndpoint& endpoint)
{
    // 1. auth
    blogInfo(_log, "client session connect,sid=%ld,ip=%s,port=%d", sid, endpoint.ip.c_str(), endpoint.port);
    {
        kdbAutoLock lock(_lock);
        _sidClient = sid;
    }
    if (!requestAuth())
    {
        blogError(_log, "client auth failed,sid=%ld,ip=%s,port=%d", sid, endpoint.ip.c_str(), endpoint.port);
        _rpc->closeSession(sid);
        return;
    }
    noticeLoopState();
}

void kdbClusterImpl::onServerConnect(uint64 sid, const kdbEndpoint& endpoint)
{
    /**
     * 注意，该接口可能包含kdb+kdbtool + hatool
     */
    blogInfo(_log, "server session connect,sid=%ld,ip=%s,port=%d", sid, endpoint.ip.c_str(), endpoint.port);
    {
        kdbAutoLock lock(_lock);
        _mapServerSidNotAuthed[sid] = kdbTime::getNow();
    }
}

void kdbClusterImpl::onServerDisconnect(uint64 sid, const kdbEndpoint& endpoint)
{
    blogDebug(_log, "server session close,sid=%ld,ip=%s,port=%d", sid, endpoint.ip.c_str(), endpoint.port);
    {
        kdbAutoLock lock(_lock);
        _setAuthedSession.erase(sid);
        _mapServerSidNotAuthed.erase(sid);
    }
    // 状态推进交由 loopState 单线程驱动，避免在回调线程持锁/发阻塞 RPC
    noticeLoopState();
}

void kdbClusterImpl::onClientDisconnect(uint64 sid, const kdbEndpoint& endpoint)
{
    blogDebug(_log, "client session close,sid=%ld,ip=%s,port=%d", sid, endpoint.ip.c_str(), endpoint.port);
    bool markNode2Offline = false;
    {
        kdbAutoLock lock(_lock);
        _mapServerSidNotAuthed.erase(sid);
        _sidClient = 0;
        _setAuthedSession.erase(sid);
        // 出站断开时，若仍有其它已认证会话（通常为入站），不应判 node2 offline
        if (!_node2.endpoint.empty() && _setAuthedSession.empty())
            markNode2Offline = true;
    }
    if (markNode2Offline)
        onNode2Offline();
    // 状态推进交由 loopState 单线程驱动，避免在回调线程持锁/发阻塞 RPC
    noticeLoopState();
}

bool kdbClusterImpl::initClusterFileCache()
{
    /**
     * _clusterid
     * _node1
     * _node2
     */
    auto& cfg = kdbClusterConfig::getinstance();

    // 1. load from cluster.dat
    if (!readClusterData())
    {
        blogError(_log, "load cluster data failed");
        return false;
    }

    // 2. _clusterid
    if (_clusterid.empty())
    {
        _clusterid = cfg.clusterid;
    }
    if (_clusterid != cfg.clusterid)
    {
        blogError(_log, "check clusterid changed,from=%s,to=%s",
                  _clusterid.c_str(), cfg.clusterid.c_str());
        return false;
    }

    // 3. self node _node1
    if (!_node1.nodeid.empty() && _node1.nodeid != cfg.nodeid)
    {
        blogError(_log, "check nodeid changed,from=%s,to=%s",
                  _node1.nodeid.c_str(), cfg.nodeid.c_str());
        return false;
    }

    if (_node1.endpoint.empty())
    {
        _node1.endpoint = cfg.bindEndpoint;
        _node1.isDeployMaster = cfg.isDeployMaster;
        _node1.nodeid = cfg.nodeid;
    }
    else if (_node1.endpoint != cfg.bindEndpoint)
    {
        blogError(_log, "node1 endpoint changed,from=%s(%d),to=%s(%d)",
                  _node1.endpoint.ip.c_str(), _node1.endpoint.port,
                  cfg.bindEndpoint.ip.c_str(), cfg.bindEndpoint.port);
        return false;
    }
    if (_node1.isDeployMaster != cfg.isDeployMaster)
    {
        blogError(_log, "isdeploymaster changed,old=%d,new=%d",
                  _node1.isDeployMaster, cfg.isDeployMaster);
        return false;
    }
    _node1.isOnline = true;

    // 4. other node _node2
    if (!cfg.connectEndpoint.ip.empty())
    {
        if (_node2.endpoint.ip.empty())
        {
            _node2.endpoint = cfg.connectEndpoint;
        }
        else
        {
            if (cfg.connectEndpoint != _node2.endpoint)
            {
                blogError(_log, "connect endpont does not match node2,connect=%s(%d),node2=%s(%d)",
                          cfg.connectEndpoint.ip.c_str(), cfg.connectEndpoint.port,
                          _node2.endpoint.ip.c_str(), _node2.endpoint.port);
                return false;
            }
        }
    }
    _node2.isSetMaster = false;
    _node2.isOnline = false;

    _isClusterDataChanged = true;
    if (!saveClusterData())
        return false;
    return true;
}

bool kdbClusterImpl::readClusterData()
{
    auto path = getClusterDataFilePath();
    if (!kdbFileUtil::fsexist(path))
        return true;
    if (kdbFileUtil::fsFilesize(path) == 0)
        return true;

    kdbConfigUtil ini;
    if (!ini.init(path))
        return false;

    string masterid;
    if (!ini.get("cluster.master", masterid))
        return false;

    if (!ini.get("cluster.clusterid", _clusterid))
        return false;

    bool have_slave = false;
    if (!ini.get("cluster.have_slave", have_slave))
        return false;

    // Read nodeSelf
    if (!ini.get("nodeSelf.nodeid", _node1.nodeid))
        return false;
    if (!ini.get("nodeSelf.ip", _node1.endpoint.ip))
        return false;
    if (!ini.get("nodeSelf.port", _node1.endpoint.port))
        return false;
    {
        // 没有设置过hastate，则保留原设置
        bool isSetMaster;
        if (!ini.get("nodeSelf.is_master", isSetMaster))
            return false;
        _node1.isSetMaster = isSetMaster;
    }
    if (!ini.get("nodeSelf.is_deploy_master", _node1.isDeployMaster))
        return false;
//    if (!ini.get("nodeSelf.is_online", _node1.isOnline))
//        return false;
    string state_str;
    if (!ini.get("nodeSelf.state", state_str))
        return false;
    _node1.state = toState(state_str.c_str());
    if (_node1.state == emNodeDataState::unknown)
    {
        blogError(_log, "node state is unknown,state=%s", state_str.c_str());
        return false;
    }
    if (_node1.state > emNodeDataState::joined)
    {
        blogInfo(_log, "change state of init,from=%s,to=%s",
                 stateToString(_node1.state), stateToString(emNodeDataState::joined));
        _node1.state = emNodeDataState::joined;
    }

    // Read nodeOther
    if (!ini.get("nodeOther.nodeid", _node2.nodeid))
        return false;
    if (!ini.get("nodeOther.ip", _node2.endpoint.ip))
        return false;
    if (!ini.get("nodeOther.port", _node2.endpoint.port))
        return false;
    {
        bool isSetMaster;
        if (!ini.get("nodeOther.is_master", isSetMaster))
            return false;
        _node2.isSetMaster = isSetMaster;
    }
    if (!ini.get("nodeOther.is_deploy_master", _node2.isDeployMaster))
        return false;
//    if (!ini.get("nodeOther.is_online", _node2.isOnline))
//        return false;
    if (!ini.get("nodeOther.state", state_str))
        return false;
    _node2.state = toState(state_str.c_str());
    if (_node2.state == emNodeDataState::unknown)
        return false;
    if (_node2.state > emNodeDataState::joined)
    {
        blogInfo(_log, "change node2 state of init,from=%s,to=%s",
                 stateToString(_node2.state), stateToString(emNodeDataState::joined));
        _node2.state = emNodeDataState::joined;
    }

    // Optionally, validate masterid
    if ((_node1.isSetMaster && masterid != _node1.nodeid) ||
        (_node2.isSetMaster && masterid != _node2.nodeid) ||
        (_node1.isSetMaster && _node2.isSetMaster)) {
        blogError(_log, "Inconsistent master configuration,isSetMaster not same with masterid,masterid=%s",
                  masterid.c_str());
        return false;
    }

    {
        if (fs::exists(getHaStatePath()))
        {
            auto ptr = kdbFile::Open(getHaStatePath(), O_RDONLY);
            if (ptr)
            {
                char buf[1];
                if (ptr->read(buf, 1) == 1)
                {
                    bool isSetMaster;
                    if (buf[0] == '1')
                        isSetMaster = true;
                    else
                        isSetMaster = false;
                    if (_node1.isSetMaster != isSetMaster)
                    {
                        _node1.isSetMaster = isSetMaster;
                        if (isSetMaster)
                            _node2.isSetMaster = false;
                    }
                }
            }
        }
    }

    if (!have_slave) {
        if (!_node2.endpoint.ip.empty()) {
            blogError(_log, "Inconsistent have_slave flag");
            return false;
        }
    } else {
        if (_node2.endpoint.ip.empty()) {
            blogError(_log, "Inconsistent have_slave flag");
            return false;
        }
    }

    _isClusterDataChanged = true;
    return true;
}

bool kdbClusterImpl::saveClusterData()
{
    bool succ = false;
    defer {
        if (!succ)
        {
            terminateProcess("save cluster data failed");
        }
    };

    kdbAutoLock lock(_lock);
    _isClusterDataChanged = false;

    auto path = getClusterDataFilePath();
    auto swappath = getClusterDataSwapFilePath();

    if (!kdbFileUtil::makeSureFile(path))
        return false;
    if (!kdbFileUtil::makeSureFile(swappath))
        return false;

    kdbConfigUtil ini;
    if (!ini.init(swappath))
        return false;

    // 有对端地址即持久化 node2（b40e75b 语义）
    const bool persistNode2 = !_node2.endpoint.ip.empty();
    {
        string masterid;
        if (_node1.isSetMaster)
            masterid = _node1.nodeid;
        else if (persistNode2 && _node2.isSetMaster)
            masterid = _node2.nodeid;
        if (!ini.set("cluster.master", masterid))
            return false;
    }
    if (!ini.set("cluster.clusterid", _clusterid))
        return false;
    if (!ini.set("cluster.have_slave", (persistNode2 && !_node2.endpoint.ip.empty())))
        return false;

    // Write nodeSelf
    if (!ini.set("nodeSelf.nodeid", _node1.nodeid))
        return false;
    if (!ini.set("nodeSelf.ip", _node1.endpoint.ip))
        return false;
    if (!ini.set("nodeSelf.port", _node1.endpoint.port))
        return false;
    if (!ini.set("nodeSelf.is_master", _node1.isSetMaster.load()))
        return false;
    if (!ini.set("nodeSelf.is_deploy_master", _node1.isDeployMaster))
        return false;
    if (!ini.set("nodeSelf.is_online", _node1.isOnline))
        return false;
    if (!ini.set("nodeSelf.state", stateToString(_node1.state)))
        return false;
    if (!ini.set("nodeSelf.rwstate", rwstateToString(_node1)))
        return false;

    // Write nodeOther（persistNode2=false 时按空 node2 写盘，与 have_slave=false 一致）
    if (persistNode2)
    {
        if (!ini.set("nodeOther.nodeid", _node2.nodeid))
            return false;
        if (!ini.set("nodeOther.ip", _node2.endpoint.ip))
            return false;
        if (!ini.set("nodeOther.port", _node2.endpoint.port))
            return false;
        if (!ini.set("nodeOther.is_master", _node2.isSetMaster.load()))
            return false;
        if (!ini.set("nodeOther.is_deploy_master", _node2.isDeployMaster))
            return false;
        if (!ini.set("nodeOther.is_online", _node2.isOnline))
            return false;
        if (!ini.set("nodeOther.state", stateToString(_node2.state)))
            return false;
        if (!ini.set("nodeOther.rwstate", rwstateToString(_node2)))
            return false;
    }
    else
    {
        if (!ini.set("nodeOther.nodeid", string()))
            return false;
        if (!ini.set("nodeOther.ip", string()))
            return false;
        if (!ini.set("nodeOther.port", 0))
            return false;
        if (!ini.set("nodeOther.is_master", false))
            return false;
        if (!ini.set("nodeOther.is_deploy_master", false))
            return false;
        if (!ini.set("nodeOther.is_online", false))
            return false;
        if (!ini.set("nodeOther.state", stateToString(emNodeDataState::init)))
            return false;
        if (!ini.set("nodeOther.rwstate", string()))
            return false;
    }

    if (!ini.save())
        return false;

    if (!kdbFileUtil::fsremove(path))
        return false;
    if (!kdbFileUtil::fsrename(swappath, path))
    {
        blogError(_log, "failed to rename swap file to cluster file, swap=%s, path=%s", swappath.c_str(), path.c_str());
        return false;
    }

    succ = true;
    return true;
}

string kdbClusterImpl::getClusterDataFilePath() const
{
    return (fs::path(kdbClusterConfig::getinstance().dbpath) / "ha" / "cluster.dat").string();
}

string kdbClusterImpl::getClusterDataSwapFilePath() const
{
    return (fs::path(kdbClusterConfig::getinstance().dbpath) / "ha" / "cluster.dat.swap").string();
}

bool kdbClusterImpl::onRequestRpcAuthNode(kdbIRpcRequestCallback* pcb, kdbRpcAuthNodeReq &req)
{
    kdbRpcAuthNodeRes res;

    if (!authNode(pcb->getsid(), req, res.error, res.needStop))
    {
        res.succ = false;
        if (res.error.empty())
            res.error = "unknown error";
        pcb->sendResponse(res);
        return false;
    }

    {
        kdbAutoLock lock(_lock);
        // 3. send response
        setRpcProtocolNodeInfo(res, _node1);
    }
    res.succ = true;
    pcb->sendResponse(res);

    noticeLoopState();
    return true;
}

bool kdbClusterImpl::onRequestNoticeSetMasterChanged(kdbIRpcRequestCallback *pcb,
                                                     kdbRpcNoticeSetMasterChangedReq &req)
{
    if (!checkAuth(pcb))
        return false;
    kdbRpcNoticeSetMasterChangedRes res;
    if (req.isSetMaster)
        changeToSlaver();
    _node2.isSetMaster = req.isSetMaster;

    res.succ = true;
    return pcb->sendResponse(res);
}

bool kdbClusterImpl::checkAuth(kdbIRpcRequestCallback* pcb)
{
    kdbAutoLock lock(_lock);
    if (_isStop)
    {
        blogWarn(_log, "check stopped,reject all request");
        return false;
    }
    auto it = _setAuthedSession.find(pcb->getsid());
    if (it != _setAuthedSession.end())
        return true;

    blogError(_log, "check auth failed, session not auth,sid=%ld", pcb->getsid());
    return false;
}
bool kdbClusterImpl::checkTransactionState()
{
    if (_node1.state < emNodeDataState::joined)
    {
    	return true;
    }
    if (_node1.state < emNodeDataState::synced)
    {
    	blogWarn(_log, "not ready,state is %d", static_cast<int>(_node1.state.load()));
    	return false;
    }
    return true;
}

bool kdbClusterImpl::onRequestGetAllData(kdbIRpcRequestCallback *pcb,
                                     kdbRpcGetAllDataReq &req)
{
    if (!checkAuth(pcb))
        return false;
    blogInfo(_log, "request all data,fileindex=%d,sinceRedoid=%lu",
             req.redoFileIndexMark, req.sinceRedoid.id);

    kdbAutoLock lock(_lock);
    kdbRpcGetAllDataRes res;
    uint32 mark = req.redoFileIndexMark;
    DBRedoID batchMaxRedoid;
    if (!_db.getAllRedoTransaction(res.vecTransaction, mark, req.sinceRedoid, &batchMaxRedoid))
    {
        blogError(_log, "get all redo transaction failed");
        return false;
    }
    res.redoFileIndexMark = mark;
    // batchMaxRedoid：本批实际最大 redoid（推进 sinceRedoid 水位）；空批退回 sinceRedoid 不倒退
    res.batchMaxRedoid = (batchMaxRedoid.id > req.sinceRedoid.id) ? batchMaxRedoid : req.sinceRedoid;
    // maxRedoid：库内全局最大（客户端据此判断是否还需追平）
    res.maxRedoid = _db.getMaxRedo();
    if (res.maxRedoid.id < req.sinceRedoid.id)
        res.maxRedoid = req.sinceRedoid;
    res.isComplete = (mark == 0);

    return pcb->sendResponse(res);
}
bool kdbClusterImpl::onRequestJoinCluster(kdbIRpcRequestCallback* pcb, kdbRpcJoinClusterReq& req)
{
    if (!checkAuth(pcb))
        return false;

    kdbRpcJoinClusterRes res;
    res.isAgree = false;
    if (_node1.isSetMaster)
        res.isSetMaster = false;
    else if (req.isSetMaster)
        res.isSetMaster = true;
    else
        res.isSetMaster = false;

    defer {
        if (!res.isAgree)
            pcb->sendResponse(res);
    };

    DBSeqID seq;
    if (!_db.getMaxSeq(seq))
    {
        res.error = "get max seq failed";
        return false;
    }
    // 主在 peer joining 期间已降级停写（见 doNodeDataStateDonor），加入时要求双方 maxseq 严格一致；
    // 落后则拒绝，由对端状态机继续 pull 后重试。
    if (req.maxseq != seq)
    {
        res.error = kdbFormat::format("req max seq not equal this node,reqmaxseq=%ld,dbmaxseq=%ld",
                                     req.maxseq.id, seq.id);
        return false;
    }
    {
        kdbAutoLock lock(_lock);
        if (_node1.state != emNodeDataState::joining
            && _node2.state != emNodeDataState::joining)
        {
            res.error = kdbFormat::format("join cluster state invalid,self=%s,other=%s",
                                         stateToString(_node1.state), stateToString(_node2.state));
            return false;
        }

        res.isAgree = true;
        _node2.isSetMaster = res.isSetMaster;
    }

    pcb->sendResponse(res);

    _isClusterDataChanged = true;
    return true;
}

bool kdbClusterImpl::onRequestChangeToMaster(kdbIRpcRequestCallback* pcb, kdbRpcChangeToMasterReq& req)
{
    if (!checkAuth(pcb))
        return false;
    kdbRpcChangeToMasterRes res;

    uint64 noticeid = 0;
    {
        kdbAutoLock lock(_lock);
        if (_node1.state < emNodeDataState::synced)
        {
            res.isAgree = false;
            res.state = _node1.state;
            pcb->sendResponse(res);
            return true;
        }
        if (_node1.isSetMaster)
        {
            changeToSlaver();
            blogInfo(_log, "set to slave when node2 request change to master");
        }
        if (!_node2.isSetMaster)
        {
            _node2.isSetMaster = true;
            blogInfo(_log, "set node2 to master when node2 request change to master");
        }

        noticeid = noticeLoopState();

        res.isAgree = true;
    }
    waitLoopStateConsumer(noticeid);
    {
        kdbAutoLock lock(_lock);
        res.state = _node1.state;
    }

    pcb->sendResponse(res);

    _isClusterDataChanged = true;
    return true;
}

bool kdbClusterImpl::onRequestSyncState(kdbIRpcRequestCallback *pcb,
                                    kdbRpcSyncStateReq &req)
{
    if (!checkAuth(pcb))
        return false;

    changeStateNode2(req.datastate);
    return true;
}
bool kdbClusterImpl::onRequestSyncTransaction(kdbIRpcRequestCallback* pcb, kdbRpcSyncTransactionReq& req)
{
    if (!checkAuth(pcb))
        return false;

    if (!checkTransactionState())
    	return false;

    kdbRpcSyncTransactionRes res;
    if (!_db.syncTransaction(req.vecTransaction, res.vecFailedSeq))
    {
        res.hasError = true;
    }
    pcb->sendResponse(res);
    return true;
}

bool kdbClusterImpl::onRequestCompleteTransaction(kdbIRpcRequestCallback* pcb, kdbRpcCompleteTransactionReq& req)
{
    if (!checkAuth(pcb))
        return false;

    if (!checkTransactionState())
    	return false;

    kdbRpcCompleteTransactionRes res;
    for (auto& v : req.vecCommit)
    {
        if (!_db.commit(v))
            res.vecFailedSeq.push_back(v);
    }
    if (!_db.rollbackBatchTransaction(req.vecRollback, res.vecFailedSeq))
    {
        res.hasError = true;
    }
    if (!res.vecFailedSeq.empty())
        res.hasError = true;

    pcb->sendResponse(res);
    return true;
}
bool kdbClusterImpl::onRequestHandlePreparedTransaction(kdbIRpcRequestCallback* pcb, kdbRpcHandlePreparedTransactionReq& req)
{
    /**
     * 什么情况下会收到这个消息：
     * 1、新加入节点，刚同步完所有数据，此时node1为synced
     *      node1有不完成事务场景：
     *          prepared后未能commit（一般不会，只有commit异常了，如磁盘满也会自杀）
     * 2、非新加入节点
     *      node1小于synced状态：正常处理
     *      node1为synced状态：也要处理，因为可能有事务未能同步
     *      node1大于synced状态：不可能为donor
     * 3、总结
     *      正常处理即可
     */
    /**
     * 仅配合对方处理，node1的数据处理由client 主动发起
     */
    if (!checkAuth(pcb))
        return false;

    kdbAutoLock lock(_lock);

    std::vector<TransactionInfo> vecPreparedTrans;
    if (!_db.getAllPreparedData(vecPreparedTrans))
        return 0;

    std::unordered_set<string> setReqKeys;
    for (auto& v : req.mapPreparedSeqKey)
    {
        setReqKeys.insert(v.second);
    }

    kdbRpcHandlePreparedTransactionRes res;
    for (uint i=0; i<vecPreparedTrans.size(); i++)
    {
        auto& info = vecPreparedTrans[i];
        if (req.mapPreparedSeqKey.count(info.seq) != 0)
            res.mapPreparedSeqKey.emplace(info.seq, info.key);
        else if (setReqKeys.count(info.key) != 0)
            res.mapPreparedSeqKey.emplace(info.seq, info.key);
    }
    for (auto& info : req.mapPreparedSeqKey)
    {
        if (!_db.exist(info.second))
            res.mapKeySeq.emplace(info.second, DBSeqID());
        else
        {
            DBStoreValue v;
            if (!_db.get(info.second, v))
                terminateProcess(kdbFormat::format("get exist key failed,key=%s", info.second.c_str()));
            res.mapKeySeq.emplace(info.second, v.seq);
        }
    }
    pcb->sendResponse(res);
    return true;
}

bool kdbClusterImpl::onRequestToolGetClusterStatus(kdbIRpcRequestCallback *pcb,
                                                   kdbRpcToolGetClusterStatusReq &req)
{
    kdbRpcToolGetClusterStatusRes res;
    res.clusterid = _clusterid;

    // 检查请求的节点ID是否匹配本节点
    if (req.nodeid != _node1.nodeid)
    {
        res.errorResult = kdbFormat::format("nodeid not match, req=%s, self=%s",
                                          req.nodeid.c_str(), _node1.nodeid.c_str());
        pcb->sendResponse(res);
        return false;
    }

    // 填充集群ID
    res.clusterid = _clusterid;

    // 添加本节点信息
    {
        kdbRpcToolShowNodeInfo nodeInfo;
        nodeInfo.nodeid = _node1.nodeid;
        nodeInfo.ip = _node1.endpoint.ip;
        nodeInfo.port = _node1.endpoint.port;
        nodeInfo.isOnline = _node1.isOnline;
        nodeInfo.isDeployMaster = _node1.isDeployMaster;
        nodeInfo.isSetMaster = _node1.isSetMaster.load();
        nodeInfo.state = stateToString(_node1.state);
        nodeInfo.kdbPath = kdbClusterConfig::getinstance().dbpath;
        nodeInfo.rwstate = rwstateToString(_node1);
        res.vecNodes.push_back(nodeInfo);
    }

    // 添加其他节点信息（如果存在）
    if (!_node2.endpoint.ip.empty())
    {
        kdbRpcToolShowNodeInfo nodeInfo;
        nodeInfo.nodeid = _node2.nodeid;
        nodeInfo.ip = _node2.endpoint.ip;
        nodeInfo.port = _node2.endpoint.port;
        nodeInfo.isOnline = _node2.isOnline;
        nodeInfo.isDeployMaster = _node2.isDeployMaster;
        nodeInfo.isSetMaster = _node2.isSetMaster.load();
        nodeInfo.state = stateToString(_node2.state);
        nodeInfo.kdbPath = "";  // 其他节点的KDB路径未知
        nodeInfo.rwstate = rwstateToString(_node2);
        res.vecNodes.push_back(nodeInfo);
    }

    return pcb->sendResponse(res);
}

bool kdbClusterImpl::onRequestToolSetState(kdbIRpcRequestCallback *pcb,
                                           kdbRpcToolSetMasterReq &req)
{
    kdbRpcToolSetMasterRes res;
    if (!req.isSetMaster.isSet())
    {
        res.errorResult = "not set isSetMaster variable";
        return pcb->sendResponse(res);
    }
    blogInfo(_log, "on Request to set state to %s", req.isSetMaster?"master":"slaver");

    if (isClientAuthed())
    {
        kdbRpcNoticeSetMasterChangedReq req2;
        kdbRpcNoticeSetMasterChangedRes res2;
        req2.isSetMaster = req.isSetMaster.value();
        if (requestClient(req2, res2))
        {
            if (!res2.succ)
            {
                blogError(_log, "request set state failed,error=%s", res2.errorResult.c_str());
                res.errorResult = res2.errorResult;
                return pcb->sendResponse(res);
            }
        }
    }
    if (req.isSetMaster)
        _node2.isSetMaster = false;
    _node1.isSetMaster = req.isSetMaster.value();

    auto nid = noticeLoopState();
    waitLoopStateConsumer(nid);
    res.isSetSucc = true;
    return pcb->sendResponse(res);
}

bool kdbClusterImpl::onRequestToolDelNode(kdbIRpcRequestCallback *pcb,
                                          kdbRpcToolDelNodeReq &req)
{
    kdbRpcToolDelNodeRes res;
    res.succ = false;
    defer {
        if (res.errorResult.empty())
            return;
        blogError(_log, "delete node failed,result=%s", res.errorResult.c_str());
        res.succ = false;
        pcb->sendResponse(res);
    };

    kdbAutoLock lock(_lock);
    if (req.nodeid == _node1.nodeid)
    {
        res.errorResult = kdbFormat::format("cannot delete this own node %s", _node1.nodeid.c_str());
        return true;
    }
    if (req.nodeid != _node2.nodeid)
    {
        res.errorResult = kdbFormat::format("not found node [%s]", req.nodeid.c_str());
        return true;
    }
    if (_node2.isOnline)
    {
        res.errorResult = "cannot delete online node";
        return true;
    }
    if (_node1.state < emNodeDataState::joined && _node2.state >= emNodeDataState::joined)
    {
        res.errorResult = kdbFormat::format("cannot delete the only node,the delete node state=%s,this node state=%s",
                                           stateToString(_node2.state),
                                           stateToString(_node1.state));
        return true;
    }

    blogWarn(_log, "will delete node %s,addr=%s,state=%s,isDeployMaster=%d",
             _node2.nodeid.c_str(), _node2.endpoint.str().c_str(),
             stateToString(_node2.state), _node2.isDeployMaster);

    // 1. 移除标记
    _node2.clear();

    // 2. 更新cluster.dat
    if (!saveClusterData())
    {
        blogError(_log, "save cluster data failed");
        res.errorResult = "save cluser data failed, please check kdb log";
    }
    else
    {
        res.succ = true;
    }

    // 3. 发送反馈
    pcb->sendResponse(res);

    // 4. 关闭rpc
    _rpc->stop();

    // 5. 结束进程
    terminateProcess(kdbFormat::format("delete node %s", req.nodeid.c_str()));

    return false;
}


void kdbClusterImpl::changeToSlaver()
{
    if (!_node1.isSetMaster)
        return;
    _node1.isSetMaster = false;

    if (!fs::exists(getHaStatePath()))
        return;

    auto ptr = kdbFile::Open(getHaStatePath(), O_RDWR);
    if (ptr)
    {
        char buf[1];
        if (ptr->read(buf, 1) == 1)
        {
            if (buf[0] != '1')
                return;

            ptr->seek(SEEK_SET, 0);

            buf[0] = '0';
            ptr->write(buf, 1);
        }
    }
}

uint64 kdbClusterImpl::noticeLoopState()
{
    if (_eventLoopState)
        return _eventLoopState->notice();
    return 0;
}
void kdbClusterImpl::waitLoopStateConsumer(uint64 idnotice)
{
	if (idnotice == 0)
		return;
	while (!_isStop)
	{
		if (_eventStateConsumerWait->wait(1) == 0)
			continue;
		if (_idStateConsumerWait >= idnotice)
			return;
	}
}
void kdbClusterImpl::loopState()
{
    blogDebug(_log, "begin loop cluster state");
    defer {
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("dbcluster loop state end error");
        blogDebug(_log, "end loop cluster state");
    };

    uint64 noticeid = 0;

    while (!_isStop)
    {
    	noticeid = _eventLoopState->wait(3);
        if (noticeid == 0)
        {
            if (_isStop)
                break;
            if (!_eventLoopState->isTimeout())
            {
                blogError(_log, "event wait error, stop thread");
                break;
            }
        }
        _eventLoopState->reset();
        if (_isStop)
            break;

        doNodeDataState();

        _idStateConsumerWait = noticeid;
        _eventStateConsumerWait->notice();
    }
}

void kdbClusterImpl::loopCheck()
{
    blogDebug(_log, "begin loop cluster check");
    defer {
        blogDebug(_log, "end loop cluster check");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("dbcluster loop check end error");
    };

    while (!_isStop)
    {
        uint64 sidNeedStop = 0;
        {
            kdbAutoLock lock(_lock);
            auto now = kdbTime::getNow();
            for (auto& v : _mapServerSidNotAuthed)
            {
                if (v.second > now)
                    v.second = now;
                if (v.second + kdbNetworkConfig::getinstance().timeout < now)
                {
                    blogWarn(_log, "check session auth timeout,will close,sid=%ld,connect time=%d,now=%d",
                             v.first, v.second, now);
                    sidNeedStop = v.first;
                    break;
                }
            }
        }
        if (sidNeedStop != 0)
        {
            const uint64 sidClose = sidNeedStop;
            _rpc->closeSession(sidClose);
            {
                kdbAutoLock lock(_lock);
                _mapServerSidNotAuthed.erase(sidClose);
            }
            continue;
        }
        ::Sleep(500);
    }
}

void kdbClusterImpl::loopSaveData()
{
    blogDebug(_log, "begin loop save data");
    defer {
        blogDebug(_log, "end loop save data");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("dbcluster loop state end error");
    };

    while (!_isStop)
    {
        if (_isClusterDataChanged)
            saveClusterData();
        for (int i=0; i<2*10 && !_isStop; i++)
            ::Sleep(500);
    }
}

kdbClusterImpl::WriteContext kdbClusterImpl::acquireWriteGate()
{
	const WriteContext empty;
    for (int i=0; i<30; i++) // 30*100ms = 3s
    {
    	if (_isStop)
    		return empty;
    	if (!_node1.isSetMaster)
    		return empty;
    	if (_node1.state == emNodeDataState::donor)
    	{
    		return WriteContext(_ctx);
    	}

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return empty;
}

void kdbClusterImpl::setRpcProtocolNodeInfo(kdbRpcNodeInfo& req, const NodeInfo& node)
{
    req.isSetMaster = node.isSetMaster;
    req.isDeployMaster = node.isDeployMaster;
    req.endpoint = node.endpoint;
    req.nodeid = node.nodeid;
    req.clusterid = _clusterid;
    req.state = node.state;
}

bool kdbClusterImpl::requestAuth()
{
    uint64 sid = 0;
    {
        kdbAutoLock lock(_lock);
        if (_sidClient == 0)
        {
            blogDebug(_log, "sid client is 0");
            return false;
        }
        sid = _sidClient;
    }
    // 1. set request
    kdbRpcAuthNodeReq req;
    {
        kdbAutoLock lock(_lock);
        setRpcProtocolNodeInfo(req, _node1);
    }
    // 2. request
    kdbRpcAuthNodeRes res;
    if (!_rpc->request(req, res, sid))
    {
        blogWarn(_log, "request rpc sync status failed,sid=%ld", sid);
        return false;
    }
    if (!res.succ)
    {
        blogError(_log, "auth node failed,error=%s,clusterid=%s,nodeid=%s,state=%s",
                  res.error.c_str(), _clusterid.c_str(), _node1.nodeid.c_str(), stateToString(_node1.state));
        if (res.needStop)
            terminateProcess(kdbFormat::format("auth node failed,error=%s,result need stop", res.error.c_str()));
        else
            return false;
    }
    string error;
    bool needStop = false;
    if (!authNode(sid, res, error, needStop))
    {
        blogError(_log, "auth node failed,sid=%ld,error=%s", sid, error.c_str());
        if (needStop)
            terminateProcess(kdbFormat::format("auth node2 %s failed,needstop", res.nodeid.c_str()));
        return false;
    }

    return true;
}

bool kdbClusterImpl::authNode(uint64 sid, kdbRpcNodeInfo& req, string& error, bool& needStop)
{
    //todo 增加数据一致性校验
    //  将所有的key+value，按照hash顺序，进行一致性校验
    //  也可以放在 joined -> synced阶段
    bool isNewNode = false;
    needStop = true;

    kdbAutoLock lock(_lock);
    // 1. check
    if (req.clusterid != _clusterid) {
        blogError(_log, "clusterid not match,self=%s,req=%s", _clusterid.c_str(), req.clusterid.c_str());
        error = kdbFormat::format("clusterid %s not match", req.clusterid.c_str());
        return false;
    }
    if (!_node2.nodeid.empty() && _node2.nodeid != req.nodeid)
    {
        blogError(_log, "nodeid not match,logged=%s,req=%s", _node2.nodeid.c_str(), req.nodeid.c_str());
        error = kdbFormat::format("nodeid %s not match", req.nodeid.c_str());
        return false;
    }
    if (req.isDeployMaster == _node1.isDeployMaster)
    {
        blogError(_log, "node deploy master conflict,same as %d", req.isDeployMaster.value());
        error = kdbFormat::format("node deploy master conflict,same as %d", req.isDeployMaster.value());
        return false;
    }
    // 部署主节点，需要先准备好，再允许slaver节点上线
    if (_node1.isDeployMaster && _node1.state < emNodeDataState::joined)
    {
        blogError(_log, "not prepared ok,nodeid=%s,state=%s", req.nodeid.c_str(), stateToString(_node1.state));
        error = kdbFormat::format("not prepared ok,state=%s", stateToString(_node1.state));
        needStop = false;
        return false;
    }
    if (_node2.endpoint.empty())
    {
        // 作为新节点加入时，新加入node状态必须为init
        if (req.state >= emNodeDataState::joined)
        {
            if (_node1.state >= emNodeDataState::joined)
            {
                blogError(_log, "new node state [%s] is invalid,nodeid=%s,addr=%s(%d),selfnode state=%s",
                          stateToString(req.state), req.nodeid.c_str(),
                          req.endpoint.ip.c_str(), req.endpoint.port,
                          stateToString(_node1.state));
                return false;
            }
        }
        isNewNode = true;
    }
    else
    {
        // 暂不支持地址变更
        if (_node2.endpoint != req.endpoint)
        {
            blogError(_log, "nodeip not support changed,from=%s(%d),to=%s(%d)",
                     _node2.endpoint.ip.c_str(), _node2.endpoint.port,
                     req.endpoint.ip.c_str(), req.endpoint.port);

            return false;
        }
    }

    needStop = false;
    // 2. update or set
    _node2.endpoint = req.endpoint;
    _node2.nodeid = req.nodeid;
    _node2.isOnline = true;
    _node2.isDeployMaster = req.isDeployMaster;

    if (_node1.state >= emNodeDataState::joined && req.state >= emNodeDataState::joined)
    {
        if (_node1.isSetMaster && req.isSetMaster)
        {
            changeToSlaver();
            blogInfo(_log, "set to slave, because node2 is set to master");
        }
        _node2.isSetMaster = req.isSetMaster;
    }

    blogInfo(_log, "node online,sid=%ld,endpoint=%s(%d),id=%s,isSetMaster=%d,isDeployMaster=%d",
             sid,
             _node2.endpoint.ip.c_str(), _node2.endpoint.port, _node2.nodeid.c_str(),
             _node2.isSetMaster.load(), _node2.isDeployMaster);
    _setAuthedSession.insert(sid);
    _mapServerSidNotAuthed.erase(sid);

    changeStateNode2(req.state);

//    noticeLoopState();

    if (isNewNode)
    {
        _rpc->setClient(_node2.endpoint);
    }

    _isClusterDataChanged = true;
    // 状态推进交由 loopState 单线程驱动，避免在回调线程持锁/发阻塞 RPC
    noticeLoopState();
    return true;
}

int kdbClusterImpl::requestJoinClusterRpc()
{
    kdbRpcJoinClusterReq req;
    if (!_db.getMaxSeq(req.maxseq))
    {
        blogError(_log, "get max seq failed");
        return 2;
    }
    req.isSetMaster = _node1.isSetMaster;

    kdbRpcJoinClusterRes res;
    if (!requestClient(req, res))
    {
        blogWarn(_log, "request join failed of network");
        return 1;
    }
    if (!res.isAgree)
    {
        blogError(_log, "not aggree cluster,error=%s", res.error.c_str());
        return 2;
    }

    {
        kdbAutoLock lock(_lock);
        if (_node1.isSetMaster != res.isSetMaster)
        {
            _node1.isSetMaster = res.isSetMaster;
            _isClusterDataChanged = true;
            if (_node1.isSetMaster)
                blogInfo(_log, "set to master when join");
            else
                blogInfo(_log, "set to slaver when join");
        }
    }
    blogInfo(_log, "join cluster succ");
    return 0;
}

int kdbClusterImpl::requestSyncAll()
{
    /**
     * 支持续传：未同步的数据，支持接续同步
     */
    uint32 lastRedoFileIndexMark = 0;

    std::vector<TransactionInfo> vecSelfTransaction;
    uint32 indexSelfNextCompare = 0;
    uint32 selfRedoFileIndexMark = 0;
    bool selfCompleteReadTransaction = false;

    // 读取本地下一段 redo（用于与对端拉取结果做前缀比对）
    auto funcReadNext = [&]() -> bool {
        if (!vecSelfTransaction.empty() && indexSelfNextCompare < vecSelfTransaction.size())
            return true;
        indexSelfNextCompare = 0;
        vecSelfTransaction.clear();
        if (selfCompleteReadTransaction)
            return true;
        if (!_db.getAllRedoTransaction(vecSelfTransaction, selfRedoFileIndexMark))
            return false;
        if (selfRedoFileIndexMark == 0)
            selfCompleteReadTransaction = true;
        return true;
    };

    // 去除本批中本地已存在的前缀（加入前要求所有事务顺序完全一致），剩余为需 apply 的新事务
    auto funcDistinct = [&](std::vector<TransactionInfo>& vecOtherTransaction) -> bool {
        if (!funcReadNext())
        {
            blogError(_log, "read next failed");
            return false;
        }
        if (vecSelfTransaction.empty())
            return true;
        uint32 i = 0;
        for (; i<vecOtherTransaction.size() ;i++, indexSelfNextCompare++)
        {
            if (indexSelfNextCompare >= vecSelfTransaction.size())
            {
                if (!funcReadNext())
                    return false;
                if (vecSelfTransaction.empty())
                    break;
            }
            if (vecOtherTransaction[i] == vecSelfTransaction[indexSelfNextCompare])
                continue;
            blogError(_log, "check redo file not match, self=%s,other=%s",
                      vecSelfTransaction[indexSelfNextCompare].str().c_str(),
                      vecOtherTransaction[i].str().c_str());
            return false;
        }
        if (i >= vecOtherTransaction.size())
        {
            vecOtherTransaction.clear();
            return true;
        }
        if (i > 0)
            vecOtherTransaction.erase(vecOtherTransaction.begin(), vecOtherTransaction.begin()+i);
        return true;
    };

    while (true)
    {
        kdbRpcGetAllDataReq req;
        req.redoFileIndexMark = lastRedoFileIndexMark;
        kdbRpcGetAllDataRes res;
        if (!requestClient(req, res))
            return 1;

        if (!funcDistinct(res.vecTransaction))
        {
            blogError(_log, "check data distinct error");
            return 2;
        }

        lastRedoFileIndexMark = res.redoFileIndexMark;
        if (!res.vecTransaction.empty())
        {
            std::vector<DBSeqID> vecFailedSeq;
            if (!_db.syncTransaction(res.vecTransaction, vecFailedSeq))
            {
                blogError(_log, "failed sync transaction,reqsize=%ld,failesize=%ld",
                          res.vecTransaction.size(), vecFailedSeq.size());
                terminateProcess(kdbFormat::format("failed sync transaction,reqsize=%ld,failesize=%ld",
                                 res.vecTransaction.size(), vecFailedSeq.size()));
            }
        }
        if (res.isComplete)
            break;
    }
    blogInfo(_log, "sync all data succ");
    return requestJoinClusterRpc();
}

int kdbClusterImpl::requestSyncPrepared()
{
    /**
     * 自己只处理自己的，仅请求方处理
     * 事务场景：
     *      node1-prepare-seq = node2-key-seq
     *          --场景：node1缺失commit
     *          node1-commit
     *      只要prepare相同，则commit
     *      key相同：prepare不同&&不等于对方节点-key-seq
     *          各自rollback即可
     * 并行处理：
     *      不会产生异常冲突
     */
    kdbRpcHandlePreparedTransactionReq req;
    std::vector<TransactionInfo> vecPreparedTrans;
    if (!_db.getAllPreparedData(vecPreparedTrans))
        terminateProcess("get prepared data failed");

    for (auto& v : vecPreparedTrans)
    {
        req.mapPreparedSeqKey.emplace(v.seq, v.key);
    }

    kdbRpcHandlePreparedTransactionRes res;
    if (!requestClient(req, res))
        return 1;

    for (auto& info : vecPreparedTrans)
    {
        auto itPreparedSeq = res.mapPreparedSeqKey.find(info.seq);
        auto itKeySeq = res.mapKeySeq.find(info.key);

        if (itKeySeq != res.mapKeySeq.end() && info.seq == itKeySeq->second)
        {
            blogWarn(_log, "auto commit because of node2 already commit,seq=%ld,key=%s",
                     info.seq.id, info.key.c_str());
            _db.commit(info.seq);
            continue;
        }
        if (itPreparedSeq != res.mapPreparedSeqKey.end())
        {
            if (itPreparedSeq->second != info.key)
            {
                blogError(_log, "conflict same seq with different key,seq=%ld,node1 key=%s,node2 key=%s",
                          info.seq.id, info.key.c_str(), itPreparedSeq->second.c_str());
                terminateProcess(kdbFormat::format("conflict same seq with different key,seq=%ld,node1 key=%s,node2 key=%s",
                          info.seq.id, info.key.c_str(), itPreparedSeq->second.c_str()));
            }
            blogWarn(_log, "auto commit because of node1.prepare.seq==node2.prepare.seq,seq=%ld,key=%s",
                     info.seq.id, info.key.c_str());
            _db.commit(info.seq);
            continue;
        }

        blogWarn(_log, "auto rollback,seq=%ld,key=%s",
                 info.seq.id, info.key.c_str());
        _db.rollback(info.seq);
        continue;
    }

    vecPreparedTrans.clear();
    if (!_db.getAllPreparedData(vecPreparedTrans))
        terminateProcess("get prepared data failed");
    if (!vecPreparedTrans.empty())
        terminateProcess(kdbFormat::format("already handle all prepared, but still with size=%ld", vecPreparedTrans.size()));

    return 0;
}

kdbReturnBool kdbClusterImpl::doAfterPrepared(TransactionInfo& info)
{
    /**
     * todo 优化：可以合并提交，或合并prepared
     */
    if (!requestPrepared(info))
    {
        blogError(_log, "sync prepared failed,will rollback,seq=%ld,key=%s",
                 info.seq.id, info.key.c_str());
        if (!_db.rollback(info.seq))
        {
            blogError(_log, "rollback failed,seq=%ld", info.seq.id);
            if (_isStop)
            {
                blogError(_log, "rollback failed,check is stop");
                return kdbError("already stopped");
            }
            terminateProcess(kdbFormat::format("rollback transaction failed,seq=%ld,key=%s", info.seq.id, info.key.c_str()));
        }
        requestRollback(info.seq);
        return kdbError("network request error");
    }

    if (!_db.commit(info.seq))
    {
        blogError(_log, "commit transaction failed,seq=%ld,key=%s", info.seq.id, info.key.c_str());
        if (_isStop)
            return kdbError("already stopped");

        terminateProcess(kdbFormat::format("commit failed,seq=%ld,key=%s", info.seq.id, info.key.c_str()));
    }
    if (!requestCommit(info.seq))
    {
        return kdbError("network request error");
    }

    return true;
}
bool kdbClusterImpl::requestPrepared(TransactionInfo& info)
{
    if (!isNode2JoinComplete())
        return true;
    kdbRpcSyncTransactionReq req;
    req.vecTransaction.emplace_back(info);

    kdbRpcSyncTransactionRes res;
    if (!requestClient(req, res))
    {
        blogError(_log, "request sync transaction failed,seq=%ld", info.seq.id);
        return false;
    }
    else if (!res.vecFailedSeq.empty())
    {
        blogError(_log, "request sync transaction error, have some failed seq,seq=%ld", info.seq.id);
        return false;
    }
    else if (res.hasError)
    {
        blogError(_log, "request sync transaction error, has some error,seq=%ld", info.seq.id);
        return false;
    }
    return true;
}
bool kdbClusterImpl::requestRollback(DBSeqID seq)
{
    if (!isNode2JoinComplete())
        return true;
    kdbRpcCompleteTransactionReq req;
    kdbRpcCompleteTransactionRes res;
    req.vecRollback.push_back(seq);
    if (!requestClient(req, res))
    {
        blogError(_log, "request rollback network failed,seq=%ld", seq.id);
        return false;
    }
    if (!res.vecFailedSeq.empty())
    {
        blogError(_log, "request rollback return failed,seq=%ld", seq.id);
        return false;
    }
    return true;
}
bool kdbClusterImpl::requestCommit(DBSeqID seq)
{
    if (!isNode2JoinComplete())
        return true;
    kdbRpcCompleteTransactionReq req;
    kdbRpcCompleteTransactionRes res;
    req.vecCommit.push_back(seq);

    if (!requestClient(req, res))
    {
        blogError(_log, "request commit failed,seq=%ld", seq.id);
        return false;
    }
    if (!res.vecFailedSeq.empty())
    {
        blogError(_log, "request commit return failed,seq=%ld", seq.id);
        return false;
    }
    return true;
}

// @return  true:changed false:no change
// 使用说明：仅单线程调用（禁止多线程调用），init阶段除外
bool kdbClusterImpl::doNodeDataState()
{
    bool hasChanged = false;
    emNodeDataState beginstate = emNodeDataState::unknown;
    emNodeDataState endstate = emNodeDataState::unknown;

    // _node1.state 仅在doNodeDataState中修改，仅通过 changeState修改
    while (true)
    {
        auto oldState = _node1.state.load();
        if (_node1.state == emNodeDataState::init)
            doNodeDataStateInit();
        if (_node1.state == emNodeDataState::joining)
            doNodeDataStateJoining();
        if (_node1.state == emNodeDataState::joined)
            doNodeDataStateJoined();
        if (_node1.state == emNodeDataState::synced)
            doNodeDataStateSynced();
        if (_node1.state == emNodeDataState::donor)
            doNodeDataStateDonor();
        if (oldState == _node1.state)
            break;
        else
        {
            if (!hasChanged)
                beginstate = oldState;
            hasChanged = true;
            endstate = _node1.state;
        }
    }
    if (hasChanged)
    {
        noticeStateChange(beginstate, endstate);
    }
    return hasChanged;
}

void kdbClusterImpl::changeState(emNodeDataState newstate, bool persistCluster)
{
    emNodeDataState oldstate;
    {
        kdbAutoLock lock(_lock);
        if (_node1.state == newstate)
            return;

        oldstate = _node1.state;
        _node1.state = newstate;
        blogInfo(_log, "change node data state,from=%s(%d),to=%s(%d)",
                 stateToString(oldstate),
                 static_cast<int>(oldstate),
                 stateToString(newstate),
                 static_cast<int>(newstate));

        if (isClientAuthed())
        {
            kdbRpcSyncStateReq req;
            req.datastate = _node1.state;

            lock.unlock();
            sendClient(req);
        }
    }
    _isClusterDataChanged = true;
    if (persistCluster && oldstate < emNodeDataState::joined && newstate >= emNodeDataState::joined)
    {
        saveClusterData();
    }
    if (oldstate != newstate)
        noticeLoopState();
}

bool kdbClusterImpl::changeStateNode2(emNodeDataState newstate)
{
    emNodeDataState oldstate;
    {
        kdbAutoLock lock(_lock);
        if (newstate == _node2.state)
            return true;
        if (newstate == emNodeDataState::donor && !_node2.isOnline)
            return false;

        oldstate = _node2.state;
        _node2.state = newstate;

        blogInfo(_log, "change node2 data state,id=%s,from=%s,to=%s",
                 _node2.nodeid.c_str(), stateToString(oldstate), stateToString(newstate));
    }

    _isClusterDataChanged = true;
    // 首次joined，立即刷新
    if (oldstate < emNodeDataState::joined && newstate >= emNodeDataState::joined)
    {
        saveClusterData();
    }
    noticeLoopState();
    return true;
}

bool kdbClusterImpl::isDeployMasterOfflineBootstrap() const
{
    return _node1.isDeployMaster
        && !_node2.endpoint.ip.empty()
        && !_node2.isOnline;
}

void kdbClusterImpl::doNodeDataStateInit()
{
    kdbAutoLock lock(_lock);
    // 单节点
    if (_node2.endpoint.ip.empty())
    {
        // 单主节点
        if (_node1.isDeployMaster)
            return changeState(emNodeDataState::joining);
        // 非主节点
        return;
    }
    // else !_cache.nodeOther.ip.empty()

    if (isDeployMasterOfflineBootstrap())
        return changeState(emNodeDataState::joining);

    if (!_rpc->hasSetClient())
    {
        _rpc->setClient(_node2.endpoint);
        return;
    }

    if (isClientAuthed())
    {
        return changeState(emNodeDataState::joining);
    }
}

void kdbClusterImpl::doNodeDataStateJoining()
{
    {
        kdbAutoLock lock(_lock);
        // 单节点
        if (_node2.endpoint.ip.empty())
        {
            // 单主节点
            if (_node1.isDeployMaster)
                changeState(emNodeDataState::joined);
            // 非主
            return;
        }

        if (isDeployMasterOfflineBootstrap())
        {
            changeState(emNodeDataState::joined);
            return;
        }

        // 部署主是权威数据源，重启后不应反向 pull 备端数据
        if (_node1.isDeployMaster)
        {
            changeState(emNodeDataState::joined);
            return;
        }

        if (!isClientAuthed())
        {
            // 部署主：备已入站上线但出站尚未认证时等待，勿回退 init（避免破坏 offline bootstrap）
            if (_node1.isDeployMaster && _node2.isOnline)
                return;
            changeState(emNodeDataState::init);
            return;
        }
    }

    int ret = requestSyncAll();
    if (ret == 0)
    {
        return changeState(emNodeDataState::joined);
    }
    // 网络问题，关闭重连即可（request内部有关闭逻辑）
    if (ret == 1)
        return;
    // 数据不一致 / 对端不同意 join：停止工作，以提醒用户及时解决（b40e75b 语义）
    if (ret > 1)
        terminateProcess(kdbFormat::format("request sync all failed,return=%d", ret));
}

void kdbClusterImpl::doNodeDataStateJoined()
{
	{
		kdbAutoLock lock(_lock);

		if (_node2.state < emNodeDataState::joined)
		{
			// 目前是单节点, 其他节点还未加入
			std::vector<TransactionInfo> data;
			if (!_db.getAllPreparedData(data))
				return;
			for (auto& info : data)
			{
				_db.commit(info.seq);
			}
			return changeState(emNodeDataState::synced);
		}

		if (!isClientAuthed())
			return;
	}

    int ret = requestSyncPrepared();
    if (ret == 0)
        return changeState(emNodeDataState::synced);
    if (ret == 1)
        return;
    if (ret > 1)
        terminateProcess(kdbFormat::format("request sync prepared failed,return=%d", ret));
}

void kdbClusterImpl::doNodeDataStateSynced()
{
    /**
     * 除重启外，不需要再降低状态
     * init初始化中，会降低状态到joined
     */
    kdbAutoLock lock(_lock);

    defer {
        // 升级时，记录下当前的sid
        if (_node1.state == emNodeDataState::donor)
            _lastDonorSid = _sidClient;
    };

    if (_node1.isSetMaster)
    {
        if (!_node2.endpoint.empty())
        {
            // 存在2节点 && 2节点未同步，此时不能写入
            if (_node2.state < emNodeDataState::synced)
                return;
            if (!isClientAuthed())
                return;

            // 2节点同步，可以向2节点请求写入
            kdbRpcChangeToMasterReq req;
            kdbRpcChangeToMasterRes res;
            if (!requestClient(req, res))
                return;
            if (!res.isAgree)
            {
                blogError(_log, "request upgrade to donor failed,node2 not aggree");
                return;
            }
            if (res.state == emNodeDataState::donor)
            {
                blogError(_log, "request upgrade to donor success,but node2 state is donor");
                return;
            }
            changeStateNode2(res.state);
            _node2.isSetMaster = false;
            _isClusterDataChanged = true;
            return changeState(emNodeDataState::donor);
        }
        // 单节点，升级可写入
        return changeState(emNodeDataState::donor);
    }
    if (_node1.isDeployMaster && _node2.endpoint.empty())
    {
        _node1.isSetMaster = true;
        _isClusterDataChanged = true;
        blogInfo(_log, "check single node,auto set to master");
        // 非主节点，即使isMaster为false也升级
        return changeState(emNodeDataState::donor);
    }
    // 非主节点，有node2，保持不变，等待工具修改状态
    return;
}

void kdbClusterImpl::doNodeDataStateDonor()
{
    kdbAutoLock lock(_lock);

    // 非主节点，需要降级
    if (!_node1.isSetMaster)
    {
        blogInfo(_log, "check set to slave,will change to synced");
        return changeState(emNodeDataState::synced);
    }

    // 单节点不需要处理
    if (_node2.endpoint.empty())
        return;

    // 连接更换，自动降级
    if (_sidClient != _lastDonorSid)
    {
        blogWarn(_log, "client session changed,from=%ld,to=%ld", _lastDonorSid, _sidClient);
        return changeState(emNodeDataState::synced);
    }
    return;
}

void kdbClusterImpl::onNode2Offline()
{
    kdbAutoLock lock(_lock);
    if (_node2.isOnline)
    {
        _node2.isOnline = false;
        blogInfo(_log, "node2 offline,nodeid=%s,ip=%s,port=%d",
                 _node2.nodeid.c_str(), _node2.endpoint.ip.c_str(), _node2.endpoint.port);
    }
    _isClusterDataChanged = true;
    if (_node2.state == emNodeDataState::donor)
    {
        changeStateNode2(emNodeDataState::synced);
    }
}
void kdbClusterImpl::terminateProcess(const string& what)
{
    _isStop = true;
    kdbProcess::getinstance().terminateSelfProcess(what);
}


void kdbClusterImpl::noticeStateChange(emNodeDataState from, emNodeDataState to)
{
    auto notice = _notice.lock();
    if (!(notice))
        return;
    notice->onClusterStateChange(getNoticeState(from), getNoticeState(to));
}

kdbClusterState kdbClusterImpl::getNoticeState(emNodeDataState state)
{
    switch (state)
    {
    case emNodeDataState::unknown:
        return kdbClusterState::NONE;
    case emNodeDataState::init:
        return kdbClusterState::NONE;
    case emNodeDataState::joining:
        return kdbClusterState::SLAVE_SYNCING;
    case emNodeDataState::joined:
        return kdbClusterState::SLAVE_SYNCING;
    case emNodeDataState::synced:
    case emNodeDataState::donor:
        break;
    default:
        blogFatal(_log, "invalid node state [%s]", stateToString(state));
        terminateProcess(kdbFormat::format("invalid node state [%s]", stateToString(state)));
    }

    if (state == emNodeDataState::synced)
    {
        if (_node1.isSetMaster)
            return kdbClusterState::MASTER_READABLE;
        return kdbClusterState::SLAVE_UNREADABLE;
    }
    if (state == emNodeDataState::donor)
    {
        if (_node1.isSetMaster)
            return kdbClusterState::MASTER_WRITABLE;
        return kdbClusterState::SLAVE_UNREADABLE;
    }
    return kdbClusterState::NONE;
}

bool kdbClusterImpl::isClientAuthed() const
{
    kdbAutoLock lock(_lock);
    if (_sidClient == 0)
        return false;
    return (_setAuthedSession.find(_sidClient) != _setAuthedSession.end());
}

bool kdbClusterImpl::isNode2JoinComplete() const
{
	return _node2.state >= emNodeDataState::joined;
}

const char* kdbClusterImpl::stateToString(emNodeDataState state) const
{
    switch (state)
    {
    case emNodeDataState::unknown:
        return "unknown";
    case emNodeDataState::init:
        return "init";
    case emNodeDataState::joining:
        return "joining";
    case emNodeDataState::joined:
        return "joined";
    case emNodeDataState::synced:
        return "synced";
    case emNodeDataState::donor:
        return "donor";
    default:
        return "unknown";
    }
}

emNodeDataState kdbClusterImpl::toState(const char *state) const
{
    if (strcmp(state, "unknown") == 0)
        return emNodeDataState::unknown;
    if (strcmp(state, "init") == 0)
        return emNodeDataState::init;
    if (strcmp(state, "joining") == 0)
        return emNodeDataState::joining;
    if (strcmp(state, "joined") == 0)
        return emNodeDataState::joined;
    if (strcmp(state, "synced") == 0)
        return emNodeDataState::synced;
    if (strcmp(state, "donor") == 0)
        return emNodeDataState::donor;
    return emNodeDataState::unknown;
}

emNodeDataState kdbClusterImpl::intToDatastate(uint8 byState) const
{
    return toNodeDataState(byState);
}

kdbClusterImpl::NodeInfo::NodeInfo()
{
    clear();
}

void kdbClusterImpl::NodeInfo::clear()
{
    nodeid.clear();
    endpoint.ip.clear();
    endpoint.port = 0;
    isSetMaster = false;
    isOnline = false;
    isDeployMaster = false;
    state = emNodeDataState::init;
}

ByteBuffer32 kdbClusterImpl::getStoreExtraInfo()
{
    StoreExtraInfo info;
    info.nodeid = _node1.nodeid;

    ByteBuffer32 bf;
    bf << info;
    return bf;
}

string kdbClusterImpl::rwstateToString(const NodeInfo &node) const
{
    if (node.isSetMaster && (node.state == emNodeDataState::donor))
        return "Writable";

    if (node.isSetMaster && (node.state >= emNodeDataState::joined))
        return "ReadOnly";

    if (node.state < emNodeDataState::joined)
        return "Syncing";
    return "UnReadable";
}

string kdbClusterImpl::getHaStatePath() const
{
    // 不再区分配置目录与运行时目录：HA 状态文件放在配置文件所在目录。
    fs::path dir = fs::path(_configPath).parent_path();
    if (dir.empty())
        dir = ".";
    return (dir / _HASTATE_CONFIG_NAME).string();
}
