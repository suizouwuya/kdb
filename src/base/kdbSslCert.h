/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_BASE_KDBSSLCERT_H_
#define KDB_BASE_KDBSSLCERT_H_

#include <string>

namespace kdb {

class SslCert
{
public:
    /* Directory that holds the certificate and key files. */
    static std::string certDir();
    static void setCertDir(const std::string& dir);

    static std::string caPath();
    static std::string certPath(bool isClient);
    static std::string keyPath(bool isClient);
    static std::string cipher();
    static std::string password();
};

} // namespace kdb

#endif /* KDB_BASE_KDBSSLCERT_H_ */
