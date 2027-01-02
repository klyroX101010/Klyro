#pragma once

#include <cstdint>
#include <string>

class SharedRealtime
{
public:
    explicit SharedRealtime(const std::string& redisUrl);

    bool Ready() const;
    std::uint64_t RoomVersion(std::int64_t gameId);
    bool PublishRoom(std::int64_t gameId);
    std::uint64_t Increment(std::int64_t gameId);

private:
    std::string m_host = "127.0.0.1";
    int m_port = 6379;
    std::string m_password;
};
