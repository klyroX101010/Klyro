#pragma once

#include <nlohmann/json.hpp>
#include <sqlite3.h>

#ifdef KLYRO_HAVE_LIBPQ
struct pg_conn;
#endif

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using SqlValue = std::variant<std::nullptr_t, std::int64_t, double, std::string>;

inline SqlValue ToSqlValue(const SqlValue& value) { return value; }
inline SqlValue ToSqlValue(std::nullptr_t) { return nullptr; }
inline SqlValue ToSqlValue(const std::string& value) { return value; }
inline SqlValue ToSqlValue(std::string_view value) { return std::string(value); }
inline SqlValue ToSqlValue(const char* value) { return std::string(value); }
inline SqlValue ToSqlValue(bool value) { return static_cast<std::int64_t>(value); }
inline SqlValue ToSqlValue(double value) { return value; }
inline SqlValue ToSqlValue(float value) { return static_cast<double>(value); }

template <typename T>
    requires std::is_integral_v<T>
inline SqlValue ToSqlValue(T value)
{
    return static_cast<std::int64_t>(value);
}

class Database
{
public:
    explicit Database(const std::filesystem::path& path);
    Database(const std::string& databaseUrl, std::size_t poolSize,
             bool isPostgres);
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    void Migrate(const std::filesystem::path& directory);
    void Exec(const std::string& sql);
    nlohmann::json RowsBound(const std::string& sql, const std::vector<SqlValue>& values);
    nlohmann::json OneBound(const std::string& sql, const std::vector<SqlValue>& values);
    int Changes() const;
    std::int64_t LastInsertId() const;

    template <typename... Args>
    nlohmann::json Rows(const std::string& sql, Args&&... args)
    {
        return RowsBound(sql, std::vector<SqlValue>{ToSqlValue(std::forward<Args>(args))...});
    }

    template <typename... Args>
    nlohmann::json One(const std::string& sql, Args&&... args)
    {
        return OneBound(sql, std::vector<SqlValue>{ToSqlValue(std::forward<Args>(args))...});
    }

    template <typename... Args>
    int Execute(const std::string& sql, Args&&... args)
    {
        RowsBound(sql, std::vector<SqlValue>{ToSqlValue(std::forward<Args>(args))...});
        return Changes();
    }

private:
    sqlite3* m_Handle = nullptr;
#ifdef KLYRO_HAVE_LIBPQ
    std::vector<pg_conn*> m_PostgresConnections;
    std::size_t m_PostgresIndex = 0;
#endif
    bool m_IsPostgres = false;
    int m_Changes = 0;
    std::int64_t m_LastInsertId = 0;
};
