#include "Database.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <regex>
#include <stdexcept>
#include <utility>

#ifdef KLYRO_HAVE_LIBPQ
#include <libpq-fe.h>
#endif

namespace
{
std::mutex g_PostgresPoolMutex;
#ifdef KLYRO_HAVE_LIBPQ
std::string NormalizePostgresSql(const std::string& sql)
{
    std::string normalized = sql;
    normalized = std::regex_replace(normalized,
        std::regex(R"(INTEGER\s+PRIMARY\s+KEY\s+AUTOINCREMENT)", std::regex_constants::icase),
        "BIGSERIAL PRIMARY KEY");
    normalized = std::regex_replace(normalized,
        std::regex(R"(COLLATE\s+NOCASE)", std::regex_constants::icase), "");
    normalized = std::regex_replace(normalized,
        std::regex(R"(INSERT\s+OR\s+IGNORE\s+INTO)", std::regex_constants::icase),
        "INSERT INTO");
    normalized = std::regex_replace(normalized,
        std::regex(R"(datetime\('now'\))", std::regex_constants::icase),
        "CURRENT_TIMESTAMP");
    normalized = std::regex_replace(normalized,
        std::regex(R"(strftime\('[^']*',\s*'now'\))", std::regex_constants::icase),
        "CURRENT_TIMESTAMP");
    normalized = std::regex_replace(normalized,
        std::regex(R"(strftime\('[^']*',\s*'now',\s*'-([0-9]+)\s+days'\))",
                   std::regex_constants::icase),
        "CURRENT_TIMESTAMP - INTERVAL '$1 days'");
    normalized = std::regex_replace(normalized,
        std::regex(R"(printf\('%07d',\s*([^)]+)\))", std::regex_constants::icase),
        "LPAD(($1)::TEXT, 7, '0')");
    normalized = std::regex_replace(normalized,
        std::regex(R"(='K'?\s*\|\|)", std::regex_constants::icase),
        "='K' ||");
    // SQLite's INSERT OR IGNORE is made valid for simple seed inserts.
    std::size_t pos = 0;
    while ((pos = normalized.find("INSERT INTO", pos)) != std::string::npos)
    {
        if (pos >= 8 && normalized.compare(pos - 8, 8, "IGNORE ") == 0)
            normalized.erase(pos - 8, 8);
        pos += 11;
    }
    return normalized;
}

std::string TranslatePlaceholders(const std::string& sql)
{
    std::string translated;
    translated.reserve(sql.size());
    int number = 1;
    char quote = 0;
    for (std::size_t i = 0; i < sql.size(); ++i)
    {
        const char ch = sql[i];
        if (quote)
        {
            translated.push_back(ch);
            if (ch == quote)
            {
                if (i + 1 < sql.size() && sql[i + 1] == quote)
                {
                    translated.push_back(sql[++i]);
                    continue;
                }
                quote = 0;
            }
        }
        else if (ch == '\'' || ch == '"')
        {
            quote = ch;
            translated.push_back(ch);
        }
        else if (ch == '?')
        {
            translated += '$';
            translated += std::to_string(number++);
        }
        else
            translated.push_back(ch);
    }
    return translated;
}

pg_conn* CheckPostgres(PGresult* result, pg_conn* connection, const char* operation)
{
    if (!result)
        throw std::runtime_error(std::string(operation) + ": " +
                                 (connection ? PQerrorMessage(connection) : "PostgreSQL connection failed"));
    const ExecStatusType status = PQresultStatus(result);
    if (status != PGRES_COMMAND_OK && status != PGRES_TUPLES_OK)
    {
        const char* message = PQresultErrorMessage(result);
        PQclear(result);
        throw std::runtime_error(std::string(operation) + ": " +
                                 (message ? message : "PostgreSQL error"));
    }
    return connection;
}
#endif

void CheckSqlite(sqlite3* handle, int result, const char* operation)
{
    if (result != SQLITE_OK)
        throw std::runtime_error(std::string(operation) + ": " +
                                 (handle ? sqlite3_errmsg(handle) : "SQLite initialization failed"));
}

void BindValue(sqlite3* handle, sqlite3_stmt* statement, int index, const SqlValue& value)
{
    const int result = std::visit(
        [statement, index](const auto& item) -> int
        {
            using Value = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<Value, std::nullptr_t>)
                return sqlite3_bind_null(statement, index);
            else if constexpr (std::is_same_v<Value, std::int64_t>)
                return sqlite3_bind_int64(statement, index, item);
            else if constexpr (std::is_same_v<Value, double>)
                return sqlite3_bind_double(statement, index, item);
            else
                return sqlite3_bind_text(statement, index, item.c_str(),
                                         static_cast<int>(item.size()), SQLITE_TRANSIENT);
        },
        value);
    CheckSqlite(handle, result, "Could not bind database parameter");
}

