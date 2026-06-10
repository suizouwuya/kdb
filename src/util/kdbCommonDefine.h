/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBCOMMONDEFINE_H_
#define KDB_UTIL_KDBCOMMONDEFINE_H_

#include <kdbprec.h>

#include "kdbTypeDefine.h"

#ifdef __WINDOWS__

#else

#ifndef ATTR_PRINTF
#define ATTR_PRINTF(F, V) __attribute__ ((format (printf, F, V)))
#endif

#endif /*__WINDOWS__*/

#endif /* KDB_UTIL_KDBCOMMONDEFINE_H_ */
