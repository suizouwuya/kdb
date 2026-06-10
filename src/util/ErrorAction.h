/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_ERRORACTION_H_
#define KDB_UTIL_ERRORACTION_H_

#include <type_traits>


enum class ErrorAction : unsigned int {
    None = 0,
    LogInfo = 1 << 0,  // 记录信息日志
    LogError = 1 << 1, // 记录错误日志
    Throw_ = 1 << 2,    // 仅抛异常
    Throw = LogError | Throw_,    // 抛异常
};

// 重载位或运算符，用于组合标志
inline constexpr ErrorAction operator|(ErrorAction lhs, ErrorAction rhs) {
    using underlying = typename std::underlying_type<ErrorAction>::type;
    return static_cast<ErrorAction>(static_cast<underlying>(lhs) | static_cast<underlying>(rhs));
}

// 重载位与运算符
inline constexpr ErrorAction operator&(ErrorAction lhs, ErrorAction rhs) {
    using underlying = typename std::underlying_type<ErrorAction>::type;
    return static_cast<ErrorAction>(static_cast<underlying>(lhs) & static_cast<underlying>(rhs));
}

// 重载位或赋值运算符
inline ErrorAction& operator|=(ErrorAction& lhs, ErrorAction rhs) {
    lhs = lhs | rhs;
    return lhs;
}

// 重载位与赋值运算符
inline ErrorAction& operator&=(ErrorAction& lhs, ErrorAction rhs) {
    lhs = lhs & rhs;
    return lhs;
}

#endif /* KDB_UTIL_ERRORACTION_H_ */
