#include "ApiClient.h"
#include "ProofOfWork.h"

#define CPPHTTPLIB_OPENSSL_SUPPORT
#include <httplib.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>
#include <thread>
#include <cctype>

#ifndef KLYRO_CLIENT_VERSION
#define KLYRO_CLIENT_VERSION "0.0.0"
#endif

namespace {

std::string ClientUserAgent()
{
    return std::string("KlyroClient/") + KLYRO_CLIENT_VERSION;
}

bool ReadBool(const nlohmann::json& data, const char* key, bool fallback)
{
    const auto it = data.find(key);
    return it != data.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

std::string ReadString(const nlohmann::json& data, const char* key)
{
    const auto it = data.find(key);
    return it != data.end() && it->is_string() ? it->get<std::string>() : std::string();
}

bool ReadInteger(const nlohmann::json& data, const char* key, std::int64_t& value)
{
    const auto it = data.find(key);
    if (it == data.end() || !it->is_number_integer())
        return false;
    value = it->get<std::int64_t>();
    return true;
}

std::string EncodeQueryParameter(const std::string& value)
{
    std::ostringstream encoded;
    encoded << std::uppercase << std::hex;
    for (unsigned char character : value)
    {
        if ((character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') ||
            character == '-' || character == '_' || character == '.' || character == '~')
        {
            encoded << static_cast<char>(character);
        }
        else
        {
            encoded << '%' << std::setw(2) << std::setfill('0')
                    << static_cast<int>(character);
        }
    }
    return encoded.str();
}

struct PersistentHttpCache
{
    std::string host;
    int port = 0;
    bool ssl = false;
    std::unique_ptr<httplib::Client> plain;
    std::unique_ptr<httplib::SSLClient> tls;

    void Reset()
    {
        plain.reset();
        tls.reset();
    }
};

template <typename HttpClient>
httplib::Result SendHttpRequest(HttpClient& http, const std::string& method,
                                const std::string& path, const httplib::Headers& headers,
                                const std::string& payload,
                                const std::string& contentType)
{
    if (method == "GET")
        return http.Get(path, headers);
    if (method == "POST")
        return http.Post(path, headers, payload, contentType);
    if (method == "PATCH")
        return http.Patch(path, headers, payload, contentType);
    if (method == "PUT")
        return http.Put(path, headers, payload, contentType);
    return http.Delete(path, headers);
}

}

ApiClient::ApiClient(std::string host, int port, std::string configurationError)
    : m_Host(std::move(host)), m_ConfigurationError(std::move(configurationError)), m_Port(port)
{
    if (m_Host.rfind("https://", 0) == 0) {
        m_SSL = true;
        m_Host = m_Host.substr(8);
    } else if (m_Host.rfind("http://", 0) == 0) {
        m_Host = m_Host.substr(7);
    }
    const auto slash = m_Host.find('/');
    if (slash != std::string::npos)
        m_Host.erase(slash);
    const auto portSeparator = m_Host.rfind(':');
    if (portSeparator != std::string::npos) {
        m_Port = std::stoi(m_Host.substr(portSeparator + 1));
        m_Host.erase(portSeparator);
    }
    const bool defaultPort = (m_SSL && m_Port == 443) || (!m_SSL && m_Port == 80);
    m_Origin = std::string(m_SSL ? "https://" : "http://") + m_Host;
    if (!defaultPort)
        m_Origin += ":" + std::to_string(m_Port);
}

bool ApiClient::FetchServerUrlFromGitHub(std::string& serverUrl, std::string& error)
{
    httplib::SSLClient http("raw.githubusercontent.com", 443);
    http.enable_server_certificate_verification(true);
    http.set_connection_timeout(5, 0);
    http.set_read_timeout(5, 0);
    const auto response = http.Get(
        "/klyrox101010/klyro/main/server-url.txt");
    if (!response || response->status != 200)
    {
        error = "Could not fetch the API URL from the Klyro GitHub repository";
        if (response)
            error += " (HTTP " + std::to_string(response->status) + ")";
        return false;
    }

    std::string value = response->body;
    const auto first = value.find_first_not_of(" \t\r\n");
    const auto last = value.find_last_not_of(" \t\r\n");
    if (first == std::string::npos)
    {
        error = "The Klyro GitHub API URL file is empty";
        return false;
    }
    value = value.substr(first, last - first + 1);
    const size_t schemeEnd = value.find("://");
    if (value.size() > 2048 || schemeEnd == std::string::npos ||
        (value.compare(0, schemeEnd, "https") != 0 &&
         value.compare(0, schemeEnd, "http") != 0))
    {
        error = "The Klyro GitHub API URL file contains an invalid URL";
        return false;
    }
    const size_t authorityStart = schemeEnd + 3;
    const size_t authorityEnd = value.find_first_of("/?#", authorityStart);
    const std::string authority = value.substr(
        authorityStart, authorityEnd == std::string::npos
            ? std::string::npos : authorityEnd - authorityStart);
    if (authority.empty() || authority.find('@') != std::string::npos ||
        (authorityEnd != std::string::npos &&
         value.substr(authorityEnd) != "/"))
    {
        error = "The Klyro GitHub API URL file must contain only an API origin";
        return false;
    }
    if (value.compare(0, schemeEnd, "http") == 0 &&
        authority != "127.0.0.1:8080" && authority != "localhost:8080" &&
        authority != "[::1]:8080")
    {
        error = "The Klyro API URL must use HTTPS outside local development";
        return false;
    }
    for (unsigned char ch : value)
    {
        if (std::isspace(ch) || ch < 0x20)
        {
            error = "The Klyro GitHub API URL file contains invalid characters";
            return false;
        }
    }
    serverUrl = std::move(value);
    error.clear();
    return true;
}

ApiResult ApiClient::Request(const char* method, const std::string& path,
                             const nlohmann::json& body, bool authenticated,
                             int connectionTimeoutMs, int readTimeoutMs,
                             const std::vector<std::pair<std::string, std::string>>& extraHeaders)
{
    return RequestRaw(method, path, body.dump(), "application/json", authenticated,
                      connectionTimeoutMs, readTimeoutMs, nullptr, extraHeaders);
}

ApiResult ApiClient::RequestRaw(
    const char* method, const std::string& path, const std::string& payload,
    const std::string& contentType, bool authenticated, int connectionTimeoutMs,
    int readTimeoutMs, std::string* rawResponse,
    const std::vector<std::pair<std::string, std::string>>& extraHeaders)
{
    if (!m_ConfigurationError.empty())
        return {false, 0, m_ConfigurationError, nlohmann::json::object()};
    if (m_Host.empty())
        return {false, 0, "The configured API URL is empty", nlohmann::json::object()};
    const std::string methodName(method);
    if (methodName != "GET" && methodName != "POST" && methodName != "PATCH" &&
        methodName != "PUT" && methodName != "DELETE")
        return {false, 0, "Unsupported request", nlohmann::json::object()};

    httplib::Headers headers;
    headers.emplace("Content-Type", contentType);
    for (const auto& header : extraHeaders)
        headers.emplace(header.first, header.second);
    if (authenticated && !m_Token.empty())
        headers.emplace("Authorization", "Bearer " + m_Token);

    thread_local PersistentHttpCache cache;
    if (cache.host != m_Host || cache.port != m_Port || cache.ssl != m_SSL)
    {
        cache.Reset();
        cache.host = m_Host;
        cache.port = m_Port;
        cache.ssl = m_SSL;
    }
    const auto configure = [&](auto& http)
    {
        http.set_connection_timeout(connectionTimeoutMs / 1000,
                                    (connectionTimeoutMs % 1000) * 1000);
        http.set_read_timeout(readTimeoutMs / 1000,
                              (readTimeoutMs % 1000) * 1000);
        http.set_keep_alive(true);
        http.set_tcp_nodelay(true);
    };
    httplib::Result result;
    if (m_SSL)
    {
        if (!cache.tls)
        {
            cache.tls = std::make_unique<httplib::SSLClient>(m_Host, m_Port);
            cache.tls->enable_server_certificate_verification(true);
        }
        configure(*cache.tls);
        result = SendHttpRequest(*cache.tls, methodName, path, headers, payload,
                                 contentType);
    }
    else
    {
        if (!cache.plain)
            cache.plain = std::make_unique<httplib::Client>(m_Host, m_Port);
        configure(*cache.plain);
        result = SendHttpRequest(*cache.plain, methodName, path, headers, payload,
                                 contentType);
    }
    if (!result)
        cache.Reset();

    if (!result)
        return {false, 0, "Cannot connect to the configured API", nlohmann::json::object()};

    ApiResult response;
    response.status = result->status;
    response.ok = result->status >= 200 && result->status < 300;
    if (rawResponse && response.ok)
        *rawResponse = result->body;

    nlohmann::json parsed = nlohmann::json::parse(result->body, nullptr, false);
    if (!parsed.is_discarded())
        response.data = parsed;

    if (response.data.is_object() && response.data.contains("error"))
        response.message = response.data["error"].get<std::string>();
    else if (response.data.is_object() && response.data.contains("message"))
        response.message = response.data["message"].get<std::string>();
    else if (!response.ok)
        response.message = "Request failed (HTTP " + std::to_string(response.status) + ")";
    else
        response.message = "Success";

    return response;
}

void ApiClient::ParseUser(const nlohmann::json& data)
{
    m_CurrentUser.id = data.value("id", 0LL);
    m_CurrentUser.username = data.value("username", "");
    m_CurrentUser.displayName = data.value("displayName", "");
    m_CurrentUser.bio = data.value("bio", "");
    m_CurrentUser.role = data.value("role", "");
    m_CurrentUser.avatarColor = data.value("avatarColor", "blue");
    m_CurrentUser.balance = data.value("balance", 0LL);
}

ApiResult ApiClient::AcquireCaptchaToken(const std::string& action, int keyEvents)
{
    ApiResult config = Request("GET", "/api/v1/captcha/config", {}, false, 5000, 5000);
    if (!config.ok)
        return {false, config.status, "Could not load the security check. Try again.",
                nlohmann::json::object()};

    const bool enabled = ReadBool(config.data, "enabled", false);
    const char* protectionKey = action == "signup" ? "signupEnabled" : "loginEnabled";
    if (!enabled || !ReadBool(config.data, protectionKey, false))
        return {true, 200, "Success", {{"required", false}, {"token", ""}}};

    const std::string siteKey = ReadString(config.data, "siteKey");
    const std::string userAgent = ClientUserAgent();
    // Let the HTTP library pick the encoding it can decode. Asking for gzip
    // breaks requests when the client is built without gzip support.
    const std::vector<std::pair<std::string, std::string>> headers = {
        {"Accept", "application/json"},
        {"Accept-Language", "en-US,en;q=0.9"},
        {"User-Agent", userAgent},
        {"Origin", m_Origin},
    };

    const auto receivedAt = std::chrono::steady_clock::now();
    ApiResult challenge = Request(
        "GET",
        "/api/v1/captcha/challenge?siteKey=" + EncodeQueryParameter(siteKey) +
            "&protocolVersions=1",
        {}, false, 5000, 8000, headers);
    if (!challenge.ok)
    {
        std::string message = "Could not start the security check. Try again.";
        if (ReadString(challenge.data, "error") == "rate_limited")
            message = "Too many security checks. Wait a moment and try again.";
        return {false, challenge.status, message, nlohmann::json::object()};
    }

    std::int64_t protocolVersion = 0;
    std::int64_t difficulty = 0;
    std::int64_t minAgeMs = 0;
    const std::string challengeId = ReadString(challenge.data, "challengeId");
    const std::string prefix = ReadString(challenge.data, "prefix");
    const std::string challengeNonce = ReadString(challenge.data, "nonce");
    if (!ReadInteger(challenge.data, "protocolVersion", protocolVersion) ||
        protocolVersion != 1 || challengeId.empty() || prefix.empty() ||
        challengeNonce.empty() || !ReadInteger(challenge.data, "difficulty", difficulty) ||
        difficulty < 1 || difficulty > 8)
    {
        return {false, challenge.status, "The security check sent an invalid challenge.",
                nlohmann::json::object()};
    }
    if (!ReadInteger(challenge.data, "minAgeMs", minAgeMs) || minAgeMs < 0)
        minAgeMs = 0;
    minAgeMs = std::min<std::int64_t>(minAgeMs, 30000);

    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    nlohmann::json signals = {
        {"meta", {
            {"widgetId", "klyro-desktop"},
            {"siteKey", siteKey},
            {"action", action},
            {"challengeNonce", challengeNonce},
            {"timestamp", nowMs},
            {"userAgent", userAgent},
        }},
        {"environmental", {
            {"nativeClient", true},
            {"webdriver", false},
        }},
        {"behavioral", {
            {"totalPoints", 0},
            {"keyEvents", std::max(0, keyEvents)},
        }},
    };
    const std::string signalsJson = signals.dump();
    const std::string signalsHash = KlyroPoW::Sha256Hex(signalsJson);
    if (signalsHash.empty())
        return {false, 0, "Could not hash the security check request.",
                nlohmann::json::object()};

    const KlyroPoW::SolveResult solved =
        KlyroPoW::Solve(prefix, signalsHash, static_cast<int>(difficulty));
    if (!solved.ok)
        return {false, 0, "Could not solve the security check. Try again.",
                nlohmann::json::object()};

    const std::int64_t elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - receivedAt).count();
    const std::int64_t waitMs = minAgeMs + 50;
    if (elapsed < waitMs)
        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs - elapsed));

    nlohmann::json verifyBody = {
        {"siteKey", siteKey},
        {"action", action},
        {"signals", signals},
        {"signalsJson", signalsJson},
        {"powSolution", {
            {"challengeId", challengeId},
            {"nonce", solved.solution.nonce},
            {"hash", solved.solution.hash},
            {"signalsHash", signalsHash},
        }},
        {"powTiming", {
            {"duration", solved.solution.durationMs},
            {"iterations", solved.solution.iterations},
            {"difficulty", difficulty},
        }},
    };
    ApiResult verified =
        Request("POST", "/api/v1/captcha/verify", verifyBody, false, 5000, 10000, headers);
    if (!verified.ok)
        return {false, verified.status, "The security check is unavailable. Try again.",
                nlohmann::json::object()};

    const std::string token = ReadString(verified.data, "token");
    if (!ReadBool(verified.data, "success", false) || token.empty())
    {
        std::string message = "The security check was not accepted. Try again.";
        if (ReadString(verified.data, "reason") == "rate_limited")
            message = "Too many security checks. Wait a moment and try again.";
        return {false, verified.status, message, nlohmann::json::object()};
    }
    return {true, 200, "Success", {{"required", true}, {"token", token}}};
}

