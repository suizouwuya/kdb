/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbRpc.h"
#include <blogger.h>
#include <kdbEpollServer.h>
#include "kdbRpcInternalProtocol.h"
#include <defer.h>
#include <kdbEventPoll.h>
#include <kdbProcess.h>

blog* kdbRpc::_log = blogger::getinstance();

kdbRpc::kdbRpc()
{
    _isStop = false;
    _nextRequestId = 1;
    _tmoutWait = 30;
    _isInit = false;
    _isRun = false;
}

kdbRpc::~kdbRpc()
{
    stop();

    if (_thrHeartbeat.joinable())
    {
        _thrHeartbeat.join();
    }
}

std::shared_ptr<kdbRpc> kdbRpc::createRpc()
{
    return std::shared_ptr<kdbRpc>(new kdbRpc);
}

bool kdbRpc::init(const string& clusterid, const kdbEndpoint& connectAddr)
{
    return init(clusterid, "", kdbEndpoint(), connectAddr);
}
bool kdbRpc::init(const string& clusterid, const string& nodeid, const kdbEndpoint& bindAddr, const kdbEndpoint& connectAddr)
{
    {
        auto& epoll = kdbEpollServer::getinstance();
        if (!epoll.isInit())
        {
            if (!epoll.init())
                return false;
        }
    }

    kdbAutoLock lock(_lock);
    if (_isInit)
    {
        blogError(_log, "repeate init");
        return false;
    }

    _isInit = true;

    _clusterid = clusterid;
    _nodeid = nodeid;
    _bindAddr = bindAddr;
    _connectAddr = connectAddr;

    if (!bindAddr.empty())
    {
        blogInfo(_log, "begin listern,ip=%s,port=%d", bindAddr.ip.c_str(), bindAddr.port);
        _server = kdbServer::createServer(bindAddr.ip, bindAddr.port);
        if (!_server)
        {
            blogError(_log, "create server failed");
            return false;
        }
        if (!_server->registerSessionNotice(kdbIServerNotice::shared_from_this()))
            return false;
    }
    if (!connectAddr.empty())
    {
        auto& addr = connectAddr;
        if (!setClient(addr))
            return false;
    }

    return true;
}

bool kdbRpc::run()
{
    {
        auto& epoll = kdbEpollServer::getinstance();
        if (!epoll.hasRun())
        {
            if (!epoll.run())
                return false;
        }
    }
    kdbAutoLock lock(_lock);
    if (_isRun)
    {
        blogError(_log, "already run");
        return false;
    }
    if (_isStop)
    {
        blogError(_log, "already stopped");
        return false;
    }

    _isRun = true;
    if (_server)
    {
        if (!_server->run())
            return false;
    }
    if (_client)
    {
        if (!_client->run())
            return false;
    }
    _thrHeartbeat = std::thread(&kdbRpc::loopHeartbeat, this);

    return true;
}

void kdbRpc::stop()
{
    {
        kdbAutoLock lock(_lock);
        if (_isStop)
            return;
        _isStop = true;
        blogInfo(_log, "stop rpc");
    }
    {
        kdbAutoLock lock(_lockRequestCallback);
        _mapRequestCallback.clear();
    }

    if (_server)
        _server->close();
    if (_client)
        _client->stop();

    if (_thrHeartbeat.joinable())
    {
        _thrHeartbeat.join();
    }

    std::unordered_map<uint64, std::shared_ptr<ResponseInfo>> mapResponseTmp;
    {
        kdbAutoLock lock(_lock);
        mapResponseTmp.swap(_mapResponse);
    }
    for (auto& v : mapResponseTmp)
    {
        v.second->event->notice();
    }
}

bool kdbRpc::registerRequestImpl(uint16 cmd,
                                 std::function<bool(kdbIRpcRequestCallback*,ByteBuffer32&)> f)
{
    kdbAutoLock lock(_lockRequestCallback);
    auto it = _mapRequestCallback.find(cmd);
    if (it != _mapRequestCallback.end())
    {
        blogError(_log, "cmd repeate registered,cmd=%X", cmd);
        return false;
    }
    _mapRequestCallback.emplace(cmd, std::make_shared<TypeFuncRequestCallback>(f));
    return true;
}

