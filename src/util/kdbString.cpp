/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#include <kdbString.h>
#include <boost/algorithm/string.hpp>

int kdbString::splitStringStreamString(bool isTrim,
                                       std::istringstream &iss,
                                       char sign,
                                       string &arg)
{
    if (iss.peek() == EOF)
        return -1;

    arg = std::string(
            std::istreambuf_iterator<char>(iss),
            std::istreambuf_iterator<char>()
        );

    if (isTrim)
        trim(arg);
    return 0;
}

void kdbString::trim(string &str)
{
    boost::trim(str);
}

string kdbString::trimCopy(const string &strSrc)
{
    string str = strSrc;
    boost::trim(str);
    return str;
}

bool kdbString::iequals(const string &a, const string &b)
{
    return boost::iequals(a, b);
}
