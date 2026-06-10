/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_BASE_KDBCODING_H_
#define KDB_BASE_KDBCODING_H_

#include <cstdint>
#include <cstring>

inline void EncodeFixed16(unsigned char* buf, uint16_t value)
{
    /* TODO(endian): convert to a fixed byte order here if needed. */
    std::memcpy(buf, &value, sizeof(value));
}

inline void EncodeFixed32(unsigned char* buf, uint32_t value)
{
    /* TODO(endian): convert to a fixed byte order here if needed. */
    std::memcpy(buf, &value, sizeof(value));
}

inline void EncodeFixed64(unsigned char* buf, uint64_t value)
{
    /* TODO(endian): convert to a fixed byte order here if needed. */
    std::memcpy(buf, &value, sizeof(value));
}

inline uint16_t DecodeFixed16(const unsigned char* ptr)
{
    /* TODO(endian): convert from the fixed byte order here if needed. */
    uint16_t value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline uint32_t DecodeFixed32(const unsigned char* ptr)
{
    /* TODO(endian): convert from the fixed byte order here if needed. */
    uint32_t value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline uint64_t DecodeFixed64(const unsigned char* ptr)
{
    /* TODO(endian): convert from the fixed byte order here if needed. */
    uint64_t value = 0;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

#endif /* KDB_BASE_KDBCODING_H_ */