nlohmann::json ReadRow(sqlite3_stmt* statement)
{
    nlohmann::json row = nlohmann::json::object();
    const int columns = sqlite3_column_count(statement);
    for (int index = 0; index < columns; ++index)
    {
        const char* name = sqlite3_column_name(statement, index);
        switch (sqlite3_column_type(statement, index))
        {
        case SQLITE_INTEGER:
            row[name] = sqlite3_column_int64(statement, index);
            break;
        case SQLITE_FLOAT:
            row[name] = sqlite3_column_double(statement, index);
            break;
        case SQLITE_TEXT:
            row[name] = reinterpret_cast<const char*>(sqlite3_column_text(statement, index));
            break;
        case SQLITE_NULL:
            row[name] = nullptr;
            break;
        default:
            row[name] = nullptr;
            break;
        }
    }
    return row;
}

bool HasColumn(sqlite3* handle, const std::string& table, const std::string& column)
{
    sqlite3_stmt* statement = nullptr;
    const std::string query = "PRAGMA table_info(" + table + ")";
    CheckSqlite(handle, sqlite3_prepare_v2(handle, query.c_str(), -1, &statement, nullptr),
                "Could not inspect database schema");
    bool found = false;
    int result = SQLITE_OK;
    while ((result = sqlite3_step(statement)) == SQLITE_ROW)
    {
        const auto* name = reinterpret_cast<const char*>(sqlite3_column_text(statement, 1));
        if (name && column == name)
            found = true;
    }
    CheckSqlite(handle, result == SQLITE_DONE ? SQLITE_OK : result,
                "Could not inspect database schema");
    sqlite3_finalize(statement);
    return found;
}
}

Database::Database(const std::filesystem::path& path)
{
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path());
    CheckSqlite(nullptr,
                sqlite3_open_v2(path.string().c_str(), &m_Handle,
                                SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                                nullptr),
                "Could not open database");
    sqlite3_busy_timeout(m_Handle, 5000);
    Exec("PRAGMA foreign_keys = ON");
    Exec("PRAGMA journal_mode = WAL");
    Exec("PRAGMA synchronous = NORMAL");
}

Database::Database(const std::string& databaseUrl, std::size_t poolSize,
                   bool isPostgres)
{
    m_IsPostgres = isPostgres;
#ifndef KLYRO_HAVE_LIBPQ
    (void)databaseUrl;
    (void)poolSize;
    throw std::runtime_error("PostgreSQL support is unavailable: libpq was not found at build time");
#else
    if (databaseUrl.empty())
        throw std::runtime_error("KLYRO_DATABASE_URL is empty");
    if (poolSize == 0)
        poolSize = 5;
    m_PostgresConnections.reserve(poolSize);
    for (std::size_t index = 0; index < poolSize; ++index)
    {
        pg_conn* connection = PQconnectdb(databaseUrl.c_str());
        if (!connection)
            throw std::runtime_error("Could not allocate PostgreSQL connection");
        if (PQstatus(connection) != CONNECTION_OK)
        {
            const std::string message = PQerrorMessage(connection);
            PQfinish(connection);
            throw std::runtime_error("Could not connect to PostgreSQL: " + message);
        }
        m_PostgresConnections.push_back(connection);
    }
#endif
}

