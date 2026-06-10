/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#ifndef KDB_KDBCOMMON_H_
#define KDB_KDBCOMMON_H_


#include <stdint.h>
#include <memory>

typedef unsigned char uchar;

typedef int8_t int8;
typedef int16_t int16;
typedef int32_t int32;
typedef int64_t int64;
typedef uint8_t uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef uint64_t uint64;

#define MAX_INT8    INT8_MAX
#define MAX_UINT8   UINT8_MAX
#define MAX_INT16   INT16_MAX
#define MAX_UINT16  UINT16_MAX
#define MAX_INT32   INT32_MAX
#define MAX_UINT32  UINT32_MAX

#define OUT
#define IN

// 用于校验format格式
#ifndef ATTR_PRINTF
#define ATTR_PRINTF(F,V) __attribute__ ((format (printf, F, V)))
#endif


// 用于批量定义智能指针的成员变量
// 使用时需  #include <memory> or <tr1/memory>
#ifndef _MAC_SHARED_VAR
#define _MAC_SHARED_VAR(TYPE, NAME)                     \
    public:                                             \
        typedef std::shared_ptr<TYPE> _Ptr##NAME;  \
    private:                                            \
        _Ptr##NAME    _var##NAME;                       \
    public:                                             \
        TYPE* get##NAME() {                             \
            return _var##NAME.get(); }                  \
        _Ptr##NAME get##NAME##Ptr() {                   \
            return _var##NAME; }                        \
        TYPE* set##NAME(_Ptr##NAME ptr) {               \
            _var##NAME = ptr; return get##NAME(); }     \
        TYPE* set##NAME(TYPE* p) {                      \
            return set##NAME(_Ptr##NAME(p)); }
#endif

#endif /* KDB_KDBCOMMON_H_ */
