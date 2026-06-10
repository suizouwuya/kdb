/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_CLUSTER_KDBRPCINTERNALPROTOCOL_H_
#define KDB_CLUSTER_KDBRPCINTERNALPROTOCOL_H_

#include <kdbprec.h>
#include <ByteBuffer32.h>

struct kdbRpcInternalHead
{
    friend class kdbRpc;
protected:
    // 0x01 : auth req(from connect)
    // 0x02 : auth response
    // 0x03 : heartbeat
    // 0x04 : request
    // 0x05 : response
    uint8 cmd;
    kdbRpcInternalHead(uint8 cmd_):cmd(cmd_),sizeBody(0){}
public:
    uint32 sizeBody;
    static uint32 size() { return sizeof(uint8) + sizeof(uint32); }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcInternalHead& head)
    {
        bf << head.cmd << head.sizeBody;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcInternalHead& head)
    {
        bf >> head.cmd >> head.sizeBody;
        return bf;
    }
};
struct kdbRpcInternalAuthReq : kdbRpcInternalHead
{
    kdbRpcInternalAuthReq():kdbRpcInternalHead(0x01){}
    string  nodeid;
    string  clusterid;
    uint32 size() const { return kdbRpcInternalHead::size()+ByteBuffer32::sizeOf(nodeid, clusterid); }
    static uint8 getcmd() { return 0x01; }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcInternalAuthReq& req)
    {
        bf << static_cast<const kdbRpcInternalHead&>(req);
        bf << req.nodeid << req.clusterid;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcInternalAuthReq& req)
    {
        bf >> static_cast<kdbRpcInternalHead&>(req);
        bf >> req.nodeid >> req.clusterid;
        return bf;
    }
};
struct kdbRpcInternalAuthResponse : kdbRpcInternalHead
{
    kdbRpcInternalAuthResponse():kdbRpcInternalHead(0x02),succ(false){}
    bool    succ;
    string  err; // set if succ==false
    string  nodeid;
    uint32 size() const { return kdbRpcInternalHead::size()+ByteBuffer32::sizeOf(succ, err, nodeid); }
    static uint8 getcmd() { return 0x02; }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcInternalAuthResponse& resp)
    {
        bf << static_cast<const kdbRpcInternalHead&>(resp);
        bf << resp.succ << resp.err << resp.nodeid;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcInternalAuthResponse& resp)
    {
        bf >> static_cast<kdbRpcInternalHead&>(resp);
        bf >> resp.succ >> resp.err >> resp.nodeid;
        return bf;
    }
};
struct kdbRpcInternalHeartbeat : kdbRpcInternalHead
{
    kdbRpcInternalHeartbeat():kdbRpcInternalHead(0x03){}
    uint32 size() const { return kdbRpcInternalHead::size(); }
    static uint8 getcmd() { return 0x03; }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcInternalHeartbeat& hb)
    {
        bf << static_cast<const kdbRpcInternalHead&>(hb);
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcInternalHeartbeat& hb)
    {
        bf >> static_cast<kdbRpcInternalHead&>(hb);
        return bf;
    }
};
struct kdbRpcInternalRequest : kdbRpcInternalHead
{
    kdbRpcInternalRequest():kdbRpcInternalHead(0x04),reqid(0){}
    uint64  reqid;
    ByteBuffer32 bf; // kdbRpcRequestHead + xxxx
    uint32 size() const { return kdbRpcInternalHead::size()+sizeof(reqid)+bf.size(); }
    static uint8 getcmd() { return 0x04; }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcInternalRequest& req)
    {
        bf << static_cast<const kdbRpcInternalHead&>(req);
        bf << req.reqid << req.bf;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcInternalRequest& req)
    {
        bf >> static_cast<kdbRpcInternalHead&>(req);
        bf >> req.reqid >> req.bf;
        return bf;
    }
};
struct kdbRpcInternalResponse : kdbRpcInternalHead
{
    kdbRpcInternalResponse():kdbRpcInternalHead(0x05),reqid(0){}
    uint64  reqid;
    ByteBuffer32 bf;
    uint32 size() const { return kdbRpcInternalHead::size()+sizeof(reqid)+bf.size(); }
    static uint8 getcmd() { return 0x05; }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbRpcInternalResponse& resp)
    {
        bf << static_cast<const kdbRpcInternalHead&>(resp);
        bf << resp.reqid << resp.bf;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbRpcInternalResponse& resp)
    {
        bf >> static_cast<kdbRpcInternalHead&>(resp);
        bf >> resp.reqid >> resp.bf;
        return bf;
    }
};



#endif /* KDB_CLUSTER_KDBRPCINTERNALPROTOCOL_H_ */
