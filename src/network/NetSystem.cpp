/******************************************************************************
 * Copyright (c) 2026 ksdb. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 ******************************************************************************/

#include <NetSystem.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <errno.h>
#include <string.h>
#include <netdb.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/epoll.h>

#include <linux/tcp.h>
#include <signal.h>

#include <kdbSecureC.h>
#include <blogger.h>

#ifdef _UT_KDB_
extern int ut_accept(int sfdserver, uint32_t *len);
#endif


blog* NetSystem::_log = blogger::getinstance();

NetSystem::NetSystem()
{
}

NetSystem::~NetSystem()
{
}

void NetSystem::initPlatform()
{
    static bool s_done = false;
    if (s_done)
        return;
    struct sigaction sa;
    memset_s(&sa, sizeof(sa), 0, sizeof(sa));
    sa.sa_handler = SIG_IGN;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPIPE, &sa, NULL);
    s_done = true;
}

SOCKET NetSystem::createClientSocket(const char *ip, uint16 port)
{
    int sfd = INVALID_SOCKET;

    int aifamily = 0;
    {
        /* 判断socket类型：IPv4 IPv6 */
        struct addrinfo addrin;
        bzero(&addrin, sizeof(addrin));
        addrin.ai_family = AF_UNSPEC;
        addrin.ai_socktype = SOCK_STREAM;
        addrin.ai_protocol = IPPROTO_TCP;

        struct addrinfo* p = NULL;
        int ret = getaddrinfo(ip, NULL, &addrin, &p);
        bool succ = false;
        do
        {
            if (ret != 0 || p == NULL)
            {
                blogError(_log, "ip getaddrinfo failed,ip=%s,port=%d, ret=%d,errinfo=%s",
                                      ip, port, ret, gai_strerror(ret));
                break;
            }
            if (p->ai_family != AF_INET && p->ai_family != AF_INET6)
            {
                blogError(_log, "ip is not valid(not ipv4 or ipv6),ip=%s", ip);
                break;
            }

            aifamily = p->ai_family;

            succ = true;
        } while (0);

        if (p != NULL)
            freeaddrinfo(p);
        if (!succ)
            return sfd;
    }

    sfd = socket(aifamily, SOCK_STREAM, IPPROTO_TCP);
    if (sfd < 0)
    {
        blogError(_log, _T("create socket error,aifamily=%d"), aifamily);
        return sfd;
    }

    bool succ = false;
    do
    {
        int flags = fcntl(sfd, F_GETFL, 0);
        if (flags == -1)
        {
            blogError(_log, "fcntl F_GETFL failed,errno=%d", errno);
            break;
        }
        int tempret = fcntl(sfd, F_SETFL, flags | O_NONBLOCK);
        if (tempret == -1)
        {
            blogError(_log, "fcntl F_SETFL failed,errno=%d", errno);
            break;
        }

        int resConn;
        if (aifamily == AF_INET)
        {
            struct sockaddr_in dest;
            bzero(&dest, sizeof(dest));
            dest.sin_family = AF_INET;
            dest.sin_port = htons(port);
            dest.sin_addr.s_addr = inet_addr(ip);

            resConn = connect(sfd, (struct sockaddr*) &dest, sizeof(dest));
        }
        else
        {
            struct sockaddr_in6 dest;
            bzero(&dest, sizeof(dest));
            dest.sin6_family = AF_INET6;
            dest.sin6_port = htons(port);
            //备注：该方法同样适用ipv4
            if (inet_pton(AF_INET6, ip, &dest.sin6_addr) != 1)
            {
                blogError(_log, "ip is invalid,ip=%s", ip);
                break;
            }

            resConn = connect(sfd, (struct sockaddr*) &dest, sizeof(dest));
        }
        if (!(resConn == 0 || (resConn == -1 && errno == EINPROGRESS)))
        {
            blogError(_log, "connect return error,res=%d,errno=%d", resConn, errno);
            break;
        }

        // 设置防止 TIME_WAIT
        struct linger ling = { 1, 1 };
        if (setsockopt(sfd, SOL_SOCKET, SO_LINGER, (void*) &ling, sizeof(ling)) != 0)
        {
            blogError(_log, "setsockopt error,errno=%d", errno);
            break;
        }

        // 设置心跳超时
        if (setKeepAlive(sfd, 15) != 0)
        {
            blogError(_log, "setKeepAlive failed");
            break;
        }

        succ = true;
    } while (0);

    if (!succ)
    {
        closeSocket(sfd);
        sfd = INVALID_SOCKET;
    }

    blogDebug(_log, "create socket client,sfd=%d,ip=%s,port=%d", sfd, ip, port);
    return sfd;
}

