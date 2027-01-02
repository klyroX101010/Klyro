#include "ApiServer.h"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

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
        std::string host = Environment("KLYRO_HOST", "127.0.0.1");
        int port = ReadPort(Environment(
            "KLYRO_PORT", Environment("PORT", "8080")));
        std::filesystem::path database = Environment("KLYRO_DATABASE", "/var/lib/klyro/klyro.sqlite");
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
            databaseUrl.empty() ? "/opt/klyro/current/migrations"
                                : "/opt/klyro/current/migrations_postgres");
        std::filesystem::path assets = Environment("KLYRO_ASSETS", "/var/lib/klyro/assets");
        std::filesystem::path web = Environment("KLYRO_WEB", "/opt/klyro/current/web");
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

        return RunApiServer(host, port, database, databaseUrl, databasePoolSize,
                            migrations, assets, web,
                            publicBaseUrl, deviceSecret, telemetrySecret);
    }
    catch (const std::exception& exception)
    {
        std::cerr << "klyro-backend: " << exception.what() << '\n';
        return 1;
    }
}