ApiResult ApiClient::Login(const std::string& username, const std::string& password,
                          int keyEvents)
{
    ApiResult captcha = AcquireCaptchaToken("login", keyEvents);
    if (!captcha.ok)
        return captcha;
    nlohmann::json payload = {{"username", username}, {"password", password}};
    if (captcha.data.value("required", false))
        payload["captchaToken"] = captcha.data.value("token", std::string());
    const std::vector<std::pair<std::string, std::string>> headers = {{"Origin", m_Origin}};
    ApiResult result = Request("POST", "/api/v1/auth/web/login", payload, false, 3000, 5000,
                               headers);
    if (!result.ok)
    {
        const std::string code = ReadString(result.data, "error");
        if (code == "captcha_required" || code == "captcha_failed")
            result.message = "The security check was not accepted. Try again.";
        return result;
    }
    if (result.data.contains("token") && result.data["token"].is_string())
        m_Token = result.data["token"].get<std::string>();
    ParseUser(result.data);
    return result;
}

ApiResult ApiClient::Signup(const std::string& username, const std::string& password,
                            const std::string& displayName, int keyEvents)
{
    ApiResult captcha = AcquireCaptchaToken("signup", keyEvents);
    if (!captcha.ok)
        return captcha;
    nlohmann::json payload = {{"username", username}, {"password", password},
                              {"displayName", displayName}};
    if (captcha.data.value("required", false))
        payload["captchaToken"] = captcha.data.value("token", std::string());
    const std::vector<std::pair<std::string, std::string>> headers = {{"Origin", m_Origin}};
    ApiResult result = Request("POST", "/api/v1/auth/web/signup", payload, false, 3000, 5000,
                               headers);
    if (!result.ok)
    {
        const std::string code = ReadString(result.data, "error");
        if (code == "captcha_required" || code == "captcha_failed")
            result.message = "The security check was not accepted. Try again.";
        return result;
    }
    if (result.data.contains("token") && result.data["token"].is_string())
        m_Token = result.data["token"].get<std::string>();
    ParseUser(result.data);
    return result;
}