int NetSystem::createServerSocket(const char *ip, uint16 port)
{
    int sfd = INVALID_SOCKET;

    int aifamily = 0;
    {
        /* 判断socket类型：IPv4 IPv6 */
        struct addrinfo addrin;
        bzero(&addrin, sizeof(addrin));
        addrin.ai_family = AF_UNSPEC;
        addrin.ai_socktype = SOCK_STREAM;
        addrin.ai_protocol = IPPROTO_TCP;

        bool succ = false;
        struct addrinfo* p = NULL;
        int ret = getaddrinfo(ip, NULL, &addrin, &p);
        do
        {
            if (ret != 0 || p == NULL)
            {
                blogError(_log, "ip getaddrinfo failed,ip=%s,port=%d, ret=%d,errinfo=%s",
                                      ip, port, ret, gai_strerror(ret));
                break;
            }
            if (p->ai_family != AF_INET && p->ai_family != AF_INET6)
            {
                blogError(_log, "ip is not valid(not ipv4 or ipv6),ip=%s", ip);
                break;
            }

            aifamily = p->ai_family;
            succ = true;
        } while (0);

        if (p != NULL)
            freeaddrinfo(p);

        if (!succ)
            return sfd;

    }

    sfd = socket(aifamily, SOCK_STREAM, IPPROTO_TCP);
    if (sfd < 0)
    {
        blogError(_log, _T("create socket error,aifamily=%d"), aifamily);
        return sfd;
    }

    bool succ = false;
    do
    {
        int flags = fcntl(sfd, F_GETFL, 0);
        if (flags == -1)
        {
            blogError(_log, "fcntl F_GETFL failed,errno=%d", flags);
            break;
        }
        int tempret = fcntl(sfd, F_SETFL, flags | O_NONBLOCK);
        if (tempret == -1)
        {
            blogError(_log, "fcntl F_SETFL failed,errno=%d", flags);
            break;
        }

        int on = 1;
        if (setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, (char*)&on, sizeof(on)) != 0)
        {
            blogError(_log, "setsockopt error,errno=%d", errno);
            break;
        }

        int resBind;
        if (aifamily == AF_INET)
        {
            struct sockaddr_in dest;
            bzero(&dest, sizeof(dest));
            dest.sin_family = AF_INET;
            dest.sin_port = htons(port);
            dest.sin_addr.s_addr = inet_addr(ip);

            resBind = bind(sfd, (struct sockaddr*) &dest, sizeof(dest));
        }
        else
        {
            struct sockaddr_in6 dest;
            bzero(&dest, sizeof(dest));
            dest.sin6_family = AF_INET6;
            dest.sin6_port = htons(port);
            //备注：该方法同样适用ipv4
            if (inet_pton(AF_INET6, ip, &dest.sin6_addr) != 1)
            {
                blogError(_log, "ip is invalid,ip=%s", ip);
                break;
            }

            resBind = bind(sfd, (struct sockaddr*) &dest, sizeof(dest));
        }
        if (resBind != 0)
        {
            blogError(_log, "bind return error,ip=%s,port=%d,res=%d,errno=%d",
                      ip, port, resBind, errno);
            break;
        }

//        // 设置防止 TIME_WAIT
//        struct linger ling = { 1, 1 };
//        setsockopt(sfd, SOL_SOCKET, SO_LINGER, (void*) &ling, sizeof(ling));
//
//        // 设置心跳超时
//        if (setKeepAlive(sfd, 5) != 0)
//        {
//            blogError(_log, "setKeepAlive failed");
//            break;
//        }

        if (listen(sfd, 50) == -1)
        {
            blogError(_log, "listen failed,sfd=%d,errno=%d", sfd, errno);
            break;
        }

        succ = true;
    } while (0);

    if (!succ)
    {
        closeSocket(sfd);
        sfd = INVALID_SOCKET;
    }

    blogInfo(_log, "create socket server,sfd=%d,ip=%s,port=%d", sfd, ip, port);

    return sfd;
}

