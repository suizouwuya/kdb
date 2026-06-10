/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_PUBLIC_KDBCLUSTERDEFINE_H_
#define KDB_PUBLIC_KDBCLUSTERDEFINE_H_

#include <kdbprec.h>

/////////////////////////////////////////////////
#include <kdbDllDecl.h>

#ifndef __DISABLE_KDB_DLL__
#ifdef __MAKE_KDB_DLL__
#define KDB_CDLLEXPORT extern "C" KDB_EXPORT
#define KDB_DLLEXPORT  KDB_EXPORT
#else //__MAKE_KDB_DLL__
#define KDB_CDLLEXPORT extern "C" KDB_IMPORT
#define KDB_DLLEXPORT  KDB_IMPORT
#endif //__MAKE_KDB_DLL__
#else //__DISABLE_KDB_DLL__
#define KDB_CDLLEXPORT extern "C"
#define KDB_DLLEXPORT
#endif //__DISABLE_KDB_DLL__
/////////////////////////////////////////////////

#include <kdbEnableSharedFromThis.h>

enum class kdbClusterState : uint8_t
{
    NONE = 0,
    SLAVE_UNREADABLE = 1,
    SLAVE_SYNCING = 2,
    SLAVE_READABLE = 3,
    MASTER_READABLE = 4,
    MASTER_WRITABLE = 5,
};

class kdbClusterNotice : public kdbEnableSharedFromThis<kdbClusterNotice>
{
    friend class kdbClusterImpl;
private:
    virtual void onClusterStateChange(kdbClusterState from, kdbClusterState to) = 0;
};


#endif /* KDB_PUBLIC_KDBCLUSTERDEFINE_H_ */