void kdbRpc::onServerConnected(std::shared_ptr<kdbSession> session)
{
    auto sid = session->sid();

    blogDebug(_log, "server connect,sid=%ld,ip=%s,port=%d",
              session->sid(), session->getendpoint().ip.c_str(),
              session->getendpoint().port);
    {
        kdbAutoLock lock(_lock);
        auto ptr = findPtrSession(sid);
        if (ptr)
        {
            blogWarn(_log, "repeated session id,id=%ld", sid);
            return;
        }
        SessionInfo info;
        info.session = session;
        info.isServer = true;

        _mapPtrSession.emplace(sid, std::make_shared<SessionInfo>(info));
    }

    if (!session->registerNotice(kdbISessionNotice::shared_from_this()))
    {
        blogError(_log, "register notice failed");

        closeSession(sid);
        return;
    }
}

void kdbRpc::onClientConnected(std::shared_ptr<kdbSession> session)
{
    auto sid = session->sid();

    blogDebug(_log, "client connect,sid=%ld,ip=%s,port=%d",
              session->sid(), session->getendpoint().ip.c_str(),
              session->getendpoint().port);
    {
        kdbAutoLock lock(_lock);
        auto ptr = findPtrSession(sid);
        if (ptr)
        {
            blogWarn(_log, "repeated session id,id=%ld", sid);
            return;
        }
        SessionInfo info;
        info.session = session;
        info.isServer = false;

        _mapPtrSession.emplace(sid, std::make_shared<SessionInfo>(info));
    }
    if (!session->registerNotice(kdbISessionNotice::shared_from_this()))
    {
        blogError(_log, "register notice failed");
        closeSession(sid);
        return;
    }

    {
        kdbRpcInternalAuthReq req;
        req.clusterid = _clusterid;
        req.nodeid = _nodeid;
        sendInternalRequest(session.get(), req);
    }
}

void kdbRpc::onSessionRecv(kdbSession* p, ByteBuffer32 &bfRecv)
{
    if (!handleSessionRecv(p, bfRecv))
    {
        p->close();
    }
}

void kdbRpc::onSessionClose(kdbSession* p)
{
    auto sid = p->sid();
    blogDebug(_log, "session close,sid=%ld,ip=%s,port=%d",
              p->sid(), p->getendpoint().ip.c_str(),
              p->getendpoint().port);
    bool wasOutboundClient = false;
    {
        kdbAutoLock lock(_lock);
        auto it = _mapPtrSession.find(sid);
        if (it != _mapPtrSession.end())
        {
            bool isServer = it->second->isServer;
            wasOutboundClient = !isServer;
            _mapPtrSession.erase(it);

            auto notice = _notice.lock();
            if (notice)
            {
                lock.unlock();

                if (isServer)
                    notice->onServerDisconnect(sid, p->getendpoint());
                else
                    notice->onClientDisconnect(sid, p->getendpoint());
            }
        }
    }
    if (wasOutboundClient)
    {
        kdbAutoLock lock(_lock);
        if (_client)
            _client->kickReconnect();
    }

    {
        kdbAutoLock lock(_lock);
        for (auto& v : _mapResponse)
        {
            if (v.second->sid != sid)
                continue;
            v.second->event->notice();
        }
    }
}

void kdbRpc::loopHeartbeat()
{
    blogDebug(_log, "begin rpc loop heart beat");
    defer {
        blogDebug(_log, "end rpc loop heart beat");
        if (!_isStop)
            kdbProcess::getinstance().terminateSelfProcess("dbprc loop heartbeat end error");
    };

    while (!_isStop)
    {
        sendHeartbeat();

        // 每3秒发送一次心跳
        for (int i=0; i<6 && !_isStop; i++)
        {
            ::Sleep(500);
        }
    }
}
void kdbRpc::sendHeartbeat()
{
    std::vector<std::shared_ptr<kdbSession>> vecSession;
    {
        kdbAutoLock lock(_lock);

        for (auto& v : _mapPtrSession)
        {
            // 未认证的不发送心跳
            if (!v.second->isAuth)
                continue;
            vecSession.push_back(v.second->session);
        }
    }

    kdbRpcInternalHeartbeat req;
    ByteBuffer32 bf;
    bf << req;
    for (auto& ptr : vecSession)
    {
        bf.rpos(0);
        ptr->send(bf);
    }
}

std::shared_ptr<kdbRpc::SessionInfo> kdbRpc::findAuthedPtrSession(uint64 sid)
{
    std::shared_ptr<SessionInfo> ptrEmpty;

    kdbAutoLock lock(_lock);
    if (sid != 0)
    {
        auto ptr = findPtrSession(sid);
        if (!ptr)
        {
            blogWarn(_log, "cannot found session,sid=%ld", sid);
            return ptrEmpty;
        }
        if (!ptr->isAuth)
        {
            blogWarn(_log, "session not auth,sid=%ld", sid);
            return ptrEmpty;
        }
        return ptr;
    }
    {
        std::shared_ptr<SessionInfo> ptr;
        bool isNotAuth = true;
        for (auto& v : _mapPtrSession)
        {
            auto& info = v.second;
            // 当前仅通过client发送，考虑支持client或server都可以
            if (info->isServer)
                continue;
            if (!info->isAuth)
            {
                isNotAuth = true;
                continue;
            }

            ptr = info;
        }
        if (!ptr)
        {
            if (isNotAuth)
                blogWarn(_log, "rpc client have not auth");
            else
                blogWarn(_log, "rpc client have not connect");
        }
        return ptr;
    }


}