SOCKET NetSystem::accept(int sfdServer)
{
    struct sockaddr_in addr;
    uint32 len = sizeof(addr);
#ifdef _UT_KDB_
    int sfdClient = ut_accept(sfdServer, &len);
    return sfdClient;
#else
    int sfdClient = ::accept(sfdServer, (sockaddr*)&addr, &len);
#endif
    if (sfdClient < 0)
    {
        if (!(errno == EAGAIN || errno == EWOULDBLOCK))
        {
            blogWarn(_log, "accept return error,sfd=%d,errno=%d",
                                   sfdServer, errno);
            perror("accept return error");
        }
        return INVALID_SOCKET;
    }
    if (sfdClient == 0)
    {
        blogWarn(_log, "accept return 0,errno=%d", errno);

        closeSocket(sfdClient);
        return INVALID_SOCKET;
    }

    blogDebug(_log, "accept socket,sfd=%d,fromserver=%d",
                            sfdClient, sfdServer);

    bool succ = false;
    do
    {
        int flags = fcntl(sfdClient, F_GETFL, 0);
        if (flags == -1)
        {
            blogError(_log, "fcntl get failed,errno=%d", errno);
            break;
        }
        if (fcntl(sfdClient, F_SETFL, flags | O_NONBLOCK) == -1)
        {
            blogError(_log, "fcntl set failed, errno=%d", errno);
            break;
        }

        struct linger ling = { 0, 0 };
        if (setsockopt(sfdClient, SOL_SOCKET, SO_LINGER, (void *) &ling, sizeof(ling)) != 0)
        {
            blogError(_log, "setsockopt failed,errno=%d", errno);
            break;
        }
        if (setKeepAlive(sfdClient, 15) != 0)
        {
            blogError(_log, "set keep alive failed,errno=%d", errno);
            break;
        }
        succ = true;
    } while (0);

    if (!succ)
    {
        blogError(_log, "socket init failed,sfd=%d", sfdClient);
        closeSocket(sfdClient);
        sfdClient = INVALID_SOCKET;
    }

    return sfdClient;
}

bool NetSystem::isSocketValid(int sfd)
{
    return ((sfd != INVALID_SOCKET) && (sfd >= 0));
}
void NetSystem::closeSocket(SOCKET sfd)
{
    if (!isSocketValid(sfd))
        return;
    blogDebug(_log, "close socket,sfd=%d", sfd);
    close(sfd);
}

