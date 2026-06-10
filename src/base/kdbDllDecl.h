/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_BASE_KDBDLLDECL_H_
#define KDB_BASE_KDBDLLDECL_H_

#if defined(_WIN32) || defined(__CYGWIN__)
  #define KDB_EXPORT __declspec(dllexport)
  #define KDB_IMPORT __declspec(dllimport)
#else
  #define KDB_EXPORT __attribute__((visibility("default")))
  #define KDB_IMPORT
#endif

#endif /* KDB_BASE_KDBDLLDECL_H_ */
