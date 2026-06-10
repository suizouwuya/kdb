/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBTIME_H_
#define KDB_UTIL_KDBTIME_H_

#include <kdbprec.h>

#include "kdbTypeDefine.h"

class kdbTime
{
    kdbTime();
    virtual ~kdbTime();
public:
    static uint32 getNow();
    static uint64 getNow64();
};

#endif /* KDB_UTIL_KDBTIME_H_ */
