/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/
#include "kdbFormatStringTable.h"
#include <kdbFormat.h>
#include <BufferFormat.h>

kdbFormatStringTable::kdbFormatStringTable()
{
}

kdbFormatStringTable::~kdbFormatStringTable()
{
}

void kdbFormatStringTable::set(uint line, uint col, const string& v)
{
    if (!makesurePos(line, col))
        return;

    _vec[line][col] = v;
}

string kdbFormatStringTable::getOutput()
{
    if (_vec.empty())
        return "";

    std::vector<uint> vMaxSize;
    uint lineSize = 1; // |

    for (uint col=0; col < _vec.front().size(); col++)
    {
        uint maxsize = 0;

        for (auto& vline : _vec)
        {
            if (col >= vline.size())
                return "";

            if (vline[col].size() > maxsize)
                maxsize = vline[col].size();
        }
        lineSize += maxsize;
        lineSize += 3; // mark1, 关注mark2
        vMaxSize.push_back(maxsize);
    }
    lineSize++; // \n

    kdbBufferFormat fmt(lineSize*(_vec.size()+1) + 1024);

    fmt.format("%s\n", string(lineSize-1, '-').c_str());

    for (auto& vline : _vec)
    {
        fmt.format("|");
        for (uint i=0; i<vline.size() && i<vMaxSize.size(); i++)
        {
            fmt.format(" %-*s |", vMaxSize[i], vline[i].c_str()); // mark2, 关注mark1
        }
        fmt.format("\n");
    }

    return fmt.str();
}

void kdbFormatStringTable::addlineVector(const std::vector<string> &vec)
{
    if (_vec.empty())
    {
        _vec.emplace_back(vec);
        return;
    }

    auto line = _vec.size();
    for (uint col=0; col<vec.size(); col++)
        set(line, col, vec[col]);
}

bool kdbFormatStringTable::makesurePos(uint line, uint col)
{
    if (line < 0 || col < 0 || line > 1024 || col > 1024)
        return false;

    while (_vec.size() <= line)
    {
        if (_vec.size() == 0)
        {
            _vec.emplace_back();
        }
        else
        {
            _vec.emplace_back(_vec.front().size());
        }
    }

    if (_vec.empty())
        return false;

    while (_vec.front().size() <= col)
    {
        for (auto& v : _vec)
        {
            v.emplace_back();
        }
    }
    return true;
}
