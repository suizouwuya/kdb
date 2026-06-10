/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#ifndef KDB_NETSYSTEM_H_
#define KDB_NETSYSTEM_H_

#include "kdbCommon.h"
#include <vector>
#include <sys/epoll.h>
#include <blog.h>
#include <ByteBuffer32.h>
#include <kdbFormat.h>

#ifndef SOCKET
#define SOCKET int
#endif

#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif

struct kdbEndpoint
{
    std::string ip;
    uint16      port;
    kdbEndpoint():port(0){}
    kdbEndpoint(std::string ip_, uint16 port_):ip(ip_),port(port_){}
    bool operator==(const kdbEndpoint& other) const {
        return ip == other.ip && port == other.port;
    }
    bool operator!=(const kdbEndpoint& other) const {
        return !(*this == other);
    }
    bool empty() const { return ip.empty() || (port == 0); }
    string str() const { return kdbFormat::format("%s(%d)", ip.c_str(), port); }
    friend ByteBuffer32& operator<<(ByteBuffer32& bf, const kdbEndpoint& ep)
    {
        bf << ep.ip << ep.port;
        return bf;
    }
    friend ByteBuffer32& operator>>(ByteBuffer32& bf, kdbEndpoint& ep)
    {
        bf >> ep.ip >> ep.port;
        return bf;
    }
};


class NetSystem
{
public:
    NetSystem();
    virtual ~NetSystem();

    /// 进程级网络环境初始化（如忽略 SIGPIPE，避免对端断连后 write 终止进程）
    static void initPlatform();

    // 非阻塞
    static SOCKET createClientSocket(const char* ip, uint16 port);
    // 非阻塞
    static SOCKET createServerSocket(const char* ip, uint16 port);

    // 接收后，自动设置超时+立即关闭（不等待time_wait）
    static SOCKET accept(SOCKET sfdServer);
    static bool isSocketValid(SOCKET sfd);
    static void closeSocket(SOCKET sfd);

    static bool getPeername(SOCKET sfd, std::string& ip, uint16& port);
    static bool getSockname(SOCKET sfd, std::string& ip, uint16& port);

    static bool checkSocketAlive(SOCKET sfd);

public: //epoll
    static bool isEpollEventError(uint32 events);
    static uint32 addEpollEventError(uint32& events);

private:
    // @return  0:succ
    //          -1:error
    static int setKeepAlive(int fd, int interval);

    static blog*    _log;
};

#endif /* KDB_NETSYSTEM_H_ */
