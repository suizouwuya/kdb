/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbDebug.h"
#include <execinfo.h>
#include <kdbFormat.h>
#include <defer.h>

kdbDebug::kdbDebug()
{
}

kdbDebug::~kdbDebug()
{
}

string kdbDebug::stack()
{
    string str;

    const int maxStackSize = 11;

    void *stackptr[maxStackSize] =
        { NULL };
    int countStack = backtrace(stackptr, maxStackSize);
    do
    {
        if (countStack <= 1)
            break;

        char **trace = backtrace_symbols(stackptr, countStack);
        if (trace == NULL)
            break;
        defer {
            free(trace);
        };

        for (int i = 1; i < countStack; i++)
        {
            str += kdbFormat::format("[%d] %s ", i - 1, trace[i]);
        }
    } while (0);

    return str;
}
