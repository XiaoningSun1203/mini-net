#include <sys/errno.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <poll.h>
#include <cstdio>
#include <iostream>

int main()
{
    // step 1: create TCP socket object
    // domain/type/protocol
    int listenFd = socket(AF_INET, SOCK_STREAM, 0);

    if (listenFd == -1)
    {
        perror("socket");
        return 1;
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
        return 1;
    }

    const sockaddr* bindAddress = reinterpret_cast<const sockaddr*>(&addr);
    if (-1 == bind(listenFd, bindAddress, sizeof(addr)))
    {
        perror("bind");
        close(listenFd);
        return 1;
    }
    std::cout << "Socket bind successfully to 127.0.0.1:8080" << std::endl;

    // step 3: listen
    if (-1 == listen(listenFd, 128))
    {
        perror("listen");
        close(listenFd);
        return 1;
    }
    std::cout << "Server is listening on 127.0.0.1:8080" << std::endl;

    // step 4: wait for connection from client
    std::cout << "Waiting for client connect ..." << std::endl;
    struct sockaddr_in clientAddr{};
    socklen_t clientAddrLen = sizeof(clientAddr);

    int connectionFd = accept(
        listenFd,
        reinterpret_cast<sockaddr*>(&clientAddr),
        &clientAddrLen
    );

    if (connectionFd == -1)
    {
        perror("accept");
        close(listenFd);
        return 1;
    }
    std::cout << "Client connect success, connectionFd = "
    << connectionFd << std::endl;
    // print Kernel recv buffer size
    int kernelRecvBufferSize = 0;
    socklen_t len = sizeof(kernelRecvBufferSize);
    getsockopt(connectionFd, SOL_SOCKET, SO_RCVBUF, &kernelRecvBufferSize, &len);
    std::cout << "Kernel Receive buffer size: "
          << kernelRecvBufferSize << std::endl;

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
        close(connectionFd);
        close(listenFd);
        return 1;
    }
    std::cout << "clientIP =" << clientIP << std::endl;
    std::cout << "clientPort = " << clientPort << std::endl;

    // set Nonblocking
    int flags = fcntl(connectionFd, F_GETFL, 0);
    if (flags == -1)
    {
        perror("fcntl F_GETFL");
        close(listenFd);
        close(connectionFd);
        return 1;
    }
    int ret = fcntl(connectionFd, F_SETFL, flags | O_NONBLOCK);
    if (ret == -1)
    {
        perror("fcntl F_SETFL");
        close(listenFd);
        close(connectionFd);
        return 1;
    }

    // create pollfd
    struct pollfd pfd{};
    pfd.fd = connectionFd;
    pfd.events = POLLIN;

    // step 6: recv() / send()
    // recv 一批字节，然后原样发送出去。
    char buffer[1024];
    while (true)
    {
        int pollRet = poll(&pfd, 1, -1);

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
                close(connectionFd);
                close(listenFd);
                return 1;
            }
        }

        if ((pfd.revents & POLLNVAL) || (pfd.revents & POLLERR))
        {
            std::cerr << "poll revent = POLLNVAL | POLLERR" << std::endl;
            close(connectionFd);
            close(listenFd);
            return 1;
        }

        if ((pfd.revents & POLLIN) || (pfd.revents & POLLHUP))
        {
        // poll()通知可读时，才进行下一步的 recv().

            // recv()默认是阻塞接收， 设置NON-blocking后是非阻塞接收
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
                    // sleep(1);
                    continue;
                }
                else
                {
                    // 需要进一步判断和处理的错误
                    perror("recv");
                    break;
                }
            }
            if (recvSize == 0)
            {
                // 对端关闭发送方向
                std::cout << "client-side is close, leave the recv loop now." << std::endl;
                break;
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
                        close(connectionFd);
                        close(listenFd);
                        return 1;
                    }
                    if (sendSize == 0)
                    {
                        std::cout << "send size = 0" << std::endl;
                        close(connectionFd);
                        close(listenFd);
                        return 1;
                    }

                    totalSend += sendSize;
                    if (sendSize == bufferRemainSize)
                    {
                        std::cout << "All received data has been sended" << std::endl;
                        break;
                    }
                    std::cout << "partial send, bufferRemainSize = "
                    << bufferRemainSize - sendSize << std::endl;
                }
            }
        }
    }

    close(connectionFd);
    close(listenFd);

    return 0;
}