bool NetSystem::getPeername(SOCKET sfd, std::string& ip_, uint16& port_)
{
    if (!isSocketValid(sfd))
        return false;

    struct sockaddr_storage addr;
    socklen_t addr_len = sizeof(addr);
    int err = getpeername(sfd, (struct sockaddr*) &addr, &addr_len);
    if (err != 0)
        return false; // errno

    char ipaddr[INET6_ADDRSTRLEN];
    memset_s(ipaddr, sizeof(ipaddr), 0, sizeof(ipaddr));

    err = getnameinfo((struct sockaddr*) &addr, addr_len, ipaddr,
                          sizeof(ipaddr), 0, 0, NI_NUMERICHOST);
    if (err != 0)
    {
        return false;
    }

    if (addr.ss_family == AF_INET6)
    {
        struct sockaddr_in6 *addr6 = (struct sockaddr_in6*) &addr;

        port_ = ntohs(addr6->sin6_port);
//        if (IN6_IS_ADDR_V4MAPPED(&addr6->sin6_addr))
//        {
//            struct sockaddr_in addr4;
//            memset_s(&addr4, sizeof(addr4), 0, sizeof(addr4));
//            addr4.sin_family = AF_INET;
//            addr4.sin_port = addr6->sin6_port;
//            memcpy_s(&addr4.sin_addr.s_addr, sizeof(addr4.sin_addr.s_addr), addr6->sin6_addr.s6_addr + 12,
//                   sizeof(addr4.sin_addr.s_addr));
//            memcpy_s(&addr, sizeof(addr), &addr4, sizeof(addr4));
//            addr_len = sizeof(addr4);
//        }
//        else
//        {
//        }
    }
    else if (addr.ss_family == AF_INET)
    {
        sockaddr_in* addr = (sockaddr_in*)&addr;
        port_ = ntohs(addr->sin_port);
    }
    else
        return false;

    ip_ = ipaddr;

    return true;
}
bool NetSystem::getSockname(SOCKET sfd, std::string& ip_, uint16& port_)
{
    if (!isSocketValid(sfd))
        return false;

    struct sockaddr_storage addr;
    socklen_t addr_len = sizeof(addr);
    int err = getsockname(sfd, (struct sockaddr*) &addr, &addr_len);
    if (err != 0)
        return false; // errno

    char ipaddr[INET6_ADDRSTRLEN];
    memset_s(ipaddr, sizeof(ipaddr), 0, sizeof(ipaddr));

    err = getnameinfo((struct sockaddr*) &addr, addr_len, ipaddr,
                          sizeof(ipaddr), 0, 0, NI_NUMERICHOST);
    if (err != 0)
    {
        return false;
    }

    if (addr.ss_family == AF_INET6)
    {
        struct sockaddr_in6 *addr6 = (struct sockaddr_in6*) &addr;

        port_ = ntohs(addr6->sin6_port);
    }
    else if (addr.ss_family == AF_INET)
    {
        sockaddr_in* addr = (sockaddr_in*)&addr;
        port_ = ntohs(addr->sin_port);
    }
    else
        return false;

    ip_ = ipaddr;

    return true;
}

bool NetSystem::checkSocketAlive(SOCKET sfd)
{
    char buf;
    int ret = recv(sfd, &buf, sizeof(buf), MSG_PEEK|MSG_NOSIGNAL);
    if (ret == 1)
        return true;
    if (ret == 0)
        return false;
    if (ret != -1)
        return false;

    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
        return true;

    return false;
}

bool NetSystem::isEpollEventError(uint32 events)
{
    if ((events & EPOLLERR) ||
            (events & EPOLLRDHUP)||
            (events & EPOLLHUP))
        return true;
    return false;
}
uint32 NetSystem::addEpollEventError(uint32& events)
{
    events |= (EPOLLERR|EPOLLRDHUP|EPOLLHUP);
    return events;
}
int NetSystem::setKeepAlive(int fd, int interval)
{
    int val = 1;

    if (setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &val, sizeof(val)) == -1)
    {
        blogError(_log, "setsockopt SO_KEEPALIVE: %s", strerror(errno));
        return -1;
    }

    /* Send first probe after `interval' seconds. */
    val = interval;
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &val, sizeof(val)) < 0)
    {
        blogError(_log, "setsockopt TCP_KEEPIDLE: %s\n", strerror(errno));
        return -1;
    }

    /* Send next probes after the specified interval. Note that we set the
     * delay as interval / 3, as we send three probes before detecting
     * an error (see the next setsockopt call). */
    val = interval / 3;
    if (val == 0)
        val = 1;
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &val, sizeof(val)) < 0)
    {
        blogError(_log, "setsockopt TCP_KEEPINTVL: %s\n", strerror(errno));
        return -1;
    }

    /* Consider the socket in error state after three we send three ACK
     * probes without getting a reply. */
    val = 3;
    if (setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &val, sizeof(val)) < 0)
    {
        blogError(_log, "setsockopt TCP_KEEPCNT: %s\n", strerror(errno));
        return -1;
    }

    return 0;

}

