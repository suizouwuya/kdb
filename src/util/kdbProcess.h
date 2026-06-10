/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBPROCESS_H_
#define KDB_UTIL_KDBPROCESS_H_

#include <blog.h>

class kdbProcess
{
    kdbProcess();
    virtual ~kdbProcess();
public:
    static kdbProcess& getinstance();
    // @param withCore  true: abort() 产生 core（需 ulimit -c unlimited 等系统配置）
    void terminateSelfProcess(string result, bool withCore = false);

private:
    void runStop();

private:
    blog*       _log;
};

#endif /* KDB_UTIL_KDBPROCESS_H_ */
