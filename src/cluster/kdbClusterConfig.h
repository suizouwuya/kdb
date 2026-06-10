/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_CLUSTER_KDBCLUSTERCONFIG_H_
#define KDB_CLUSTER_KDBCLUSTERCONFIG_H_

#include <kdbprec.h>
#include <NetSystem.h>


class kdbClusterConfig
{
    kdbClusterConfig();
    virtual ~kdbClusterConfig();
public:
    static kdbClusterConfig& getinstance();

    string str() const;

public:
    std::string     clusterid; // 集群ID，当前设置为部署时master节点的节点ID
    std::string     nodeid; // 当前节点ID
    bool            isDeployMaster;

    // 需要监听的地址, 不为空
    kdbEndpoint                 bindEndpoint;
    // 需要连接的地址,一定不等于bindEndpoint
    kdbEndpoint                 connectEndpoint;

    std::string     dbpath;
};

#endif /* KDB_CLUSTER_KDBCLUSTERCONFIG_H_ */
