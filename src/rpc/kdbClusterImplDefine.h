/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_CLUSTER_KDBCLUSTERIMPLDEFINE_H_
#define KDB_CLUSTER_KDBCLUSTERIMPLDEFINE_H_

#include <kdbprec.h>

/**
节点数据状态：
    init
        刚初始化
    joining
        已连接并认证成功
    redo syncing:
        需要同步数据，同步数据中
        单节点&&isDeployMaster=master节点：跳过
    joined
        加入集群成功（已完成初步数据同步）
    SYNCED
        已经同步数据，不提供读写服务，但随时可提供读写服务
        TO joined：
            重启服务
        TO Donor
            外部设置为master
    Donor
        提供读写服务
        TO SYNCED:
            外部设置为slave
*/
enum class emNodeDataState : uint8 {
    unknown = 0,
    // 刚初始化
    // to joining: 需要连接&连接+认证成功
    // to synced: 单deploy master节点
    init = 1,
    // 已连接并认证成功
    // 需要同步数据，同步数据中
    // 单节点&&isDeployMaster=master节点：跳过
    joining = 2,
    // 加入集群成功（已完成初步数据同步）
    // 这是个特殊标志，这个操作后需要立即同步状态到其他节点
    // 特殊情况：如果node1:joining -> joined
    //              node2 没有记录到node1 joined
    //              重启后，node1同步数据给node2时，由于node2中已经记录了node1，所以node2直接同步信息给node1覆盖即可
    // to synced: prepared事务处理完成
    joined = 3,
    // 已经同步数据，不提供读写服务，但随时可提供读写服务
    // to joined: 重启服务
    // to donor: 外部设置为master
    synced = 4,
    // 提供读写服务
    // to synced: 外部设置为slave
    // to joined: 重启服务
    donor = 5,
};
inline uint8 toUint8(const emNodeDataState& state)
{
    return (uint8)state;
}
inline emNodeDataState toNodeDataState(uint8 state)
{
    if (state > (uint8)emNodeDataState::donor) return emNodeDataState::unknown;
    return (emNodeDataState)state;
}

inline ByteBuffer32& operator<<(ByteBuffer32& bf, const emNodeDataState& state)
{
    bf << toUint8(state);
    return bf;
}
inline ByteBuffer32& operator>>(ByteBuffer32& bf, emNodeDataState& state)
{
    uint8 state8;
    bf >> state8;
    state = toNodeDataState(state8);
    return bf;
}

struct ClusterNodeInfo
{
    string  nodeid;
    string  ip;
    uint16  port;
    // 只要 master，数据一定同步完成了
    bool    isMaster;
    bool    isOnline;
    // 是否成功加入过
    // 只要成功加入过，数据就同步过一次，只需要合并prepared数据就可以了
    //  self-isJoined: 是否曾经加入过(包含自己是否曾经成为独立的主节点)
    bool    isJoined;
    // 是否保持数据同步, 只要掉线就设置为不同步
    bool    isKeepSyncing;
    bool    isDeployMaster;

    emNodeDataState datastate;
    ClusterNodeInfo()
             :port(0),
              isMaster(false),
              isOnline(0),
              isJoined(false),
              isKeepSyncing(false),
              isDeployMaster(false),
              datastate(emNodeDataState::init)
    {}
    bool empty() const { return ip.empty(); }
};




#endif /* KDB_CLUSTER_KDBCLUSTERIMPLDEFINE_H_ */
