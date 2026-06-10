/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "blogger.h"
#include <cstdarg>
#include <boost/date_time/posix_time/posix_time.hpp>
#include <sys/syscall.h>


thread_local pid_t blogger::_thrlocalPid = 0;

blogger::blogger()
{
    _levelShow = Level::error;
}

blogger::~blogger()
{
}

blogger* blogger::getinstance()
{
    static blogger s_instance;
    return &s_instance;
}

void blogger::log(Level level,
                  const char *func,
                  const char *file,
                  int line,
                  const char* fmt,
                  ...)
{
    if (!islog(level))
        return;
    // 一般使用栈内存
    char buf1[1024];

    char* pbuf = buf1;
    int sizeBuf = sizeof(buf1);

    // 栈内存不够，使用堆内存
    string strbuf2;

    {
        va_list args;

        // 第一次调用：获取所需缓冲区大小
        va_start(args, fmt);
        int szNeed = std::vsnprintf(nullptr, 0, fmt, args) + 1; // +1 给空终止符
        va_end(args);

        if (szNeed <= 0) throw std::runtime_error("格式化错误");
        if (szNeed >= sizeBuf)
        {
            strbuf2.resize(szNeed);
            pbuf = (char*)strbuf2.data();
            sizeBuf = szNeed;
        }

        // 第二次调用：实际格式化
        va_start(args, fmt);
        std::vsnprintf(pbuf, sizeBuf, fmt, args);
        va_end(args);
    }
    const char* shortfile = file;
    {
        int lenfile = strlen(shortfile);
        int posbegin = (lenfile<=32)?0:(lenfile-32);
        shortfile += posbegin;
    }

    boost::posix_time::ptime current_time = boost::posix_time::microsec_clock::local_time();
    auto strtime = boost::posix_time::to_simple_string(current_time);
    const char* strlevel = "LOG";
    switch (level)
    {
    case Level::trace:
        strlevel = "TRACE";
        break;
    case Level::debug:
        strlevel = "DEBUG";
        break;
    case Level::info:
        strlevel = "INFO";
        break;
    case Level::warn:
        strlevel = "WARN";
        break;
    case Level::error:
        strlevel = "ERROR";
        break;
    case Level::fatal:
        strlevel = "FATAL";
        break;
    default:
        strlevel = "LOG";
        break;
    }

    if (_thrlocalPid == 0)
        _thrlocalPid = syscall(SYS_gettid);
    if (level <= Level::warn)
        printf("[%s][%s][%d][%s:%d:%s] %s\n",
               strtime.c_str(), strlevel, _thrlocalPid, shortfile, line, func, pbuf);
    else
        fprintf(stderr, "[%s][%s][%d][%s:%d:%s] %s\n",
               strtime.c_str(), strlevel, _thrlocalPid, shortfile, line, func, pbuf);
}

bool blogger::islog(Level level) const
{
    return (level >= _levelShow.load(std::memory_order_relaxed));
}

void blogger::setMinShowLevel(Level level)
{
    _levelShow = level;
}