std::shared_ptr<kdbRpc::SessionInfo> kdbRpc::findPtrSession(uint64 sid)
{
    kdbAutoLock lock(_lock);
    auto it = _mapPtrSession.find(sid);
    if (it == _mapPtrSession.end())
        return std::shared_ptr<SessionInfo>();
    return it->second;
}
bool kdbRpc::sendRpcBytebuffer(ByteBuffer32 &bf, uint64 sid/*=0*/)
{
    std::shared_ptr<kdbSession> session;
    {
        kdbAutoLock lock(_lock);
        auto ptrSessionInfo = findAuthedPtrSession(sid);
        if (!ptrSessionInfo)
            return false;

        session = ptrSessionInfo->session;
    }

    kdbRpcInternalRequest req;
    req.reqid = nextRequestId();
    req.bf.swap(bf);
    return sendInternalRequest(session.get(), req);
}

bool kdbRpc::sendRequestRpcBytebuffer(ByteBuffer32 &bfReq, ByteBuffer32 &bfRes, uint64 sidSend/*=0*/)
{
    uint64 reqid = 0;
    std::shared_ptr<ResponseInfo> ptrRes;
    defer {
        // 最后清理等待数据
        kdbAutoLock lock(_lock);
        _mapResponse.erase(reqid);
    };

    std::shared_ptr<kdbSession> ptr;
    {
        kdbAutoLock lock(_lock);
        auto ptrInfo = findAuthedPtrSession(sidSend);
        if (!ptrInfo)
            return false;
        ptr = ptrInfo->session;

        reqid = nextRequestId();
        ptrRes = std::make_shared<ResponseInfo>();
        ptrRes->sid = ptr->sid();
        ptrRes->event = kdbEventPoll::getInstance()->acquireEventModel();
        if (!ptrRes->event)
        {
            blogError(_log, "acquire event model failed");
            return false;
        }
        _mapResponse.insert(std::make_pair(reqid, ptrRes));
    }
    {
        kdbRpcInternalRequest req;
        req.reqid = reqid;
        req.bf.swap(bfReq);

        if (!sendInternalRequest(ptr.get(), req))
        {
            kdbAutoLock lock(_lock);
            _mapResponse.erase(reqid);
            return false;
        }
        blogDebug(_log, "request,sid=%ld,reqid=%ld", sidSend, reqid);
    }
    {
        if (!ptrRes->event->wait(_tmoutWait))
            return false;
        // 异常数据
        if (ptrRes->bfResponse.empty())
        {
            blogWarn(_log, "wait response is empty,sid=%ld,reqid=%ld",
                     sidSend, reqid);
            return false;
        }
        ptrRes->bfResponse.swap(bfRes);
        return true;
    }
}

bool kdbRpc::registeRpcNotice(std::shared_ptr<kdbRpcNotice> notice)
{
    kdbAutoLock lock(_lock);
    if (_notice.lock())
    {
        blogError(_log, "repeate registe rpc notice");
        return false;
    }
    _notice = notice;
    return true;
}

bool kdbRpc::sendResponse(uint64 sid, uint64 reqid, ByteBuffer32 &bf)
{
    blogTrace(_log, "response,sid=%ld,reqid=%ld", sid, reqid);
    std::shared_ptr<kdbSession> ptr;
    {
        kdbAutoLock lock(_lock);
        auto ptrinfo = findAuthedPtrSession(sid);
        if (!ptrinfo)
            return false;
        if (ptrinfo)
        {

        }

        ptr = ptrinfo->session;
    }

    kdbRpcInternalResponse res;
    res.reqid = reqid;
    res.bf.swap(bf);
    return sendInternalRequest(ptr.get(), res);
}

uint64 kdbRpc::nextRequestId()
{
    kdbAutoLock lock(_lock);
    return _nextRequestId++;
}