ApiResult ApiClient::Logout()
{
    ApiResult result = Request("POST", "/api/v1/auth/logout", {}, true);
    if (result.ok)
    {
        m_Token.clear();
        m_CurrentUser = KlyroUser{};
    }
    return result;
}

ApiResult ApiClient::FetchMe()
{
    ApiResult result = Request("GET", "/api/v1/users/me", {}, true);
    if (result.ok)
        ParseUser(result.data);
    return result;
}

ApiResult ApiClient::FetchGames()
{
    ApiResult result = Request("GET", "/api/v1/games?limit=100", {}, true);
    m_Games.clear();
    if (result.ok && result.data.contains("games"))
    {
        for (const auto& game : result.data["games"])
        {
            KlyroGame item;
            item.id = game.value("id", 0LL);
            item.ownerId = game.value("ownerId", 0LL);
            item.name = game.value("name", "Untitled");
            item.description = game.value("description", "");
            item.genre = game.value("genre", "All");
            item.visits = game.value("visits", 0LL);
            item.playing = game.value("playing", 0LL);
            item.averageRating = game.value("averageRating", 0.0);
            item.ratingCount = game.value("ratingCount", 0LL);
            item.isFavorite = game.value("isFavorite", false);
            item.creatorName = game.value("creatorName", "");
            item.isFeatured = game.value("isFeatured", false);
            item.weeklyVisits = game.value("weeklyVisits", 0LL);
            item.shareCode = game.value("shareCode", "");
            item.shareLink = game.value("shareLink", "");
            item.createdAt = game.value("createdAt", "");
            m_Games.push_back(item);
        }
    }
    return result;
}

