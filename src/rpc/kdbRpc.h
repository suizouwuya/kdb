/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_CLUSTER_KDBRPC_H_
#define KDB_CLUSTER_KDBRPC_H_

#include <kdbprec.h>
#include <type_traits>
#include <ByteBuffer32.h>
#include <blog.h>
#include <kdbLock.h>
#include <kdbServer.h>
#include <kdbClient.h>
#include <unordered_set>
#include <kdbEventPoll.h>
#include <type_traits>
#include <kdbRpcInternalProtocol.h>
#include <kdbProcess.h>
#include <kdbFormat.h>

struct kdbRpcRequestHead
{
    friend class kdbRpc;
    uint16  cmd;
protected:
    kdbRpcRequestHead() = delete;
    // 如：0x0100 0x0200
    kdbRpcRequestHead(uint16 cmd_):cmd(cmd_){}
public:
    uint16 getcmd() const { return cmd; }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcRequestHead& head)
    {
        bf << head.cmd;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcRequestHead& head)
    {
        bf >> head.cmd;
        return bf;
    }
};

class kdbIRpcRequestCallback
{
public:
    virtual ~kdbIRpcRequestCallback(){}
    virtual uint64 getReqestId() const = 0;
    virtual uint64 getsid() const = 0;
    template <typename T>
    bool sendResponse(T& to) {
        ByteBuffer32 bf;
        bf << to;
        return sendResponseBf(bf);
    }
protected:
    virtual bool sendResponseBf(ByteBuffer32& bf) = 0;
};

class kdbRpcNotice : public kdbEnableSharedFromThis<kdbRpcNotice>
{
    friend class kdbRpc;
private:
    virtual void onClientConnect(uint64 sid, const kdbEndpoint&) = 0;
    virtual void onServerConnect(uint64 sid, const kdbEndpoint&) = 0;
    virtual void onServerDisconnect(uint64 sid, const kdbEndpoint&) = 0;
    virtual void onClientDisconnect(uint64 sid, const kdbEndpoint&) = 0;
};

class kdbRpc : public kdbIServerNotice, public kdbIClientNotice, public kdbISessionNotice
{
    friend class kdbRpcRequstCallback;

    kdbRpc();
public:
    virtual ~kdbRpc();
    static std::shared_ptr<kdbRpc> createRpc();

    // 服务使用该接口
    bool init(const string& clusterid, const string& nodeid, const kdbEndpoint& bindAddr, const kdbEndpoint& connectAddr);
    // 工具使用该接口
    bool init(const string& clusterid, const kdbEndpoint& connectAddr);
    bool run();
    void stop();

    bool hasSetClient();
    bool setClient(const kdbEndpoint& endpoint);
    void closeSession(uint64 sid);

    bool registeRpcNotice(std::shared_ptr<kdbRpcNotice> notice);
    // kdbRpcRequestHead必须为TRequest第一个基类
    // @param   func    函数指针, 返回值为bool, 如果返回false, 则关闭连接
    template <typename TClass, typename TRequest>
    bool registeRequest(bool (TClass::*func)(kdbIRpcRequestCallback*, TRequest&), TClass* p)
    {
        static_assert(std::is_base_of<kdbRpcRequestHead, TRequest>::value,
                      "TRequest must derive from kdbRpcRequestHead");

        TRequest reqTmp;
        return registerRequestImpl(reqTmp.getcmd(), [p, func, this](kdbIRpcRequestCallback* pcb, ByteBuffer32& bf)->bool{
            TRequest req;
            if (!readBytebuffer(bf, req)) {
                blogError(_log, "read bytebuffer failed,type=%s,cmd=%X",
                          typeid(TRequest).name(), req.getcmd());
                return false;
            }
            try {
                return (p->*func)(pcb, req);
            } catch (std::exception& e) {
                blogError(_log, "call func failed,type=%s,cmd=%X,exception=%s",
                          typeid(TRequest).name(), req.getcmd(), e.what());
                return false;
            }
        });
    }

    // @param   sid 0:auto select client's session
    template <typename T>
    bool send(T& req, uint64 sid=0) {
        ByteBuffer32 bf;
        bf << req;
        blogTrace(_log, "send,cmd=%04X,sid=%ld", req.cmd, sid);
        return sendRpcBytebuffer(bf, sid);
    }
    // 超时时间默认10秒
    template <typename TReq, typename TRes>
    bool request(TReq& req, TRes& res, uint64 sid=0) {
        ByteBuffer32 bfReq;
        ByteBuffer32 bfRes;
        bfReq << req;
        blogTrace(_log, "request,cmd=%04X,sid=%ld", req.cmd, sid);
        if (!sendRequestRpcBytebuffer(bfReq, bfRes, sid))
            return false;
        if (!readBytebuffer(bfRes, res))
        {
            kdbProcess::getinstance().terminateSelfProcess(
                kdbFormat::format("request response protocol not match,cmd=%04X,sid=%lu,resType=%s",
                                 req.cmd, sid, typeid(TRes).name()),
                true);
            return false;
        }
        return true;
    }

private: // 继承
    // kdbIServerNotice
    // session如需保存，请使用weak_ptr
    virtual void onServerConnected(std::shared_ptr<kdbSession> session) override;
    // kdbIClientNotice
    // session如需保存，请使用weak_ptr
    virtual void onClientConnected(std::shared_ptr<kdbSession> session) override;
    // kdbISessionNotice
    // @param   bfRecv  可以随意使用
    virtual void onSessionRecv(kdbSession*, ByteBuffer32& bfRecv) override;
    virtual void onSessionClose(kdbSession*) override;

private: //业务
    struct SessionInfo
    {
        std::shared_ptr<kdbSession> session;
        bool    isServer;
        bool    isAuth;
        string  nodeid;
        ByteBuffer32    bfRecv;
        SessionInfo():isServer(false),isAuth(false){}
    };

