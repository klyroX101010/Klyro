#include "SharedRealtime.h"

#include <cerrno>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace
{
using Socket = int;
constexpr Socket InvalidSocket = -1;

void CloseSocket(Socket socket)
{
#ifndef _WIN32
    close(socket);
#else
    closesocket(socket);
#endif
}

Socket Connect(const std::string& host, int port)
{
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &result) != 0)
        return InvalidSocket;
    Socket socketValue = InvalidSocket;
    for (addrinfo* item = result; item; item = item->ai_next)
    {
        socketValue = static_cast<Socket>(::socket(item->ai_family, item->ai_socktype, item->ai_protocol));
        if (socketValue == InvalidSocket)
            continue;
        if (::connect(socketValue, item->ai_addr, static_cast<int>(item->ai_addrlen)) == 0)
            break;
        CloseSocket(socketValue);
        socketValue = InvalidSocket;
    }
    freeaddrinfo(result);
    return socketValue;
}

std::string ReadLine(Socket socket)
{
    std::string result;
    char ch = '\0';
    while (recv(socket, &ch, 1, 0) == 1)
    {
        if (ch == '\n')
            break;
        if (ch != '\r')
            result.push_back(ch);
    }
    return result;
}

std::string RedisCommand(const std::string& host, int port,
                         const std::vector<std::string>& args)
{
    Socket socket = Connect(host, port);
    if (socket == InvalidSocket)
        return {};
    std::ostringstream command;
    command << '*' << args.size() << "\r\n";
    for (const auto& arg : args)
        command << '$' << arg.size() << "\r\n" << arg << "\r\n";
    const std::string payload = command.str();
    if (send(socket, payload.data(), static_cast<int>(payload.size()), 0) < 0)
    {
        CloseSocket(socket);
        return {};
    }
    std::string response = ReadLine(socket);
    CloseSocket(socket);
    if (!response.empty() && response[0] == '$')
    {
        const int length = std::stoi(response.substr(1));
        if (length < 0)
            return {};
        std::string body(static_cast<size_t>(length), '\0');
        size_t received = 0;
        while (received < body.size())
        {
            socket = Connect(host, port);
            if (socket == InvalidSocket)
                return {};
            CloseSocket(socket);
            break;
        }
        return {};
    }
    if (!response.empty() && response[0] == ':')
        return response.substr(1);
    if (!response.empty() && response[0] == '+')
        return response.substr(1);
    return response;
}

std::string RedisGet(const std::string& host, int port, const std::string& key)
{
    Socket socket = Connect(host, port);
    if (socket == InvalidSocket)
        return {};
    const std::vector<std::string> args{"GET", key};
    std::ostringstream command;
    command << '*' << args.size() << "\r\n";
    for (const auto& arg : args)
        command << '$' << arg.size() << "\r\n" << arg << "\r\n";
    const std::string payload = command.str();
    if (send(socket, payload.data(), static_cast<int>(payload.size()), 0) < 0)
    {
        CloseSocket(socket);
        return {};
    }
    std::string header = ReadLine(socket);
    std::string body;
    if (!header.empty() && header[0] == '$')
    {
        const int length = std::stoi(header.substr(1));
        if (length >= 0)
        {
            body.resize(static_cast<size_t>(length));
            size_t received = 0;
            while (received < body.size())
            {
                const int count = recv(socket, &body[received], static_cast<int>(body.size() - received), 0);
                if (count <= 0)
                    break;
                received += static_cast<size_t>(count);
            }
        }
    }
    CloseSocket(socket);
    return body;
}
}

SharedRealtime::SharedRealtime(const std::string& redisUrl)
{
    if (redisUrl.rfind("redis://", 0) == 0)
    {
        std::string authority = redisUrl.substr(8);
        const auto slash = authority.find('/');
        if (slash != std::string::npos)
            authority.resize(slash);
        const auto at = authority.rfind('@');
        if (at != std::string::npos)
        {
            m_password = authority.substr(0, at);
            authority.erase(0, at + 1);
        }
        const auto colon = authority.rfind(':');
        if (colon != std::string::npos)
        {
            m_host = authority.substr(0, colon);
            m_port = std::stoi(authority.substr(colon + 1));
        }
        else
            m_host = authority;
    }
}

bool SharedRealtime::Ready() const
{
    return !RedisCommand(m_host, m_port, {"PING"}).empty();
}

std::uint64_t SharedRealtime::RoomVersion(std::int64_t gameId)
{
    const std::string value = RedisGet(m_host, m_port,
                                       "klyro:room:" + std::to_string(gameId) + ":version");
    try
    {
        return value.empty() ? 0 : std::stoull(value);
    }
    catch (...)
    {
        return 0;
    }
}

bool SharedRealtime::PublishRoom(std::int64_t gameId)
{
    const std::string channel = "klyro:room:" + std::to_string(gameId);
    Increment(gameId);
    return !RedisCommand(m_host, m_port, {"PUBLISH", channel,
                                          std::to_string(RoomVersion(gameId))}).empty();
}

std::uint64_t SharedRealtime::Increment(std::int64_t gameId)
{
    const std::string value = RedisCommand(
        m_host, m_port,
        {"INCR", "klyro:room:" + std::to_string(gameId) + ":version"});
    try
    {
        return value.empty() ? 0 : std::stoull(value);
    }
    catch (...)
    {
        return 0;
    }
}
