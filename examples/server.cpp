#include "server.hpp"
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/socket.h>
#include <poll.h>
#include <sys/types.h>
#include <vector>
#include <fcntl.h>
#include <cerrno>
#include <cstdio>
#include <iostream>
#include <algorithm>

enum AcceptResult
{
   FAIL,
   SUCCESS,
   RETRY_ACCEPT,
   NO_CONNECTION
};

enum RecvResult
{
    CLOSE,
    KEEP_CONNECTION,
    RETRY_RECV
};

enum ExitStatus
{
    NORMAL_EXIT,
    ABNORMAL_EXIT
};

bool setNonBlocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags == -1)
    {
        perror("fcntl F_GETFL");
        // fcntl F_GETFL 失败：指关闭新获得的 fd
        // setNonBlocking() 内部只负责设置属性，由调用方决定是否关闭 fd
        return false;
    }

    int ret = fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    if (ret == -1)
    {
        perror("fcntl F_SETFL");
        // fcntl F_SETFL 失败：指关闭新获得的 fd
        return false;
    }

    return true;
}

void parseAddressToString(const struct sockaddr_in& clientAddr)
{
    // step 5: 从 clientAddr 中解析客户端 IP 和 port
    char clientIP[INET_ADDRSTRLEN] {};
    // 将 IP 地址从二进制转换成人类可读字符串
    const char* result = inet_ntop(
        AF_INET,
        &clientAddr.sin_addr,
        clientIP,
        sizeof(clientIP)
    );
    uint16_t clientPort = ntohs(clientAddr.sin_port);

    if (result == nullptr)
    {
        perror("parse client IP");
        // 如果 inet_ntop() 失败：不需要关闭任何 fd,
        // 因为这个函数只是负责地址转换和打印日志，并不影响 TCP 通信本身
        return;
    }

    std::cout << "clientIP =" << clientIP << std::endl;
    std::cout << "clientPort = " << clientPort << std::endl;

    return;
}

void closeAllFd(const std::vector<struct pollfd>& pollFds)
{
    for (const auto& pfd : pollFds)
    {
        if (pfd.fd >= 0)
        {
            close(pfd.fd);
        }
    }
    return;
}

AcceptResult acceptOperation(int listenFd, std::vector<struct pollfd>& pending)
{
    struct sockaddr_in clientAddr{};
    socklen_t clientAddrLen = sizeof(clientAddr);

    int connectionFd = accept(
        listenFd,
        reinterpret_cast<sockaddr*>(&clientAddr),
        &clientAddrLen
    );

    if (connectionFd == -1)
    {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
        {
            perror("accept");
            // accept() 失败，通常不关闭任何 fd
            return AcceptResult::NO_CONNECTION;
        }
        else if (errno == EINTR)
        {
            return AcceptResult::RETRY_ACCEPT;
        }
        else
        {
            perror("accept");
            return AcceptResult::FAIL;
        }
    }
    std::cout << "Client connect success, connectionFd = "
    << connectionFd << std::endl;

    // set Non-blocking
    if (!setNonBlocking(connectionFd))
    {
        close(connectionFd);
        return AcceptResult::FAIL;
    }

    // add fd into pollfd Container
    struct pollfd connectionPollFd{};
    connectionPollFd.fd = connectionFd;
    connectionPollFd.events = POLLIN;

    pending.push_back(connectionPollFd);
    std::cout << "add new connection fd:" << connectionPollFd.fd << std::endl;

    return AcceptResult::SUCCESS;
}

uint recvData(int connectionFd)
{
    char buffer[1024];
    ssize_t recvSize = recv(connectionFd,
        buffer,
        sizeof(buffer),
        0
    );

    if (recvSize == -1)
    {
        // 由于设置了NON-blocking，因此 -1 可能不是代表错误
        if (errno == EAGAIN || errno == EWOULDBLOCK)
        {
            // 当前没有数据可读
            std::cout << "no data available" << std::endl;
            return RecvResult::KEEP_CONNECTION;
        }
        else if (errno == EINTR)
        {
            return RecvResult::RETRY_RECV;
        }
        else
        {
            // 需要进一步判断和处理的错误
            perror("recv");
            return RecvResult::CLOSE;
        }
    }

    if (recvSize == 0)
    {
        // 对端关闭发送方向
        std::cout << "client-side is close, leave the recv loop now." << std::endl;
        return RecvResult::CLOSE;
    }

    if (recvSize > 0)
    {
        // print
        std::cout << "recv size = " << recvSize << std::endl;
        std::cout.write(buffer, recvSize);
        std::cout << std::endl;

        // echo
        size_t totalSend = 0;
        while(totalSend < recvSize)
        {
            ssize_t bufferRemainSize = recvSize - totalSend;
            ssize_t sendSize = send(
                connectionFd,
                buffer + totalSend,
                bufferRemainSize,
                0
            );
            if (sendSize == -1)
            {
                perror("send");
                return RecvResult::CLOSE;
            }
            if (sendSize == 0)
            {
                std::cout << "send size = 0" << std::endl;
                return RecvResult::CLOSE;
            }

            totalSend += sendSize;
            if (sendSize == bufferRemainSize)
            {
                std::cout << "All received data has been sent" << std::endl;
                return RecvResult::KEEP_CONNECTION;
            }
            std::cout << "partial send, bufferRemainSize = "
            << bufferRemainSize - sendSize << std::endl;
        }
    }

    return RecvResult::KEEP_CONNECTION;
}

