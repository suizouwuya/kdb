/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#ifndef GROOT_NORMAL_NCTESTARGARRAY_H_
#define GROOT_NORMAL_NCTESTARGARRAY_H_

#include <kdbprec.h>

class ntArgArray
{
public:
    ntArgArray(int argc, const tchar_t* argv[]);
    // 向后几个
    string next(unsigned int jump=0);
    // 预览
    string preview(unsigned int jump=0) const;
    // 向前几个
    void previous(unsigned int prevNum=1);

    bool hasNext();
    void reset();
private:
    unsigned int    _argc;
    const tchar_t** _argv;
    unsigned int    _cursor;
};

#endif /* GROOT_NORMAL_NCTESTARGARRAY_H_ */