Database::~Database()
{
#ifdef KLYRO_HAVE_LIBPQ
    if (m_IsPostgres)
    {
        for (pg_conn* connection : m_PostgresConnections)
            if (connection)
                PQfinish(connection);
        m_PostgresConnections.clear();
        return;
    }
#endif
    if (m_Handle)
        sqlite3_close(m_Handle);
}

void Database::Exec(const std::string& sql)
{
#ifdef KLYRO_HAVE_LIBPQ
    if (m_IsPostgres)
    {
        std::string normalized = NormalizePostgresSql(sql);
        if (sql.find("INSERT OR IGNORE") != std::string::npos)
        {
            const auto semicolon = normalized.find(';');
            if (semicolon != std::string::npos)
                normalized.insert(semicolon, " ON CONFLICT DO NOTHING");
            else
                normalized += " ON CONFLICT DO NOTHING";
        }
        normalized = TranslatePlaceholders(normalized);
        std::lock_guard<std::mutex> lock(g_PostgresPoolMutex);
        pg_conn* connection = m_PostgresConnections[m_PostgresIndex++ % m_PostgresConnections.size()];
        PGresult* result = PQexec(connection, normalized.c_str());
        CheckPostgres(result, connection, "Database command failed");
        const char* tuples = PQcmdTuples(result);
        m_Changes = tuples && *tuples ? std::atoi(tuples) : 0;
        PQclear(result);
        if (normalized.find("INSERT") == 0)
        {
            PGresult* idResult = PQexec(connection, "SELECT lastval()");
            if (idResult && PQresultStatus(idResult) == PGRES_TUPLES_OK &&
                PQntuples(idResult) == 1)
                m_LastInsertId = std::strtoll(PQgetvalue(idResult, 0, 0), nullptr, 10);
            else
                m_LastInsertId = 0;
            if (idResult)
                PQclear(idResult);
        }
        return;
    }
#endif
    char* error = nullptr;
    const int result = sqlite3_exec(m_Handle, sql.c_str(), nullptr, nullptr, &error);
    if (result != SQLITE_OK)
    {
        const std::string message = error ? error : sqlite3_errmsg(m_Handle);
        sqlite3_free(error);
        throw std::runtime_error("Database command failed: " + message);
    }
}

