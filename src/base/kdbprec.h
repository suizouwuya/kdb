/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_BASE_KDBPREC_H_
#define KDB_BASE_KDBPREC_H_

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <string>
#include <vector>
#include <list>
#include <set>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <atomic>
#include <mutex>
#include <thread>
#include <sstream>
#include <ios>
#include <functional>
#include <algorithm>
#include <stdexcept>

#include <unistd.h>

#include <kdbTypeDefine.h>

/* ---- integer type aliases (complement <kdbTypeDefine.h>) ---- */
typedef uint64_t        uint64;
typedef int64_t         int64;
typedef unsigned int    uint;

/* ---- frequently-used std names brought into the global scope (targeted) ---- */
/* NOTE: deliberately use targeted using-declarations instead of `using namespace std;` */
using std::string;
using std::wstring;
using std::to_string;
using std::vector;
using std::streamoff;

/* ---- cross-platform compatibility shims ---- */
typedef char tchar_t;

#ifndef _T
#define _T(x) x
#endif

/* The sources define the program entry point as `tmain`. */
#ifndef tmain
#define tmain main
#endif

/*
 * Windows-style Sleep(milliseconds) used throughout the code base.
 * Map it to the POSIX usleep so `::Sleep(ms)` resolves on Linux.
 */
inline void Sleep(unsigned long milliseconds)
{
    ::usleep(static_cast<useconds_t>(milliseconds) * 1000UL);
}

#endif /* KDB_BASE_KDBPREC_H_ */