bool kdbRpc::handleSessionRecv(kdbSession* p, ByteBuffer32 &bfRecv)
{
    auto sid = p->sid();
    blogTrace(_log, "---jia--- recv,size=%ld", bfRecv.size());

    {
        kdbAutoLock lock(_lock);
        auto ptr = findPtrSession(sid);
        if (!ptr)
            return false;

        SessionInfo& info = *ptr;
        info.bfRecv.append(bfRecv.contents(), bfRecv.size());
    }

    while (true)
    {
        kdbAutoLock lock(_lock);
        auto ptr = findPtrSession(sid);
        if (!ptr)
            return false;
        SessionInfo& info = *ptr;

        auto rposBegin = info.bfRecv.rpos();

        if (info.bfRecv.rpos() + kdbRpcInternalHead::size() > info.bfRecv.size())
        {
            info.bfRecv.rpos(rposBegin);
            return true; // head不足
        }
        kdbRpcInternalHead head(0x00);
        if (!readBytebuffer(info.bfRecv, head))
        {
            blogError(_log, "analyze rpc internal head failed,sid=%ld", p->sid());
            return false;
        }
        if (info.bfRecv.rpos() + head.sizeBody > info.bfRecv.size())
        {
            info.bfRecv.rpos(rposBegin);
            return true; // body接收内容不足，等待下一次
        }
        info.bfRecv.rpos(rposBegin);

        // 不变式：一帧解析完后实际消费字节必须等于 head + sizeBody。
        // 不符说明发送端帧长(sizeBody)与线缆字节不一致，立即断连以尽早暴露问题，
        // 避免错位字节流被后续帧当作合法数据解析(产生越界长度等隐蔽损坏)。
        const size_t expectedEnd = rposBegin + kdbRpcInternalHead::size() + head.sizeBody;

        if (head.cmd == kdbRpcInternalRequest::getcmd())
        {
            if (!info.isAuth)
            {
                blogError(_log, "not auth,sid=%ld, cmd=%X", p->sid(), head.cmd);
                return false;
            }
            kdbRpcInternalRequest req;
            if (!readBytebuffer(info.bfRecv, req))
                return false;

            if (info.bfRecv.rpos() != expectedEnd)
            {
                blogError(_log, "frame size mismatch,sid=%ld,cmd=%X,consumed=%lu,expected=%lu",
                          p->sid(), head.cmd,
                          (unsigned long)(info.bfRecv.rpos() - rposBegin),
                          (unsigned long)(kdbRpcInternalHead::size() + head.sizeBody));
                return false;
            }

            lock.unlock();

            // 只有request特殊，这里有回调，可能会阻塞
            if (!handleRecvRequest(p, req))
                return false;
            continue;
        }
        else
        {
            if (!handleRecv(p, info, head))
                return false;

            if (info.bfRecv.rpos() != expectedEnd)
            {
                blogError(_log, "frame size mismatch,sid=%ld,cmd=%X,consumed=%lu,expected=%lu",
                          p->sid(), head.cmd,
                          (unsigned long)(info.bfRecv.rpos() - rposBegin),
                          (unsigned long)(kdbRpcInternalHead::size() + head.sizeBody));
                return false;
            }

            if (head.cmd == kdbRpcInternalAuthReq::getcmd() ||
                    head.cmd == kdbRpcInternalAuthResponse::getcmd())
            {
                auto notice = _notice.lock();
                lock.unlock();

                if (notice)
                {
                    if (info.isServer)
                        notice->onServerConnect(p->sid(), p->getendpoint());
                    else
                        notice->onClientConnect(p->sid(), p->getendpoint());
                }
            }
            continue;
        }
    }
}