nlohmann::json Database::RowsBound(const std::string& sql, const std::vector<SqlValue>& values)
{
#ifdef KLYRO_HAVE_LIBPQ
    if (m_IsPostgres)
    {
        std::string translated = TranslatePlaceholders(NormalizePostgresSql(sql));
        if (sql.find("INSERT OR IGNORE") != std::string::npos)
        {
            const auto semicolon = translated.find(';');
            if (semicolon != std::string::npos)
                translated.insert(semicolon, " ON CONFLICT DO NOTHING");
            else
                translated += " ON CONFLICT DO NOTHING";
        }
        std::vector<const char*> parameters(values.size());
        std::vector<std::string> textValues(values.size());
        for (std::size_t index = 0; index < values.size(); ++index)
        {
            std::visit([&, index](const auto& item)
            {
                using Value = std::decay_t<decltype(item)>;
                if constexpr (std::is_same_v<Value, std::nullptr_t>)
                    textValues[index].clear();
                else if constexpr (std::is_same_v<Value, std::string>)
                    textValues[index] = item;
                else
                    textValues[index] = std::to_string(item);
            }, values[index]);
            parameters[index] = std::holds_alternative<std::nullptr_t>(values[index])
                                ? nullptr : textValues[index].c_str();
        }
        std::lock_guard<std::mutex> lock(g_PostgresPoolMutex);
        pg_conn* connection = m_PostgresConnections[m_PostgresIndex++ % m_PostgresConnections.size()];
        PGresult* result = PQexecParams(connection, translated.c_str(),
                                        static_cast<int>(parameters.size()),
                                        nullptr, parameters.data(), nullptr, nullptr, 0);
        CheckPostgres(result, connection, "Could not execute database query");
        const char* tuples = PQcmdTuples(result);
        m_Changes = tuples && *tuples ? std::atoi(tuples) : 0;
        nlohmann::json rows = nlohmann::json::array();
        const int columnCount = PQnfields(result);
        for (int rowIndex = 0; rowIndex < PQntuples(result); ++rowIndex)
        {
            nlohmann::json row = nlohmann::json::object();
            for (int columnIndex = 0; columnIndex < columnCount; ++columnIndex)
            {
                const char* name = PQfname(result, columnIndex);
                if (PQgetisnull(result, rowIndex, columnIndex))
                    row[name] = nullptr;
                else
                {
                    const char* value = PQgetvalue(result, rowIndex, columnIndex);
                    const Oid type = PQftype(result, columnIndex);
                    if (type == 20 || type == 21 || type == 23) // int8/int2/int4
                        row[name] = std::stoll(value);
                    else if (type == 700 || type == 701) // float4/float8
                        row[name] = std::stod(value);
                    else if (type == 16) // bool
                        row[name] = (value[0] == 't');
                    else
                        row[name] = value;
                }
            }
            rows.push_back(std::move(row));
        }
        if (translated.find("INSERT") == 0)
        {
            if (PQnfields(result) > 0)
            {
                for (int columnIndex = 0; columnIndex < PQnfields(result); ++columnIndex)
                {
                    if (std::string(PQfname(result, columnIndex)) == "id" &&
                        PQntuples(result) > 0 && !PQgetisnull(result, 0, columnIndex))
                        m_LastInsertId = std::strtoll(PQgetvalue(result, 0, columnIndex),
                                                      nullptr, 10);
                }
            }
            if (m_LastInsertId == 0)
            {
                PGresult* idResult = PQexec(connection, "SELECT lastval()");
                if (idResult && PQresultStatus(idResult) == PGRES_TUPLES_OK &&
                    PQntuples(idResult) == 1)
                    m_LastInsertId = std::strtoll(PQgetvalue(idResult, 0, 0), nullptr, 10);
                if (idResult)
                    PQclear(idResult);
            }
        }
        PQclear(result);
        return rows;
    }
#endif
    sqlite3_stmt* statement = nullptr;
    CheckSqlite(m_Handle,
                sqlite3_prepare_v2(m_Handle, sql.c_str(), -1, &statement, nullptr),
                "Could not prepare database query");
    try
    {
        for (size_t index = 0; index < values.size(); ++index)
            BindValue(m_Handle, statement, static_cast<int>(index + 1), values[index]);

        nlohmann::json rows = nlohmann::json::array();
        int result = SQLITE_OK;
        while ((result = sqlite3_step(statement)) == SQLITE_ROW)
            rows.push_back(ReadRow(statement));
        CheckSqlite(m_Handle, result == SQLITE_DONE ? SQLITE_OK : result,
                    "Could not execute database query");
        sqlite3_finalize(statement);
        return rows;
    }
    catch (...)
    {
        sqlite3_finalize(statement);
        throw;
    }
}

nlohmann::json Database::OneBound(const std::string& sql, const std::vector<SqlValue>& values)
{
    const nlohmann::json rows = RowsBound(sql, values);
    return rows.empty() ? nlohmann::json(nullptr) : rows.front();
}

int Database::Changes() const
{
#ifdef KLYRO_HAVE_LIBPQ
    if (m_IsPostgres)
        return m_Changes;
#endif
    return sqlite3_changes(m_Handle);
}

