#pragma once

#include <filesystem>
#include <string>

inline constexpr int kApiServerReloadExitCode = 75;

int RunApiServer(const std::string& host, int port,
                 const std::filesystem::path& databasePath,
                 const std::string& databaseUrl,
                 std::size_t databasePoolSize,
                 const std::filesystem::path& migrationDirectory,
                 const std::filesystem::path& assetDirectory,
                 const std::filesystem::path& webDirectory,
                 const std::string& publicBaseUrl,
                 const std::string& deviceIdHmacSecret,
                 const std::string& telemetrySecret,
                 const std::filesystem::path& executablePath);
