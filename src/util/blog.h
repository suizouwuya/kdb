/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_BLOG_H_
#define KDB_UTIL_BLOG_H_

#include <kdbprec.h>
#include <kdbCommonDefine.h>

#ifndef KDB_LOG_NAME
#define KDB_LOG_NAME "kdb"
#endif

class blog
{
    friend class blogger;
    virtual ~blog(){}
public:
    // DEBUG ERROR 定义可能重复，所以改为小写
    // 用户一般不会使用，除非使用blogger
    enum class Level : unsigned int {
        trace = 0, debug = 1, info = 2, warn = 3, error = 4, fatal = 5,
    };
public:
    virtual void log(Level level, const char* func, const char* file, int line, const char* format, ...) ATTR_PRINTF(6, 7) = 0;
    virtual bool islog(Level level) const = 0;
};

#define blogWithLevel(plog, level, format, ...) \
    do { if (plog && plog->islog(level)) \
            plog->log(level, __func__, __FILE__, __LINE__, format, ##__VA_ARGS__); \
    } while (0)

// @param   plog    blog*
// 注意：如需支持写文件，应使用异步方案
#define blogTrace(plog, format, ...) blogWithLevel(plog, blog::Level::trace, format, ##__VA_ARGS__)
#define blogDebug(plog, format, ...) blogWithLevel(plog, blog::Level::debug, format, ##__VA_ARGS__)
#define blogInfo(plog, format, ...)  blogWithLevel(plog, blog::Level::info,  format, ##__VA_ARGS__)
#define blogWarn(plog, format, ...)  blogWithLevel(plog, blog::Level::warn,  format, ##__VA_ARGS__)
#define blogError(plog, format, ...) blogWithLevel(plog, blog::Level::error, format, ##__VA_ARGS__)
#define blogFatal(plog, format, ...) blogWithLevel(plog, blog::Level::fatal, format, ##__VA_ARGS__)

#define blogShowDebug(plog, format, ...) blogWithLevel(plog, blog::Level::debug, format, ##__VA_ARGS__)
#define blogShowInfo(plog, format, ...) blogWithLevel(plog, blog::Level::info, format, ##__VA_ARGS__)
#define blogShowWarn(plog, format, ...) blogWithLevel(plog, blog::Level::warn, format, ##__VA_ARGS__)
#define blogShowError(plog, format, ...) blogWithLevel(plog, blog::Level::error, format, ##__VA_ARGS__)
#define blogShowFatal(plog, format, ...) blogWithLevel(plog, blog::Level::fatal, format, ##__VA_ARGS__)

#endif /* KDB_UTIL_BLOG_H_ */