std::int64_t Database::LastInsertId() const
{
#ifdef KLYRO_HAVE_LIBPQ
    if (m_IsPostgres)
        return m_LastInsertId;
#endif
    return sqlite3_last_insert_rowid(m_Handle);
}

void Database::Migrate(const std::filesystem::path& directory)
{
#ifdef KLYRO_HAVE_LIBPQ
    if (m_IsPostgres)
    {
        Exec("CREATE TABLE IF NOT EXISTS schema_migrations "
             "(version TEXT PRIMARY KEY, applied_at TEXT NOT NULL)");
        std::vector<std::filesystem::path> migrations;
        if (!std::filesystem::exists(directory))
            throw std::runtime_error("Migration directory does not exist: " + directory.string());
        for (const auto& entry : std::filesystem::directory_iterator(directory))
            if (entry.is_regular_file() && entry.path().extension() == ".sql")
                migrations.push_back(entry.path());
        std::sort(migrations.begin(), migrations.end());
        for (const auto& migration : migrations)
        {
            const std::string version = migration.filename().string();
            if (!One("SELECT version FROM schema_migrations WHERE version = ?", version).is_null())
                continue;
            std::ifstream file(migration, std::ios::binary);
            if (!file)
                throw std::runtime_error("Could not read migration: " + migration.string());
            std::string sql((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
            try
            {
                std::string escapedVersion;
                escapedVersion.reserve(version.size());
                for (char ch : version)
                {
                    escapedVersion.push_back(ch);
                    if (ch == '\'')
                        escapedVersion.push_back('\'');
                }
                Exec("BEGIN;\nSELECT pg_advisory_xact_lock(hashtext('klyro-migrations'));\n" + sql +
                     "\nINSERT INTO schema_migrations(version, applied_at) VALUES('" +
                     escapedVersion + "', CURRENT_TIMESTAMP);\nCOMMIT;");
            }
            catch (...)
            {
                try { Exec("ROLLBACK"); } catch (...) {}
                throw;
            }
        }
        return;
    }
#endif
    Exec("CREATE TABLE IF NOT EXISTS schema_migrations "
         "(version TEXT PRIMARY KEY, applied_at TEXT NOT NULL)");

    std::vector<std::filesystem::path> migrations;
    if (!std::filesystem::exists(directory))
        throw std::runtime_error("Migration directory does not exist: " + directory.string());
    for (const auto& entry : std::filesystem::directory_iterator(directory))
    {
        if (entry.is_regular_file() && entry.path().extension() == ".sql")
            migrations.push_back(entry.path());
    }
    std::sort(migrations.begin(), migrations.end());

    for (const auto& migration : migrations)
    {
        const std::string version = migration.filename().string();
        if (!One("SELECT version FROM schema_migrations WHERE version = ?", version).is_null())
            continue;

        std::ifstream file(migration, std::ios::binary);
        if (!file)
            throw std::runtime_error("Could not read migration: " + migration.string());
        std::string sql((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());
        if (version == "0002_user_avatar_color.sql" &&
            HasColumn(m_Handle, "users", "avatar_color"))
            sql.clear();
        if (version == "0008_game_discovery.sql" &&
            HasColumn(m_Handle, "games", "is_featured"))
        {
            const std::string addColumn =
                "ALTER TABLE games ADD COLUMN is_featured INTEGER NOT NULL DEFAULT 0;";
            const auto position = sql.find(addColumn);
            if (position != std::string::npos)
                sql.erase(position, addColumn.size());
        }
        try
        {
            Exec("BEGIN IMMEDIATE");
            Exec(sql);
            Execute("INSERT INTO schema_migrations(version, applied_at) VALUES(?, datetime('now'))",
                    version);
            Exec("COMMIT");
        }
        catch (...)
        {
            try { Exec("ROLLBACK"); } catch (...) {}
            throw;
        }
    }
}
