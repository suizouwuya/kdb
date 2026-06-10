/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBDEBUG_H_
#define KDB_UTIL_KDBDEBUG_H_

#include <kdbprec.h>

class kdbDebug
{
    kdbDebug();
    virtual ~kdbDebug();
public:
    // 10级堆栈(不含当前层)
    static string stack();
};

#endif /* KDB_UTIL_KDBDEBUG_H_ */
