// This is client-side
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <iostream>
#include <string>
#include <cstdio>

int main()
{
    // step 1: create socket object
    int clientFd = socket(AF_INET, SOCK_STREAM, 0);

    if (clientFd == -1)
    {
        perror("client socket");
        return 1;
    }
    std::cout << "client: socket create successfully, clientFd = "
    << clientFd << std::endl;

    // step 2: connect
    // 此时可能server-side没有listen，要保证connect success需要先确定server-side
    struct sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons(8080);
    int res = inet_pton(AF_INET, "127.0.0.1", &serverAddr.sin_addr);
    if(res != 1)
    {
        if (res == -1)
        {
            perror("inet_pton");
        }
        if (res == 0)
        {
            std::cerr << "client: IP address is invalid" << std::endl;
        }
        close(clientFd);
        return 1;
    }

    res = connect(
        clientFd,
        reinterpret_cast<const sockaddr*>(&serverAddr),
        sizeof(serverAddr)
    );

    if (res == -1)
    {
        perror("connect");
        close(clientFd);
        return 1;
    }
    std::cout << "client: connect success" << std::endl;

    // step 3: send()/recv()
    // 发送一条完整的消息，接收完整的 Echo，然后再允许用户输入下一条消息。
    while(true)
    {
        // user input
        std::string inputMsg;
        std::cout << "client: input a line text:" << std::endl;
        if (!std::getline(std::cin, inputMsg))
        {
            // 处理没有读取到任何字符就遇到 EOF情况，比如ctrl+D
            break;
        }
        if (inputMsg.empty())
        {
            // 处理直接按回车的这种情况
            continue;
        }

        if (inputMsg == "exit")
        {
            break;
        }

        // send
        size_t totalSend = 0;
        while(totalSend < inputMsg.size())
        {
            ssize_t sendSize = send(
                clientFd,
                inputMsg.data() + totalSend,
                inputMsg.size() - totalSend,
                0
                );
            if (sendSize == -1)
            {
                perror("send");
                close(clientFd);
                return 1;
            }
            if (sendSize == 0)
            {
                std::cout << "send size = 0" << std::endl;
                close(clientFd);
                return 1;
            }

            totalSend += sendSize;
            std::cout << "client: totalSend = " << totalSend << std::endl;
            if (totalSend == inputMsg.size())
            {
                break;
            }
        }

        // receive
        size_t totalRecv = 0;
        char buffer[10];
        std::string recvMsg{};
        while(totalRecv < inputMsg.size())
        {
            ssize_t recvSize = recv(clientFd,
                buffer,
                std::min(sizeof(buffer), inputMsg.size() - totalRecv),
                0
            );
            if (recvSize == -1)
            {
                perror("recv");
                close(clientFd);
                return 1;
            }
            if (recvSize == 0)
            {
                std::cout << "client: recv size = 0" << std::endl;
                close(clientFd);
                return 1;
            }

            // update
            totalRecv += recvSize;
            // buffer不以 \0 结尾，需要自己去控制长度
            recvMsg.append(buffer, recvSize);

            if (totalRecv >= inputMsg.size())
            {
                std::cout << "client: recv msg: " << recvMsg << std::endl;
                continue;
            }
        }
    }

    // step 4: close()
    close(clientFd);

    return 0;
}

