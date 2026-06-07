/***********************************************************************************************
 kdbSslCert.cpp:
    Implementation of the TLS material locations (see kdbSslCert.h).
***********************************************************************************************/
#include "kdbSslCert.h"

#include <cstdlib>

namespace kdb {

static std::string s_configCertDir;

void SslCert::setCertDir(const std::string& dir)
{
    s_configCertDir = dir;
}

std::string SslCert::certDir()
{
    const char* env = ::getenv("KDB_CERT_DIR");
    if (env != NULL && env[0] != '\0')
        return std::string(env);
    if (!s_configCertDir.empty())
        return s_configCertDir;
    return std::string("./cert");
}

std::string SslCert::caPath()
{
    return certDir() + "/ca.crt";
}

std::string SslCert::certPath(bool isClient)
{
    return certDir() + (isClient ? "/client.crt" : "/server.crt");
}

std::string SslCert::keyPath(bool isClient)
{
    return certDir() + (isClient ? "/client.key" : "/server.key");
}

std::string SslCert::cipher()
{
    /* A broadly-compatible TLS 1.2 cipher suite list. */
    return "ECDHE-RSA-AES256-GCM-SHA384:ECDHE-RSA-AES128-GCM-SHA256:"
           "AES256-GCM-SHA384:AES128-GCM-SHA256:HIGH:!aNULL:!eNULL:!MD5";
}

std::string SslCert::password()
{
    /* Keys produced by buildca.sh are not password protected. */
    return std::string();
}

} // namespace kdb