bool kdbRpc::handleRecv(kdbSession* p, SessionInfo& info, kdbRpcInternalHead& head)
{
    blogTrace(_log, "---jia--- recv,sid=%ld,cmd=%d", p->sid(), head.cmd);
    if (head.cmd == kdbRpcInternalAuthReq::getcmd())
    {
        if (info.isAuth)
        {
            blogError(_log, "repeate auth,sid=%ld", p->sid());
            return false;
        }
        kdbRpcInternalAuthReq req;
        if (!readBytebuffer(info.bfRecv, req))
        {
            blogError(_log, "analyze to kdbRpcInternalAuthReq failed");
            return false;
        }
        kdbRpcInternalAuthResponse res;
        res.succ = false;
        if (req.clusterid != _clusterid)
        {
            res.err = "clusterid not match";
            sendInternalRequest(p, res);
            return false;
        }
        if (req.nodeid == _nodeid)
        {
            res.err = "repeate nodeid";
            sendInternalRequest(p, res);
            return false;
        }
        res.succ = true;
        res.nodeid = _nodeid;
        sendInternalRequest(p, res);
        info.isAuth = true;
        info.nodeid = req.nodeid;

        return true;
    }
    if (head.cmd == kdbRpcInternalAuthResponse::getcmd())
    {
        if (info.isAuth)
        {
            blogError(_log, "repeate auth response,sid=%ld", p->sid());
            return false;
        }
        kdbRpcInternalAuthResponse req;
        if (!readBytebuffer(info.bfRecv, req))
        {
            blogError(_log, "analyze to kdbRpcInternalAuthResponse failed");
            return false;
        }
        if (!req.succ)
        {
            blogError(_log, "auth failed,sid=%ld,error=%s", p->sid(), req.err.c_str());
            return false;
        }
        info.isAuth = true;
        info.nodeid = req.nodeid;

        return true;
    }
    if (head.cmd == kdbRpcInternalHeartbeat::getcmd())
    {
        kdbRpcInternalHeartbeat req;
        if (!readBytebuffer(info.bfRecv, req))
        {
            blogError(_log, "analyze to kdbRpcInternalHeartbeat failed");
            return false;
        }
        return true;
    }
    if (!info.isAuth)
    {
        blogError(_log, "not auth,sid=%ld, cmd=%X", p->sid(), head.cmd);
        return false;
    }
    if (head.cmd == kdbRpcInternalResponse::getcmd())
    {
        kdbRpcInternalResponse reqInternal;
        if (!readBytebuffer(info.bfRecv, reqInternal))
            return false;
        blogDebug(_log, "recv response,sid=%ld,reqid=%ld", p->sid(), reqInternal.reqid);

        auto it = _mapResponse.find(reqInternal.reqid);
        if (it != _mapResponse.end())
        {
            it->second->bfResponse.swap(reqInternal.bf);
            it->second->event->notice();
        }
        return true;
    }
    else
    {
        blogError(_log, "invalid rpc internal command,sid=%ld,cmd=%X", p->sid(), head.cmd);
        return false;
    }
}

bool kdbRpc::handleRecvRequest(kdbSession* p, kdbRpcInternalRequest& reqInternal)
{
    kdbRpcRequestHead req(0x00);
    if (!readBytebuffer(reqInternal.bf, req))
    {
        blogError(_log, "analyze failed,sid=%ld,cmd=%X,reqid=%ld", p->sid(), reqInternal.cmd, reqInternal.reqid);
        return false;
    }
    blogTrace(_log, "recv request,sid=%ld,cmd=%04X,reqid=%ld",
              p->sid(), req.getcmd(), reqInternal.reqid);
    reqInternal.bf.rpos(0);

    TypePtrFuncRequestCallback ptrFunc;
    {
        kdbAutoLock lock(_lockRequestCallback, LockType::READ);
        auto it = _mapRequestCallback.find(req.getcmd());
        if (it == _mapRequestCallback.end())
        {
            blogError(_log, "not found request callback,sid=%ld,cmd=%X,reqid=%ld", p->sid(), req.getcmd(), reqInternal.reqid);
            return false;
        }
        ptrFunc = it->second;
        lock.unlock();
    }

    kdbRpcRequstCallback cb(p->sid(), reqInternal.reqid, this);
    if (!(*ptrFunc)(&cb, reqInternal.bf))
    {
        blogError(_log, "deal request failed,sid=%ld,cmd=%X,reqid=%ld", p->sid(), req.getcmd(), reqInternal.reqid);
        return false;
    }
    return true;
}

bool kdbRpc::hasSetClient()
{
    kdbAutoLock lock(_lock);
    return (_client.get() != NULL);
}

bool kdbRpc::setClient(const char *ip, uint16 port)
{
    kdbAutoLock lock(_lock);
    if (_client)
    {
        blogError(_log, "already set client");
        return false;
    }
    blogInfo(_log, "begin connect,ip=%s,port=%d", ip, port);
    _client = kdbClient::createClient(ip, port);
    if (!_client)
    {
        blogError(_log, "create client failed");
        return false;
    }
    if (!_client->registerNotice(kdbIClientNotice::shared_from_this()))
        return false;
    if (_isRun)
    {
        if (!_client->run())
            return false;
    }
    return true;
}

bool kdbRpc::setClient(const kdbEndpoint& edp)
{
    return setClient(edp.ip.c_str(), edp.port);
}

void kdbRpc::closeSession(uint64 sid)
{
    kdbAutoLock lock(_lock);
    auto it = _mapPtrSession.find(sid);
    if (it == _mapPtrSession.end())
        return;

    auto ptr = it->second;
    _mapPtrSession.erase(it);

    ptr->session->close();
}
