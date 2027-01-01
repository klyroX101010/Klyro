#include "ApiServer.h"

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef __linux__
#include <unistd.h>
#endif

namespace
{
std::string Environment(const char* key, const std::string& fallback)
{
    const char* value = std::getenv(key);
    return value && *value ? value : fallback;
}

int ReadPort(const std::string& value)
{
    size_t consumed = 0;
    const int port = std::stoi(value, &consumed);
    if (consumed != value.size() || port < 1 || port > 65535)
        throw std::invalid_argument("Port must be between 1 and 65535");
    return port;
}

std::filesystem::path ExecutablePath(const char* argument)
{
#ifdef __linux__
    std::array<char, 4096> buffer{};
    const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size());
    if (length > 0)
    {
        std::string raw(buffer.data(), static_cast<size_t>(length));
        static constexpr std::string_view deletedSuffix = " (deleted)";
        if (raw.size() > deletedSuffix.size() &&
            raw.compare(raw.size() - deletedSuffix.size(), deletedSuffix.size(),
                        deletedSuffix) == 0)
            raw.resize(raw.size() - deletedSuffix.size());
        return std::filesystem::path(raw);
    }
#endif
    if (!argument || !*argument)
        return {};
    std::error_code error;
    const auto path = std::filesystem::absolute(argument, error);
    return error ? std::filesystem::path() : path;
}
}

int main(int argc, char** argv)
{
    try
    {
        if (!std::getenv("KLYRO_INSTANCE_ID") || !*std::getenv("KLYRO_INSTANCE_ID"))
        {
#ifdef _WIN32
            _putenv_s("KLYRO_INSTANCE_ID", "klyro-instance-local");
#else
            setenv("KLYRO_INSTANCE_ID", "klyro-instance-local", 0);
#endif
        }
        for (int index = 1; index < argc; ++index)
        {
            if (std::string(argv[index]) == "--dry-run")
            {
                const char* databaseUrl = std::getenv("KLYRO_DATABASE_URL");
                const char* assetProvider = std::getenv("KLYRO_ASSET_PROVIDER");
                const char* redisUrl = std::getenv("KLYRO_REDIS_URL");
                if (databaseUrl && *databaseUrl &&
                    std::string(databaseUrl).rfind("postgresql://", 0) != 0 &&
                    std::string(databaseUrl).rfind("postgres://", 0) != 0)
                    throw std::invalid_argument("KLYRO_DATABASE_URL must be a PostgreSQL URL or be unset");
                if (assetProvider && std::string(assetProvider) == "s3" &&
                    (!std::getenv("KLYRO_S3_PUBLIC_URL") ||
                     !*std::getenv("KLYRO_S3_PUBLIC_URL")))
                    throw std::invalid_argument("KLYRO_S3_PUBLIC_URL is required for S3 assets");
                if (redisUrl && *redisUrl &&
                    std::string(redisUrl).rfind("redis://", 0) != 0)
                    throw std::invalid_argument("KLYRO_REDIS_URL must be redis://...");
                std::cout << "Klyro configuration valid\n";
                return 0;
            }
        }
        std::string host = Environment("KLYRO_HOST", "0.0.0.0");
        int port = ReadPort(Environment(
            "KLYRO_PORT", Environment("PORT", "8080")));
        std::filesystem::path database = Environment("KLYRO_DATABASE", "/data/klyro.sqlite");
        const std::string databaseUrl = Environment("KLYRO_DATABASE_URL", "");
        const std::string poolSizeText = Environment("KLYRO_DATABASE_POOL_SIZE", "5");
        size_t databasePoolSize = 5;
        try
        {
            databasePoolSize = std::stoul(poolSizeText);
            if (databasePoolSize == 0)
                throw std::invalid_argument("pool size");
        }
        catch (...)
        {
            throw std::invalid_argument("KLYRO_DATABASE_POOL_SIZE must be a positive integer");
        }
        std::filesystem::path migrations = Environment(
            "KLYRO_MIGRATIONS",
            databaseUrl.empty() ? "/app/migrations" : "/app/migrations_postgres");
        std::filesystem::path assets = Environment("KLYRO_ASSETS", "/data/assets");
        std::filesystem::path web = Environment("KLYRO_WEB", "/app/web");
        std::string publicBaseUrl = Environment(
            "PUBLIC_BASE_URL", "https://klyro-production-10d25636.up.railway.app");
        const std::string deviceSecret = Environment("DEVICE_ID_HMAC_SECRET", "");
        const std::string telemetrySecret = Environment("EDGE_TELEMETRY_SECRET", "");

        for (int index = 1; index < argc; ++index)
        {
            const std::string argument = argv[index];
            if (argument == "--help")
            {
                std::cout << "Usage: klyro-backend [--host HOST] [--port PORT] "
                             "[--database PATH] [--migrations PATH] [--asset-directory PATH] "
                             "[--web-directory PATH] [--dry-run]\n";
                return 0;
            }
            if (index + 1 >= argc)
                throw std::invalid_argument("Missing value for " + argument);
            const std::string value = argv[++index];
            if (argument == "--host")
                host = value;
            else if (argument == "--port")
                port = ReadPort(value);
            else if (argument == "--database")
                database = value;
            else if (argument == "--migrations")
                migrations = value;
            else if (argument == "--asset-directory")
                assets = value;
            else if (argument == "--web-directory")
                web = value;
            else if (argument == "--public-base-url")
                publicBaseUrl = value;
            else
                throw std::invalid_argument("Unknown option: " + argument);
        }

        const std::filesystem::path executablePath =
            ExecutablePath(argc > 0 ? argv[0] : "");
        const int status = RunApiServer(host, port, database, databaseUrl, databasePoolSize,
                                        migrations, assets, web,
                                        publicBaseUrl, deviceSecret, telemetrySecret,
                                        executablePath);
#ifndef _WIN32
        if (status == kApiServerReloadExitCode && !executablePath.empty())
        {
            std::vector<char*> arguments;
            arguments.reserve(static_cast<size_t>(argc) + 1);
            for (int index = 0; index < argc; ++index)
                arguments.push_back(argv[index]);
            arguments.push_back(nullptr);
            execv(executablePath.c_str(), arguments.data());
            std::cerr << "klyro-backend: could not reload: " << std::strerror(errno) << '\n';
            return 1;
        }
#endif
        return status;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "klyro-backend: " << exception.what() << '\n';
        return 1;
    }
}