ApiResult ApiClient::FetchGame(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("GET", "/api/v1/games/" + std::to_string(gameId), {}, true);
}

ApiResult ApiClient::FetchGameByCode(const std::string& code)
{
    if (code.empty())
        return {false, 0, "Enter a game join code", nlohmann::json::object()};
    return Request("GET", "/api/v1/games/code/" + EncodeQueryParameter(code));
}

std::string ApiClient::WebUrl(const std::string& url) const
{
    if (url.empty())
        return {};
    if (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0)
        return url;
    if (url.front() == '/')
        return m_Origin + url;
    return m_Origin + "/" + url;
}

ApiResult ApiClient::RateGame(long long gameId, int rating)
{
    if (gameId <= 0 || rating < 1 || rating > 5)
        return {false, 0, "Invalid game rating", nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/rating",
                   {{"rating", rating}}, true);
}

ApiResult ApiClient::ToggleGameFavorite(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/favorite",
                   {}, true);
}

ApiResult ApiClient::SubmitReport(const std::string& targetType, long long targetId,
                                  const std::string& reason)
{
    if ((targetType != "user" && targetType != "game" &&
         targetType != "asset" && targetType != "message") || targetId <= 0)
        return {false, 0, "Invalid report target", nlohmann::json::object()};
    return Request("POST", "/api/v1/reports",
                   {{"targetType", targetType}, {"targetId", targetId},
                    {"reason", reason}}, true);
}

