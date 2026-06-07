/******************************************************************************
 * Copyright (c) 2026 kdb. All rights reserved.
 *
 * For learning and communication only.
 ******************************************************************************/
#include "kdbClusterConfig.h"
#include <kdbFormat.h>

kdbClusterConfig::kdbClusterConfig()
{
    isDeployMaster = false;
}

kdbClusterConfig::~kdbClusterConfig()
{
}

kdbClusterConfig& kdbClusterConfig::getinstance()
{
    static kdbClusterConfig s_instance;
    return s_instance;
}

string kdbClusterConfig::str() const
{
    return kdbFormat::format("clusterid=%s,nodeid=%s,is deploy master=%d,bind endpoint=%s,connect endpoint=%s",
            clusterid.c_str(), nodeid.c_str(), isDeployMaster,
            bindEndpoint.str().c_str(), connectEndpoint.str().c_str());
}