    class kdbRpcRequstCallback : public kdbIRpcRequestCallback
    {
        kdbRpc* _rpc;
        uint64  _sid;
        uint64  _reqid;
        bool    _hasResponse = false;
    protected:
        virtual bool sendResponseBf(ByteBuffer32& bf) override {
            if (_rpc == NULL)
                return false;
            if (_hasResponse) {
                blogError(_log, "repeate send response");
                return false;
            }
            _hasResponse = true;
            return _rpc->sendResponse(_sid, _reqid, bf);
        }
    public:
        kdbRpcRequstCallback():_rpc(NULL),_sid(0),_reqid(0){}
        kdbRpcRequstCallback(uint64 sid, uint64 reqid, kdbRpc* rpc)
                : _rpc(rpc), _sid(sid), _reqid(reqid) {}
        virtual uint64 getReqestId() const override {
            return _reqid;
        }
        virtual uint64 getsid() const override {
            return _sid;
        }
    };

    bool registerRequestImpl(uint16 cmd, std::function<bool(kdbIRpcRequestCallback*,ByteBuffer32&)> f);
    void loopHeartbeat();
    void sendHeartbeat();

    bool sendResponse(uint64 sid, uint64 reqid, ByteBuffer32& bf);

    std::shared_ptr<SessionInfo> findAuthedPtrSession(uint64 sid);
    std::shared_ptr<SessionInfo> findPtrSession(uint64 sid);
    bool sendRpcBytebuffer(ByteBuffer32& bf, uint64 sid=0);
    bool sendRequestRpcBytebuffer(ByteBuffer32& bfReq, ByteBuffer32& bfRes, uint64 sid=0);

    uint64 nextRequestId();

    bool handleSessionRecv(kdbSession* p, ByteBuffer32 &bfRecv);
    bool handleRecv(kdbSession* p, SessionInfo& info, kdbRpcInternalHead& head);
    bool handleRecvRequest(kdbSession* p, kdbRpcInternalRequest& req);

    bool setClient(const char* ip, uint16 port);

private: // 工具
    template <typename T>
    bool readBytebuffer(ByteBuffer32& bf, T& to) {
        try {
            bf >> to;
            return true;
        } catch (ByteBufferException32& e) {
            blogError(_log, "read ByteBuffer failed,type is [%s],exception=%s",
                      typeid(T).name(), e.what());
            return false;
        }
    }
    template <typename T>
    bool sendInternalRequest(kdbSession* p, T& to) {
        static_assert(std::is_base_of<kdbRpcInternalHead, T>::value,
                      "TRequest must derive from kdbRpcInternalHead");

        kdbRpcInternalHead* head = static_cast<kdbRpcInternalHead*>(&to);
        // 先以占位值序列化，再用真实序列化字节数回填 sizeBody。
        // 不依赖手维护的 T::size()：嵌套 ByteBuffer32 的长度前缀宽度(size_t)易被漏算，
        // 一旦 sizeBody 偏小，接收端在大消息边界处会误判"收齐"而越界解析/断连。
        head->sizeBody = 0;

        ByteBuffer32 bf;
        bf << to;

        const uint32 headSize = kdbRpcInternalHead::size();
        if (bf.size() < headSize) {
            blogError(_log, "internal frame too small,size=%lu", (unsigned long)bf.size());
            return false;
        }
        const uint32 realSizeBody = static_cast<uint32>(bf.size() - headSize);
        head->sizeBody = realSizeBody; // 保持对象与线缆字节一致
        // sizeBody 字段位于 head 内 cmd(uint8) 之后；与 operator<< 一致用 EncodeFixed32 写回
        unsigned char enc[sizeof(uint32)];
        EncodeFixed32(enc, realSizeBody);
        bf.put(sizeof(uint8), enc, sizeof(enc));

        return p->send(bf);
    }

private:
    static blog*    _log;

    std::recursive_mutex    _lock;
    kdbEndpoint             _bindAddr;
    kdbEndpoint             _connectAddr;
    bool                    _isInit;
    bool                    _isRun;
    string                  _clusterid;
    string                  _nodeid;

    std::shared_ptr<kdbServer>  _server;
    std::shared_ptr<kdbClient>  _client;
    std::weak_ptr<kdbRpcNotice> _notice;

    // <sid, >
    std::unordered_map<uint64, std::shared_ptr<SessionInfo>> _mapPtrSession;

    std::thread _thrHeartbeat;
    bool        _isStop;

    struct ResponseInfo
    {
        std::shared_ptr<kdbEventModel>   event;
        ByteBuffer32    bfResponse;
        uint64          sid;
    };
    // <reqid, >
    std::unordered_map<uint64, std::shared_ptr<ResponseInfo>>   _mapResponse;

    uint64  _nextRequestId;
    uint32  _tmoutWait;

    // kdbRpcRequstCallback
    typedef std::function<bool (kdbIRpcRequestCallback*, ByteBuffer32&)> TypeFuncRequestCallback;
    typedef std::shared_ptr<TypeFuncRequestCallback> TypePtrFuncRequestCallback;
    std::unordered_map<uint16, TypePtrFuncRequestCallback>  _mapRequestCallback;
    kdbLock _lockRequestCallback;
};


#endif /* KDB_CLUSTER_KDBRPC_H_ */
