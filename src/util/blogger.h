/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_BLOGGER_H_
#define KDB_UTIL_BLOGGER_H_

#include <blog.h>

class blogger : public blog
{
    blogger();
    virtual ~blogger();
public:
    static blogger* getinstance();

    virtual void log(Level level, const char* func, const char* file, int line, const char* format, ...) ATTR_PRINTF(6, 7);
    virtual bool islog(Level level) const override;

    // show >= level
    void setMinShowLevel(Level level);

//    bool setModleName(string modlename);
//    bool isSetModleName() const;

//private:
//    bool isNeedPrint(Level level) const;
//    bool isNeedWriteLog(Level level) const;
//    int toAppLogLevel(Level level) const;

private:
    std::atomic<Level>  _levelShow;

//    std::atomic<int>    _nSetModleName;
//    string              _modlename;

    static thread_local pid_t  _thrlocalPid;

    //优化：可支持当前线程临时设置日志级别
};

#endif /* KDB_UTIL_BLOGGER_H_ */