ApiResult ApiClient::FetchDiscovery()
{
    return Request("GET", "/api/v1/discovery?limit=10");
}

ApiResult ApiClient::DeleteGame(long long gameId)
{
    return Request("DELETE", "/api/v1/games/" + std::to_string(gameId), {}, true);
}

ApiResult ApiClient::UpdateGame(long long gameId, const std::string& name,
                                const std::string& description)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("PATCH", "/api/v1/games/" + std::to_string(gameId),
                   {{"name", name}, {"description", description}}, true);
}

ApiResult ApiClient::FetchGameProject(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("GET", "/api/v1/games/" + std::to_string(gameId) + "/project",
                   {}, true);
}

ApiResult ApiClient::SaveGameProject(long long gameId, const nlohmann::json& project)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("PUT", "/api/v1/games/" + std::to_string(gameId) + "/project",
                   {{"project", project}}, true);
}

ApiResult ApiClient::SaveGameProject(long long gameId, const nlohmann::json& project,
                                     long long expectedRevision)
{
    if (gameId <= 0 || expectedRevision < 0)
        return {false, 0, "Invalid game ID or project revision", nlohmann::json::object()};
    return Request("PUT", "/api/v1/games/" + std::to_string(gameId) + "/project",
                   {{"project", project}, {"expectedRevision", expectedRevision}}, true);
}

ApiResult ApiClient::SaveGameProject(long long gameId, const nlohmann::json& project,
                                     long long expectedRevision,
                                     const nlohmann::json& baseProject)
{
    if (gameId <= 0 || expectedRevision < 0 || !baseProject.is_object())
        return {false, 0, "Invalid project, revision, or base snapshot",
                nlohmann::json::object()};
    return Request("PUT", "/api/v1/games/" + std::to_string(gameId) + "/project",
                   {{"project", project}, {"expectedRevision", expectedRevision},
                    {"baseProject", baseProject}}, true);
}

ApiResult ApiClient::FetchStudioVersions(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("GET", "/api/v1/games/" + std::to_string(gameId) + "/versions",
                   {}, true);
}

ApiResult ApiClient::RestoreStudioVersion(long long gameId, long long versionId,
                                          long long expectedRevision)
{
    if (gameId <= 0 || versionId <= 0 || expectedRevision < 0)
        return {false, 0, "Invalid game ID, version ID, or project revision",
                nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) +
                       "/versions/" + std::to_string(versionId) + "/restore",
                   {{"expectedRevision", expectedRevision}}, true);
}

