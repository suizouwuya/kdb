/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbProcess.h"
#include <blogger.h>
#include <thread>
#include <stdlib.h>
#include <sys/types.h>
#include <signal.h>
#include <unistd.h>

kdbProcess::kdbProcess()
{
    _log = blogger::getinstance();
}

kdbProcess::~kdbProcess()
{
}

kdbProcess& kdbProcess::getinstance()
{
    static kdbProcess s_instance;
    return s_instance;
}

void kdbProcess::terminateSelfProcess(string result, bool withCore)
{
    if (withCore)
    {
        blogFatal(_log, "terminate self process with core dump (abort), result=%s "
                  "(ensure ulimit -c unlimited if core is needed)", result.c_str());
        ::Sleep(2000);
        ::abort();
    }

    blogFatal(_log, "terminate self process, send signal SIGTERM and SIGKILL, result=%s", result.c_str());

    // 等2秒，让日志写入
    ::Sleep(2000);
    do
    {
        auto thr = std::thread(&kdbProcess::runStop, this);
        if (thr.joinable())
            thr.join();
    } while (0);

    runStop();
    ::exit(1);
}

void kdbProcess::runStop()
{
    pid_t selfPid = ::getpid();
    ::kill(selfPid, SIGTERM);

    for (int i=0; ; i++)
    {
        ::Sleep(1000);
        blogInfo(_log, "stop self waiting [%d] ...", i);

        if (i >= 10)
        {
            ::kill(selfPid, SIGKILL);
        }
    }
}
