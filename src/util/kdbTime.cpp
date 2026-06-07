/******************************************************************************
 * Copyright (c) 2026 kdb. All rights reserved.
 *
 * For learning and communication only.
 ******************************************************************************/
#include "kdbTime.h"

#include <chrono>

kdbTime::kdbTime()
{
}

kdbTime::~kdbTime()
{
}

uint32 kdbTime::getNow()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

uint64 kdbTime::getNow64()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