ApiResult ApiClient::FetchStudioCollaboration(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("GET", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaboration", {}, true);
}

ApiResult ApiClient::UpdateStudioPresence(long long gameId,
                                          const std::string& selectedPart,
                                          const nlohmann::json& cursor)
{
    if (gameId <= 0 || !cursor.is_object())
        return {false, 0, "Invalid game ID or cursor", nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaboration",
                   {{"selectedPart", selectedPart}, {"cursor", cursor}},
                   true, 1000, 1500);
}

ApiResult ApiClient::LeaveStudioCollaboration(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaboration/leave", {}, true);
}

ApiResult ApiClient::AcquireStudioPartLock(long long gameId,
                                           const std::string& partName)
{
    if (gameId <= 0 || partName.empty())
        return {false, 0, "Invalid game ID or part name", nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaboration/locks", {{"partName", partName}}, true);
}

ApiResult ApiClient::ReleaseStudioPartLock(long long gameId,
                                           const std::string& partName)
{
    if (gameId <= 0 || partName.empty())
        return {false, 0, "Invalid game ID or part name", nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaboration/locks/release", {{"partName", partName}}, true);
}

ApiResult ApiClient::AddStudioCollaborator(long long gameId, long long userId,
                                           const std::string& permission)
{
    if (gameId <= 0 || userId <= 0 ||
        (permission != "viewer" && permission != "editor"))
        return {false, 0, "Invalid game, user, or collaborator permission",
                nlohmann::json::object()};
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaborators",
                   {{"userId", userId}, {"permission", permission}}, true);
}

ApiResult ApiClient::RemoveStudioCollaborator(long long gameId, long long userId)
{
    if (gameId <= 0 || userId <= 0)
        return {false, 0, "Invalid game or user ID", nlohmann::json::object()};
    return Request("DELETE", "/api/v1/games/" + std::to_string(gameId) +
                   "/collaborators/" + std::to_string(userId), {}, true);
}

ApiResult ApiClient::VisitGame(long long gameId)
{
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/visit", {}, true);
}

ApiResult ApiClient::JoinGame(long long gameId, const std::string& shareCode)
{
    nlohmann::json payload = nlohmann::json::object();
    if (!shareCode.empty())
        payload["code"] = shareCode;
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/join",
                   payload, true, 1500, 2000);
}

ApiResult ApiClient::SyncGame(long long gameId, float x, float y, float z, float yaw,
                              bool onGround)
{
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/sync",
                   {{"x", x}, {"y", y}, {"z", z}, {"yaw", yaw},
                    {"onGround", onGround}}, true, 1500, 2000);
}

ApiResult ApiClient::UseGamePart(long long gameId, const std::string& part)
{
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/use",
                   {{"part", part}}, true, 1000, 1500);
}

