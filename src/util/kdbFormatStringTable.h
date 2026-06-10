/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef KDB_UTIL_KDBFORMATSTRINGTABLE_H_
#define KDB_UTIL_KDBFORMATSTRINGTABLE_H_

#include <kdbprec.h>
#include <kdbFormat.h>

class kdbFormatStringTable
{
public:
    kdbFormatStringTable();
    virtual ~kdbFormatStringTable();

    template <typename... Args>
    void addLine(Args&&... args) {
        vector<string> vec;
        (void)std::initializer_list<int>{
                (vec.push_back(kdbFormat::toString(std::forward<Args>(args))), 0)...
            };
        return addlineVector(vec);
    }
    void addlineVector(const std::vector<string>& vec);

    string getOutput();

private:
    // @param   line    [0, M]
    // @param   col     [0, N]
    void set(uint line, uint col, const string& v);

    bool makesurePos(uint line, uint col);
private:
    vector<vector<string>> _vec;
};

#endif /* KDB_UTIL_KDBFORMATSTRINGTABLE_H_ */