int main()
{
    // step 1: create TCP socket object
    // domain/type/protocol
    int listenFd = socket(AF_INET, SOCK_STREAM, 0);

    if (listenFd == -1)
    {
        perror("socket");
        return ABNORMAL_EXIT;
    }
    std::cout << "Socket created successfully, listenFd = "
    << listenFd << std::endl;

    // step 2: bind, 指定 IP and Port
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    // htons=host to network(short),why?网络字节序统一采用大端序，而你的 iMac 使用小端序。
    addr.sin_port = htons(8080);
    // 转换IP地址 presentation To network,它将人类可读的 IP 地址字符串转换为网络字节序的二进制地址
    int res = inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if(res != 1)
    {
        if (res == -1)
        {
            perror("inet_pton");
        }
        if (res == 0)
        {
            std::cerr << "IP address is invalid" << std::endl;
        }
        close(listenFd);
        return ABNORMAL_EXIT;
    }

    const sockaddr* bindAddress = reinterpret_cast<const sockaddr*>(&addr);
    if (-1 == bind(listenFd, bindAddress, sizeof(addr)))
    {
        perror("bind");
        close(listenFd);
        return ABNORMAL_EXIT;
    }
    std::cout << "Socket bind successfully to 127.0.0.1:8080" << std::endl;

    // step 3: listen
    if (-1 == listen(listenFd, 128))
    {
        perror("listen");
        close(listenFd);
        return ABNORMAL_EXIT;
    }

    // set Non-blocking,防止 accept() 阻塞 Event Loop
    if (!setNonBlocking(listenFd))
    {
        close(listenFd);
        return ABNORMAL_EXIT;
    }
    std::cout << "Server is listening on 127.0.0.1:8080, Waiting for client connect ..."
    << std::endl;


    // create pollfd
    struct pollfd listenPollFd{};
    listenPollFd.fd = listenFd;
    listenPollFd.events = POLLIN;

    std::vector<struct pollfd> pollFds;
    pollFds.push_back(listenPollFd);

    std::vector<struct pollfd> pendingAdd;

    // Event loop
    bool running = true;
    int exitCode = NORMAL_EXIT;

    while (running)
    {
        // 统一处理 vector，防止迭代器失效
        // Deferred Modification（延迟修改）。
        // 在整个 Event Dispatch 期间，pollFds 的大小和内存布局保持不变。
        pollFds.erase(std::remove_if(pollFds.begin(), pollFds.end(),
            [](const pollfd& pfd)
            {
                return pfd.fd == -1;
            }
            ), pollFds.end());

        pollFds.insert(pollFds.end(), pendingAdd.begin(), pendingAdd.end());
        pendingAdd.clear();

        // 执行 poll()
        int pollRet = poll(pollFds.data(), pollFds.size(), -1);
        if (pollRet == -1)
        {
            if (errno == EINTR)
            {
                // 当 errno == EINTR，可以重新调用 poll()
                continue;
            }
            else
            {
                // poll()调用失败
                perror("poll");
                exitCode = ABNORMAL_EXIT;
                break;
            }
        }

        // 遍历所有的fd，找到就绪的fd，进行 event dispatch
        for (auto iter = pollFds.begin(); iter != pollFds.end(); ++iter)
        {
            if (iter->revents == 0)
            {
                // 本次 poll() 调用没有检测到这个 fd 的任何就绪事件或异常事件
                continue;
            }

            // Event Dispatch 事件分发
            if (iter->fd == listenFd)
            {
                // this fd is listening socket
                // handle accept event
                if (iter->revents & POLLNVAL)
                {
                    std::cerr << "fd: " << iter->fd << "revent = POLLNVAL" << std::endl;
                    // fd 本身已无效，直接移除
                    // 属于 Server 级别的错误，应该彻底退出
                    iter->fd = -1;
                    running = false;
                    exitCode = ABNORMAL_EXIT;
                    break;
                }

                if ((iter->revents & POLLERR) ||
                    (iter->revents & POLLHUP))
                {
                    std::cerr << "fd: " << iter->fd << "revent = POLLERR" << std::endl;
                    // POLLERR：fd 有效，但 Socket 发生错误 ->关闭并移除
                    // 属于 Server 级别的错误，应该彻底退出
                    iter->fd = -1;
                    running = false;
                    exitCode = ABNORMAL_EXIT;
                    break;
                }
                if (iter->revents & POLLIN)
                {
                    acceptOperation(iter->fd, pendingAdd);
                    continue;
                }
            }
            else
            {
                // this fd is connection socket
                if (iter->revents & POLLNVAL)
                {
                    std::cerr << "fd: " << iter->fd << "revent = POLLNVAL" << std::endl;
                    // POLLNVAL : fd 本身已无效，直接移除
                    iter->fd = -1;
                    continue;
                }

                if (iter->revents & POLLERR)
                {
                    std::cerr << "fd: " << iter->fd << "revent = POLLERR" << std::endl;
                    // POLLERR: fd 有效，但 Socket 发生错误 ->关闭并移除
                    close(iter->fd);
                    iter->fd = -1;
                    continue;
                }
                if ((iter->revents & POLLIN) || (iter->revents & POLLHUP))
                {
                    auto ret = recvData(iter->fd);
                    switch (ret)
                    {
                        case RecvResult::KEEP_CONNECTION:
                        {
                            continue;
                        }
                        case RecvResult::RETRY_RECV:
                        {
                            continue;
                        }
                        case RecvResult::CLOSE:
                        {
                            close(iter->fd);
                            iter->fd = -1;
                            continue;
                        }
                    }
                }
            }
        }
    }

    closeAllFd(pollFds);
    closeAllFd(pendingAdd);

    return exitCode;
}
