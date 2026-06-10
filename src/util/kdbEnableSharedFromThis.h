/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBENABLESHAREDFROMTHIS_H_
#define KDB_UTIL_KDBENABLESHAREDFROMTHIS_H_

#include <memory>

class virtual_enable_shared_from_this_base:
   public std::enable_shared_from_this<virtual_enable_shared_from_this_base>
{
public:
   virtual ~virtual_enable_shared_from_this_base() {}
};

template<typename T>
class kdbEnableSharedFromThis:
virtual public virtual_enable_shared_from_this_base
{
public:
   std::shared_ptr<T> shared_from_this() {
      return std::dynamic_pointer_cast<T>(
         virtual_enable_shared_from_this_base::shared_from_this());
   }
};



#endif /* KDB_UTIL_KDBENABLESHAREDFROMTHIS_H_ */