ApiResult ApiClient::StreamGameEvents(
    long long gameId, const std::atomic<bool>& stop,
    const std::function<void(const nlohmann::json&)>& onState)
{
    if (!m_ConfigurationError.empty())
        return {false, 0, m_ConfigurationError, nlohmann::json::object()};
    if (m_Host.empty())
        return {false, 0, "The configured API URL is empty", nlohmann::json::object()};

    const std::string path = "/api/v1/games/" + std::to_string(gameId) + "/events";
    while (!stop.load())
    {
        httplib::Headers headers;
        headers.emplace("Accept", "text/event-stream");
        headers.emplace("Cache-Control", "no-cache");
        if (!m_Token.empty())
            headers.emplace("Authorization", "Bearer " + m_Token);

        int statusCode = 0;
        bool receivedStream = false;
        std::string buffer;
        std::string eventName;
        std::string eventData;
        const auto consume = [&](const char* data, size_t length) -> bool
        {
            if (stop.load())
                return false;
            buffer.append(data, length);
            size_t newline = 0;
            while ((newline = buffer.find('\n')) != std::string::npos)
            {
                std::string line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty())
                {
                    if (!eventData.empty() && (eventName.empty() || eventName == "state"))
                    {
                        const auto parsed = nlohmann::json::parse(eventData, nullptr, false);
                        if (!parsed.is_discarded() && parsed.is_object() && onState)
                            onState(parsed);
                    }
                    eventName.clear();
                    eventData.clear();
                    continue;
                }
                if (line[0] == ':')
                    continue;
                const auto colon = line.find(':');
                const std::string field = colon == std::string::npos
                    ? line : line.substr(0, colon);
                std::string value = colon == std::string::npos
                    ? std::string() : line.substr(colon + 1);
                if (!value.empty() && value[0] == ' ')
                    value.erase(0, 1);
                if (field == "event")
                    eventName = value;
                else if (field == "data")
                {
                    if (!eventData.empty())
                        eventData.push_back('\n');
                    eventData += value;
                }
            }
            return true;
        };
        const auto responseHandler = [&](const httplib::Response& response) -> bool
        {
            statusCode = response.status;
            receivedStream = response.status == 200;
            return receivedStream;
        };

        httplib::Result result;
        if (m_SSL)
        {
            httplib::SSLClient http(m_Host, m_Port);
            http.enable_server_certificate_verification(true);
            http.set_connection_timeout(3, 0);
            http.set_read_timeout(10, 0);
            result = http.Get(path, headers, responseHandler,
                              [&](const char* data, size_t length)
                              {
                                  return consume(data, length);
                              });
        }
        else
        {
            httplib::Client http(m_Host, m_Port);
            http.set_connection_timeout(3, 0);
            http.set_read_timeout(10, 0);
            result = http.Get(path, headers, responseHandler,
                              [&](const char* data, size_t length)
                              {
                                  return consume(data, length);
                              });
        }

        if (stop.load())
            return {true, 200, "Stopped", nlohmann::json::object()};
        if (receivedStream)
        {
            if (!stop.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        if (statusCode == 401 || statusCode == 403 || statusCode == 404)
        {
            std::string message = "Could not open the game event stream";
            if (result && !result->body.empty())
            {
                const auto parsed = nlohmann::json::parse(result->body, nullptr, false);
                if (!parsed.is_discarded() && parsed.is_object() &&
                    parsed.contains("error") && parsed["error"].is_string())
                    message = parsed["error"].get<std::string>();
            }
            return {false, statusCode, message, nlohmann::json::object()};
        }
        for (int wait = 0; wait < 5 && !stop.load(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return {true, 200, "Stopped", nlohmann::json::object()};
}

ApiResult ApiClient::LeaveGame(long long gameId)
{
    return Request("POST", "/api/v1/games/" + std::to_string(gameId) + "/leave",
                   {}, true, 1000, 1000);
}

ApiResult ApiClient::FetchInventory()
{
    return Request("GET", "/api/v1/inventory", {}, true);
}

ApiResult ApiClient::FetchAssets()
{
    return Request("GET", "/api/v1/assets");
}

ApiResult ApiClient::FetchAssetLibrary()
{
    return Request("GET", "/api/v1/assets/library", {}, true);
}

ApiResult ApiClient::CreateStudioAsset(const std::string& name,
                                       const std::string& description,
                                       const std::string& assetType,
                                       const std::string& sourceFormat,
                                       const std::string& mimeType,
                                       const nlohmann::json& metadata,
                                       long long price)
{
    return Request("POST", "/api/v1/assets",
                   {{"name", name}, {"description", description},
                    {"assetType", assetType}, {"sourceFormat", sourceFormat},
                    {"mimeType", mimeType}, {"metadata", metadata},
                    {"price", price}},
                   true);
}

ApiResult ApiClient::UploadStudioAsset(long long assetId,
                                       const std::string& payload)
{
    if (assetId <= 0 || payload.empty() || payload.size() > 25 * 1024 * 1024)
        return {false, 0, "Invalid asset ID or payload size",
                nlohmann::json::object()};
    ApiResult result = RequestRaw(
        "POST", "/api/v1/assets/" + std::to_string(assetId) + "/upload",
        payload, "application/octet-stream", true, 5000, 30000);
    if (result.ok && result.data.is_object() && result.data.contains("uploadUrl"))
        return {false, result.status,
                "This server requires a signed object-storage upload workflow, which "
                "is not supported by the Studio asset publisher",
                result.data};
    return result;
}

ApiResult ApiClient::DownloadStudioAsset(long long assetId, std::string& payload)
{
    payload.clear();
    if (assetId <= 0)
        return {false, 0, "Invalid asset ID", nlohmann::json::object()};
    return RequestRaw("GET", "/api/v1/assets/" + std::to_string(assetId) +
                      "/content", {}, "application/octet-stream", true,
                      5000, 30000, &payload);
}

ApiResult ApiClient::PurchaseAsset(long long assetId)
{
    ApiResult result = Request("POST", "/api/v1/assets/" +
                               std::to_string(assetId) + "/purchase", {}, true);
    if (result.ok && result.data.is_object() && result.data.contains("balance") &&
        result.data["balance"].is_number_integer())
        m_CurrentUser.balance = result.data["balance"].get<long long>();
    return result;
}

ApiResult ApiClient::FetchGamePasses(long long gameId)
{
    if (gameId <= 0)
        return {false, 0, "Invalid game ID", nlohmann::json::object()};
    return Request("GET", "/api/v1/games/" + std::to_string(gameId) + "/passes",
                   {}, true);
}

ApiResult ApiClient::PurchaseGamePass(long long passId)
{
    if (passId <= 0)
        return {false, 0, "Invalid game pass ID", nlohmann::json::object()};
    ApiResult result = Request("POST", "/api/v1/game-passes/" +
                               std::to_string(passId) + "/purchase", {}, true);
    if (result.ok && result.data.is_object() && result.data.contains("balance") &&
        result.data["balance"].is_number_integer())
        m_CurrentUser.balance = result.data["balance"].get<long long>();
    return result;
}

ApiResult ApiClient::UploadCrashReport(const std::string& source,
                                       const std::string& clientVersion,
                                       const std::string& log)
{
    if (log.empty())
        return {false, 0, "Crash log is empty", nlohmann::json::object()};
    return Request("POST", "/api/v1/crash-reports",
                   {{"source", source}, {"clientVersion", clientVersion}, {"log", log}},
                   true);
}

ApiResult ApiClient::FetchFriends()
{
    return Request("GET", "/api/v1/friends", {}, true);
}

ApiResult ApiClient::SearchUsers(const std::string& search)
{
    return Request("GET", "/api/v1/users?search=" + EncodeQueryParameter(search) +
                   "&limit=100", {}, true);
}

ApiResult ApiClient::FetchFriendRequests()
{
    return Request("GET", "/api/v1/friends/requests", {}, true);
}

ApiResult ApiClient::SendFriendRequest(long long userId)
{
    return Request("POST", "/api/v1/friends/" + std::to_string(userId), {}, true);
}

ApiResult ApiClient::AcceptFriendRequest(long long userId)
{
    return Request("POST", "/api/v1/friends/" + std::to_string(userId) + "/accept",
                   {}, true);
}

ApiResult ApiClient::FetchGroups()
{
    return Request("GET", "/api/v1/groups", {}, true);
}

ApiResult ApiClient::CreateGroup(const std::string& name, const std::string& description)
{
    return Request("POST", "/api/v1/groups",
                   {{"name", name}, {"description", description}}, true);
}

ApiResult ApiClient::JoinGroup(long long groupId)
{
    return Request("POST", "/api/v1/groups/" + std::to_string(groupId) + "/join",
                   {}, true);
}

ApiResult ApiClient::FetchMessages(const std::string& channel)
{
    return Request("GET", "/api/v1/messages?channel=" + EncodeQueryParameter(channel),
                   {}, true);
}

ApiResult ApiClient::SendChatMessage(const std::string& body, const std::string& channel,
                                     long long recipientId)
{
    nlohmann::json payload = {{"body", body}, {"channel", channel}};
    if (recipientId > 0)
        payload["recipientId"] = recipientId;
    return Request("POST", "/api/v1/messages", payload, true);
}

ApiResult ApiClient::ReportAntiCheatEvent(const std::string& eventType, const std::string& details,
                                          long long gameId)
{
    nlohmann::json payload = {{"eventType", eventType}, {"details", details}};
    if (gameId > 0)
        payload["gameId"] = gameId;
    return Request("POST", "/api/v1/anticheat/events", payload, true, 1500, 2000);
}

ApiResult ApiClient::ReportAntiCheatDevice(const std::string& hardwareId)
{
    if (!m_SSL)
    {
        return {false, 0, "Device identifier reporting requires HTTPS",
                nlohmann::json::object()};
    }
    return Request("POST", "/api/v1/anticheat/device-id",
                   {{"hardwareId", hardwareId}}, true, 1500, 2000);
}

ApiResult ApiClient::FetchModerationActions()
{
    return Request("GET", "/api/v1/moderation/me", {}, true);
}

ApiResult ApiClient::FetchEconomy()
{
    return Request("GET", "/api/v1/economy", {}, true);
}

ApiResult ApiClient::ClaimPlayReward()
{
    ApiResult result = Request("POST", "/api/v1/economy/earn", {}, true, 1500, 3000);
    if (result.ok && result.data.is_object() && result.data.contains("balance") &&
        result.data["balance"].is_number_integer())
        m_CurrentUser.balance = result.data["balance"].get<long long>();
    return result;
}

ApiResult ApiClient::UpdateProfile(const std::string& displayName, const std::string& bio)
{
    if (m_CurrentUser.id == 0)
        return {false, 0, "Not logged in", nlohmann::json::object()};
    ApiResult result = Request("PATCH", "/api/v1/users/" + std::to_string(m_CurrentUser.id),
                               {{"displayName", displayName}, {"bio", bio}}, true);
    if (result.ok)
        ParseUser(result.data);
    return result;
}

ApiResult ApiClient::UpdateAvatarColor(const std::string& color)
{
    if (m_CurrentUser.id == 0)
        return {false, 0, "Not logged in", nlohmann::json::object()};
    ApiResult result = Request("PATCH", "/api/v1/users/" + std::to_string(m_CurrentUser.id),
                               {{"avatarColor", color}}, true);
    if (result.ok)
        ParseUser(result.data);
    return result;
}

ApiResult ApiClient::CreateGame(const std::string& name, const std::string& description,
                                const std::string& genre)
{
    return Request("POST", "/api/v1/games",
                   {{"name", name}, {"description", description},
                    {"genre", genre}, {"maxPlayers", 50}, {"isPrivate", false}},
                   true);
}
