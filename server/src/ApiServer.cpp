#include "ApiServer.h"

#include "Captcha.h"
#include "ClientAddress.h"
#include "AgentIdentity.h"
#include "AiDetections.h"
#include "Database.h"
#include "Decoys.h"
#include "EdgeSensor.h"
#include "GameLogic.h"
#include "ResponseActions.h"
#include "Roles.h"
#include "SharedRealtime.h"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using Json = nlohmann::json;
using klyro::GameLogic;

struct AuthUser
{
    std::int64_t id = 0;
    std::string username;
    std::string role;
};

std::string Now()
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto seconds = system_clock::to_time_t(now);
    const auto millis = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    std::ostringstream result;
    result << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S") << '.'
           << std::setw(3) << std::setfill('0') << millis << 'Z';
    return result.str();
}

std::string AfterSeconds(long long seconds)
{
    using namespace std::chrono;
    const auto expiry = system_clock::now() +
                        duration_cast<system_clock::duration>(std::chrono::seconds(seconds));
    const auto time = system_clock::to_time_t(expiry);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif
    std::ostringstream result;
    result << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S") << ".000Z";
    return result.str();
}

std::string Hex(const unsigned char* bytes, size_t length)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string result(length * 2, '0');
    for (size_t i = 0; i < length; ++i)
    {
        result[i * 2] = digits[bytes[i] >> 4];
        result[i * 2 + 1] = digits[bytes[i] & 0x0f];
    }
    return result;
}

std::string RandomHex(size_t bytes = 32)
{
    std::vector<unsigned char> data(bytes);
    if (RAND_bytes(data.data(), static_cast<int>(data.size())) != 1)
        throw std::runtime_error("Cryptographic random generation failed");
    return Hex(data.data(), data.size());
}

std::string Sha256(std::string_view value)
{
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(reinterpret_cast<const unsigned char*>(value.data()), value.size(), digest.data());
    return Hex(digest.data(), digest.size());
}

std::string HmacSha256(std::string_view secret, std::string_view value)
{
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    if (!HMAC(EVP_sha256(), secret.data(), static_cast<int>(secret.size()),
              reinterpret_cast<const unsigned char*>(value.data()), value.size(),
              digest.data(), &length))
        throw std::runtime_error("HMAC generation failed");
    return Hex(digest.data(), length);
}

bool ConstantTimeEquals(std::string_view left, std::string_view right)
{
    return left.size() == right.size() &&
           CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
}

std::string PasswordHash(const std::string& password, const std::string& salt)
{
    std::array<unsigned char, 32> digest{};
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                          reinterpret_cast<const unsigned char*>(salt.data()),
                          static_cast<int>(salt.size()), 100000, EVP_sha256(),
                          static_cast<int>(digest.size()), digest.data()) != 1)
        throw std::runtime_error("Password hashing failed");
    return "pbkdf2$100000$" + salt + "$" + Hex(digest.data(), digest.size());
}

bool VerifyPassword(const std::string& password, const std::string& salt,
                    const std::string& stored)
{
    const std::string prefix = "pbkdf2$100000$" + salt + "$";
    if (stored.rfind(prefix, 0) != 0)
        return false;
    const std::string candidate = PasswordHash(password, salt);
    unsigned char difference = 0;
    const size_t start = prefix.size();
    if (candidate.size() - start != stored.size() - start)
        return false;
    for (size_t i = start; i < candidate.size(); ++i)
        difference |= static_cast<unsigned char>(candidate[i] ^ stored[i]);
    return difference == 0;
}

bool ValidText(const Json& value, size_t maxLength, bool allowEmpty = true,
               bool singleLine = false)
{
    if (!value.is_string())
        return false;
    const std::string text = value.get<std::string>();
    if (text.size() > maxLength || (!allowEmpty && text.empty()))
        return false;
    for (unsigned char ch : text)
    {
        if (ch < 0x20 && ch != '\n' && ch != '\r' && ch != '\t')
            return false;
        if (ch == 0x7f || (singleLine && (ch == '\n' || ch == '\r')))
            return false;
    }
    return true;
}

bool ValidUsername(const Json& value)
{
    if (!value.is_string())
        return false;
    const std::string text = value.get<std::string>();
    return text.size() >= 3 && text.size() <= 32 &&
           std::all_of(text.begin(), text.end(), [](unsigned char ch)
           {
               return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
           });
}

bool ValidDisplayName(const Json& value)
{
    if (!ValidText(value, 50, false, true))
        return false;
    const std::string text = value.get<std::string>();
    return text.find("\xe2\x80\xae") == std::string::npos &&
           text.find("\xe2\x80\xad") == std::string::npos;
}

bool ValidUrl(const Json& value)
{
    if (value.is_null() || value == "")
        return true;
    if (!value.is_string())
        return false;
    const std::string text = value.get<std::string>();
    return text.rfind("https://", 0) == 0 || text.rfind("http://", 0) == 0;
}

bool ValidAssetMimeType(const Json& value)
{
    static const std::set<std::string> Allowed = {
        "application/octet-stream",
        "application/json",
        "application/vnd.klyro.mesh",
        "model/gltf-binary",
        "model/gltf+json",
        "image/png",
        "image/jpeg",
        "image/webp",
        "audio/ogg",
        "audio/wav",
        "audio/mpeg",
    };
    return value.is_string() && Allowed.contains(value.get<std::string>());
}

Json ReadBody(const httplib::Request& request)
{
    if (request.body.empty())
        return Json::object();
    Json body = Json::parse(request.body, nullptr, false);
    return body.is_discarded() ? Json(nullptr) : body;
}

void Respond(httplib::Response& response, int status, const Json& body)
{
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
}

void Error(httplib::Response& response, int status, const std::string& message)
{
    Respond(response, status, {{"error", message}});
}

void Success(httplib::Response& response, const Json& body = Json::object(), int status = 200)
{
    Respond(response, status, body);
}

std::string ClientAddress(const httplib::Request& request)
{
    return ClientIpAddress(request);
}

std::optional<AuthUser> Authenticate(Database& db, const httplib::Request& request)
{
    const std::string authorization = request.get_header_value("Authorization");
    if (authorization.rfind("Bearer ", 0) != 0)
        return std::nullopt;
    const Json row = db.One(
        "SELECT u.id, u.username, u.role FROM sessions s "
        "JOIN users u ON u.id = s.user_id WHERE s.token_hash = ? AND s.expires_at > ?",
        Sha256(authorization.substr(7)), Now());
    if (row.is_null())
        return std::nullopt;
    return AuthUser{row.value("id", 0LL), row.value("username", ""),
                    row.value("role", "user")};
}

bool RequireAuth(Database& db, const httplib::Request& request,
                 httplib::Response& response, AuthUser& user)
{
    const auto auth = Authenticate(db, request);
    if (!auth)
    {
        Error(response, 401, "Authentication required");
        return false;
    }
    user = *auth;
    return true;
}

bool RequirePermission(Database& db, const AuthUser& user, httplib::Response& response,
                       const std::string& permission)
{
    if (Roles::Has(db, user.role, permission))
        return true;
    Error(response, 403, "Missing permission: " + permission);
    return false;
}

bool RateLimit(Database& db, const std::string& key, int limit, int windowSeconds)
{
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto start = now - (now % windowSeconds);
    const Json row = db.One("SELECT count, window_start FROM rate_limits WHERE key = ?", key);
    if (row.is_null() || row.value("window_start", 0LL) != start)
    {
        db.Execute(
            "INSERT INTO rate_limits(key, window_start, count) VALUES(?, ?, 1) "
            "ON CONFLICT(key) DO UPDATE SET window_start = excluded.window_start, count = 1",
            key, start);
        return true;
    }
    if (row.value("count", 0LL) >= limit)
        return false;
    db.Execute("UPDATE rate_limits SET count = count + 1 WHERE key = ?", key);
    return true;
}

void Audit(Database& db, std::int64_t actorId, const std::string& action,
           const std::string& targetType, std::int64_t targetId,
           const std::string& details = "")
{
    db.Execute("INSERT INTO audit_log(actor_id, action, target_type, target_id, details, created_at) "
               "VALUES(?, ?, ?, ?, ?, ?)",
               actorId, action, targetType, targetId, details, Now());
}

std::string ActiveSince()
{
    return AfterSeconds(-15);
}

constexpr double kMaxPlayerSpeed = 13.5;
constexpr double kMaxPlayerJumpSpeed = 14.0;
constexpr double kMovementSlack = 0.75;
constexpr double kJumpSlack = 1.0;
constexpr double kMaxMovementGapSeconds = 1.5;

void RecordSuspiciousMovement(Database& db, std::int64_t userId,
                              std::int64_t gameId, const std::string& details)
{
    const Json recent = db.One(
        "SELECT 1 FROM anticheat_events WHERE user_id = ? AND game_id = ? "
        "AND event_type = 'suspicious_movement' AND created_at >= ? LIMIT 1",
        userId, gameId, AfterSeconds(-30));
    if (!recent.is_null())
        return;
    db.Execute(
        "INSERT INTO anticheat_events(user_id, event_type, details, game_id, created_at) "
        "VALUES(?, 'suspicious_movement', ?, ?, ?)",
        userId, details, gameId, Now());
}

Json GamePlayers(Database& db, std::int64_t gameId, const std::string& since)
{
    Json players = db.Rows(
        "SELECT gp.user_id AS userId, u.display_name AS displayName, "
        "u.avatar_color AS avatarColor, gp.x, gp.y, gp.z, gp.yaw, gp.on_ground AS onGround "
        "FROM game_players gp JOIN users u ON u.id = gp.user_id "
        "WHERE gp.game_id = ? AND gp.last_seen_at >= ? ORDER BY gp.user_id",
        gameId, since);
    for (Json& player : players)
    {
        if (!player.is_object() || !player.contains("onGround"))
            continue;
        if (player["onGround"].is_boolean())
            continue;
        player["onGround"] = player["onGround"].is_number()
            ? player["onGround"].get<double>() != 0.0 : true;
    }
    return players;
}

Json NearbyMessages(Database& db, std::int64_t gameId, std::int64_t userId,
                    const std::string& since)
{
    const Json receiver = db.One(
        "SELECT x, y, z FROM game_players WHERE game_id = ? AND user_id = ? "
        "AND last_seen_at >= ?", gameId, userId, since);
    if (receiver.is_null())
        return nullptr;
    Json messages = Json::array();
    for (const Json& row : db.Rows(
             "SELECT m.id, m.sender_id, u.display_name AS sender_name, m.recipient_id, "
             "m.channel, m.body, m.created_at, gp.x, gp.y, gp.z FROM messages m "
             "JOIN users u ON u.id = m.sender_id LEFT JOIN game_players gp "
             "ON gp.game_id = ? AND gp.user_id = m.sender_id "
             "WHERE m.channel = ? ORDER BY m.id DESC LIMIT 100",
             gameId, "proximity:" + std::to_string(gameId)))
    {
        if (row["x"].is_null() || row["y"].is_null() || row["z"].is_null())
            continue;
        const double dx = row["x"].get<double>() - receiver["x"].get<double>();
        const double dy = row["y"].get<double>() - receiver["y"].get<double>();
        const double dz = row["z"].get<double>() - receiver["z"].get<double>();
        if (std::sqrt(dx * dx + dy * dy + dz * dz) <= 30.0)
            messages.push_back({{"id", row["id"]}, {"senderId", row["sender_id"]},
                                {"senderName", row["sender_name"]},
                                {"recipientId", row["recipient_id"]},
                                {"channel", row["channel"]}, {"body", row["body"]},
                                {"createdAt", row["created_at"]}});
    }
    std::reverse(messages.begin(), messages.end());
    return messages;
}

struct GameRealtimeState
{
    bool ok = false;
    Json payload = Json::object();
};

GameRealtimeState ReadGameRealtimeState(Database& db, GameLogic& gameLogic,
                                        std::int64_t gameId, std::int64_t userId,
                                        std::uint64_t knownSceneRevision,
                                        std::uint64_t afterLogId)
{
    const std::string since = ActiveSince();
    if (db.One("SELECT 1 FROM game_players WHERE game_id = ? AND user_id = ? "
               "AND last_seen_at >= ?", gameId, userId, since).is_null())
        return {};
    const Json messages = NearbyMessages(db, gameId, userId, since);
    if (messages.is_null())
        return {};
    Json payload = {{"gameId", gameId},
                    {"players", GamePlayers(db, gameId, since)},
                    {"messages", messages}};
    gameLogic.FillRealtimeState(gameId, userId, knownSceneRevision, afterLogId, payload);
    return {true, std::move(payload)};
}

void EnsureDefaultGamePasses(Database& db, std::int64_t gameId)
{
    const Json existing = db.One(
        "SELECT COUNT(*) AS count FROM game_passes WHERE game_id = ?", gameId);
    if (existing.value("count", 0LL) > 0)
        return;
    const std::string now = Now();
    db.Execute("INSERT INTO game_passes(game_id, name, description, price, perk, created_at) "
               "VALUES(?, ?, ?, ?, ?, ?)", gameId, std::string("Speed Boost"),
               std::string("Run 30% faster in this game."), 30, std::string("speed"), now);
    db.Execute("INSERT INTO game_passes(game_id, name, description, price, perk, created_at) "
               "VALUES(?, ?, ?, ?, ?, ?)", gameId, std::string("High Jump"),
               std::string("Jump higher in this game."), 30, std::string("jump"), now);
    db.Execute("INSERT INTO game_passes(game_id, name, description, price, perk, created_at) "
               "VALUES(?, ?, ?, ?, ?, ?)", gameId, std::string("Super Pack"),
               std::string("Speed Boost and High Jump together."), 50, std::string("all"), now);
}

bool IsRestricted(Database& db, std::int64_t userId, const std::string& action)
{
    return !db.One(
        "SELECT 1 FROM moderation_actions WHERE target_user_id = ? AND action = ? "
        "AND revoked_at IS NULL AND (expires_at IS NULL OR expires_at > ?) LIMIT 1",
        userId, action, Now()).is_null();
}

Json PublicUser(const Json& row)
{
    return {{"id", row.value("id", 0LL)},
            {"username", row.value("username", "")},
            {"displayName", row.value("display_name", "")},
            {"bio", row.value("bio", "")},
            {"createdAt", row.value("created_at", "")}};
}

Json PublicGame(const Json& row)
{
    return {{"id", row.value("id", 0LL)},
            {"ownerId", row.value("owner_id", 0LL)},
            {"name", row.value("name", "")},
            {"description", row.value("description", "")},
            {"genre", row.value("genre", "All")},
            {"isPrivate", row.value("is_private", 0) != 0},
            {"maxPlayers", row.value("max_players", 50)},
            {"visits", row.value("visits", 0LL)},
            {"playing", row.value("playing", 0LL)},
            {"iconUrl", row.value("icon_url", "")},
            {"placeUrl", row.value("place_url", "")},
            {"shareCode", row.value("share_code", "")},
            {"createdAt", row.value("created_at", "")},
            {"updatedAt", row.value("updated_at", "")}};
}

std::string NormalizeShareCode(const std::string& input)
{
    std::string code;
    code.reserve(input.size());
    for (unsigned char ch : input)
    {
        if (std::isalnum(ch))
            code.push_back(static_cast<char>(std::toupper(ch)));
    }
    if (code.size() > 16)
        code.resize(16);
    return code;
}

bool ValidShareCode(const std::string& code)
{
    return code.size() >= 4 && code.size() <= 16;
}

std::string GenerateShareCode(Database& db)
{
    static constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        unsigned char bytes[8]{};
        if (RAND_bytes(bytes, sizeof(bytes)) != 1)
            throw std::runtime_error("Could not generate a game share code");
        std::string code;
        code.reserve(sizeof(bytes));
        for (unsigned char byte : bytes)
            code.push_back(alphabet[byte % (sizeof(alphabet) - 1)]);
        if (db.One("SELECT 1 FROM games WHERE share_code = ?", code).is_null())
            return code;
    }
    throw std::runtime_error("Could not generate a unique game share code");
}

std::string GameShareLink(const std::string& publicBaseUrl, const std::string& code)
{
    std::string base = publicBaseUrl;
    while (!base.empty() && base.back() == '/')
        base.pop_back();
    return base + "/game/" + code;
}

bool ValidVector(const Json& value, double minimum, double maximum)
{
    if (!value.is_array() || value.size() != 3)
        return false;
    for (const Json& component : value)
    {
        if (!component.is_number())
            return false;
        const double number = component.get<double>();
        if (!std::isfinite(number) || number < minimum || number > maximum)
            return false;
    }
    return true;
}

bool ValidProject(const Json& project)
{
    if (!project.is_object() || !project.contains("version") ||
        !project["version"].is_number_integer() ||
        project["version"].get<int>() != 1 ||
        !ValidText(project.value("name", Json()), 80, false, true) ||
        !ValidText(project.value("description", Json("")), 2000) ||
        !ValidText(project.value("script", Json("")), 16384) ||
        !project.contains("parts") || !project["parts"].is_array() ||
        project["parts"].size() > 256)
        return false;
    std::set<std::string> names;
    std::set<std::string> meshNames;
    if (project.contains("meshes"))
    {
        if (!project["meshes"].is_array() || project["meshes"].size() > 128)
            return false;
        for (const Json& mesh : project["meshes"])
        {
            if (!mesh.is_object() ||
                !ValidText(mesh.value("name", Json()), 64, false, true))
                return false;
            const std::string name = mesh["name"].get<std::string>();
            if (!meshNames.insert(name).second)
                return false;
            if (mesh.contains("assetId"))
            {
                if (!mesh["assetId"].is_string())
                    return false;
                const std::string assetId = mesh["assetId"].get<std::string>();
                const bool localId = assetId.rfind("local-sha256-", 0) == 0 &&
                    assetId.size() == 77 &&
                    std::all_of(assetId.begin() + 13, assetId.end(),
                        [](unsigned char ch)
                        {
                            return (ch >= '0' && ch <= '9') ||
                                   (ch >= 'a' && ch <= 'f');
                        });
                std::int64_t parsedLibraryId = 0;
                const auto parsed = std::from_chars(
                    assetId.data(), assetId.data() + assetId.size(), parsedLibraryId);
                const bool libraryId = !assetId.empty() && assetId.size() <= 19 &&
                    parsed.ec == std::errc{} &&
                    parsed.ptr == assetId.data() + assetId.size() &&
                    parsedLibraryId > 0;
                if (!assetId.empty() && !localId && !libraryId)
                    return false;
            }
        }
    }
    for (const Json& part : project["parts"])
    {
        if (!part.is_object() || !ValidText(part.value("name", Json()), 48, false, true) ||
            !ValidVector(part.value("position", Json()), -10000, 10000) ||
            !ValidVector(part.value("size", Json()), 0.05, 1000) ||
            !ValidVector(part.value("rotation", Json()), -36000, 36000) ||
            !ValidVector(part.value("color", Json()), 0, 1))
            return false;
        if (part.contains("meshName"))
        {
            if (!ValidText(part["meshName"], 64, true, true))
                return false;
            const std::string meshName = part["meshName"].get<std::string>();
            if (!meshName.empty() && !meshNames.contains(meshName))
                return false;
        }
        if (!names.insert(part["name"].get<std::string>()).second)
            return false;
    }
    return true;
}

bool CanViewStudioProject(Database& db, std::int64_t gameId, const AuthUser& auth)
{
    const Json game = db.One("SELECT owner_id FROM games WHERE id = ?", gameId);
    if (game.is_null())
        return false;
    if (game.value("owner_id", 0LL) == auth.id || auth.role == "admin")
        return true;
    return !db.One(
        "SELECT 1 FROM game_collaborators WHERE game_id = ? AND user_id = ? "
        "AND permission IN ('viewer', 'editor')",
        gameId, auth.id).is_null();
}

bool CanEditStudioProject(Database& db, std::int64_t gameId, const AuthUser& auth)
{
    const Json game = db.One("SELECT owner_id FROM games WHERE id = ?", gameId);
    if (game.is_null())
        return false;
    if (game.value("owner_id", 0LL) == auth.id || auth.role == "admin")
        return true;
    return !db.One(
        "SELECT 1 FROM game_collaborators WHERE game_id = ? AND user_id = ? "
        "AND permission = 'editor'",
        gameId, auth.id).is_null();
}

Json StudioCollaborationState(Database& db, std::int64_t gameId)
{
    Json presence = Json::array();
    for (const Json& row : db.Rows(
             "SELECT p.user_id, u.username, u.display_name, p.selected_part, "
             "p.cursor_json, p.updated_at FROM studio_presence p "
             "JOIN users u ON u.id = p.user_id WHERE p.game_id = ? "
             "AND p.expires_at > ? ORDER BY p.updated_at DESC",
             gameId, Now()))
    {
        Json cursor = Json::parse(row.value("cursor_json", ""), nullptr, false);
        if (cursor.is_discarded() || !cursor.is_object())
            cursor = Json::object();
        presence.push_back({
            {"userId", row["user_id"]},
            {"username", row.value("username", "")},
            {"displayName", row.value("display_name", "")},
            {"selectedPart", row.value("selected_part", "")},
            {"cursor", std::move(cursor)},
            {"updatedAt", row["updated_at"]},
        });
    }

    Json locks = Json::array();
    for (const Json& row : db.Rows(
             "SELECT l.part_name, l.user_id, u.username, l.expires_at "
             "FROM studio_part_locks l JOIN users u ON u.id = l.user_id "
             "WHERE l.game_id = ? AND l.expires_at > ? ORDER BY l.part_name",
             gameId, Now()))
    {
        locks.push_back({
            {"partName", row["part_name"]},
            {"userId", row["user_id"]},
            {"username", row.value("username", "")},
            {"expiresAt", row["expires_at"]},
        });
    }
    const Json project = db.One(
        "SELECT revision FROM game_projects WHERE game_id = ?", gameId);
    return {{"presence", std::move(presence)}, {"locks", std::move(locks)},
            {"revision", project.is_null()
                ? 0LL : project.value("revision", 0LL)}};
}

bool ChangedPartIsLockedByOther(Database& db, std::int64_t gameId,
                                std::int64_t userId, const Json& current,
                                const Json& proposed, std::string& lockedPart)
{
    std::map<std::string, Json> before;
    std::map<std::string, Json> after;
    for (const Json& part : current.value("parts", Json::array()))
        before.emplace(part.value("name", ""), part);
    for (const Json& part : proposed.value("parts", Json::array()))
        after.emplace(part.value("name", ""), part);

    for (const auto& [name, oldPart] : before)
    {
        const auto next = after.find(name);
        if (next != after.end() && next->second == oldPart)
            continue;
        const Json lock = db.One(
            "SELECT user_id FROM studio_part_locks WHERE game_id = ? "
            "AND part_name = ? AND expires_at > ?",
            gameId, name, Now());
        if (!lock.is_null() && lock.value("user_id", 0LL) != userId)
        {
            lockedPart = name;
            return true;
        }
    }
    return false;
}

bool SameOptionalJson(bool leftPresent, const Json& left,
                      bool rightPresent, const Json& right)
{
    return leftPresent == rightPresent && (!leftPresent || left == right);
}

bool IsNamedJsonArray(const Json& value)
{
    if (!value.is_array())
        return false;
    std::set<std::string> names;
    for (const Json& item : value)
    {
        if (!item.is_object() || !item.contains("name") ||
            !item["name"].is_string() ||
            !names.insert(item["name"].get<std::string>()).second)
            return false;
    }
    return true;
}

bool CanAccessLibraryAsset(Database& db, const AuthUser& user, std::int64_t assetId)
{
    const Json asset = db.One(
        "SELECT creator_id, state, price, asset_type FROM assets WHERE id = ?", assetId);
    if (asset.is_null())
        return false;
    if (asset.value("asset_type", "") != "mesh")
        return false;
    if (asset.value("creator_id", 0LL) == user.id)
        return true;
    if (!db.One("SELECT asset_id FROM inventory WHERE user_id = ? AND asset_id = ?",
                user.id, assetId).is_null())
        return true;
    return asset.value("state", "") == "approved" &&
           asset.value("price", 0LL) == 0;
}

bool ProjectMeshAssetsAuthorized(Database& db, const AuthUser& user,
                                 const Json& project, std::string& error)
{
    if (!project.contains("meshes"))
        return true;
    for (const Json& mesh : project["meshes"])
    {
        if (!mesh.contains("assetId") || mesh["assetId"] == "")
            continue;
        const std::string assetId = mesh["assetId"].get<std::string>();
        if (assetId.rfind("local-sha256-", 0) == 0)
            continue;
        std::int64_t numericId = 0;
        const auto parsed = std::from_chars(
            assetId.data(), assetId.data() + assetId.size(), numericId);
        if (parsed.ec != std::errc{} ||
            parsed.ptr != assetId.data() + assetId.size() ||
            numericId <= 0 ||
            !CanAccessLibraryAsset(db, user, numericId))
        {
            error = "Studio project references an asset unavailable to this account";
            return false;
        }
    }
    return true;
}

bool MergeOptionalJson(bool hasBase, const Json& base,
                       bool hasProposed, const Json& proposed,
                       bool hasCurrent, const Json& current,
                       Json& merged, const std::string& path,
                       std::string& conflict);

bool MergeNamedJsonArray(const Json& base, const Json& proposed,
                         const Json& current, Json& merged,
                         const std::string& path, std::string& conflict)
{
    std::map<std::string, Json> baseByName;
    std::map<std::string, Json> proposedByName;
    std::map<std::string, Json> currentByName;
    for (const Json& item : base)
        baseByName.emplace(item["name"].get<std::string>(), item);
    for (const Json& item : proposed)
        proposedByName.emplace(item["name"].get<std::string>(), item);
    for (const Json& item : current)
        currentByName.emplace(item["name"].get<std::string>(), item);

    std::set<std::string> allNames;
    for (const auto& [name, unused] : baseByName)
    {
        (void)unused;
        allNames.insert(name);
    }
    for (const auto& [name, unused] : proposedByName)
    {
        (void)unused;
        allNames.insert(name);
    }
    for (const auto& [name, unused] : currentByName)
    {
        (void)unused;
        allNames.insert(name);
    }

    std::vector<std::string> order;
    std::set<std::string> seen;
    for (const Json& item : current)
    {
        const std::string name = item["name"].get<std::string>();
        if (seen.insert(name).second)
            order.push_back(name);
    }
    for (const Json& item : proposed)
    {
        const std::string name = item["name"].get<std::string>();
        if (seen.insert(name).second)
            order.push_back(name);
    }

    std::map<std::string, Json> result;
    for (const std::string& name : allNames)
    {
        const auto before = baseByName.find(name);
        const auto proposal = proposedByName.find(name);
        const auto latest = currentByName.find(name);
        Json item;
        if (!MergeOptionalJson(
                before != baseByName.end(),
                before == baseByName.end() ? Json() : before->second,
                proposal != proposedByName.end(),
                proposal == proposedByName.end() ? Json() : proposal->second,
                latest != currentByName.end(),
                latest == currentByName.end() ? Json() : latest->second,
                item, path + "[" + name + "]", conflict))
            return false;
        if (!item.is_discarded())
            result.emplace(name, std::move(item));
    }

    merged = Json::array();
    for (const std::string& name : order)
    {
        const auto item = result.find(name);
        if (item != result.end())
            merged.push_back(item->second);
    }
    return true;
}

bool MergeOptionalJson(bool hasBase, const Json& base,
                       bool hasProposed, const Json& proposed,
                       bool hasCurrent, const Json& current,
                       Json& merged, const std::string& path,
                       std::string& conflict)
{
    if (SameOptionalJson(hasBase, base, hasProposed, proposed))
    {
        if (hasCurrent)
            merged = current;
        else
            merged = Json(Json::value_t::discarded);
        return true;
    }
    if (SameOptionalJson(hasBase, base, hasCurrent, current) ||
        SameOptionalJson(hasProposed, proposed, hasCurrent, current))
    {
        if (hasProposed)
            merged = proposed;
        else
            merged = Json(Json::value_t::discarded);
        return true;
    }

    if (hasBase && hasProposed && hasCurrent &&
        base.is_object() && proposed.is_object() && current.is_object())
    {
        merged = Json::object();
        std::set<std::string> keys;
        for (auto it = base.begin(); it != base.end(); ++it)
            keys.insert(it.key());
        for (auto it = proposed.begin(); it != proposed.end(); ++it)
            keys.insert(it.key());
        for (auto it = current.begin(); it != current.end(); ++it)
            keys.insert(it.key());
        for (const std::string& key : keys)
        {
            const bool before = base.contains(key);
            const bool proposal = proposed.contains(key);
            const bool latest = current.contains(key);
            Json child;
            if (!MergeOptionalJson(
                    before, before ? base[key] : Json(),
                    proposal, proposal ? proposed[key] : Json(),
                    latest, latest ? current[key] : Json(),
                    child, path.empty() ? key : path + "." + key, conflict))
                return false;
            if (!child.is_discarded())
                merged[key] = std::move(child);
        }
        return true;
    }

    if (hasBase && hasProposed && hasCurrent &&
        IsNamedJsonArray(base) && IsNamedJsonArray(proposed) &&
        IsNamedJsonArray(current))
        return MergeNamedJsonArray(base, proposed, current, merged, path, conflict);

    conflict = path.empty() ? "project" : path;
    return false;
}

std::optional<std::int64_t> PathId(const std::string& path, const std::string& pattern)
{
    std::smatch match;
    if (!std::regex_match(path, match, std::regex(pattern)))
        return std::nullopt;
    try { return std::stoll(match[1].str()); }
    catch (...) { return std::nullopt; }
}

std::string LoadWebPage(const std::filesystem::path& webDirectory,
                        const std::string& fileName)
{
    const auto path = webDirectory / fileName;
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("Could not read frontend: " + path.string());
    std::string page((std::istreambuf_iterator<char>(file)),
                     std::istreambuf_iterator<char>());
    if (page.empty())
        throw std::runtime_error("Frontend page is empty: " + path.string());
    return page;
}

class RealtimeHub
{
public:
    explicit RealtimeHub(SharedRealtime* shared = nullptr)
        : m_shared(shared)
    {
    }

    void Notify(std::int64_t gameId)
    {
        if (m_shared)
            m_shared->PublishRoom(gameId);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_versions[gameId];
        }
        m_changed.notify_all();
    }

    std::uint64_t Version(std::int64_t gameId) const
    {
        if (m_shared)
        {
            const auto sharedVersion = m_shared->RoomVersion(gameId);
            if (sharedVersion)
                return sharedVersion;
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto found = m_versions.find(gameId);
        return found == m_versions.end() ? 0 : found->second;
    }

    void Wait(std::int64_t gameId, std::uint64_t version, int timeoutMs) const
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_changed.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&]
        {
            if (m_stopped)
                return true;
            const auto found = m_versions.find(gameId);
            const auto current = found == m_versions.end() ? 0 : found->second;
            return current != version;
        });
    }

    void Stop()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stopped = true;
        }
        m_changed.notify_all();
    }

    bool Stopped() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_stopped;
    }

    bool SharedReady() const
    {
        return m_shared ? m_shared->Ready() : true;
    }

private:
    mutable std::mutex m_mutex;
    mutable std::condition_variable m_changed;
    std::map<std::int64_t, std::uint64_t> m_versions;
    SharedRealtime* m_shared = nullptr;
    bool m_stopped = false;
};

class WebAssets
{
public:
    explicit WebAssets(std::filesystem::path directory)
        : m_directory(std::move(directory))
    {
        for (const char* name : {"index.html", "compare.html", "admin.html", "admin.css",
                                 "admin.js", "bot-detection.js", "auth.html", "auth.js",
                                 "klyro-captcha.js"})
            m_fallback.emplace(name, LoadWebPage(m_directory, name));
    }

    std::string Get(const std::string& fileName) const
    {
        try
        {
            return LoadWebPage(m_directory, fileName);
        }
        catch (const std::exception& exception)
        {
            std::cerr << "Web asset reload failed: " << exception.what() << '\n';
            const auto found = m_fallback.find(fileName);
            return found == m_fallback.end() ? std::string() : found->second;
        }
    }

private:
    std::filesystem::path m_directory;
    std::map<std::string, std::string> m_fallback;
};

// Bot detection scoring. Keep this table in sync with WEIGHTS in
// server/web/bot-detection.js.
int BotFlagWeight(const std::string& flag)
{
    static const std::map<std::string, int> weights{
        {"webdriver", 40},
        {"automation_framework", 35},
        {"headless", 25},
        {"ai_crawler", 50},
        {"mouse_low_count", 25},
        {"mouse_linear_path", 20},
        {"mouse_constant_velocity", 15},
        {"mouse_instant_movements", 15},
        {"mouse_grid_aligned", 10},
        {"click_instant", 30},
        {"click_no_pre_move", 20},
        {"click_ghost", 45},
        {"scroll_constant_speed", 15},
        {"synthetic_mouse_move", 40},
        {"synthetic_click", 35},
        {"webgl_software", 30},
        {"webgl_no_unmasked", 25},
        {"webgl_unavailable", 20},
        {"webgl_low_extensions", 15},
        {"audio_zero", 20},
        {"audio_mocked", 25},
        {"audio_unavailable", 15},
        {"audio_timeout", 10},
        {"canvas_unavailable", 20},
        {"canvas_blocked", 15},
        {"cdp_artifact", 40},
        {"messagechannel_failure", 10},
        {"chrome_missing_object", 10},
        {"chrome_missing_app", 10},
        {"chrome_missing_loadtimes", 10},
        {"permission_inconsistency", 20},
        {"iframe_webdriver_true", 40},
        {"iframe_no_chrome", 25},
        {"iframe_other_mismatch", 10},
        {"ai_extension_assistant", 15},
        {"ai_writing_extension", 10},
        {"ai_other_signal", 8},
        {"mutation_observer_modified", 5},
        {"claude_extension", 15},
        {"chatgpt_extension", 15},
        {"copilot_extension", 15},
        {"gemini_extension", 15},
        {"perplexity_extension", 15},
        {"monica_extension", 10},
        {"jasper_extension", 10},
        {"writesonic_extension", 10},
        {"merlin_extension", 10},
        {"sider_extension", 10},
        {"maxai_extension", 10},
        {"generic_ai_extension", 8},
        {"ai_context_menu", 8},
        {"modified_mutation_observer", 5},
        {"wrapped_fetch", 0},
        {"wrapped_xhr", 0},
        {"ghost_clicks", 45},
        {"instant_clicks", 30},
        {"clicks_no_pre_movement", 25},
        {"extension_click", 40},
        {"extension_click_ratio", 25},
        {"honeypot", 60},
    };
    const auto found = weights.find(flag);
    return found == weights.end() ? 0 : found->second;
}

bool IsKnownBotFlag(const std::string& flag)
{
    static const std::set<std::string> knownFlags{
        "webdriver", "automation_framework", "headless", "ai_crawler",
        "mouse_low_count", "mouse_linear_path", "mouse_constant_velocity",
        "mouse_instant_movements", "mouse_grid_aligned", "click_instant",
        "click_no_pre_move", "click_ghost", "scroll_constant_speed",
        "synthetic_mouse_move", "synthetic_click", "webgl_software",
        "webgl_no_unmasked", "webgl_unavailable", "webgl_low_extensions",
        "audio_zero", "audio_mocked", "audio_unavailable", "audio_timeout",
        "canvas_unavailable", "canvas_blocked", "cdp_artifact",
        "messagechannel_failure", "chrome_missing_object", "chrome_missing_app",
        "chrome_missing_loadtimes", "permission_inconsistency",
        "iframe_webdriver_true", "iframe_no_chrome", "iframe_other_mismatch",
        "ai_extension_assistant", "ai_writing_extension", "ai_other_signal",
        "mutation_observer_modified", "claude_extension", "chatgpt_extension",
        "copilot_extension", "gemini_extension", "perplexity_extension",
        "monica_extension", "jasper_extension", "writesonic_extension",
        "merlin_extension", "sider_extension", "maxai_extension",
        "generic_ai_extension", "ai_context_menu", "modified_mutation_observer",
        "wrapped_fetch", "wrapped_xhr", "ghost_clicks", "instant_clicks",
        "clicks_no_pre_movement", "extension_click", "extension_click_ratio",
        "honeypot"};
    return knownFlags.contains(flag);
}

bool IsWeakBotFlag(const std::string& flag)
{
    static const std::set<std::string> weak{
        "mouse_low_count", "webgl_unavailable", "webgl_low_extensions",
        "audio_unavailable", "audio_timeout", "messagechannel_failure",
        "iframe_other_mismatch",
    };
    return weak.contains(flag);
}

int BotDetectionScore(const std::vector<std::string>& flags)
{
    int strong = 0;
    int weak = 0;
    for (const std::string& flag : flags)
    {
        if (IsWeakBotFlag(flag))
            weak += BotFlagWeight(flag);
        else
            strong += BotFlagWeight(flag);
    }
    return std::min(100, strong + (strong > 0 ? weak : 0));
}

bool ValidBotSessionId(const Json& value)
{
    if (!value.is_string())
        return false;
    const std::string text = value.get<std::string>();
    if (text.size() < 8 || text.size() > 64)
        return false;
    return std::all_of(text.begin(), text.end(), [](unsigned char ch)
    {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    });
}

bool ValidBotPagePath(const Json& value)
{
    return ValidText(value, 512, false, true) &&
           value.get<std::string>().rfind("/", 0) == 0;
}

std::string WebHostname(const httplib::Request& request)
{
    return Captcha::Hostname(request.get_header_value("Origin"),
                             request.get_header_value("Referer"),
                             request.get_header_value("Host"));
}

std::string LowerHeaderName(std::string value)
{
    for (char& ch : value)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return value;
}

std::map<std::string, std::string> RequestHeaderMap(const httplib::Request& request)
{
    std::map<std::string, std::string> headers;
    for (const auto& item : request.headers)
    {
        const std::string key = LowerHeaderName(item.first);
        if (headers.find(key) == headers.end())
            headers[key] = item.second;
    }
    return headers;
}

bool CaptchaPeerTrusted()
{
    const char* raw = std::getenv("KLYRO_CAPTCHA_UNTRUSTED_PEER");
    if (raw == nullptr)
        return true;
    std::string value = LowerHeaderName(raw);
    return !(value == "1" || value == "true" || value == "yes" || value == "on");
}

Captcha::RequestInfo BuildCaptchaRequest(const httplib::Request& request)
{
    Captcha::RequestInfo info;
    info.ip = ClientAddress(request);
    info.userAgent = request.get_header_value("User-Agent");
    info.hostname = WebHostname(request);
    info.headers = RequestHeaderMap(request);
    info.peerTrusted = CaptchaPeerTrusted();
    return info;
}

std::string RequestCaptchaToken(const httplib::Request& request, const Json& body)
{
    const std::string header = request.get_header_value("X-Klyro-Captcha-Token");
    if (!header.empty())
        return header;
    if (body.is_object())
    {
        if (body.contains("captchaToken") && body["captchaToken"].is_string())
            return body["captchaToken"].get<std::string>();
        if (body.contains("klyro_captcha_token") && body["klyro_captcha_token"].is_string())
            return body["klyro_captcha_token"].get<std::string>();
    }
    return "";
}

void RespondApi(httplib::Response& response, const Captcha::ApiResult& result)
{
    Respond(response, result.status, result.body);
}

Json SessionPayload(Database& db, const Json& user, const std::string& token)
{
    return {{"id", user["id"]}, {"username", user["username"]},
            {"displayName", user["display_name"]}, {"bio", user["bio"]},
            {"avatarColor", user["avatar_color"]}, {"status", "online"},
            {"balance", user["balance"]}, {"role", user["role"]},
            {"permissions", Roles::ForRole(db, user.value("role", std::string("user")))},
            {"createdAt", user["created_at"]}, {"token", token}};
}

std::string CreateSession(Database& db, std::int64_t userId)
{
    const std::string token = RandomHex();
    const std::string now = Now();
    db.Execute("DELETE FROM sessions WHERE expires_at <= ?", now);
    db.Execute("INSERT INTO sessions(token_hash, user_id, expires_at, created_at) VALUES(?, ?, ?, ?)",
               Sha256(token), userId, AfterSeconds(30LL * 86400), now);
    db.Execute("UPDATE users SET status = 'online' WHERE id = ?", userId);
    return token;
}

void HandleSignup(Database& db, const httplib::Request& request, httplib::Response& response,
                  Captcha::Runtime& captchaRuntime, bool returnSession)
{
    if (!RateLimit(db, "signup:" + ClientAddress(request), 5, 3600))
    {
        Error(response, 429, "Too many signup attempts");
        return;
    }
    const Json body = ReadBody(request);
    if (!body.is_object() || !body.contains("username") || !body.contains("password"))
    {
        Error(response, 400, "username and password are required");
        return;
    }
    if (!ValidUsername(body["username"]))
    {
        Error(response, 400, "Invalid username");
        return;
    }
    if (!body["password"].is_string() || body["password"].get<std::string>().size() < 8 ||
        body["password"].get<std::string>().size() > 128)
    {
        Error(response, 400, "Password must be 8-128 characters");
        return;
    }
    const Json displayName = body.value("displayName", body["username"]);
    if (!ValidDisplayName(displayName))
    {
        Error(response, 400, "Invalid display name");
        return;
    }
    const Captcha::WebAuthCheck check = Captcha::CheckWebAuth(
        db, captchaRuntime, "signup", RequestCaptchaToken(request, body),
        WebHostname(request), ClientAddress(request));
    if (!check.ok)
    {
        Respond(response, check.failure.status, check.failure.body);
        return;
    }
    const Json userCount = db.One("SELECT COUNT(*) AS count FROM users WHERE role != 'shop'");
    const std::string role =
        userCount.is_null() || userCount.value("count", 0LL) == 0 ? "admin" : "user";
    const std::string salt = RandomHex(16);
    try
    {
        db.Execute("INSERT INTO users(username, display_name, password_salt, password_hash, bio, role, created_at) "
                   "VALUES(?, ?, ?, ?, '', ?, ?)",
                   body["username"].get<std::string>(), displayName.get<std::string>(),
                   salt, PasswordHash(body["password"].get<std::string>(), salt), role, Now());
    }
    catch (const std::exception& exception)
    {
        if (std::string(exception.what()).find("UNIQUE") != std::string::npos)
        {
            Error(response, 409, "Username already exists");
            return;
        }
        throw;
    }
    const Json row = db.One(
        "SELECT id, username, display_name, bio, avatar_color, status, balance, role, created_at "
        "FROM users WHERE username = ?",
        body["username"].get<std::string>());
    if (returnSession)
    {
        const std::string token = CreateSession(db, row["id"].get<std::int64_t>());
        Audit(db, row["id"].get<std::int64_t>(), "signup", "user", row["id"].get<std::int64_t>());
        Success(response, SessionPayload(db, row, token), 201);
        return;
    }
    Success(response, PublicUser(row), 201);
}

void HandleLogin(Database& db, const httplib::Request& request, httplib::Response& response,
                 Captcha::Runtime& captchaRuntime)
{
    if (!RateLimit(db, "login:" + ClientAddress(request), 10, 60))
    {
        Error(response, 429, "Too many login attempts");
        return;
    }
    const Json body = ReadBody(request);
    if (!body.is_object() || !body.contains("username") || !body.contains("password") ||
        !body["username"].is_string() || !body["password"].is_string())
    {
        Error(response, 400, "username and password are required");
        return;
    }
    const Captcha::WebAuthCheck check = Captcha::CheckWebAuth(
        db, captchaRuntime, "login", RequestCaptchaToken(request, body),
        WebHostname(request), ClientAddress(request));
    if (!check.ok)
    {
        Respond(response, check.failure.status, check.failure.body);
        return;
    }
    const Json user = db.One(
        "SELECT id, username, display_name, bio, avatar_color, status, balance, role, "
        "created_at, password_salt, password_hash FROM users WHERE username = ?",
        body["username"].get<std::string>());
    if (user.is_null() ||
        !VerifyPassword(body["password"].get<std::string>(),
                        user.value("password_salt", ""), user.value("password_hash", "")))
    {
        Error(response, 401, "Invalid credentials");
        return;
    }
    const Json ban = db.One(
        "SELECT reason, expires_at FROM moderation_actions WHERE target_user_id = ? "
        "AND action = 'ban' AND revoked_at IS NULL "
        "AND (expires_at IS NULL OR expires_at > ?) ORDER BY id DESC LIMIT 1",
        user["id"].get<std::int64_t>(), Now());
    if (!ban.is_null())
    {
        Respond(response, 403, {{"error", "Account is banned"},
                                {"reason", ban.value("reason", "")},
                                {"expiresAt", ban["expires_at"]}});
        return;
    }
    const std::string token = CreateSession(db, user["id"].get<std::int64_t>());
    Audit(db, user["id"].get<std::int64_t>(), "login", "user",
          user["id"].get<std::int64_t>());
    Success(response, SessionPayload(db, user, token));
}

void SendHtmlPage(const std::string& page, httplib::Response& response)
{
    response.set_header("Cache-Control", "no-cache");
    response.set_header("X-Content-Type-Options", "nosniff");
    response.set_header("Referrer-Policy", "strict-origin-when-cross-origin");
    response.set_header("Content-Security-Policy",
                        "default-src 'self'; img-src 'self' https: data:; "
                        "style-src 'self' 'unsafe-inline'; "
                        "script-src 'self' 'unsafe-inline'; worker-src 'self' blob:; "
                        "connect-src 'self'; base-uri 'none'; frame-ancestors 'none'");
    response.set_content(page, "text/html; charset=utf-8");
}

std::string TrimTrailingSlash(std::string value)
{
    while (!value.empty() && value.back() == '/')
        value.pop_back();
    return value;
}

std::string XmlEscape(const std::string& value)
{
    std::string out;
    out.reserve(value.size());
    for (char ch : value)
    {
        switch (ch)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out.push_back(ch); break;
        }
    }
    return out;
}

std::string TrimLowerText(const std::string& value)
{
    size_t start = 0;
    size_t end = value.size();
    while (start < end && std::isspace(static_cast<unsigned char>(value[start])))
        ++start;
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    std::string out = value.substr(start, end - start);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

std::string EdgeIpHash(const std::string& secret, const std::string& ip)
{
    return secret.empty() ? Sha256("klyro-edge-ip:" + ip)
                          : HmacSha256(secret, "edge-ip:" + ip);
}

void HandleRequest(Database& db, RealtimeHub& realtime, GameLogic& gameLogic,
                   std::mutex& databaseMutex,
                   const std::filesystem::path& assetDirectory,
                   const WebAssets& web,
                   const std::string& publicBaseUrl, const std::string& deviceSecret,
                   const std::string& telemetrySecret, const Decoys::Runtime& decoyRuntime,
                   Captcha::Runtime& captchaRuntime,
                   const httplib::Request& request, httplib::Response& response)
{
    const std::string& path = request.path;
    const std::string& method = request.method;

    if (method == "OPTIONS")
    {
        response.status = 204;
        return;
    }
    if (method == "GET" && path == "/health")
    {
        const char* instance = std::getenv("KLYRO_INSTANCE_ID");
        Success(response, {{"status", "ok"}, {"service", "klyro-backend"},
                           {"time", Now()},
                           {"instanceId", instance && *instance ? instance : "default"}});
        return;
    }
    if (method == "GET" && (path == "/ready" || path == "/api/v1/health"))
    {
        const char* instance = std::getenv("KLYRO_INSTANCE_ID");
        const bool databaseReady = !db.One("SELECT 1 AS ready").is_null();
        const bool realtimeReady = realtime.SharedReady();
        Success(response, {
            {"status", databaseReady && realtimeReady ? "ready" : "degraded"},
            {"database", databaseReady ? "ok" : "unavailable"},
            {"realtime", realtimeReady ? "ok" : "unavailable"},
            {"instanceId", instance && *instance ? instance : "default"},
            {"time", Now()}});
        return;
    }
    if (method == "GET" && path == "/metrics")
    {
        const char* instance = std::getenv("KLYRO_INSTANCE_ID");
        std::ostringstream metrics;
        metrics << "# HELP klyro_up Klyro backend availability\n"
                << "# TYPE klyro_up gauge\nklyro_up 1\n"
                << "# HELP klyro_instance_id Instance ID metric label\n"
                << "# TYPE klyro_instance_id gauge\n"
                << "klyro_instance_id{instance=\""
                << (instance && *instance ? instance : "default") << "\"} 1\n";
        response.status = 200;
        response.set_content(metrics.str(), "text/plain; version=0.0.4");
        return;
    }
    if (method == "GET" && path == "/api/v1/transports")
    {
        const char* websocket = std::getenv("KLYRO_WEBSOCKET_ENABLED");
        const char* udp = std::getenv("KLYRO_UDP_POSITION_ENABLED");
        Success(response, {
            {"primary", "websocket"},
            {"fallback", "sse"},
            {"websocketEnabled", websocket && *websocket == '1'},
            {"udpPositionEnabled", udp && *udp == '1'}});
        return;
    }
    if (method == "GET" &&
        (path == "/" || (path.rfind("/game/", 0) == 0 && path.size() > 6 &&
                        path.find('/', 6) == std::string::npos)))
    {
        SendHtmlPage(web.Get("index.html"), response);
        return;
    }
    if (method == "GET" && path == "/compare")
    {
        SendHtmlPage(web.Get("compare.html"), response);
        return;
    }
    if (method == "GET" && path == "/bot-detection.js")
    {
        response.set_header("Cache-Control", "no-cache");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(web.Get("bot-detection.js"), "text/javascript; charset=utf-8");
        return;
    }
    if (method == "GET" && (path == "/klyro-captcha.js" || path == "/turnstile/v0/api.js" ||
                            path == "/1/api.js" || path == "/recaptcha/api.js"))
    {
        response.set_header("Cache-Control", "no-cache");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(web.Get("klyro-captcha.js"), "text/javascript; charset=utf-8");
        return;
    }
    if (method == "GET" && path == "/auth.js")
    {
        response.set_header("Cache-Control", "no-cache");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(web.Get("auth.js"), "text/javascript; charset=utf-8");
        return;
    }
    if (method == "GET" && (path == "/login" || path == "/signup"))
    {
        SendHtmlPage(web.Get("auth.html"), response);
        return;
    }
    if (method == "GET" && (path == "/admin" || path == "/admin/" ||
                            path.rfind("/admin/", 0) == 0))
    {
        if (path == "/admin/assets/admin.css")
        {
            response.set_header("Cache-Control", "no-cache");
            response.set_header("X-Content-Type-Options", "nosniff");
            response.set_content(web.Get("admin.css"), "text/css; charset=utf-8");
            return;
        }
        if (path == "/admin/assets/admin.js")
        {
            response.set_header("Cache-Control", "no-cache");
            response.set_header("X-Content-Type-Options", "nosniff");
            response.set_content(web.Get("admin.js"), "text/javascript; charset=utf-8");
            return;
        }
        SendHtmlPage(web.Get("admin.html"), response);
        return;
    }
    if (method == "GET" && path == "/robots.txt")
    {
        const std::string base = TrimTrailingSlash(publicBaseUrl);
        std::string body = "User-agent: *\nAllow: /\nDisallow: /api/\n";
        if (!base.empty())
            body += "\nSitemap: " + base + "/sitemap.xml\n";
        response.set_header("Cache-Control", "no-cache");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(body, "text/plain; charset=utf-8");
        return;
    }
    if (method == "GET" && path == "/sitemap.xml")
    {
        const std::string base = XmlEscape(TrimTrailingSlash(publicBaseUrl));
        std::string body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
        body += "<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n";
        body += "  <url><loc>" + base + "/</loc></url>\n";
        body += "  <url><loc>" + base + "/compare</loc></url>\n";
        body += "</urlset>\n";
        response.set_header("Cache-Control", "no-cache");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(body, "application/xml; charset=utf-8");
        return;
    }
    if (method == "GET" && path == "/api/v1")
    {
        Success(response, {
            {"auth", Json::array({"/api/v1/auth/signup", "/api/v1/auth/login",
                                  "/api/v1/auth/logout"})},
            {"webAuth", {{"signup", "/api/v1/auth/web/signup"},
                         {"login", "/api/v1/auth/web/login"}}},
            {"captcha", {{"config", "/api/v1/captcha/config"},
                         {"challenge", "/api/v1/captcha/challenge"},
                         {"verify", "/api/v1/captcha/verify"},
                         {"score", "/api/v1/captcha/score"},
                         {"tokenVerify", "/api/v1/captcha/token/verify"},
                         {"siteverify", "/api/v1/captcha/siteverify"}}},
            {"captchaCompat", {{"challenge", "/api/pow/challenge"},
                               {"verify", "/api/verify"},
                               {"score", "/api/score"},
                               {"tokenVerify", "/api/token/verify"},
                               {"siteverify", "/siteverify"},
                               {"turnstileSiteverify", "/turnstile/v0/siteverify"},
                               {"recaptchaSiteverify", "/recaptcha/api/siteverify"}}},
            {"captchaAdmin", {{"settings", "/api/v1/admin/captcha"},
                              {"verdicts", "/api/v1/admin/captcha/verdicts"},
                              {"rotateSecret", "/api/v1/admin/captcha/rotate-secret"}}},
            {"users", "/api/v1/users"},
            {"games", "/api/v1/games"},
            {"gameShare", {{"code", "/api/v1/games/code/:code"},
                          {"page", "/game/:code"}}},
            {"gameRooms", {{"join", "/api/v1/games/:id/join"},
                           {"sync", "/api/v1/games/:id/sync"},
                           {"use", "/api/v1/games/:id/use"},
                           {"leave", "/api/v1/games/:id/leave"},
                           {"events", "/api/v1/games/:id/events"}}},
            {"assets", {{"marketplace", "/api/v1/assets"},
                        {"library", "/api/v1/assets/library"},
                        {"create", "/api/v1/assets"},
                        {"upload", "/api/v1/assets/:id/upload"},
                        {"content", "/api/v1/assets/:id/content"},
                        {"uploadUrl", "/api/v1/assets/:id/upload-url"},
                        {"downloadUrl", "/api/v1/assets/:id/download-url"}}},
            {"assetUpload", "/api/v1/assets/:id/upload"},
            {"friends", "/api/v1/friends"},
            {"groups", "/api/v1/groups"},
            {"messages", "/api/v1/messages"},
            {"economy", {{"summary", "/api/v1/economy"},
                         {"earn", "/api/v1/economy/earn"}}},
            {"gamePasses", {{"list", "/api/v1/games/:id/passes"},
                            {"create", "/api/v1/games/:id/passes"},
                            {"purchase", "/api/v1/game-passes/:id/purchase"}}},
            {"crashReports", {{"report", "/api/v1/crash-reports"},
                              {"list", "/api/v1/admin/crash-reports"}}},
            {"botDetection", {{"heartbeat", "/api/v1/bot/heartbeat"},
                               {"detect", "/api/v1/bot/detect"},
                               {"detections", "/api/v1/admin/bot/detections"},
                               {"heartbeats", "/api/v1/admin/bot/heartbeats"},
                               {"summary", "/api/v1/admin/bot/summary"}}},
            {"aiDetections", {{"summary", "/api/v1/admin/ai/summary"},
                              {"scrapers", "/api/v1/admin/ai/scrapers"},
                              {"referrals", "/api/v1/admin/ai/referrals"},
                              {"traffic", "/api/v1/admin/ai/traffic"},
                              {"detections", "/api/v1/admin/ai/detections"}}},
            {"edgeSensor", {{"clearance", "/api/v1/edge/clearance"},
                             {"config", "/api/v1/admin/edge/config"},
                             {"requests", "/api/v1/admin/edge/requests"},
                             {"summary", "/api/v1/admin/edge/summary"}}},
            {"verifiedAgents", {{"overview", "/api/v1/admin/verified-agents/overview"},
                                 {"agents", "/api/v1/admin/verified-agents/agents"},
                                 {"handshakes", "/api/v1/admin/verified-agents/handshakes"},
                                 {"detections", "/api/v1/admin/verified-agents/detections"},
                                 {"keys", "/api/v1/admin/verified-agents/keys"}}},
            {"enforcement", {{"overview", "/api/v1/admin/enforcement"},
                             {"mode", "/api/v1/admin/enforcement/mode"},
                             {"policy", "/api/v1/admin/enforcement/policy"},
                             {"setup", "/api/v1/admin/enforcement/setup"},
                             {"history", "/api/v1/admin/enforcement/history"}}},
            {"responseActions", {{"list", "/api/v1/admin/response-actions"},
                                  {"runs", "/api/v1/admin/response-actions/runs"}}},
            {"wafBlocks", "/api/v1/admin/waf-blocks"},
            {"actors", "/api/v1/admin/actors"},
            {"decoys", {{"list", "/api/v1/admin/decoys"},
                        {"create", "/api/v1/admin/decoys"},
                        {"detections", "/api/v1/admin/decoy-detections"},
                        {"detectionContext", "/api/v1/admin/decoy-detections/:id/context"},
                        {"metrics", "/api/v1/admin/endpoint-metrics"}}},
            {"decoyDomains", {{"list", "/api/v1/admin/decoy-domains"},
                              {"create", "/api/v1/admin/decoy-domains"},
                              {"verify", "/api/v1/admin/decoy-domains/:id/verify"}}},
            {"decoyDelivery", "/api/v1/decoy-deliveries"},
            {"detections", "/api/v1/detections"},
            {"detect", "/api/v1/detect"},
            {"domains", "/api/v1/domains"},
            {"validateKey", "/api/v1/auth/validate-key"},
            {"automation", {{"connection", "/api/automation/v1/connection"},
                            {"detections", "/api/automation/v1/detections"}}},
            {"admin", "/admin"},
            {"roles", {{"list", "/api/v1/admin/roles"},
                       {"create", "/api/v1/admin/roles"}}},
            {"adminUsers", {{"list", "/api/v1/admin/users"},
                            {"assignRole", "/api/v1/admin/users/:id/role"}}},
            {"properties", "/api/v1/admin/properties"},
            {"apiKeys", "/api/v1/admin/api-keys"},
            {"moderation", "/api/v1/reports"},
            {"antiCheat", "/api/v1/anticheat/events"},
            {"antiCheatDevice", "/api/v1/anticheat/device-id"},
            {"antiCheatDevices", "/api/v1/admin/anticheat/devices"},
            {"sanctions", "/api/v1/moderation/me"}});
        return;
    }

    if (method == "GET" && path == "/api/v1/captcha/config")
    {
        Success(response, Captcha::PublicConfig(db));
        return;
    }
    if (method == "GET" && (path == "/api/v1/captcha/challenge" || path == "/api/pow/challenge"))
    {
        const std::string siteKey = request.has_param("siteKey")
            ? request.get_param_value("siteKey") : std::string();
        const std::string versions = request.has_param("protocolVersions")
            ? request.get_param_value("protocolVersions") : std::string();
        response.set_header("Cache-Control", "no-store");
        RespondApi(response, Captcha::Challenge(db, captchaRuntime, ClientAddress(request),
                                                siteKey, versions));
        return;
    }
    if (method == "POST" && (path == "/api/v1/captcha/verify" ||
                             path == "/api/v1/captcha/score" ||
                             path == "/api/verify" || path == "/api/score"))
    {
        const Json body = ReadBody(request);
        if (!body.is_object())
        {
            Error(response, 400, "Invalid request body");
            return;
        }
        const bool scoreOnly = path == "/api/v1/captcha/score" || path == "/api/score";
        RespondApi(response, Captcha::Verify(db, captchaRuntime, body,
                                             BuildCaptchaRequest(request), scoreOnly));
        return;
    }
    if (method == "POST" && (path == "/api/v1/captcha/token/verify" || path == "/api/token/verify"))
    {
        RespondApi(response, Captcha::TokenVerify(db, captchaRuntime, ReadBody(request)));
        return;
    }
    if (method == "POST" && (path == "/api/v1/captcha/siteverify" ||
                             path == "/turnstile/v0/siteverify" ||
                             path == "/recaptcha/api/siteverify" || path == "/siteverify"))
    {
        RespondApi(response, Captcha::SiteVerify(
            db, captchaRuntime, request.get_header_value("Content-Type"), request.body,
            path == "/recaptcha/api/siteverify"));
        return;
    }

    if (method == "GET" && path.rfind("/assets/", 0) == 0)
    {
        const std::string pathKey = path.substr(8);
        const std::string key = pathKey.rfind("assets/", 0) == 0
            ? pathKey : "assets/" + pathKey;
        if (key.empty() || key.find("..") != std::string::npos ||
            key.find('\\') != std::string::npos)
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const Json asset = db.One(
            "SELECT state, price, storage_key, size_bytes, content_hash, mime_type "
            "FROM assets WHERE storage_key = ?", key);
        if (asset.is_null())
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const bool publicFree = asset.value("state", "") == "approved" &&
                                asset.value("price", 0LL) == 0;
        if (!publicFree)
        {
            if (!request.has_param("expires") || !request.has_param("signature"))
            {
                Error(response, 403, "A signed asset URL is required");
                return;
            }
            const std::string expiresText = request.get_param_value("expires");
            const std::string signature = request.get_param_value("signature");
            if (expiresText.empty() || expiresText.size() > 12 ||
                !std::all_of(expiresText.begin(), expiresText.end(),
                    [](unsigned char ch) { return ch >= '0' && ch <= '9'; }))
            {
                Error(response, 403, "Signed asset URL is invalid or expired");
                return;
            }
            long long expiresAt = 0;
            try
            {
                expiresAt = std::stoll(expiresText);
            }
            catch (...)
            {
                Error(response, 403, "Signed asset URL is invalid or expired");
                return;
            }
            const long long nowSeconds =
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
            const char* signingSecret =
                std::getenv("KLYRO_ASSET_SIGNING_SECRET");
            const std::string secret = signingSecret && *signingSecret
                ? signingSecret : "klyro-local-development-asset-signing";
            const bool validSignature = ConstantTimeEquals(
                signature, HmacSha256(secret, key + ":" + expiresText));
            if (!validSignature || expiresAt < nowSeconds ||
                expiresAt > nowSeconds + 900)
            {
                Error(response, 403, "Signed asset URL is invalid or expired");
                return;
            }
        }
        const char* provider = std::getenv("KLYRO_ASSET_PROVIDER");
        if (provider && std::string(provider) == "s3")
        {
            const char* cdn = std::getenv("KLYRO_CDN_URL");
            const char* s3 = std::getenv("KLYRO_S3_PUBLIC_URL");
            std::string base = cdn && *cdn ? cdn : (s3 && *s3 ? s3 : "");
            if (!base.empty())
            {
                while (!base.empty() && base.back() == '/')
                    base.pop_back();
                response.status = 302;
                response.set_header("Location", base + "/" + key);
                response.set_header("Cache-Control", "private, max-age=60");
                return;
            }
            Error(response, 503, "Object storage not configured");
            return;
        }
        const auto root = std::filesystem::weakly_canonical(assetDirectory);
        const auto file = std::filesystem::weakly_canonical(root / key);
        const auto relative = file.lexically_relative(root);
        if (relative.empty() || relative.generic_string().rfind("..", 0) == 0 ||
            !std::filesystem::is_regular_file(file))
        {
            Error(response, 404, "Asset not found");
            return;
        }
        std::error_code fileError;
        const std::uintmax_t size = std::filesystem::file_size(file, fileError);
        constexpr std::uintmax_t MaxAssetBytes = 25 * 1024 * 1024;
        if (fileError || size == 0 || size > MaxAssetBytes ||
            size != static_cast<std::uintmax_t>(asset.value("size_bytes", 0LL)))
        {
            Error(response, 500, "Stored asset size is invalid");
            return;
        }
        std::ifstream input(file, std::ios::binary);
        if (!input)
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const std::string body((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
        if (body.size() != size || Sha256(body) != asset.value("content_hash", ""))
        {
            Error(response, 500, "Stored asset integrity check failed");
            return;
        }
        const std::string mimeType = asset.value("mime_type", "");
        if (!ValidAssetMimeType(mimeType))
        {
            Error(response, 500, "Stored asset file type is invalid");
            return;
        }
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(body, mimeType);
        return;
    }

    if (method == "POST" && path == "/api/v1/auth/signup")
    {
        HandleSignup(db, request, response, captchaRuntime, false);
        return;
    }
    if (method == "POST" && path == "/api/v1/auth/web/signup")
    {
        HandleSignup(db, request, response, captchaRuntime, true);
        return;
    }

    if (method == "POST" && path == "/api/v1/auth/login")
    {
        HandleLogin(db, request, response, captchaRuntime);
        return;
    }
    if (method == "POST" && path == "/api/v1/auth/web/login")
    {
        HandleLogin(db, request, response, captchaRuntime);
        return;
    }

    if (method == "POST" &&
        (path == "/api/v1/auth/logout" || path == "/api/v1/auth/logout-all" ||
         path == "/api/v1/auth/change-password"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (path == "/api/v1/auth/logout")
        {
            const std::string bearer = request.get_header_value("Authorization").substr(7);
            db.Execute("DELETE FROM sessions WHERE token_hash = ?", Sha256(bearer));
            db.Execute("UPDATE users SET status = 'offline' WHERE id = ?", auth.id);
            Success(response, {{"message", "Logged out"}});
            return;
        }
        if (path == "/api/v1/auth/logout-all")
        {
            db.Execute("DELETE FROM sessions WHERE user_id = ?", auth.id);
            db.Execute("UPDATE users SET status = 'offline' WHERE id = ?", auth.id);
            Success(response, {{"message", "Logged out everywhere"}});
            return;
        }

        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("currentPassword") ||
            !body.contains("newPassword") || !body["currentPassword"].is_string() ||
            !body["newPassword"].is_string())
        {
            Error(response, 400, "currentPassword and newPassword are required");
            return;
        }
        const std::string password = body["newPassword"].get<std::string>();
        if (password.size() < 8 || password.size() > 128)
        {
            Error(response, 400, "Password must be 8-128 characters");
            return;
        }
        const Json row = db.One("SELECT password_salt, password_hash FROM users WHERE id = ?", auth.id);
        if (row.is_null() ||
            !VerifyPassword(body["currentPassword"].get<std::string>(),
                            row.value("password_salt", ""), row.value("password_hash", "")))
        {
            Error(response, 401, "Invalid credentials");
            return;
        }
        const std::string salt = RandomHex(16);
        db.Execute("UPDATE users SET password_salt = ?, password_hash = ? WHERE id = ?",
                   salt, PasswordHash(password, salt), auth.id);
        db.Execute("DELETE FROM sessions WHERE user_id = ?", auth.id);
        Success(response, {{"message", "Password changed; please log in again"}});
        return;
    }

    if (method == "GET" && path == "/api/v1/users/me")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json row = db.One(
            "SELECT id, username, display_name, bio, avatar_color, status, balance, role, created_at "
            "FROM users WHERE id = ?", auth.id);
        if (row.is_null())
        {
            Error(response, 404, "User not found");
            return;
        }
        Success(response, {{"id", row["id"]}, {"username", row["username"]},
                           {"displayName", row["display_name"]}, {"bio", row["bio"]},
                           {"avatarColor", row["avatar_color"]}, {"status", row["status"]},
                           {"balance", row["balance"]}, {"role", row["role"]},
                           {"permissions", Roles::ForRole(db, row.value("role", std::string("user")))},
                           {"createdAt", row["created_at"]}});
        return;
    }

    if (method == "GET" && path == "/api/v1/users")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const std::string search = request.has_param("search")
            ? request.get_param_value("search") : "";
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 20;
        Json users = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, username, display_name, bio, created_at FROM users "
                 "WHERE (username LIKE ? OR display_name LIKE ?) AND role != 'shop' LIMIT ?",
                 "%" + search + "%", "%" + search + "%", limit))
            users.push_back(PublicUser(row));
        Success(response, {{"users", users}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/users/([0-9]+))");
        id && (method == "GET" || method == "PATCH"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (method == "GET")
        {
            const Json row = db.One(
                "SELECT id, username, display_name, bio, created_at FROM users WHERE id = ?", *id);
            if (row.is_null()) Error(response, 404, "User not found");
            else Success(response, PublicUser(row));
            return;
        }
        if (auth.id != *id && !Roles::Has(db, auth.role, "users.manage"))
        {
            Error(response, 403, "Cannot modify this user");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object())
        {
            Error(response, 400, "Invalid JSON");
            return;
        }
        if (body.contains("avatarColor") &&
            (!body["avatarColor"].is_string() ||
             !std::set<std::string>{"blue", "purple", "green", "red"}.contains(
                 body["avatarColor"].get<std::string>())))
        {
            Error(response, 400, "Invalid avatar color");
            return;
        }
        if (body.contains("displayName"))
        {
            if (!ValidDisplayName(body["displayName"]))
            {
                Error(response, 400, "Invalid display name");
                return;
            }
            db.Execute("UPDATE users SET display_name = ? WHERE id = ?",
                       body["displayName"].get<std::string>(), *id);
        }
        if (body.contains("bio"))
        {
            if (!ValidText(body["bio"], 500))
            {
                Error(response, 400, "Bio must be at most 500 characters");
                return;
            }
            db.Execute("UPDATE users SET bio = ? WHERE id = ?",
                       body["bio"].get<std::string>(), *id);
        }
        if (body.contains("avatarColor"))
            db.Execute("UPDATE users SET avatar_color = ? WHERE id = ?",
                       body["avatarColor"].get<std::string>(), *id);
        const Json row = db.One(
            "SELECT id, username, display_name, bio, avatar_color, created_at FROM users WHERE id = ?", *id);
        if (row.is_null()) Error(response, 404, "User not found");
        else
        {
            Json result = PublicUser(row);
            result["avatarColor"] = row["avatar_color"];
            Success(response, result);
        }
        return;
    }

    if (method == "GET" && path == "/api/v1/discovery")
    {
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 20) : 10;
        Json featured = Json::array();
        Json trending = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT g.id, g.owner_id, g.name, g.description, g.genre, g.visits, "
                 "u.display_name AS creator_name FROM games g JOIN users u ON u.id = g.owner_id "
                 "WHERE g.is_private = 0 AND g.is_featured = 1 ORDER BY g.visits DESC LIMIT ?", limit))
            featured.push_back({{"id", row["id"]}, {"ownerId", row["owner_id"]},
                                {"name", row["name"]}, {"description", row["description"]},
                                {"genre", row["genre"]}, {"visits", row["visits"]},
                                {"creatorName", row["creator_name"]}});
        for (const Json& row : db.Rows(
                 "SELECT g.id, g.owner_id, g.name, g.description, g.genre, g.visits, "
                 "u.display_name AS creator_name, (SELECT COUNT(*) FROM game_visits gv "
                 "WHERE gv.game_id = g.id AND gv.visited_at >= "
                 "strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-7 days')) AS weekly_visits "
                 "FROM games g JOIN users u ON u.id = g.owner_id WHERE g.is_private = 0 "
                 "ORDER BY weekly_visits DESC, g.visits DESC LIMIT ?", limit))
            trending.push_back({{"id", row["id"]}, {"ownerId", row["owner_id"]},
                                {"name", row["name"]}, {"description", row["description"]},
                                {"genre", row["genre"]}, {"visits", row["visits"]},
                                {"weeklyVisits", row["weekly_visits"]},
                                {"creatorName", row["creator_name"]}});
        Success(response, {{"featured", featured}, {"trending", trending}});
        return;
    }

    if (path == "/api/v1/games" && method == "GET")
    {
        const std::string search = request.has_param("search")
            ? request.get_param_value("search") : "";
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 20;
        const auto auth = Authenticate(db, request);
        Json games = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, owner_id, name, description, genre, is_private, max_players, visits, share_code, "
                 "(SELECT COUNT(*) FROM game_players gp WHERE gp.game_id = games.id AND "
                 "gp.last_seen_at >= ?) AS playing, "
                 "(SELECT COALESCE(AVG(rating), 0) FROM game_ratings WHERE game_id = games.id) AS average_rating, "
                 "(SELECT COUNT(*) FROM game_ratings WHERE game_id = games.id) AS rating_count, "
                 "CASE WHEN ? > 0 THEN (SELECT COUNT(*) FROM game_favorites WHERE game_id = games.id AND user_id = ?) "
                 "ELSE 0 END AS is_favorite, is_featured, "
                 "(SELECT display_name FROM users WHERE users.id = games.owner_id) AS creator_name, "
                 "(SELECT COUNT(*) FROM game_visits gv WHERE gv.game_id = games.id AND gv.visited_at >= "
                 "strftime('%Y-%m-%dT%H:%M:%fZ', 'now', '-7 days')) AS weekly_visits, "
                 "icon_url, place_url, created_at, updated_at FROM games WHERE is_private = 0 AND name LIKE ? "
                 "ORDER BY playing DESC, visits DESC LIMIT ?",
                 ActiveSince(), auth ? auth->id : 0, auth ? auth->id : 0,
                 "%" + search + "%", limit))
        {
            Json game = PublicGame(row);
            game["averageRating"] = row.value("average_rating", 0.0);
            game["ratingCount"] = row.value("rating_count", 0LL);
            game["isFavorite"] = row.value("is_favorite", 0) != 0;
            game["creatorName"] = row.value("creator_name", "");
            game["isFeatured"] = row.value("is_featured", 0) != 0;
            game["weeklyVisits"] = row.value("weekly_visits", 0LL);
            game["shareLink"] = GameShareLink(publicBaseUrl, game.value("shareCode", ""));
            games.push_back(std::move(game));
        }
        Success(response, {{"games", games}});
        return;
    }

    if (method == "POST" && path == "/api/v1/games")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("name") ||
            !ValidText(body["name"], 100, false, true) ||
            !ValidText(body.value("description", Json("")), 2000))
        {
            Error(response, 400, "Invalid game fields");
            return;
        }
        Json iconUrl = body.value("iconUrl", Json(""));
        Json placeUrl = body.value("placeUrl", Json(""));
        Json descriptionValue = body.value("description", Json(""));
        if (iconUrl.is_null()) iconUrl = "";
        if (placeUrl.is_null()) placeUrl = "";
        if (descriptionValue.is_null()) descriptionValue = "";
        const Json maxPlayersValue = body.value("maxPlayers", Json(50));
        if (!ValidUrl(iconUrl) || !ValidUrl(placeUrl) ||
            !maxPlayersValue.is_number_integer() ||
            maxPlayersValue.get<std::int64_t>() < 1 ||
            maxPlayersValue.get<std::int64_t>() > 200 ||
            !ValidText(descriptionValue, 2000) ||
            (body.contains("isPrivate") && !body["isPrivate"].is_boolean()) ||
            (body.contains("genre") &&
             !ValidText(body["genre"], 100, false, true)))
        {
            Error(response, 400, "Invalid game fields");
            return;
        }
        const std::string now = Now();
        const std::string description = descriptionValue.get<std::string>();
        const std::string genre = body.value("genre", "All");
        const bool isPrivate = body.value("isPrivate", false);
        const int maxPlayers = maxPlayersValue.get<int>();
        const std::string shareCode = GenerateShareCode(db);
        db.Execute("INSERT INTO games(owner_id, name, description, genre, is_private, max_players, "
                   "icon_url, place_url, share_code, created_at, updated_at) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                   auth.id, body["name"].get<std::string>(), description, genre, isPrivate,
                   maxPlayers, iconUrl.get<std::string>(), placeUrl.get<std::string>(), shareCode, now, now);
        const auto id = db.LastInsertId();
        EnsureDefaultGamePasses(db, id);
        Success(response, {{"id", id}, {"ownerId", auth.id}, {"name", body["name"]},
                           {"description", description}, {"genre", genre},
                           {"isPrivate", isPrivate}, {"maxPlayers", maxPlayers},
                           {"visits", 0}, {"playing", 0}, {"iconUrl", iconUrl},
                           {"placeUrl", placeUrl}, {"shareCode", shareCode},
                           {"shareLink", GameShareLink(publicBaseUrl, shareCode)},
                           {"createdAt", now}, {"updatedAt", now}}, 201);
        return;
    }

    if (method == "GET" && path.rfind("/api/v1/games/code/", 0) == 0)
    {
        if (!RateLimit(db, "game_code:" + ClientAddress(request), 120, 60))
        {
            Error(response, 429, "Too many game code lookups");
            return;
        }
        const std::string rawCode = path.substr(std::string("/api/v1/games/code/").size());
        const std::string code = NormalizeShareCode(rawCode);
        if (rawCode.find('/') != std::string::npos || !ValidShareCode(code))
        {
            Error(response, 404, "Game code not found");
            return;
        }
        const Json row = db.One(
            "SELECT g.id, g.owner_id, g.name, g.description, g.genre, g.is_private, g.max_players, "
            "g.visits, g.icon_url, g.place_url, g.created_at, g.updated_at, g.share_code, "
            "u.display_name AS creator_name, "
            "(SELECT COUNT(*) FROM game_players gp WHERE gp.game_id = g.id AND "
            "gp.last_seen_at >= ?) AS playing, "
            "(SELECT COALESCE(AVG(rating), 0) FROM game_ratings WHERE game_id = g.id) AS average_rating, "
            "(SELECT COUNT(*) FROM game_ratings WHERE game_id = g.id) AS rating_count "
            "FROM games g JOIN users u ON u.id = g.owner_id WHERE g.share_code = ?",
            ActiveSince(), code);
        if (row.is_null())
        {
            Error(response, 404, "Game code not found");
            return;
        }
        Json game = PublicGame(row);
        game["shareCode"] = row.value("share_code", code);
        game["shareLink"] = GameShareLink(publicBaseUrl, game["shareCode"].get<std::string>());
        game["creatorName"] = row.value("creator_name", "");
        game["averageRating"] = row.value("average_rating", 0.0);
        game["ratingCount"] = row.value("rating_count", 0LL);
        Success(response, {{"game", game}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/passes)"); id && method == "GET")
    {
        const auto auth = Authenticate(db, request);
        const Json game = db.One("SELECT owner_id, is_private FROM games WHERE id = ?", *id);
        if (game.is_null() ||
            (game.value("is_private", 0) != 0 &&
             (!auth || (game.value("owner_id", 0LL) != auth->id && auth->role != "admin"))))
        {
            Error(response, 404, "Game not found");
            return;
        }
        EnsureDefaultGamePasses(db, *id);
        const long long userId = auth ? auth->id : 0;
        Json passes = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT gp.id, gp.name, gp.description, gp.price, gp.perk, "
                 "CASE WHEN ? > 0 THEN (SELECT COUNT(*) FROM game_pass_ownership o "
                 "WHERE o.pass_id = gp.id AND o.user_id = ?) ELSE 0 END AS owned, gp.created_at "
                 "FROM game_passes gp WHERE gp.game_id = ? ORDER BY gp.price, gp.id",
                 userId, userId, *id))
        {
            passes.push_back({{"id", row["id"]}, {"gameId", *id},
                              {"name", row["name"]}, {"description", row["description"]},
                              {"price", row["price"]}, {"perk", row["perk"]},
                              {"owned", row.value("owned", 0LL) != 0},
                              {"createdAt", row["created_at"]}});
        }
        Success(response, {{"gameId", *id}, {"passes", passes}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/passes)"); id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json game = db.One("SELECT owner_id FROM games WHERE id = ?", *id);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (game.value("owner_id", 0LL) != auth.id && auth.role != "admin")
        {
            Error(response, 403, "Cannot edit this game");
            return;
        }
        const Json body = ReadBody(request);
        const Json name = body.is_object() ? body.value("name", Json()) : Json();
        const Json description = body.is_object() ? body.value("description", Json("")) : Json();
        const Json priceValue = body.is_object() ? body.value("price", Json(0)) : Json();
        const Json perk = body.is_object() ? body.value("perk", Json("speed")) : Json();
        const std::set<std::string> allowedPerks{"speed", "jump", "all"};
        if (!body.is_object() || !ValidText(name, 80, false, true) ||
            !ValidText(description, 500) || !priceValue.is_number_integer() ||
            priceValue.get<long long>() < 0 || priceValue.get<long long>() > 1000000 ||
            !perk.is_string() || !allowedPerks.contains(perk.get<std::string>()))
        {
            Error(response, 400, "Invalid game pass fields");
            return;
        }
        const std::string now = Now();
        db.Execute("INSERT INTO game_passes(game_id, name, description, price, perk, created_at) "
                   "VALUES(?, ?, ?, ?, ?, ?)", *id, name.get<std::string>(),
                   description.get<std::string>(), priceValue.get<long long>(),
                   perk.get<std::string>(), now);
        const auto passId = db.LastInsertId();
        Success(response, {{"id", passId}, {"gameId", *id}, {"name", name},
                           {"description", description}, {"price", priceValue},
                           {"perk", perk}, {"owned", false}, {"createdAt", now}}, 201);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/game-passes/([0-9]+)/purchase)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json pass = db.One(
            "SELECT gp.price, gp.game_id, gp.name FROM game_passes gp WHERE gp.id = ?", *id);
        if (pass.is_null())
        {
            Error(response, 404, "Game pass not found");
            return;
        }
        const Json game = db.One("SELECT owner_id, is_private FROM games WHERE id = ?",
                                 pass["game_id"].get<long long>());
        if (game.is_null() ||
            (game.value("is_private", 0) != 0 && game.value("owner_id", 0LL) != auth.id &&
             auth.role != "admin"))
        {
            Error(response, 404, "Game pass not found");
            return;
        }
        const Json user = db.One("SELECT balance FROM users WHERE id = ?", auth.id);
        if (user.is_null())
        {
            Error(response, 404, "User not found");
            return;
        }
        const long long price = std::max(0LL, pass.value("price", 0LL));
        const long long balance = user.value("balance", 0LL);
        if (price > balance)
        {
            Error(response, 402, "Not enough coins. This pass costs " +
                std::to_string(price) + " coins and you have " +
                std::to_string(balance) + ".");
            return;
        }
        if (!db.One("SELECT 1 FROM game_pass_ownership WHERE pass_id = ? AND user_id = ?",
                    *id, auth.id).is_null())
        {
            Error(response, 409, "Game pass already owned");
            return;
        }
        db.Exec("BEGIN IMMEDIATE");
        try
        {
            db.Execute("UPDATE users SET balance = balance - ? WHERE id = ? AND balance >= ?",
                       price, auth.id, price);
            db.Execute("INSERT INTO game_pass_ownership(pass_id, user_id, acquired_at) "
                       "VALUES(?, ?, ?)", *id, auth.id, Now());
            db.Execute("INSERT INTO transactions(user_id, amount, kind, reference, created_at) "
                       "VALUES(?, ?, 'game_pass', ?, ?)", auth.id, -price,
                       std::to_string(*id), Now());
            db.Exec("COMMIT");
        }
        catch (...)
        {
            try { db.Exec("ROLLBACK"); } catch (...) {}
            throw;
        }
        const Json updated = db.One("SELECT balance FROM users WHERE id = ?", auth.id);
        Success(response, {{"message", "Game pass purchased"}, {"passId", *id},
                           {"balance", updated.value("balance", 0LL)}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/rating)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("rating") ||
            !body["rating"].is_number_integer() ||
            body["rating"].get<int>() < 1 || body["rating"].get<int>() > 5)
        {
            Error(response, 400, "Rating must be an integer from 1 to 5");
            return;
        }
        if (db.One("SELECT id FROM games WHERE id = ?", *id).is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        const int rating = body["rating"].get<int>();
        db.Execute("INSERT INTO game_ratings(game_id, user_id, rating, updated_at) VALUES(?, ?, ?, ?) "
                   "ON CONFLICT(game_id, user_id) DO UPDATE SET rating = excluded.rating, "
                   "updated_at = excluded.updated_at",
                   *id, auth.id, rating, Now());
        const Json summary = db.One(
            "SELECT COALESCE(AVG(rating), 0) AS average_rating, COUNT(*) AS rating_count "
            "FROM game_ratings WHERE game_id = ?", *id);
        Success(response, {{"gameId", *id}, {"rating", rating},
                           {"averageRating", summary.value("average_rating", 0.0)},
                           {"ratingCount", summary.value("rating_count", 0LL)}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/favorite)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (db.One("SELECT id FROM games WHERE id = ?", *id).is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        const bool exists = !db.One(
            "SELECT 1 FROM game_favorites WHERE game_id = ? AND user_id = ?", *id, auth.id).is_null();
        if (exists)
            db.Execute("DELETE FROM game_favorites WHERE game_id = ? AND user_id = ?", *id, auth.id);
        else
            db.Execute("INSERT INTO game_favorites(game_id, user_id, created_at) VALUES(?, ?, ?)",
                       *id, auth.id, Now());
        Success(response, {{"gameId", *id}, {"isFavorite", !exists}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/project)");
        id && (method == "GET" || method == "PUT"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json game = db.One("SELECT owner_id, is_private FROM games WHERE id = ?", *id);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (method == "GET")
        {
            if (!CanViewStudioProject(db, *id, auth) &&
                (game.value("is_private", 0) != 0 ||
                 IsRestricted(db, auth.id, "game_restriction")))
            {
                Error(response, 404, "Game not found");
                return;
            }
            const Json row = db.One(
                "SELECT project_json, updated_at, revision FROM game_projects WHERE game_id = ?", *id);
            if (row.is_null())
            {
                Error(response, 404, "Game project not found");
                return;
            }
            Json project = Json::parse(row.value("project_json", ""), nullptr, false);
            if (project.is_discarded())
            {
                Error(response, 500, "Stored game project is invalid");
                return;
            }
            Success(response, {{"project", project}, {"updatedAt", row["updated_at"]},
                               {"revision", row.value("revision", 1LL)}});
            return;
        }
        if (!CanEditStudioProject(db, *id, auth))
        {
            Error(response, 403, "Cannot edit this Studio project");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("project") || !ValidProject(body["project"]))
        {
            Error(response, 400, "Invalid Studio project");
            return;
        }
        std::string logicError;
        if (!GameLogic::ValidateProject(body["project"], logicError))
        {
            Error(response, 400, logicError.rfind("KlyroScript", 0) == 0
                                     ? logicError
                                     : "Invalid Studio project: " + logicError);
            return;
        }
        std::string project = body["project"].dump();
        if (!ProjectMeshAssetsAuthorized(db, auth, body["project"], logicError))
        {
            Error(response, 403, logicError);
            return;
        }
        if (project.size() > 524288)
        {
            Error(response, 413, "Studio project exceeds the 512 KB limit");
            return;
        }
        const std::string updatedAt = Now();
        const bool hasExpectedRevision = body.contains("expectedRevision");
        long long expectedRevision = -1;
        if (hasExpectedRevision)
        {
            if (!body["expectedRevision"].is_number_integer() ||
                body["expectedRevision"].get<long long>() < 0)
            {
                Error(response, 400, "expectedRevision must be a non-negative integer");
                return;
            }
            expectedRevision = body["expectedRevision"].get<long long>();
        }

        long long nextRevision = 0;
        db.Exec("BEGIN");
        try
        {
            db.Execute("UPDATE game_projects SET revision = revision WHERE game_id = ?",
                       *id);
            const Json currentRow = db.One(
                "SELECT project_json, revision FROM game_projects WHERE game_id = ?", *id);
            const long long currentRevision = currentRow.is_null()
                ? 0LL : currentRow.value("revision", 1LL);
            Json projectToSave = body["project"];
            if (hasExpectedRevision && expectedRevision != currentRevision)
            {
                if (!body.contains("baseProject") ||
                    !ValidProject(body["baseProject"]) ||
                    body["baseProject"].dump().size() > 524288)
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409,
                          "Studio project changed; reload before saving");
                    return;
                }
                const Json savedBase = db.One(
                    "SELECT project_json FROM game_project_versions "
                    "WHERE game_id = ? AND revision = ?",
                    *id, expectedRevision);
                Json savedBaseProject = Json(Json::value_t::discarded);
                if (!savedBase.is_null())
                    savedBaseProject = Json::parse(
                        savedBase.value("project_json", ""), nullptr, false);
                if (savedBaseProject.is_discarded() ||
                    savedBaseProject != body["baseProject"])
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409,
                          "Base snapshot does not match the saved revision; reload before saving");
                    return;
                }
                std::string conflictPath;
                if (currentRow.is_null() ||
                    !MergeOptionalJson(
                        true, body["baseProject"], true, body["project"],
                        true, Json::parse(currentRow.value("project_json", ""),
                                          nullptr, false),
                        projectToSave, "", conflictPath))
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409,
                          "Concurrent Studio edits overlap at " + conflictPath);
                    return;
                }
                if (!ValidProject(projectToSave) ||
                    !GameLogic::ValidateProject(projectToSave, logicError))
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409,
                          "Merged Studio project is no longer valid; reload before saving");
                    return;
                }
            }
            project = projectToSave.dump();
            if (project.size() > 524288)
            {
                db.Exec("ROLLBACK");
                Error(response, 413, "Studio project exceeds the 512 KB limit");
                return;
            }
            if (!currentRow.is_null())
            {
                const Json currentProject = Json::parse(
                    currentRow.value("project_json", ""), nullptr, false);
                if (currentProject.is_discarded())
                {
                    db.Exec("ROLLBACK");
                    Error(response, 500, "Stored game project is invalid");
                    return;
                }
                std::string lockedPart;
                if (ChangedPartIsLockedByOther(db, *id, auth.id, currentProject,
                                               projectToSave, lockedPart))
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409, "Scene part is locked by another editor: " +
                                         lockedPart);
                    return;
                }
            }
            nextRevision = currentRevision + 1;
            if (currentRow.is_null())
            {
                const int inserted = db.Execute(
                    "INSERT INTO game_projects(game_id, project_json, updated_at, revision) "
                    "VALUES(?, ?, ?, 1) ON CONFLICT(game_id) DO NOTHING",
                    *id, project, updatedAt);
                if (inserted == 0)
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409, "Studio project changed; reload before saving");
                    return;
                }
            }
            else
            {
                const int changed = db.Execute(
                    "UPDATE game_projects SET project_json = ?, updated_at = ?, revision = ? "
                    "WHERE game_id = ? AND revision = ?",
                    project, updatedAt, nextRevision, *id, currentRevision);
                if (changed == 0)
                {
                    db.Exec("ROLLBACK");
                    Error(response, 409, "Studio project changed; reload before saving");
                    return;
                }
            }
            db.Execute(
                "INSERT INTO game_project_versions(game_id, user_id, revision, "
                "project_json, created_at) VALUES(?, ?, ?, ?, ?)",
                *id, auth.id, nextRevision, project, updatedAt);
            db.Execute(
                "DELETE FROM game_project_versions WHERE game_id = ? AND id NOT IN "
                "(SELECT id FROM game_project_versions WHERE game_id = ? "
                "ORDER BY id DESC LIMIT 50)",
                *id, *id);
            db.Exec("COMMIT");
        }
        catch (...)
        {
            try { db.Exec("ROLLBACK"); } catch (...) {}
            throw;
        }
        const Json projectToSave = Json::parse(project, nullptr, false);
        if (projectToSave.is_discarded() ||
            !gameLogic.ResetRoom(*id, projectToSave, logicError))
        {
            Error(response, 500, "Studio game logic error: " + logicError);
            return;
        }
        realtime.Notify(*id);
        Success(response, {{"message", "Project saved"}, {"updatedAt", updatedAt},
                           {"revision", nextRevision}, {"project", projectToSave}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/versions)");
        id && method == "GET")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json game = db.One("SELECT is_private FROM games WHERE id = ?", *id);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (!CanViewStudioProject(db, *id, auth) &&
            (game.value("is_private", 0) != 0 ||
             IsRestricted(db, auth.id, "game_restriction")))
        {
            Error(response, 404, "Game not found");
            return;
        }
        Json versions = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT v.id, v.user_id, u.username, u.display_name, v.created_at "
                 "FROM game_project_versions v JOIN users u ON u.id = v.user_id "
                 "WHERE v.game_id = ? ORDER BY v.id DESC LIMIT 50",
                 *id))
        {
            versions.push_back({
                {"id", row["id"]},
                {"userId", row["user_id"]},
                {"username", row.value("username", "")},
                {"displayName", row.value("display_name", "")},
                {"createdAt", row["created_at"]},
            });
        }
        Success(response, {{"versions", std::move(versions)}});
        return;
    }

    if (const auto versionId = PathId(
            path, R"(/api/v1/games/[0-9]+/versions/([0-9]+)/restore)");
        versionId && method == "POST")
    {
        std::smatch match;
        if (!std::regex_match(path, match, std::regex(
                R"(/api/v1/games/([0-9]+)/versions/([0-9]+)/restore)")))
        {
            Error(response, 404, "Version not found");
            return;
        }
        std::int64_t gameId = 0;
        try { gameId = std::stoll(match[1].str()); }
        catch (...) { Error(response, 404, "Version not found"); return; }
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!CanEditStudioProject(db, gameId, auth))
        {
            Error(response, 403, "Cannot restore this Studio project");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("expectedRevision") ||
            !body["expectedRevision"].is_number_integer() ||
            body["expectedRevision"].get<long long>() < 0)
        {
            Error(response, 400, "expectedRevision must be a non-negative integer");
            return;
        }
        const Json version = db.One(
            "SELECT project_json FROM game_project_versions WHERE id = ? AND game_id = ?",
            *versionId, gameId);
        if (version.is_null())
        {
            Error(response, 404, "Version not found");
            return;
        }
        Json restored = Json::parse(version.value("project_json", ""), nullptr, false);
        if (restored.is_discarded() || !ValidProject(restored))
        {
            Error(response, 500, "Stored Studio version is invalid");
            return;
        }
        std::string logicError;
        if (!GameLogic::ValidateProject(restored, logicError))
        {
            Error(response, 500, "Stored Studio version is invalid");
            return;
        }

        const std::string updatedAt = Now();
        const long long expectedRevision =
            body["expectedRevision"].get<long long>();
        long long nextRevision = 0;
        db.Exec("BEGIN");
        try
        {
            db.Execute("UPDATE game_projects SET revision = revision WHERE game_id = ?",
                       gameId);
            const Json current = db.One(
                "SELECT project_json, revision FROM game_projects WHERE game_id = ?",
                gameId);
            if (current.is_null())
            {
                db.Exec("ROLLBACK");
                Error(response, 404, "Game project not found");
                return;
            }
            const long long currentRevision = current.value("revision", 1LL);
            if (expectedRevision != currentRevision)
            {
                db.Exec("ROLLBACK");
                Error(response, 409, "Studio project changed; reload before restoring");
                return;
            }
            const Json currentProject = Json::parse(
                current.value("project_json", ""), nullptr, false);
            if (currentProject.is_discarded())
            {
                db.Exec("ROLLBACK");
                Error(response, 500, "Stored game project is invalid");
                return;
            }
            std::string lockedPart;
            if (ChangedPartIsLockedByOther(db, gameId, auth.id, currentProject,
                                           restored, lockedPart))
            {
                db.Exec("ROLLBACK");
                Error(response, 409, "Scene part is locked by another editor: " +
                                     lockedPart);
                return;
            }
            nextRevision = currentRevision + 1;
            const int changed = db.Execute(
                "UPDATE game_projects SET project_json = ?, updated_at = ?, revision = ? "
                "WHERE game_id = ? AND revision = ?",
                restored.dump(), updatedAt, nextRevision, gameId, currentRevision);
            if (changed == 0)
            {
                db.Exec("ROLLBACK");
                Error(response, 409, "Studio project changed; reload before restoring");
                return;
            }
            db.Execute(
                "INSERT INTO game_project_versions(game_id, user_id, revision, "
                "project_json, created_at) VALUES(?, ?, ?, ?, ?)",
                gameId, auth.id, nextRevision, restored.dump(), updatedAt);
            db.Execute(
                "DELETE FROM game_project_versions WHERE game_id = ? AND id NOT IN "
                "(SELECT id FROM game_project_versions WHERE game_id = ? "
                "ORDER BY id DESC LIMIT 50)",
                gameId, gameId);
            db.Exec("COMMIT");
        }
        catch (...)
        {
            try { db.Exec("ROLLBACK"); } catch (...) {}
            throw;
        }
        if (!gameLogic.ResetRoom(gameId, restored, logicError))
        {
            Error(response, 500, "Studio game logic error: " + logicError);
            return;
        }
        realtime.Notify(gameId);
        Success(response, {{"project", restored}, {"revision", nextRevision},
                           {"updatedAt", updatedAt}});
        return;
    }

    if (const auto id = PathId(
            path, R"(/api/v1/games/([0-9]+)/collaboration)");
        id && (method == "GET" || method == "POST"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!CanViewStudioProject(db, *id, auth))
        {
            Error(response, 404, "Studio collaboration not found");
            return;
        }
        if (method == "GET")
        {
            db.Execute("DELETE FROM studio_presence WHERE expires_at <= ?", Now());
            db.Execute("DELETE FROM studio_part_locks WHERE expires_at <= ?", Now());
            Success(response, StudioCollaborationState(db, *id));
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object())
        {
            Error(response, 400, "Invalid presence payload");
            return;
        }
        const Json selected = body.value("selectedPart", Json(""));
        const Json cursor = body.value("cursor", Json::object());
        if (!selected.is_string() || !ValidText(selected, 48, true) ||
            !cursor.is_object() ||
            !cursor.contains("x") || !cursor.contains("y") || !cursor.contains("z") ||
            !cursor["x"].is_number() || !cursor["y"].is_number() ||
            !cursor["z"].is_number())
        {
            Error(response, 400, "Presence requires a part name and 3D cursor coordinates");
            return;
        }
        for (const char* axis : {"x", "y", "z"})
        {
            const double value = cursor[axis].get<double>();
            if (!std::isfinite(value) || std::abs(value) > 10000.0)
            {
                Error(response, 400, "Presence cursor coordinates are out of range");
                return;
            }
        }
        const std::string updatedAt = Now();
        db.Execute(
            "INSERT INTO studio_presence(game_id, user_id, selected_part, cursor_json, "
            "updated_at, expires_at) VALUES(?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(game_id, user_id) DO UPDATE SET "
            "selected_part = excluded.selected_part, cursor_json = excluded.cursor_json, "
            "updated_at = excluded.updated_at, expires_at = excluded.expires_at",
            *id, auth.id, selected.get<std::string>(), cursor.dump(), updatedAt,
            AfterSeconds(60));
        db.Execute(
            "UPDATE studio_part_locks SET expires_at = ? WHERE game_id = ? AND user_id = ?",
            AfterSeconds(30), *id, auth.id);
        db.Execute("DELETE FROM studio_presence WHERE expires_at <= ?", updatedAt);
        db.Execute("DELETE FROM studio_part_locks WHERE expires_at <= ?", updatedAt);
        Success(response, StudioCollaborationState(db, *id));
        return;
    }

    if (const auto id = PathId(
            path, R"(/api/v1/games/([0-9]+)/collaboration/leave)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!CanViewStudioProject(db, *id, auth))
        {
            Error(response, 404, "Studio collaboration not found");
            return;
        }
        db.Execute("DELETE FROM studio_presence WHERE game_id = ? AND user_id = ?",
                   *id, auth.id);
        db.Execute("DELETE FROM studio_part_locks WHERE game_id = ? AND user_id = ?",
                   *id, auth.id);
        Success(response, {{"left", true}});
        return;
    }

    if (const auto id = PathId(
            path, R"(/api/v1/games/([0-9]+)/collaboration/locks)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!CanEditStudioProject(db, *id, auth))
        {
            Error(response, 403, "Cannot lock parts in this Studio project");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("partName") ||
            !body["partName"].is_string() ||
            !ValidText(body["partName"], 48, false))
        {
            Error(response, 400, "partName must be between 1 and 48 characters");
            return;
        }
        const std::string partName = body["partName"].get<std::string>();
        const std::string now = Now();
        int acquired = 0;
        std::string expiresAt;
        db.Exec("BEGIN");
        try
        {
        db.Execute("UPDATE game_projects SET revision = revision WHERE game_id = ?", *id);
        const Json projectRow = db.One(
            "SELECT project_json FROM game_projects WHERE game_id = ?", *id);
        if (projectRow.is_null())
        {
            db.Exec("ROLLBACK");
            Error(response, 404, "Game project not found");
            return;
        }
        const Json project = Json::parse(projectRow.value("project_json", ""),
                                         nullptr, false);
        bool partExists = false;
        if (!project.is_discarded() && project.contains("parts") &&
            project["parts"].is_array())
        {
            for (const Json& part : project["parts"])
            {
                if (part.value("name", "") == partName)
                {
                    partExists = true;
                    break;
                }
            }
        }
        if (!partExists)
        {
            db.Exec("ROLLBACK");
            Error(response, 404, "Scene part not found");
            return;
        }
        expiresAt = AfterSeconds(30);
        acquired = db.Execute(
            "INSERT INTO studio_part_locks(game_id, part_name, user_id, expires_at) "
            "VALUES(?, ?, ?, ?) ON CONFLICT(game_id, part_name) DO UPDATE SET "
            "user_id = excluded.user_id, expires_at = excluded.expires_at "
            "WHERE studio_part_locks.expires_at <= ? OR studio_part_locks.user_id = ?",
            *id, partName, auth.id, expiresAt, now, auth.id);
        db.Exec("COMMIT");
        }
        catch (...)
        {
            try { db.Exec("ROLLBACK"); } catch (...) {}
            throw;
        }
        if (acquired == 0)
        {
            const Json lock = db.One(
                "SELECT u.username FROM studio_part_locks l JOIN users u ON u.id = l.user_id "
                "WHERE l.game_id = ? AND l.part_name = ? AND l.expires_at > ?",
                *id, partName, now);
            Error(response, 409, "Scene part is locked by " +
                                 lock.value("username", "another editor"));
            return;
        }
        Success(response, {{"partName", partName}, {"expiresAt", expiresAt}});
        return;
    }

    if (const auto id = PathId(
            path, R"(/api/v1/games/([0-9]+)/collaboration/locks/release)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!CanEditStudioProject(db, *id, auth))
        {
            Error(response, 403, "Cannot unlock parts in this Studio project");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("partName") ||
            !body["partName"].is_string() ||
            !ValidText(body["partName"], 48, false))
        {
            Error(response, 400, "partName must be between 1 and 48 characters");
            return;
        }
        const int released = db.Execute(
            "DELETE FROM studio_part_locks WHERE game_id = ? AND part_name = ? AND user_id = ?",
            *id, body["partName"].get<std::string>(), auth.id);
        Success(response, {{"released", released > 0}});
        return;
    }

    if (const auto id = PathId(
            path, R"(/api/v1/games/([0-9]+)/collaborators)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json game = db.One("SELECT owner_id FROM games WHERE id = ?", *id);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (game.value("owner_id", 0LL) != auth.id && auth.role != "admin")
        {
            Error(response, 403, "Only the game owner can manage collaborators");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("userId") ||
            !body["userId"].is_number_integer() ||
            body["userId"].get<long long>() <= 0 ||
            !body.contains("permission") || !body["permission"].is_string() ||
            (body["permission"] != "viewer" && body["permission"] != "editor"))
        {
            Error(response, 400, "userId and viewer/editor permission are required");
            return;
        }
        const long long userId = body["userId"].get<long long>();
        if (db.One("SELECT 1 FROM users WHERE id = ?", userId).is_null())
        {
            Error(response, 404, "User not found");
            return;
        }
        db.Execute(
            "INSERT INTO game_collaborators(game_id, user_id, permission, invited_by, created_at) "
            "VALUES(?, ?, ?, ?, ?) ON CONFLICT(game_id, user_id) DO UPDATE SET "
            "permission = excluded.permission, invited_by = excluded.invited_by, "
            "created_at = excluded.created_at",
            *id, userId, body["permission"].get<std::string>(), auth.id, Now());
        if (body["permission"] == "viewer")
            db.Execute("DELETE FROM studio_part_locks WHERE game_id = ? AND user_id = ?",
                       *id, userId);
        Success(response, {{"gameId", *id}, {"userId", userId},
                           {"permission", body["permission"]}});
        return;
    }

    if (const auto userId = PathId(
            path, R"(/api/v1/games/[0-9]+/collaborators/([0-9]+))");
        userId && method == "DELETE")
    {
        std::smatch match;
        if (!std::regex_match(path, match, std::regex(
                R"(/api/v1/games/([0-9]+)/collaborators/([0-9]+))")))
        {
            Error(response, 404, "Collaborator not found");
            return;
        }
        std::int64_t gameId = 0;
        try { gameId = std::stoll(match[1].str()); }
        catch (...) { Error(response, 404, "Game not found"); return; }
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json game = db.One("SELECT owner_id FROM games WHERE id = ?", gameId);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (game.value("owner_id", 0LL) != auth.id && auth.role != "admin")
        {
            Error(response, 403, "Only the game owner can manage collaborators");
            return;
        }
        db.Execute("DELETE FROM game_collaborators WHERE game_id = ? AND user_id = ?",
                   gameId, *userId);
        db.Execute("DELETE FROM studio_presence WHERE game_id = ? AND user_id = ?",
                   gameId, *userId);
        db.Execute("DELETE FROM studio_part_locks WHERE game_id = ? AND user_id = ?",
                   gameId, *userId);
        Success(response, {{"gameId", gameId}, {"userId", *userId}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+))");
        id && (method == "GET" || method == "PATCH" || method == "DELETE"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json row = db.One(
            "SELECT id, owner_id, name, description, genre, is_private, max_players, visits, "
            "playing, icon_url, place_url, share_code, created_at, updated_at FROM games WHERE id = ?", *id);
        if (row.is_null() ||
            (row.value("is_private", 0) != 0 && row.value("owner_id", 0LL) != auth.id &&
             auth.role != "admin"))
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (method == "DELETE")
        {
            if (row.value("owner_id", 0LL) != auth.id && auth.role != "admin")
            {
                Error(response, 403, "Cannot delete this game");
                return;
            }
            db.Execute("DELETE FROM games WHERE id = ?", *id);
            gameLogic.RemoveRoom(*id);
            Success(response, {{"message", "Game deleted"}});
            return;
        }
        if (method == "PATCH")
        {
            if (row.value("owner_id", 0LL) != auth.id && auth.role != "admin")
            {
                Error(response, 403, "Cannot edit this game");
                return;
            }
            const Json body = ReadBody(request);
            const Json description = body.is_object()
                ? body.value("description", Json("")) : Json();
            if (!body.is_object() || !ValidText(body.value("name", Json()), 100, false, true) ||
                !ValidText(description, 2000))
            {
                Error(response, 400, "Invalid game fields");
                return;
            }
            const std::string updatedAt = Now();
            db.Execute("UPDATE games SET name = ?, description = ?, updated_at = ? WHERE id = ?",
                       body["name"].get<std::string>(), description.get<std::string>(),
                       updatedAt, *id);
            Success(response, {{"message", "Game updated"}, {"updatedAt", updatedAt}});
            return;
        }
        Json game = PublicGame(row);
        game["shareLink"] = GameShareLink(publicBaseUrl, game.value("shareCode", ""));
        Success(response, game);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/visit)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "game_visit:" + std::to_string(auth.id), 60, 60))
        {
            Error(response, 429, "Too many visit requests");
            return;
        }
        if (IsRestricted(db, auth.id, "game_restriction"))
        {
            Error(response, 403, "Game access is restricted");
            return;
        }
        const Json game = db.One("SELECT owner_id, is_private FROM games WHERE id = ?", *id);
        if (game.is_null() ||
            (game.value("is_private", 0) != 0 && game.value("owner_id", 0LL) != auth.id))
        {
            Error(response, 404, "Game not found");
            return;
        }
        const std::string now = Now();
        db.Execute("INSERT INTO game_visits(user_id, game_id, visited_at) VALUES(?, ?, ?) "
                   "ON CONFLICT(user_id, game_id) DO UPDATE SET visited_at = excluded.visited_at",
                   auth.id, *id, now);
        db.Execute("UPDATE games SET visits = visits + 1 WHERE id = ?", *id);
        const Json server = db.One(
            "SELECT id, address, port, max_players, player_count FROM game_servers "
            "WHERE game_id = ? AND status = 'running' AND player_count < max_players "
            "ORDER BY player_count DESC LIMIT 1", *id);
        Json result = {{"gameId", *id}};
        if (server.is_null())
        {
            result["server"] = nullptr;
            result["message"] = "No available server";
        }
        else
            result["server"] = {{"id", server["id"]}, {"address", server["address"]},
                                {"port", server["port"]}, {"maxPlayers", server["max_players"]},
                                {"playerCount", server["player_count"]}};
        Success(response, result);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/join)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "game_join:" + std::to_string(auth.id), 30, 60))
        {
            Error(response, 429, "Too many game joins");
            return;
        }
        if (IsRestricted(db, auth.id, "game_restriction"))
        {
            Error(response, 403, "Game access is restricted");
            return;
        }
        const Json game = db.One(
            "SELECT owner_id, is_private, max_players, share_code FROM games WHERE id = ?", *id);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        const Json joinBody = ReadBody(request);
        std::string inviteCode;
        if (joinBody.is_object() && joinBody.contains("code") && joinBody["code"].is_string())
            inviteCode = NormalizeShareCode(joinBody["code"].get<std::string>());
        const std::string shareCode = game.value("share_code", "");
        if (game.value("is_private", 0) != 0 &&
            game.value("owner_id", 0LL) != auth.id && auth.role != "admin" &&
            (shareCode.empty() || inviteCode != shareCode))
        {
            Error(response, 404, "Game not found");
            return;
        }
        const std::string since = ActiveSince();
        const std::string now = Now();
        db.Execute("DELETE FROM game_players WHERE game_id = ? AND last_seen_at < ?", *id, since);
        const Json active = db.One(
            "SELECT COUNT(*) AS count FROM game_players WHERE game_id = ? "
            "AND last_seen_at >= ?", *id, since);
        const bool firstPlayer = active.value("count", 0LL) == 0;
        double spawnX = 0.0;
        double spawnY = 0.0;
        double spawnZ = 9.0;
        const Json projectRow = db.One(
            "SELECT project_json FROM game_projects WHERE game_id = ?", *id);
        if (!projectRow.is_null())
        {
            if (firstPlayer || !gameLogic.HasRoom(*id))
            {
                const Json project = Json::parse(
                    projectRow.value("project_json", ""), nullptr, false);
                if (project.is_discarded())
                {
                    Error(response, 500, "Stored game project is invalid");
                    return;
                }
                std::string logicError;
                if (!gameLogic.ResetRoom(*id, project, logicError))
                {
                    Error(response, 500, "Studio game logic error: " + logicError);
                    return;
                }
            }
            (void)gameLogic.SpawnPoint(*id, spawnX, spawnY, spawnZ);
        }
        else if (firstPlayer)
        {
            gameLogic.RemoveRoom(*id);
        }
        const int joined = db.Execute(
            "INSERT INTO game_players(game_id, user_id, x, y, z, yaw, on_ground, last_seen_at) "
            "SELECT ?, ?, ?, ?, ?, 0, 1, ? WHERE "
            "EXISTS (SELECT 1 FROM game_players WHERE game_id = ? AND user_id = ?) OR "
            "(SELECT COUNT(*) FROM game_players WHERE game_id = ? AND last_seen_at >= ?) < ? "
            "ON CONFLICT(game_id, user_id) DO UPDATE SET x = excluded.x, y = excluded.y, "
            "z = excluded.z, yaw = 0, on_ground = 1, last_seen_at = excluded.last_seen_at",
            *id, auth.id, spawnX, spawnY, spawnZ, now, *id, auth.id, *id, since,
            game.value("max_players", 50));
        if (!joined)
        {
            Error(response, 409, "Game server is full");
            return;
        }
        (void)gameLogic.PlayerJoined(*id, auth.id);
        db.Execute("INSERT INTO game_visits(user_id, game_id, visited_at) VALUES(?, ?, ?) "
                   "ON CONFLICT(user_id, game_id) DO UPDATE SET visited_at = excluded.visited_at",
                   auth.id, *id, now);
        db.Execute("UPDATE games SET visits = visits + 1 WHERE id = ?", *id);
        const Json players = GamePlayers(db, *id, since);
        realtime.Notify(*id);
        Json payload = {{"gameId", *id},
                        {"server", {{"id", *id},
                                    {"maxPlayers", game.value("max_players", 50)},
                                    {"playerCount", players.size()}}},
                        {"shareCode", shareCode},
                        {"shareLink", GameShareLink(publicBaseUrl, shareCode)},
                        {"players", players}};
        gameLogic.FillJoinState(*id, auth.id, payload);
        Success(response, payload);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/sync)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "game_sync:" + std::to_string(auth.id), 2400, 60))
        {
            Error(response, 429, "Too many game updates");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("x") || !body.contains("y") ||
            !body.contains("z") || !body.contains("yaw") ||
            !body["x"].is_number() || !body["y"].is_number() ||
            !body["z"].is_number() || !body["yaw"].is_number())
        {
            Error(response, 400, "Player position is required");
            return;
        }
        const double x = body["x"].get<double>();
        const double y = body["y"].get<double>();
        const double z = body["z"].get<double>();
        const double yaw = body["yaw"].get<double>();
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
            !std::isfinite(yaw) || std::abs(x) > 10000 || y < -100 ||
            y > 1000 || std::abs(z) > 10000 || std::abs(yaw) > 7)
        {
            Error(response, 400, "Player position is out of range");
            return;
        }
        bool onGround = y <= 0.01;
        if (body.contains("onGround"))
        {
            if (!body["onGround"].is_boolean())
            {
                Error(response, 400, "onGround must be true or false");
                return;
            }
            onGround = body["onGround"].get<bool>();
        }
        if (IsRestricted(db, auth.id, "game_restriction"))
        {
            db.Execute("DELETE FROM game_players WHERE game_id = ? AND user_id = ?", *id, auth.id);
            (void)gameLogic.PlayerLeft(*id, auth.id);
            realtime.Notify(*id);
            Error(response, 403, "Game access is restricted");
            return;
        }
        const std::string now = Now();
        const Json previous = db.One(
            "SELECT x, y, z, (julianday(?) - julianday(last_seen_at)) * 86400.0 AS elapsed "
            "FROM game_players WHERE game_id = ? AND user_id = ?",
            now, *id, auth.id);
        if (previous.is_null())
        {
            Error(response, 409, "Join the game server before syncing");
            return;
        }
        const double fromX = previous.value("x", 0.0);
        const double fromY = previous.value("y", 0.0);
        const double fromZ = previous.value("z", 0.0);
        double elapsed = 0.0;
        if (previous.contains("elapsed") && previous["elapsed"].is_number())
            elapsed = previous["elapsed"].get<double>();
        elapsed = std::clamp(elapsed, 0.0, kMaxMovementGapSeconds);
        // Script teleports, new-round spawns, and fall respawns can move a
        // player farther than normal running speed allows.
        bool relocated = gameLogic.ConsumeRelocation(*id, auth.id, x, y, z);
        if (!relocated && fromY < -20.0)
        {
            double spawnX = 0.0;
            double spawnY = 0.0;
            double spawnZ = 9.0;
            (void)gameLogic.SpawnPoint(*id, spawnX, spawnY, spawnZ);
            const double spawnDistanceX = x - spawnX;
            const double spawnDistanceZ = z - spawnZ;
            relocated =
                spawnDistanceX * spawnDistanceX +
                    spawnDistanceZ * spawnDistanceZ <= 25.0 &&
                std::abs(y - spawnY) <= 5.0;
        }
        if (!relocated)
        {
            const double horizontal = std::hypot(x - fromX, z - fromZ);
            const double horizontalAllowance =
                kMaxPlayerSpeed * elapsed + kMovementSlack;
            const double upward = y - fromY;
            const double upwardAllowance =
                kMaxPlayerJumpSpeed * elapsed + kJumpSlack;
            std::string blockingPart;
            std::string rejectedDetail;
            if (horizontal > horizontalAllowance)
            {
                std::ostringstream detail;
                detail << std::fixed << std::setprecision(2)
                       << "Server sync check: horizontal move " << horizontal
                       << " units in " << elapsed << " s (limit "
                       << horizontalAllowance << ")";
                rejectedDetail = detail.str();
            }
            else if (upward > upwardAllowance)
            {
                std::ostringstream detail;
                detail << std::fixed << std::setprecision(2)
                       << "Server sync check: upward move " << upward
                       << " units in " << elapsed << " s (limit "
                       << upwardAllowance << ")";
                rejectedDetail = detail.str();
            }
            else
            {
                blockingPart = gameLogic.BlockingPart(
                    *id, fromX, fromY, fromZ, x, y, z);
                if (!blockingPart.empty())
                {
                    std::ostringstream detail;
                    detail << std::fixed << std::setprecision(2)
                           << "Server sync check: path crosses solid part "
                           << blockingPart << " from (" << fromX << ", "
                           << fromY << ", " << fromZ << ") to (" << x << ", "
                           << y << ", " << z << ")";
                    rejectedDetail = detail.str();
                }
            }
            if (!rejectedDetail.empty())
            {
                RecordSuspiciousMovement(db, auth.id, *id, rejectedDetail);
                Respond(response, 400,
                        {{"error", blockingPart.empty()
                            ? "Player movement is too fast"
                            : "Player movement passed through a wall"},
                         {"code", "movement_rejected"},
                         {"position", Json::array({fromX, fromY, fromZ})}});
                return;
            }
        }
        const int changed = db.Execute(
            "UPDATE game_players SET x = ?, y = ?, z = ?, yaw = ?, on_ground = ?, "
            "last_seen_at = ? WHERE game_id = ? AND user_id = ?",
            x, y, z, yaw, onGround ? 1 : 0, now, *id, auth.id);
        if (!changed)
        {
            Error(response, 409, "Join the game server before syncing");
            return;
        }
        gameLogic.PlayerMoved(*id, auth.id, x, y, z);
        realtime.Notify(*id);
        Json syncPayload = {{"gameId", *id},
                            {"players", GamePlayers(db, *id, ActiveSince())}};
        gameLogic.FillPlayerState(*id, auth.id, syncPayload);
        Success(response, syncPayload);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/use)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "game_use:" + std::to_string(auth.id), 600, 60))
        {
            Error(response, 429, "Too many game use actions");
            return;
        }
        if (IsRestricted(db, auth.id, "game_restriction"))
        {
            Error(response, 403, "Game access is restricted");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("part") ||
            !body["part"].is_string())
        {
            Error(response, 400, "A part name is required");
            return;
        }
        const std::string part = body["part"].get<std::string>();
        if (part.empty() || part.size() > 48)
        {
            Error(response, 400, "The part name is invalid");
            return;
        }
        if (db.One("SELECT 1 FROM game_players WHERE game_id = ? AND user_id = ? "
                   "AND last_seen_at >= ?", *id, auth.id, ActiveSince()).is_null())
        {
            Error(response, 409, "Join the game server before using a part");
            return;
        }
        bool handled = false;
        const bool changed = gameLogic.UsePart(*id, auth.id, part, handled);
        if (!handled)
        {
            Error(response, 404, "No use event for that part");
            return;
        }
        if (changed)
            realtime.Notify(*id);
        Success(response, {{"gameId", *id}, {"used", handled}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/leave)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        db.Execute("DELETE FROM game_players WHERE game_id = ? AND user_id = ?", *id, auth.id);
        (void)gameLogic.PlayerLeft(*id, auth.id);
        realtime.Notify(*id);
        Success(response, {{"gameId", *id}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/games/([0-9]+)/events)");
        id && method == "GET")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json game = db.One("SELECT id FROM games WHERE id = ?", *id);
        if (game.is_null())
        {
            Error(response, 404, "Game not found");
            return;
        }
        if (IsRestricted(db, auth.id, "game_restriction"))
        {
            Error(response, 403, "Game access is restricted");
            return;
        }
        if (db.One("SELECT 1 FROM game_players WHERE game_id = ? AND user_id = ? "
                   "AND last_seen_at >= ?", *id, auth.id, ActiveSince()).is_null())
        {
            Error(response, 403, "Join the game server before reading room events");
            return;
        }
        response.set_header("Cache-Control", "no-cache");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_header("X-Accel-Buffering", "no");
        const std::int64_t gameId = *id;
        const std::int64_t userId = auth.id;
        response.set_chunked_content_provider(
            "text/event-stream",
            [&db, &databaseMutex, &realtime, &gameLogic, gameId, userId](
                size_t, httplib::DataSink& sink) -> bool
            {
                if (!sink.is_writable || !sink.is_writable())
                    return false;
                const auto started = std::chrono::steady_clock::now();
                auto lastWrite = started;
                std::uint64_t lastVersion = realtime.Version(gameId);
                std::uint64_t lastSceneRevision = 0;
                std::uint64_t lastLogId = 0;
                bool first = true;
                for (;;)
                {
                    if (realtime.Stopped())
                        return false;
                    const auto version = realtime.Version(gameId);
                    if (first || version != lastVersion)
                    {
                        GameRealtimeState state;
                        {
                            std::lock_guard<std::mutex> lock(databaseMutex);
                            state = ReadGameRealtimeState(
                                db, gameLogic, gameId, userId, lastSceneRevision,
                                lastLogId);
                        }
                        if (!state.ok)
                            return false;
                        state.payload["version"] = static_cast<long long>(version);
                        if (state.payload.contains("sceneRevision") &&
                            state.payload["sceneRevision"].is_number_unsigned())
                            lastSceneRevision =
                                state.payload["sceneRevision"].get<std::uint64_t>();
                        if (state.payload.contains("logs") &&
                            state.payload["logs"].is_array())
                        {
                            for (const Json& entry : state.payload["logs"])
                            {
                                if (entry.is_object() && entry.contains("id") &&
                                    entry["id"].is_number_unsigned())
                                    lastLogId = std::max(
                                        lastLogId,
                                        entry["id"].get<std::uint64_t>());
                            }
                        }
                        const std::string frame =
                            "event: state\ndata: " + state.payload.dump() + "\n\n";
                        if (!sink.write(frame.data(), frame.size()))
                            return false;
                        lastVersion = version;
                        lastWrite = std::chrono::steady_clock::now();
                        first = false;
                    }
                    const auto now = std::chrono::steady_clock::now();
                    if (now - started > std::chrono::seconds(120))
                        return false;
                    if (now - lastWrite > std::chrono::seconds(10))
                    {
                        static constexpr char heartbeat[] = ": keep-alive\n\n";
                        if (!sink.write(heartbeat, sizeof(heartbeat) - 1))
                            return false;
                        lastWrite = now;
                    }
                    realtime.Wait(gameId, lastVersion, 200);
                }
            });
        return;
    }

    if (path == "/api/v1/assets/library" && method == "GET")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        Json assets = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT DISTINCT a.id, a.creator_id, a.name, a.description, "
                 "a.asset_type, a.content_url, a.price, a.state, a.created_at, "
                 "a.source_format, a.mime_type, a.size_bytes, a.content_hash, "
                 "a.metadata_json FROM assets a LEFT JOIN inventory i ON "
                 "i.asset_id = a.id AND i.user_id = ? WHERE a.creator_id = ? OR "
                 "i.user_id = ? OR (a.state = 'approved' AND a.price = 0) "
                 "ORDER BY a.id DESC LIMIT 100", auth.id, auth.id, auth.id))
        {
            Json metadata = Json::parse(row.value("metadata_json", "{}"),
                                        nullptr, false);
            if (metadata.is_discarded() || !metadata.is_object())
            {
                Error(response, 500, "Stored asset metadata is invalid");
                return;
            }
            assets.push_back({
                {"id", row["id"]}, {"assetId", std::to_string(row["id"].get<long long>())},
                {"creatorId", row["creator_id"]}, {"name", row["name"]},
                {"description", row["description"]}, {"assetType", row["asset_type"]},
                {"contentUrl", row["content_url"]}, {"price", row["price"]},
                {"state", row["state"]}, {"createdAt", row["created_at"]},
                {"sourceFormat", row["source_format"]}, {"mimeType", row["mime_type"]},
                {"sizeBytes", row["size_bytes"]}, {"sha256", row["content_hash"]},
                {"metadata", std::move(metadata)},
            });
        }
        Success(response, {{"assets", assets}});
        return;
    }

    if (path == "/api/v1/assets" && method == "GET")
    {
        Json assets = Json::array();
        const std::string type = request.has_param("type")
            ? request.get_param_value("type") : "";
        const Json rows = type.empty()
            ? db.Rows("SELECT id, creator_id, name, description, asset_type, content_url, "
                      "price, state, created_at, source_format, mime_type, size_bytes, "
                      "content_hash, metadata_json FROM assets WHERE state = 'approved' "
                      "ORDER BY id DESC")
            : db.Rows("SELECT id, creator_id, name, description, asset_type, content_url, "
                      "price, state, created_at, source_format, mime_type, size_bytes, "
                      "content_hash, metadata_json FROM assets WHERE state = 'approved' "
                      "AND asset_type = ? ORDER BY id DESC", type);
        for (const Json& row : rows)
        {
            Json metadata = Json::parse(row.value("metadata_json", "{}"),
                                        nullptr, false);
            if (metadata.is_discarded() || !metadata.is_object())
            {
                Error(response, 500, "Stored asset metadata is invalid");
                return;
            }
            assets.push_back({
                {"id", row["id"]}, {"assetId", std::to_string(row["id"].get<long long>())},
                {"creatorId", row["creator_id"]}, {"name", row["name"]},
                {"description", row["description"]}, {"assetType", row["asset_type"]},
                {"contentUrl", row["content_url"]}, {"price", row["price"]},
                {"state", row["state"]}, {"createdAt", row["created_at"]},
                {"sourceFormat", row["source_format"]}, {"mimeType", row["mime_type"]},
                {"sizeBytes", row["size_bytes"]}, {"sha256", row["content_hash"]},
                {"metadata", std::move(metadata)},
            });
        }
        Success(response, {{"assets", assets}});
        return;
    }

    if (path == "/api/v1/assets" && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json body = ReadBody(request);
        if (!body.is_object() || !ValidText(body.value("name", Json()), 100, false, true) ||
            !ValidText(body.value("assetType", Json()), 50, false, true))
        {
            Error(response, 400, "name and assetType are required");
            return;
        }
        const Json description = body.value("description", Json(""));
        const Json contentUrl = body.value("contentUrl", Json(""));
        const Json priceValue = body.value("price", Json(0));
        const Json sourceFormat = body.value("sourceFormat", Json(""));
        const Json mimeType = body.value("mimeType", Json("application/octet-stream"));
        const Json metadata = body.value("metadata", Json::object());
        bool validMeshMetadata = true;
        if (body["assetType"] == "mesh")
        {
            validMeshMetadata = metadata.is_object();
            if (validMeshMetadata)
            {
                validMeshMetadata =
                    (sourceFormat == "glTF" || sourceFormat == "FBX" ||
                     sourceFormat == "CSG") &&
                    mimeType == "application/vnd.klyro.mesh" &&
                    metadata.value("payloadEncoding", Json()) == "zlib+base64" &&
                    metadata.value("vertexCount", Json()).is_number_integer() &&
                    metadata.value("indexCount", Json()).is_number_integer() &&
                    metadata.value("uncompressedSizeBytes", Json()).is_number_integer();
                if (validMeshMetadata)
                {
                    const long long vertices =
                        metadata["vertexCount"].get<long long>();
                    const long long indices =
                        metadata["indexCount"].get<long long>();
                    const long long uncompressedBytes =
                        metadata["uncompressedSizeBytes"].get<long long>();
                    validMeshMetadata =
                        vertices > 0 && vertices <= 2000000 && indices > 0 &&
                        indices <= 6000000 && indices % 3 == 0 &&
                        uncompressedBytes > 0 &&
                        uncompressedBytes <= 100 * 1024 * 1024 &&
                        uncompressedBytes == vertices * 32 + indices * 4;
                }
            }
        }
        if (!ValidText(description, 2000) || !ValidUrl(contentUrl) ||
            !priceValue.is_number_integer() || priceValue.get<long long>() < 0 ||
            priceValue.get<long long>() > 100000000 ||
            !ValidText(sourceFormat, 32, true, true) ||
            !ValidAssetMimeType(mimeType) || !metadata.is_object() ||
            metadata.dump().size() > 16384 || !validMeshMetadata)
        {
            Error(response, 400, "Invalid asset fields or metadata");
            return;
        }
        db.Execute("INSERT INTO assets(creator_id, name, description, asset_type, content_url, "
                   "price, state, created_at, source_format, mime_type, metadata_json) "
                   "VALUES(?, ?, ?, ?, ?, ?, 'pending', ?, ?, ?, ?)",
                   auth.id, body["name"].get<std::string>(), description.get<std::string>(),
                   body["assetType"].get<std::string>(), contentUrl.get<std::string>(),
                   priceValue.get<long long>(), Now(), sourceFormat.get<std::string>(),
                   mimeType.get<std::string>(), metadata.dump());
        const long long assetId = db.LastInsertId();
        Success(response, {{"id", assetId}, {"assetId", std::to_string(assetId)},
                           {"state", "pending"}}, 201);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/assets/([0-9]+)/content)");
        id && method == "GET")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json asset = db.One(
            "SELECT creator_id, state, price, storage_key, mime_type, size_bytes, "
            "content_hash FROM assets WHERE id = ?", *id);
        if (asset.is_null())
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const bool owner = asset.value("creator_id", 0LL) == auth.id;
        const bool inventory = !db.One(
            "SELECT asset_id FROM inventory WHERE user_id = ? AND asset_id = ?",
            auth.id, *id).is_null();
        const bool freeApproved = asset.value("state", "") == "approved" &&
                                  asset.value("price", 0LL) == 0;
        if (!owner && !inventory && !freeApproved)
        {
            Error(response, 403, "This account is not authorized to retrieve the asset");
            return;
        }
        const std::string key = asset.value("storage_key", "");
        const std::regex keyPattern("^assets/" + std::to_string(*id) +
                                    "/[0-9a-f]{32}$");
        if (!std::regex_match(key, keyPattern))
        {
            Error(response, 404, "Asset payload is not available in local storage");
            return;
        }
        std::error_code fileError;
        const auto root = std::filesystem::weakly_canonical(assetDirectory, fileError);
        if (fileError)
        {
            Error(response, 500, "Asset storage directory is unavailable");
            return;
        }
        const auto file = std::filesystem::weakly_canonical(root / key, fileError);
        if (fileError)
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const auto relative = file.lexically_relative(root);
        if (relative.empty() || relative.generic_string().rfind("..", 0) == 0 ||
            !std::filesystem::is_regular_file(file, fileError) || fileError)
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const std::uintmax_t size = std::filesystem::file_size(file, fileError);
        constexpr std::uintmax_t MaxAssetBytes = 25 * 1024 * 1024;
        if (fileError || size == 0 || size > MaxAssetBytes ||
            size != static_cast<std::uintmax_t>(asset.value("size_bytes", 0LL)))
        {
            Error(response, 500, "Stored asset size is invalid");
            return;
        }
        std::ifstream input(file, std::ios::binary);
        if (!input)
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const std::string payload((std::istreambuf_iterator<char>(input)),
                                  std::istreambuf_iterator<char>());
        if (payload.size() != size ||
            Sha256(payload) != asset.value("content_hash", ""))
        {
            Error(response, 500, "Stored asset integrity check failed");
            return;
        }
        const std::string mimeType = asset.value("mime_type", "");
        if (!ValidAssetMimeType(mimeType))
        {
            Error(response, 500, "Stored asset file type is invalid");
            return;
        }
        response.set_header("Cache-Control", "private, no-store");
        response.set_header("X-Content-Type-Options", "nosniff");
        response.set_content(payload, mimeType);
        return;
    }

    if (const auto id = PathId(path,
            R"(/api/v1/assets/([0-9]+)/(upload-url|download-url))");
        id && method == "GET")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json asset = db.One(
            "SELECT creator_id, state, price, storage_key FROM assets WHERE id = ?", *id);
        if (asset.is_null())
        {
            Error(response, 404, "Asset not found");
            return;
        }
        const bool upload = path.rfind("/upload-url") != std::string::npos;
        const bool owner = asset.value("creator_id", 0LL) == auth.id;
        const bool inventory = !db.One(
            "SELECT asset_id FROM inventory WHERE user_id = ? AND asset_id = ?",
            auth.id, *id).is_null();
        const bool freeApproved = asset.value("state", "") == "approved" &&
                                  asset.value("price", 0LL) == 0;
        if ((upload && !owner && auth.role != "admin") ||
            (!upload && !owner && !inventory && !freeApproved))
        {
            Error(response, 403, "This account is not authorized for this asset operation");
            return;
        }
        std::string key = asset.value("storage_key", "");
        if (path.rfind("/upload-url") != std::string::npos)
        {
            key = "assets/" + std::to_string(*id) + "/" + RandomHex(16);
            std::string contentBase = publicBaseUrl;
            while (!contentBase.empty() && contentBase.back() == '/')
                contentBase.pop_back();
            db.Execute("UPDATE assets SET storage_key = ?, content_url = ? WHERE id = ?",
                       key, contentBase + "/" + key, *id);
        }
        else
        {
            const std::regex keyPattern("^assets/" + std::to_string(*id) +
                                        "/[0-9a-f]{32}$");
            if (!std::regex_match(key, keyPattern))
            {
                Error(response, 404, "Asset payload is not available");
                return;
            }
        }
        const char* cdn = std::getenv("KLYRO_CDN_URL");
        const char* s3 = std::getenv("KLYRO_S3_PUBLIC_URL");
        std::string base = cdn && *cdn ? cdn : (s3 && *s3 ? s3 : publicBaseUrl);
        while (!base.empty() && base.back() == '/')
            base.pop_back();
        const char* signingSecret = std::getenv("KLYRO_ASSET_SIGNING_SECRET");
        const std::string secret = signingSecret && *signingSecret
            ? signingSecret : "klyro-local-development-asset-signing";
        const std::string expires = std::to_string(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count() + 900);
        const std::string signature = HmacSha256(secret, key + ":" + expires);
        const std::string signedUrl = base + "/" + key + "?expires=" + expires +
                                      "&signature=" + signature;
        if (upload)
            Success(response, {{"uploadUrl", signedUrl}, {"method", "PUT"},
                               {"key", key}, {"expiresAt", expires}});
        else
            Success(response, {{"downloadUrl", signedUrl}, {"expiresAt", expires}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/assets/([0-9]+)/upload)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "asset_upload:" + std::to_string(auth.id), 20, 3600))
        {
            Error(response, 429, "Too many asset uploads");
            return;
        }
        const Json asset = db.One("SELECT creator_id FROM assets WHERE id = ?", *id);
        if (asset.is_null())
        {
            Error(response, 404, "Asset not found");
            return;
        }
        if (asset.value("creator_id", 0LL) != auth.id && auth.role != "admin")
        {
            Error(response, 403, "Cannot modify this asset");
            return;
        }
        constexpr std::size_t MaxAssetBytes = 25 * 1024 * 1024;
        if (request.body.empty() || request.body.size() > MaxAssetBytes)
        {
            Error(response, request.body.empty() ? 400 : 413,
                  "Asset payload must be between 1 byte and 25 MiB");
            return;
        }
        const Json details = db.One(
            "SELECT asset_type, mime_type FROM assets WHERE id = ?", *id);
        if (details.is_null() ||
            !ValidAssetMimeType(Json(details.value("mime_type", ""))))
        {
            Error(response, 400, "Asset file type is not supported");
            return;
        }
        if (details.value("asset_type", "") == "studio-project")
        {
            constexpr std::size_t MaxProjectAssetBytes = 512 * 1024;
            if (details.value("mime_type", "") != "application/json")
            {
                Error(response, 400, "Studio project assets must use application/json");
                return;
            }
            if (request.body.size() > MaxProjectAssetBytes)
            {
                Error(response, 413, "Studio project asset exceeds the 512 KiB limit");
                return;
            }
            const Json project = Json::parse(request.body, nullptr, false);
            std::string projectError;
            if (project.is_discarded() || !ValidProject(project) ||
                !GameLogic::ValidateProject(project, projectError))
            {
                Error(response, 400, projectError.empty()
                    ? "Invalid Studio project asset"
                    : "Invalid Studio project asset: " + projectError);
                return;
            }
            if (!ProjectMeshAssetsAuthorized(db, auth, project, projectError))
            {
                Error(response, 403, projectError);
                return;
            }
        }
        const std::string key = "assets/" + std::to_string(*id) + "/" + RandomHex(16);
        const char* provider = std::getenv("KLYRO_ASSET_PROVIDER");
        if (provider && std::string(provider) == "s3")
        {
            const char* cdn = std::getenv("KLYRO_S3_PUBLIC_URL");
            std::string base = cdn && *cdn ? cdn : publicBaseUrl;
            while (!base.empty() && base.back() == '/')
                base.pop_back();
            const char* signingSecret = std::getenv("KLYRO_ASSET_SIGNING_SECRET");
            const std::string secret = signingSecret && *signingSecret
                ? signingSecret : "klyro-local-development-asset-signing";
            const std::string expires = std::to_string(
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count() + 900);
            const std::string signature = HmacSha256(secret, key + ":" + expires);
            Success(response, {{"id", *id}, {"uploadUrl", base + "/" + key +
                                "?expires=" + expires + "&signature=" + signature},
                               {"key", key}, {"method", "PUT"}});
            return;
        }
        const auto destination = assetDirectory / key;
        std::error_code fileError;
        std::filesystem::create_directories(destination.parent_path(), fileError);
        if (fileError)
        {
            Error(response, 500, "Could not create the asset storage directory");
            return;
        }
        std::ofstream output(destination, std::ios::binary | std::ios::trunc);
        if (!output || !output.write(request.body.data(),
                                     static_cast<std::streamsize>(request.body.size())))
            throw std::runtime_error("Could not save uploaded asset");
        std::string base = publicBaseUrl;
        while (!base.empty() && base.back() == '/')
            base.pop_back();
        const std::string contentUrl = base + "/" + key;
        const std::string hash = Sha256(request.body);
        db.Execute("UPDATE assets SET content_url = ?, storage_key = ?, size_bytes = ?, "
                   "content_hash = ? WHERE id = ?",
                   contentUrl, key, request.body.size(), hash, *id);
        Success(response, {{"id", *id}, {"assetId", std::to_string(*id)},
                           {"contentUrl", contentUrl}, {"sizeBytes", request.body.size()},
                           {"sha256", hash}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/assets/([0-9]+)/purchase)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json asset = db.One("SELECT price, state FROM assets WHERE id = ?", *id);
        if (asset.is_null())
        {
            Error(response, 404, "Asset not found");
            return;
        }
        if (asset.value("state", "") != "approved")
        {
            Error(response, 400, "Asset is not for sale");
            return;
        }
        const Json user = db.One("SELECT balance FROM users WHERE id = ?", auth.id);
        if (user.is_null())
        {
            Error(response, 404, "User not found");
            return;
        }
        const long long price = std::max(0LL, asset.value("price", 0LL));
        const long long balance = user.value("balance", 0LL);
        if (price > balance)
        {
            Error(response, 402, "Not enough coins. This item costs " +
                std::to_string(price) + " coins and you have " +
                std::to_string(balance) + ".");
            return;
        }
        if (!db.One("SELECT 1 FROM inventory WHERE user_id = ? AND asset_id = ?", auth.id, *id).is_null())
        {
            Error(response, 409, "Asset already owned");
            return;
        }
        db.Exec("BEGIN IMMEDIATE");
        try
        {
            db.Execute("UPDATE users SET balance = balance - ? WHERE id = ? AND balance >= ?",
                       price, auth.id, price);
            db.Execute("INSERT INTO inventory(user_id, asset_id, acquired_at) VALUES(?, ?, ?)",
                       auth.id, *id, Now());
            db.Execute("INSERT INTO transactions(user_id, amount, kind, reference, created_at) "
                       "VALUES(?, ?, 'purchase', ?, ?)", auth.id, -price,
                       std::to_string(*id), Now());
            db.Exec("COMMIT");
        }
        catch (...)
        {
            try { db.Exec("ROLLBACK"); } catch (...) {}
            throw;
        }
        const Json updated = db.One("SELECT balance FROM users WHERE id = ?", auth.id);
        Success(response, {{"message", "Asset purchased"},
                           {"balance", updated.value("balance", 0LL)}});
        return;
    }

    if (method == "GET" && path == "/api/v1/inventory")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        Json assets = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT a.id, a.name, a.asset_type, a.content_url, a.price, i.acquired_at "
                 "FROM inventory i JOIN assets a ON a.id = i.asset_id WHERE i.user_id = ?", auth.id))
            assets.push_back({{"id", row["id"]}, {"name", row["name"]},
                              {"assetType", row["asset_type"]}, {"contentUrl", row["content_url"]},
                              {"price", row["price"]}, {"acquiredAt", row["acquired_at"]}});
        Success(response, {{"assets", assets}});
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/friends/([0-9]+)(/accept)?)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const bool accept = path.ends_with("/accept");
        if (accept)
        {
            const Json existing = db.One(
                "SELECT requester_id FROM friendships WHERE requester_id = ? AND addressee_id = ?",
                *id, auth.id);
            if (existing.is_null())
            {
                Error(response, 404, "Friend request not found");
                return;
            }
            db.Execute("UPDATE friendships SET status = 'accepted', updated_at = ? "
                       "WHERE requester_id = ? AND addressee_id = ?", Now(), *id, auth.id);
            Success(response, {{"status", "accepted"}});
            return;
        }
        if (*id == auth.id)
        {
            Error(response, 400, "Cannot friend yourself");
            return;
        }
        if (db.One("SELECT id FROM users WHERE id = ?", *id).is_null())
        {
            Error(response, 404, "User not found");
            return;
        }
        const Json existing = db.One(
            "SELECT status FROM friendships WHERE (requester_id = ? AND addressee_id = ?) "
            "OR (requester_id = ? AND addressee_id = ?) LIMIT 1", auth.id, *id, *id, auth.id);
        if (!existing.is_null())
        {
            Success(response, {{"status", existing["status"]}});
            return;
        }
        const std::string now = Now();
        db.Execute("INSERT INTO friendships(requester_id, addressee_id, status, created_at, updated_at) "
                   "VALUES(?, ?, 'pending', ?, ?)", auth.id, *id, now, now);
        Success(response, {{"status", "pending"}}, 201);
        return;
    }

    if (method == "GET" && path == "/api/v1/friends")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        Json friends = Json::array();
        const std::string since = ActiveSince();
        for (const Json& row : db.Rows(
                 "SELECT u.id, u.username, u.display_name, u.status FROM friendships f "
                 "JOIN users u ON u.id = CASE WHEN f.requester_id = ? "
                 "THEN f.addressee_id ELSE f.requester_id END "
                 "WHERE (f.requester_id = ? OR f.addressee_id = ?) AND f.status = 'accepted'",
                 auth.id, auth.id, auth.id))
        {
            Json friendEntry = {{"id", row["id"]}, {"username", row["username"]},
                                {"displayName", row["display_name"]}, {"status", row["status"]}};
            const Json playing = db.One(
                "SELECT g.id, g.name, g.genre, g.share_code FROM game_players gp "
                "JOIN games g ON g.id = gp.game_id WHERE gp.user_id = ? "
                "AND gp.last_seen_at >= ? "
                "ORDER BY gp.last_seen_at DESC LIMIT 1",
                row.value("id", 0LL), since);
            if (playing.is_null())
                friendEntry["currentGame"] = nullptr;
            else
                friendEntry["currentGame"] = {
                    {"id", playing["id"]}, {"name", playing["name"]},
                    {"genre", playing["genre"]},
                    {"shareCode", playing.value("share_code", "")},
                    {"shareLink", GameShareLink(publicBaseUrl, playing.value("share_code", ""))}};
            friends.push_back(std::move(friendEntry));
        }
        Success(response, {{"friends", friends}});
        return;
    }

    if (method == "GET" && path == "/api/v1/friends/requests")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        Json requests = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT u.id, u.username, u.display_name, f.created_at FROM friendships f "
                 "JOIN users u ON u.id = f.requester_id WHERE f.addressee_id = ? "
                 "AND f.status = 'pending' ORDER BY f.created_at", auth.id))
            requests.push_back({{"id", row["id"]}, {"username", row["username"]},
                                {"displayName", row["display_name"]},
                                {"createdAt", row["created_at"]}});
        Success(response, {{"requests", requests}});
        return;
    }

    if (path == "/api/v1/groups" && method == "GET")
    {
        Json groups = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, owner_id, name, description, member_count, created_at "
                 "FROM groups_table ORDER BY member_count DESC LIMIT 100"))
            groups.push_back({{"id", row["id"]}, {"ownerId", row["owner_id"]},
                              {"name", row["name"]}, {"description", row["description"]},
                              {"memberCount", row["member_count"]},
                              {"createdAt", row["created_at"]}});
        Success(response, {{"groups", groups}});
        return;
    }

    if (path == "/api/v1/groups" && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json body = ReadBody(request);
        if (!body.is_object() || !ValidText(body.value("name", Json()), 100, false, true) ||
            !ValidText(body.value("description", Json("")), 2000))
        {
            Error(response, 400, "Invalid group fields");
            return;
        }
        const std::string now = Now();
        try
        {
            db.Execute("INSERT INTO groups_table(owner_id, name, description, member_count, created_at) "
                       "VALUES(?, ?, ?, 1, ?)", auth.id, body["name"].get<std::string>(),
                       body.value("description", std::string()), now);
            const auto groupId = db.LastInsertId();
            db.Execute("INSERT INTO group_members(group_id, user_id, role, joined_at) "
                       "VALUES(?, ?, 'owner', ?)", groupId, auth.id, now);
            Success(response, {{"id", groupId}, {"name", body["name"]}}, 201);
        }
        catch (const std::exception& exception)
        {
            if (std::string(exception.what()).find("UNIQUE") == std::string::npos)
                throw;
            Error(response, 409, "Group name already exists");
        }
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/groups/([0-9]+)/join)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (db.One("SELECT id FROM groups_table WHERE id = ?", *id).is_null())
        {
            Error(response, 404, "Group not found");
            return;
        }
        if (!db.One("SELECT 1 FROM group_members WHERE group_id = ? AND user_id = ?",
                    *id, auth.id).is_null())
        {
            Success(response, {{"message", "Already a member"}});
            return;
        }
        db.Execute("INSERT INTO group_members(group_id, user_id, role, joined_at) "
                   "VALUES(?, ?, 'member', ?)", *id, auth.id, Now());
        db.Execute("UPDATE groups_table SET member_count = member_count + 1 WHERE id = ?", *id);
        Success(response, {{"message", "Joined group"}});
        return;
    }

    if (path == "/api/v1/messages" && (method == "GET" || method == "POST"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (method == "POST")
        {
            if (IsRestricted(db, auth.id, "chat_restriction"))
            {
                Error(response, 403, "Chat access is restricted");
                return;
            }
            if (!RateLimit(db, "message:" + std::to_string(auth.id), 30, 60))
            {
                Error(response, 429, "Too many messages");
                return;
            }
            const Json body = ReadBody(request);
            if (!body.is_object() || !ValidText(body.value("body", Json()), 4000, false))
            {
                Error(response, 400, "body is required");
                return;
            }
            const std::string channel = body.value("channel", "global");
            if (channel.size() > 100 ||
                (channel != "global" && channel != "direct" &&
                 channel.rfind("group:", 0) != 0 && channel.rfind("proximity:", 0) != 0))
            {
                Error(response, 400, "Invalid channel");
                return;
            }
            Json recipient = nullptr;
            if (body.contains("recipientId") && !body["recipientId"].is_null())
            {
                if (!body["recipientId"].is_number_integer() ||
                    body["recipientId"].get<long long>() <= 0)
                {
                    Error(response, 400, "Invalid recipientId");
                    return;
                }
                const auto recipientId = body["recipientId"].get<long long>();
                if (db.One("SELECT id FROM users WHERE id = ?", recipientId).is_null())
                {
                    Error(response, 404, "Recipient not found");
                    return;
                }
                if (recipientId == auth.id || channel != "direct")
                {
                    Error(response, 400, "Direct messages require recipientId and channel=direct");
                    return;
                }
                recipient = recipientId;
            }
            else if (channel == "direct")
            {
                Error(response, 400, "recipientId is required");
                return;
            }
            if (channel.rfind("group:", 0) == 0)
            {
                const auto groupId = std::strtoll(channel.c_str() + 6, nullptr, 10);
                if (!groupId || db.One("SELECT 1 FROM group_members WHERE group_id = ? AND user_id = ?",
                                       groupId, auth.id).is_null())
                {
                    Error(response, 403, "Not a group member");
                    return;
                }
            }
            if (channel.rfind("proximity:", 0) == 0)
            {
                const auto gameId = std::strtoll(channel.c_str() + 10, nullptr, 10);
                if (gameId <= 0 || db.One(
                        "SELECT 1 FROM game_players WHERE game_id = ? AND user_id = ? "
                        "AND last_seen_at >= ?", gameId, auth.id, ActiveSince()).is_null())
                {
                    Error(response, 403, "Join the game server before using proximity chat");
                    return;
                }
            }
            const std::string createdAt = Now();
            db.Execute("INSERT INTO messages(sender_id, recipient_id, channel, body, created_at) "
                       "VALUES(?, ?, ?, ?, ?)", auth.id,
                       recipient.is_null() ? SqlValue(nullptr) : ToSqlValue(recipient.get<long long>()),
                       channel, body["body"].get<std::string>(), createdAt);
            if (channel.rfind("proximity:", 0) == 0)
            {
                const auto gameId = std::strtoll(channel.c_str() + 10, nullptr, 10);
                if (gameId > 0)
                    realtime.Notify(gameId);
            }
            Success(response, {{"id", db.LastInsertId()}, {"createdAt", createdAt}}, 201);
            return;
        }
        const std::string channel = request.has_param("channel")
            ? request.get_param_value("channel") : "global";
        if (channel != "global" && channel != "direct" &&
            channel.rfind("group:", 0) != 0 && channel.rfind("proximity:", 0) != 0)
        {
            Error(response, 400, "Invalid channel");
            return;
        }
        if (channel.rfind("group:", 0) == 0)
        {
            const auto groupId = std::strtoll(channel.c_str() + 6, nullptr, 10);
            if (db.One("SELECT 1 FROM group_members WHERE group_id = ? AND user_id = ?",
                       groupId, auth.id).is_null())
            {
                Error(response, 403, "Not a group member");
                return;
            }
        }
        if (channel.rfind("proximity:", 0) == 0)
        {
            const auto gameId = std::strtoll(channel.c_str() + 10, nullptr, 10);
            if (gameId <= 0)
            {
                Error(response, 403, "Join the game server before using proximity chat");
                return;
            }
            const Json messages = NearbyMessages(db, gameId, auth.id, ActiveSince());
            if (messages.is_null())
            {
                Error(response, 403, "Join the game server before using proximity chat");
                return;
            }
            Success(response, {{"messages", messages}});
            return;
        }
        Json messages = Json::array();
        {
            for (const Json& row : db.Rows(
                     "SELECT m.id, m.sender_id, u.username AS sender_name, m.recipient_id, "
                     "m.channel, m.body, m.created_at FROM messages m JOIN users u "
                     "ON u.id = m.sender_id WHERE m.channel = ? AND "
                     "(m.recipient_id IS NULL OR m.recipient_id = ? OR m.sender_id = ?) "
                     "ORDER BY m.id DESC LIMIT 100", channel, auth.id, auth.id))
                messages.push_back({{"id", row["id"]}, {"senderId", row["sender_id"]},
                                    {"senderName", row["sender_name"]},
                                    {"recipientId", row["recipient_id"]},
                                    {"channel", row["channel"]}, {"body", row["body"]},
                                    {"createdAt", row["created_at"]}});
            std::reverse(messages.begin(), messages.end());
        }
        Success(response, {{"messages", messages}});
        return;
    }

    if (method == "GET" && path == "/api/v1/economy")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const Json user = db.One("SELECT balance FROM users WHERE id = ?", auth.id);
        Json transactions = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, amount, kind, reference, created_at FROM transactions "
                 "WHERE user_id = ? ORDER BY id DESC LIMIT 100", auth.id))
            transactions.push_back({{"id", row["id"]}, {"amount", row["amount"]},
                                    {"kind", row["kind"]}, {"reference", row["reference"]},
                                    {"createdAt", row["created_at"]}});
        Success(response, {{"balance", user.value("balance", 0LL)},
                           {"transactions", transactions}});
        return;
    }

    if (method == "POST" && path == "/api/v1/economy/earn")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "economy_earn:" + std::to_string(auth.id), 1, 60))
        {
            Error(response, 429, "Play reward is not ready yet");
            return;
        }
        const long long reward = 10;
        db.Execute("UPDATE users SET balance = balance + ? WHERE id = ?",
                   reward, auth.id);
        db.Execute("INSERT INTO transactions(user_id, amount, kind, reference, created_at) "
                   "VALUES(?, ?, 'play_reward', ?, ?)",
                   auth.id, reward, "game", Now());
        const Json balance = db.One("SELECT balance FROM users WHERE id = ?", auth.id);
        Success(response, {{"balance", balance.value("balance", 0LL)},
                           {"earned", reward}});
        return;
    }

    if (method == "POST" && path == "/api/v1/anticheat/events")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "anticheat_event:" + std::to_string(auth.id), 20, 60))
        {
            Error(response, 429, "Too many anti-cheat events");
            return;
        }
        const Json body = ReadBody(request);
        const std::set<std::string> eventTypes{
            "debugger_detected", "process_integrity_failed", "client_tampering",
            "suspicious_movement", "other"};
        if (!body.is_object() || !body.contains("eventType") ||
            !body["eventType"].is_string() ||
            !eventTypes.contains(body["eventType"].get<std::string>()) ||
            !ValidText(body.value("details", Json("")), 1000))
        {
            Error(response, 400, "Invalid anti-cheat event");
            return;
        }
        SqlValue gameId = nullptr;
        if (body.contains("gameId") && !body["gameId"].is_null())
        {
            if (!body["gameId"].is_number_integer() || body["gameId"].get<long long>() <= 0)
            {
                Error(response, 400, "Invalid gameId");
                return;
            }
            const auto value = body["gameId"].get<long long>();
            if (db.One("SELECT id FROM games WHERE id = ?", value).is_null())
            {
                Error(response, 404, "Game not found");
                return;
            }
            gameId = static_cast<std::int64_t>(value);
        }
        db.Execute("INSERT INTO anticheat_events(user_id, event_type, details, game_id, created_at) "
                   "VALUES(?, ?, ?, ?, ?)", auth.id,
                   body["eventType"].get<std::string>(),
                   body.value("details", std::string()), gameId, Now());
        Success(response, {{"id", db.LastInsertId()}, {"status", "open"}}, 201);
        return;
    }

    if (method == "POST" && path == "/api/v1/anticheat/device-id")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (deviceSecret.size() < 32 || deviceSecret.size() > 4096)
        {
            Error(response, 503, "Device identifier reporting is not configured");
            return;
        }
        if (!RateLimit(db, "device_report:" + std::to_string(auth.id), 24, 86400))
        {
            Error(response, 429, "Too many device identifier reports");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !ValidText(body.value("hardwareId", Json()), 256, false))
        {
            Error(response, 400, "Invalid device identifier");
            return;
        }
        const std::string now = Now();
        db.Execute("INSERT INTO anticheat_device_ids(user_id, device_hash, first_seen_at, last_seen_at) "
                   "VALUES(?, ?, ?, ?) ON CONFLICT(user_id, device_hash) "
                   "DO UPDATE SET last_seen_at = excluded.last_seen_at",
                   auth.id, HmacSha256(deviceSecret, body["hardwareId"].get<std::string>()),
                   now, now);
        Success(response, {{"status", "recorded"}}, 201);
        return;
    }

    if (path == "/api/v1/admin/roles" || path.rfind("/api/v1/admin/roles/", 0) == 0)
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (method == "GET" && path == "/api/v1/admin/roles")
        {
            if (!RequirePermission(db, auth, response, "roles.view"))
                return;
            Success(response, Roles::List(db));
            return;
        }
        if (method == "POST" && path == "/api/v1/admin/roles")
        {
            if (!RequirePermission(db, auth, response, "roles.manage"))
                return;
            const Roles::ApiResult result = Roles::Create(
                db, ReadBody(request), auth.role, Roles::ForRole(db, auth.role));
            if (result.status == 201)
                Audit(db, auth.id, "create_role", "role", 0,
                      result.body.value("name", std::string()));
            Respond(response, result.status, result.body);
            return;
        }
        if (path.rfind("/api/v1/admin/roles/", 0) == 0)
        {
            if (!RequirePermission(db, auth, response, "roles.manage"))
                return;
            const std::string name = path.substr(std::string("/api/v1/admin/roles/").size());
            if (name.empty() || name.find('/') != std::string::npos)
            {
                Error(response, 404, "Role not found");
                return;
            }
            if (method == "PATCH" || method == "PUT")
            {
                const Roles::ApiResult result = Roles::Update(
                    db, name, ReadBody(request), auth.role, Roles::ForRole(db, auth.role));
                if (result.status == 200)
                    Audit(db, auth.id, "update_role", "role", 0,
                          result.body.value("name", name));
                Respond(response, result.status, result.body);
                return;
            }
            if (method == "DELETE")
            {
                const Roles::ApiResult result = Roles::Remove(db, name);
                if (result.status == 200)
                    Audit(db, auth.id, "delete_role", "role", 0, name);
                Respond(response, result.status, result.body);
                return;
            }
            Error(response, 405, "Method not allowed");
            return;
        }
        Error(response, 404, "Not found");
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/users")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "users.view"))
            return;
        const std::string search = request.has_param("search")
            ? request.get_param_value("search") : "";
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 50;
        const Roles::ApiResult result = Roles::ListUsers(db, search, limit);
        Respond(response, result.status, result.body);
        return;
    }

    if (const auto userId = PathId(path, R"(/api/v1/admin/users/([0-9]+)/role)");
        userId && (method == "PATCH" || method == "PUT"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "users.manage"))
            return;
        const Roles::ApiResult result = Roles::AssignRole(
            db, auth.id, auth.role, Roles::ForRole(db, auth.role), *userId, ReadBody(request));
        if (result.status == 200)
            Audit(db, auth.id, "assign_role", "user", *userId,
                  result.body.value("role", std::string()));
        Respond(response, result.status, result.body);
        return;
    }

    if (method == "GET" &&
        (path == "/api/v1/admin/anticheat/devices" ||
         path == "/api/v1/admin/anticheat/events"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "moderation.view"))
            return;
        if (path == "/api/v1/admin/anticheat/devices")
        {
            Json devices = Json::array();
            for (const Json& row : db.Rows(
                     "SELECT d.id, d.user_id, u.username, d.device_hash, d.first_seen_at, d.last_seen_at "
                     "FROM anticheat_device_ids d JOIN users u ON u.id = d.user_id "
                     "ORDER BY d.last_seen_at DESC LIMIT 100"))
                devices.push_back({{"id", row["id"]}, {"userId", row["user_id"]},
                                   {"username", row["username"]}, {"deviceHash", row["device_hash"]},
                                   {"firstSeenAt", row["first_seen_at"]},
                                   {"lastSeenAt", row["last_seen_at"]}});
            Success(response, {{"devices", devices}});
        }
        else
        {
            Json events = Json::array();
            for (const Json& row : db.Rows(
                     "SELECT e.id, e.user_id, u.username, e.event_type, e.details, e.game_id, "
                     "e.status, e.reviewed_by, e.reviewed_at, e.created_at "
                     "FROM anticheat_events e JOIN users u ON u.id = e.user_id "
                     "ORDER BY CASE e.status WHEN 'open' THEN 0 ELSE 1 END, e.id DESC LIMIT 100"))
                events.push_back({{"id", row["id"]}, {"userId", row["user_id"]},
                                  {"username", row["username"]}, {"eventType", row["event_type"]},
                                  {"details", row["details"]}, {"gameId", row["game_id"]},
                                  {"status", row["status"]}, {"reviewedBy", row["reviewed_by"]},
                                  {"reviewedAt", row["reviewed_at"]},
                                  {"createdAt", row["created_at"]}});
            Success(response, {{"events", events}});
        }
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/admin/anticheat/events/([0-9]+)/review)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "moderation.manage"))
            return;
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("status") || !body["status"].is_string() ||
            (body["status"] != "confirmed" && body["status"] != "dismissed"))
        {
            Error(response, 400, "status must be confirmed or dismissed");
            return;
        }
        const std::string status = body["status"].get<std::string>();
        const std::string reviewedAt = Now();
        const int changed = db.Execute(
            "UPDATE anticheat_events SET status = ?, reviewed_by = ?, reviewed_at = ? "
            "WHERE id = ? AND status = 'open'", status, auth.id, reviewedAt, *id);
        if (!changed)
        {
            Error(response, 404, "Open anti-cheat event not found");
            return;
        }
        Audit(db, auth.id, "anticheat_event_" + status, "anticheat_event", *id);
        Success(response, {{"status", status}, {"reviewedAt", reviewedAt}});
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/moderation/actions")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "moderation.view"))
            return;
        Json actions = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT a.id, a.target_user_id, target.username AS target_username, "
                 "a.actor_id, actor.username AS actor_username, a.action, a.reason, "
                 "a.expires_at, a.revoked_at, a.created_at FROM moderation_actions a "
                 "JOIN users target ON target.id = a.target_user_id "
                 "JOIN users actor ON actor.id = a.actor_id ORDER BY a.id DESC LIMIT 100"))
            actions.push_back({{"id", row["id"]}, {"targetUserId", row["target_user_id"]},
                               {"targetUsername", row["target_username"]},
                               {"actorId", row["actor_id"]},
                               {"actorUsername", row["actor_username"]},
                               {"action", row["action"]}, {"reason", row["reason"]},
                               {"expiresAt", row["expires_at"]}, {"revokedAt", row["revoked_at"]},
                               {"createdAt", row["created_at"]}});
        Success(response, {{"actions", actions}});
        return;
    }

    if (method == "POST" && path == "/api/v1/admin/moderation/actions")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "moderation.manage"))
            return;
        const Json body = ReadBody(request);
        const std::set<std::string> types{"warning", "chat_restriction", "game_restriction", "ban"};
        if (!body.is_object() || !body.contains("targetUserId") ||
            !body["targetUserId"].is_number_integer() ||
            body["targetUserId"].get<long long>() <= 0 ||
            !body.contains("action") || !body["action"].is_string() ||
            !types.contains(body["action"].get<std::string>()) ||
            !ValidText(body.value("reason", Json()), 500, false) ||
            (body.contains("durationHours") && !body["durationHours"].is_null() &&
             (!body["durationHours"].is_number_integer() ||
              body["durationHours"].get<int>() < 1 || body["durationHours"].get<int>() > 8760)))
        {
            Error(response, 400, "Invalid moderation action");
            return;
        }
        const auto targetId = body["targetUserId"].get<std::int64_t>();
        const std::string action = body["action"].get<std::string>();
        const std::string reason = body["reason"].get<std::string>();
        if (targetId == auth.id)
        {
            Error(response, 400, "Cannot moderate your own account");
            return;
        }
        if (db.One("SELECT id FROM users WHERE id = ?", targetId).is_null())
        {
            Error(response, 404, "User not found");
            return;
        }
        const std::string createdAt = Now();
        SqlValue expiresAt = nullptr;
        if (body.contains("durationHours") && !body["durationHours"].is_null())
            expiresAt = AfterSeconds(static_cast<long long>(body["durationHours"].get<int>()) * 3600);
        db.Execute("INSERT INTO moderation_actions(target_user_id, actor_id, action, reason, "
                   "expires_at, created_at) VALUES(?, ?, ?, ?, ?, ?)",
                   targetId, auth.id, action, reason, expiresAt, createdAt);
        const auto actionId = db.LastInsertId();
        if (action == "ban")
        {
            db.Execute("DELETE FROM sessions WHERE user_id = ?", targetId);
            db.Execute("UPDATE users SET status = 'offline' WHERE id = ?", targetId);
        }
        Audit(db, auth.id, "moderation_" + action, "user", targetId, reason);
        const Json expiry = std::holds_alternative<std::nullptr_t>(expiresAt)
            ? Json(nullptr) : Json(std::get<std::string>(expiresAt));
        Success(response, {{"id", actionId}, {"targetUserId", targetId},
                           {"action", action}, {"reason", reason},
                           {"expiresAt", expiry}, {"createdAt", createdAt}}, 201);
        return;
    }

    if (const auto id = PathId(path, R"(/api/v1/admin/moderation/actions/([0-9]+)/revoke)");
        id && method == "POST")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "moderation.manage"))
            return;
        const std::string revokedAt = Now();
        if (!db.Execute(
                "UPDATE moderation_actions SET revoked_at = ? WHERE id = ? AND revoked_at IS NULL "
                "AND (expires_at IS NULL OR expires_at > ?)", revokedAt, *id, revokedAt))
        {
            Error(response, 404, "Active moderation action not found");
            return;
        }
        Audit(db, auth.id, "revoke_moderation_action", "moderation_action", *id);
        Success(response, {{"status", "revoked"}, {"revokedAt", revokedAt}});
        return;
    }

    if (method == "POST" && path == "/api/v1/bot/heartbeat")
    {
        if (!RateLimit(db, "bot-heartbeat:" + ClientAddress(request), 60, 3600))
        {
            Error(response, 429, "Too many bot heartbeats");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !ValidBotSessionId(body.value("sessionId", Json())))
        {
            Error(response, 400, "Invalid bot heartbeat");
            return;
        }
        const Json pageValue = body.value("page", Json("/"));
        const Json referrerValue = body.value("referrerOrigin", Json(""));
        const Json landingValue = body.value("landingPath", Json(""));
        if (!ValidBotPagePath(pageValue) || !ValidText(referrerValue, 256, true, true) ||
            !ValidText(landingValue, 512, true, true))
        {
            Error(response, 400, "Invalid bot heartbeat");
            return;
        }
        const std::string referrerOrigin = referrerValue.get<std::string>();
        if (!referrerOrigin.empty() && referrerOrigin.rfind("https://", 0) != 0 &&
            referrerOrigin.rfind("http://", 0) != 0)
        {
            Error(response, 400, "Invalid bot heartbeat");
            return;
        }
        const std::string landingPath = landingValue.get<std::string>();
        const std::string pagePath = pageValue.get<std::string>();
        const AiDetections::ReferralInfo referral =
            AiDetections::ClassifyReferral(referrerOrigin, landingPath);
        const std::string landingPage =
            AiDetections::LandingPageFromPath(landingPath, pagePath);
        const std::string now = Now();
        std::string likelyPlatform;
        const bool hasCampaignTags = landingPath.find('?') != std::string::npos;
        if (!referral.matched() && referrerOrigin.empty() && !hasCampaignTags)
            likelyPlatform = AiDetections::LikelyPlatformForFetch(
                db, landingPage, body["sessionId"].get<std::string>(), now);
        db.Execute("INSERT OR IGNORE INTO bot_heartbeats(session_id, page_path, "
                   "referrer_origin, landing_path, ai_platform, ai_category, "
                   "referral_signal, landing_page, likely_platform, created_at) "
                   "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                   body["sessionId"].get<std::string>(), pagePath,
                   referrerOrigin, landingPath, referral.platform, referral.category,
                   referral.signal, landingPage, likelyPlatform, now);
        Success(response, {{"received", true},
                           {"aiPlatform", referral.platform},
                           {"aiCategory", referral.category},
                           {"referralSignal", referral.signal},
                           {"landingPage", landingPage},
                           {"likelyPlatform", likelyPlatform}});
        return;
    }

    if (method == "POST" && path == "/api/v1/bot/detect")
    {
        if (!RateLimit(db, "bot-detect:" + ClientAddress(request), 120, 3600))
        {
            Error(response, 429, "Too many bot detections");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !ValidBotSessionId(body.value("sessionId", Json())) ||
            !body.contains("phase") || !body["phase"].is_string() ||
            (body["phase"].get<std::string>() != "initial" &&
             body["phase"].get<std::string>() != "behavioral") ||
            !body.contains("flags") || !body["flags"].is_array() ||
            body["flags"].size() > 64)
        {
            Error(response, 400, "Invalid bot detection");
            return;
        }
        const Json pageValue = body.value("page", Json("/"));
        const Json signalsValue = body.value("signals", Json::object());
        if (!ValidBotPagePath(pageValue) || !signalsValue.is_object() ||
            signalsValue.dump().size() > 8192)
        {
            Error(response, 400, "Invalid bot detection");
            return;
        }
        std::vector<std::string> flags;
        for (const Json& flag : body["flags"])
        {
            if (!flag.is_string() || !IsKnownBotFlag(flag.get<std::string>()))
            {
                Error(response, 400, "Invalid bot detection");
                return;
            }
            flags.push_back(flag.get<std::string>());
        }
        const Json referrerCandidate = body.contains("referrerOrigin")
            ? body["referrerOrigin"]
            : (signalsValue.contains("referrerOrigin") ? signalsValue["referrerOrigin"] : Json(""));
        const Json landingCandidate = body.contains("landingPath")
            ? body["landingPath"]
            : (signalsValue.contains("landingPath") ? signalsValue["landingPath"] : Json(""));
        if (!ValidText(referrerCandidate, 256, true, true) ||
            !ValidText(landingCandidate, 512, true, true))
        {
            Error(response, 400, "Invalid bot detection");
            return;
        }
        const std::string referrerOrigin = referrerCandidate.get<std::string>();
        const std::string landingPath = landingCandidate.get<std::string>();
        if (!referrerOrigin.empty() && referrerOrigin.rfind("https://", 0) != 0 &&
            referrerOrigin.rfind("http://", 0) != 0)
        {
            Error(response, 400, "Invalid bot detection");
            return;
        }
        const int flagsScore = BotDetectionScore(flags);
        const int formScore = AiDetections::FormAnalysisScore(signalsValue);
        const int score = std::min(100, flagsScore + formScore);
        const AiDetections::AutomationResult automation =
            AiDetections::ClassifyClientAutomation(flags, signalsValue, flagsScore, formScore);
        const std::string agent = AiDetections::DetectAgent(signalsValue);
        const std::string userAgent = signalsValue.contains("userAgent") &&
                signalsValue["userAgent"].is_string()
            ? signalsValue["userAgent"].get<std::string>() : std::string();
        const AiDetections::ScraperClassification scraper =
            AiDetections::ClassifyScraper(userAgent, !referrerOrigin.empty());
        const AiDetections::ReferralInfo referral =
            AiDetections::ClassifyReferral(referrerOrigin, landingPath);
        const std::string threatLevel = AiDetections::ThreatLevel(score);
        const std::string now = Now();
        db.Execute("INSERT INTO bot_detections(session_id, page_path, phase, score, flags, "
                   "signals, created_at, updated_at, source, agent, automation, "
                   "automation_reason, flags_score, form_score, ai_scraper_name, "
                   "ai_scraper_operator, ai_scraper_category, ai_scraper_score, "
                   "ai_scraper_confidence, is_llm_referral, llm_platform, llm_category, "
                   "llm_referral_signal, referrer_origin, landing_path, threat_level) "
                   "VALUES(?, ?, ?, ?, ?, ?, ?, ?, 'bot_scanner', ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
                   "ON CONFLICT(session_id, page_path) DO UPDATE SET phase = excluded.phase, "
                   "score = excluded.score, flags = excluded.flags, signals = excluded.signals, "
                   "agent = excluded.agent, automation = excluded.automation, "
                   "automation_reason = excluded.automation_reason, "
                   "flags_score = excluded.flags_score, form_score = excluded.form_score, "
                   "ai_scraper_name = excluded.ai_scraper_name, "
                   "ai_scraper_operator = excluded.ai_scraper_operator, "
                   "ai_scraper_category = excluded.ai_scraper_category, "
                   "ai_scraper_score = excluded.ai_scraper_score, "
                   "ai_scraper_confidence = excluded.ai_scraper_confidence, "
                   "is_llm_referral = excluded.is_llm_referral, "
                   "llm_platform = excluded.llm_platform, "
                   "llm_category = excluded.llm_category, "
                   "llm_referral_signal = excluded.llm_referral_signal, "
                   "referrer_origin = excluded.referrer_origin, "
                   "landing_path = excluded.landing_path, "
                   "threat_level = excluded.threat_level, "
                   "updated_at = excluded.updated_at",
                   body["sessionId"].get<std::string>(), pageValue.get<std::string>(),
                   body["phase"].get<std::string>(), score, Json(flags).dump(),
                   signalsValue.dump(), now, now, agent, automation.value,
                   automation.reason, flagsScore, formScore, scraper.name,
                   scraper.operatorName, scraper.category, scraper.score,
                   scraper.confidence, referral.matched() ? 1 : 0, referral.platform,
                   referral.category, referral.signal, referrerOrigin, landingPath,
                   threatLevel);
        Success(response, {{"received", true}, {"score", score},
                           {"flags_score", flagsScore},
                           {"form_analysis_score", formScore},
                           {"threat_level", threatLevel},
                           {"automation", automation.value},
                           {"agent", agent},
                           {"ai_scraper_score", scraper.score},
                           {"ai_scraper_name", scraper.name},
                           {"ai_platform", referral.platform}});
        return;
    }

    if (method == "POST" && path == "/api/v1/edge/clearance")
    {
        if (!RateLimit(db, "edge-clearance:" + ClientAddress(request), 60, 3600))
        {
            Error(response, 429, "Too many clearance requests");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !ValidBotSessionId(body.value("sessionId", Json())) ||
            !body.contains("flags") || !body["flags"].is_array() || body["flags"].size() > 64)
        {
            Error(response, 400, "Invalid clearance request");
            return;
        }
        std::vector<std::string> flags;
        for (const Json& flag : body["flags"])
        {
            if (!flag.is_string() || !IsKnownBotFlag(flag.get<std::string>()))
            {
                Error(response, 400, "Invalid clearance request");
                return;
            }
            flags.push_back(flag.get<std::string>());
        }
        const std::string userAgent = request.get_header_value("User-Agent");
        const std::string fetchSite = TrimLowerText(request.get_header_value("Sec-Fetch-Site"));
        const std::string fetchMode = TrimLowerText(request.get_header_value("Sec-Fetch-Mode"));
        if (BotDetectionScore(flags) >= 20 || !EdgeSensor::BrowserLikeUserAgent(userAgent) ||
            fetchSite != "same-origin" ||
            (fetchMode != "cors" && fetchMode != "same-origin"))
        {
            Error(response, 403, "Browser verification failed");
            return;
        }
        const std::string token = RandomHex(32);
        const std::string now = Now();
        const std::string expiresAt = AfterSeconds(86400);
        db.Execute("DELETE FROM edge_clearances WHERE expires_at <= ?", now);
        db.Execute("INSERT INTO edge_clearances(token_hash, session_id, user_agent_hash, "
                   "expires_at, created_at) VALUES(?, ?, ?, ?, ?)",
                   Sha256(token), body["sessionId"].get<std::string>(),
                   Sha256(userAgent), expiresAt, now);
        std::string cookie = std::string(EdgeSensor::ClearanceCookieName) + "=" + token +
                             "; Path=/; Max-Age=86400; HttpOnly; SameSite=Lax";
        std::string proto = request.get_header_value("X-Forwarded-Proto");
        std::transform(proto.begin(), proto.end(), proto.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (publicBaseUrl.rfind("https://", 0) == 0 || proto.rfind("https", 0) == 0)
            cookie += "; Secure";
        response.set_header("Set-Cookie", cookie);
        Success(response, {{"cleared", true}, {"expiresAt", expiresAt}});
        return;
    }

    if (method == "POST" && path == "/api/v1/crash-reports")
    {
        if (!RateLimit(db, "crash:" + ClientAddress(request), 10, 3600))
        {
            Error(response, 429, "Too many crash reports");
            return;
        }
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("log") ||
            !ValidText(body["log"], 32768, false))
        {
            Error(response, 400, "Invalid crash report");
            return;
        }
        const Json versionValue = body.value("clientVersion", Json(""));
        const Json sourceValue = body.value("source", Json(""));
        if (!ValidText(versionValue, 64) || !ValidText(sourceValue, 32))
        {
            Error(response, 400, "Invalid crash report");
            return;
        }
        const std::string clientVersion = versionValue.get<std::string>();
        const std::string source =
            sourceValue.get<std::string>() == "crash" ? "crash" : "error";
        const std::string log = body["log"].get<std::string>();
        const auto auth = Authenticate(db, request);
        if (auth)
            db.Execute("INSERT INTO crash_reports(user_id, client_version, source, log_text, "
                       "created_at) VALUES(?, ?, ?, ?, ?)",
                       auth->id, clientVersion, source, log, Now());
        else
            db.Execute("INSERT INTO crash_reports(user_id, client_version, source, log_text, "
                       "created_at) VALUES(NULL, ?, ?, ?, ?)",
                       clientVersion, source, log, Now());
        Success(response, {{"id", db.LastInsertId()}, {"received", true}}, 201);
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/crash-reports")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "crash_reports.view"))
            return;
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 50;
        Json reports = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT c.id, c.user_id, c.client_version, c.source, c.log_text, c.created_at, "
                 "u.username, u.display_name FROM crash_reports c "
                 "LEFT JOIN users u ON u.id = c.user_id ORDER BY c.id DESC LIMIT ?", limit))
            reports.push_back({{"id", row["id"]},
                               {"userId", row["user_id"]},
                               {"username", row["username"]},
                               {"displayName", row["display_name"]},
                               {"clientVersion", row["client_version"]},
                               {"source", row["source"]},
                               {"log", row["log_text"]},
                               {"createdAt", row["created_at"]}});
        Success(response, {{"reports", reports}});
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/bot/detections")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "bot.view"))
            return;
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 50;
        Json detections = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, session_id, page_path, phase, score, flags, signals, source, "
                 "agent, automation, automation_reason, flags_score, form_score, "
                 "ai_scraper_name, ai_scraper_operator, ai_scraper_category, "
                 "ai_scraper_score, ai_scraper_confidence, is_llm_referral, llm_platform, "
                 "llm_category, llm_referral_signal, referrer_origin, landing_path, "
                 "threat_level, created_at, updated_at FROM bot_detections "
                 "ORDER BY updated_at DESC, id DESC LIMIT ?", limit))
        {
            Json flags = Json::parse(row.value("flags", std::string("[]")), nullptr, false);
            Json signals = Json::parse(row.value("signals", std::string("{}")), nullptr, false);
            detections.push_back(AiDetections::ClientDetectionJson(
                row, flags.is_array() ? flags : Json::array(),
                signals.is_object() ? signals : Json::object()));
        }
        Success(response, {{"detections", detections}});
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/bot/heartbeats")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "bot.view"))
            return;
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 50;
        Json heartbeats = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, session_id, page_path, referrer_origin, landing_path, "
                 "ai_platform, ai_category, referral_signal, landing_page, likely_platform, "
                 "created_at FROM bot_heartbeats ORDER BY id DESC LIMIT ?", limit))
        {
            const std::string platform = row.value("ai_platform", std::string());
            std::string category = row.value("ai_category", std::string());
            if (category.empty())
                category = AiDetections::CategoryForPlatform(platform);
            std::string landingPage = row.value("landing_page", std::string());
            if (landingPage.empty())
                landingPage = AiDetections::LandingPageFromPath(
                    row.value("landing_path", std::string()),
                    row.value("page_path", std::string()));
            heartbeats.push_back({
                {"id", row["id"]},
                {"sessionId", row["session_id"]},
                {"page", row["page_path"]},
                {"referrerOrigin", row["referrer_origin"]},
                {"landingPath", row["landing_path"]},
                {"landingPage", landingPage},
                {"aiPlatform", platform},
                {"aiCategory", category},
                {"referralSignal", row["referral_signal"]},
                {"likelyPlatform", row["likely_platform"]},
                {"createdAt", row["created_at"]},
            });
        }
        Success(response, {{"heartbeats", heartbeats}});
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/bot/summary")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "bot.view"))
            return;
        const Json last = db.One("SELECT MAX(created_at) AS last_seen FROM bot_heartbeats");
        const std::string lastSeen = last.is_object() && last.contains("last_seen") &&
                last["last_seen"].is_string()
            ? last["last_seen"].get<std::string>() : std::string();
        const auto countSince = [&](const std::string& sql, const std::string& since)
        {
            const Json row = db.One(sql, since);
            return row.is_object() ? row.value("count", 0LL) : 0LL;
        };
        const std::string dayAgo = AfterSeconds(-86400);
        const std::string weekAgo = AfterSeconds(-604800);
        const long long heartbeats24h = countSince(
            "SELECT COUNT(*) AS count FROM bot_heartbeats WHERE created_at >= ?", dayAgo);
        const long long heartbeats7d = countSince(
            "SELECT COUNT(*) AS count FROM bot_heartbeats WHERE created_at >= ?", weekAgo);
        const long long detections24h = countSince(
            "SELECT COUNT(*) AS count FROM bot_detections WHERE updated_at >= ?", dayAgo);
        const long long detections7d = countSince(
            "SELECT COUNT(*) AS count FROM bot_detections WHERE updated_at >= ?", weekAgo);
        const Json totalRow = db.One("SELECT COUNT(*) AS count FROM bot_detections");
        const long long detectionsTotal = totalRow.is_object()
            ? totalRow.value("count", 0LL) : 0LL;
        Json aiPlatforms = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT ai_platform AS platform, COUNT(*) AS sessions FROM bot_heartbeats "
                 "WHERE ai_platform != '' GROUP BY ai_platform "
                 "ORDER BY sessions DESC, ai_platform"))
            aiPlatforms.push_back({{"platform", row["platform"]},
                                   {"category", AiDetections::CategoryForPlatform(
                                       row.value("platform", std::string()))},
                                   {"sessions", row["sessions"]}});
        Success(response, {{"lastHeartbeatAt", lastSeen},
                           {"heartbeats24h", heartbeats24h},
                           {"heartbeats7d", heartbeats7d},
                           {"detections24h", detections24h},
                           {"detections7d", detections7d},
                           {"detectionsTotal", detectionsTotal},
                           {"aiPlatforms", aiPlatforms}});
        return;
    }

    if (path.rfind("/api/v1/admin/ai/", 0) == 0)
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "ai.view"))
            return;
        if (method != "GET")
        {
            Error(response, 405, "Method not allowed");
            return;
        }
        const std::string period = request.has_param("period")
            ? request.get_param_value("period") : std::string();
        AiDetections::ApiResult result{404, {{"error", "Not found"}}};
        if (path == "/api/v1/admin/ai/summary")
            result = AiDetections::Summary(db, period);
        else if (path == "/api/v1/admin/ai/scrapers")
            result = AiDetections::Scrapers(db, period);
        else if (path == "/api/v1/admin/ai/referrals")
            result = AiDetections::Referrals(db, period);
        else if (path == "/api/v1/admin/ai/traffic")
            result = AiDetections::Traffic(db, period);
        else if (path == "/api/v1/admin/ai/detections")
        {
            const int limit = request.has_param("limit")
                ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 200)
                : 50;
            const std::string source = request.has_param("source")
                ? request.get_param_value("source") : std::string();
            const std::string automation = request.has_param("automation")
                ? request.get_param_value("automation") : std::string();
            const std::string aiScraperName = request.has_param("ai_scraper_name")
                ? request.get_param_value("ai_scraper_name") : std::string();
            const std::string agentImpersonation = request.has_param("agent_impersonation")
                ? request.get_param_value("agent_impersonation") : std::string();
            const std::string agent = request.has_param("agent")
                ? request.get_param_value("agent") : std::string();
            result = AiDetections::Detections(db, source, automation, aiScraperName,
                                              agentImpersonation, agent, limit);
        }
        if (result.status != 200)
        {
            Error(response, result.status,
                  result.body.value("error", std::string("Request failed")));
            return;
        }
        Success(response, result.body);
        return;
    }

    if (path == "/api/v1/admin/captcha" || path.rfind("/api/v1/admin/captcha/", 0) == 0)
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response,
                               method == "GET" ? "captcha.view" : "captcha.manage"))
            return;
        if (method == "GET" && path == "/api/v1/admin/captcha")
        {
            RespondApi(response, Captcha::GetSettings(db));
            return;
        }
        if ((method == "PUT" || method == "PATCH" || method == "POST") &&
            path == "/api/v1/admin/captcha")
        {
            const Captcha::ApiResult result = Captcha::UpdateSettings(db, ReadBody(request));
            if (result.status == 200)
                Audit(db, auth.id, "update_captcha_settings", "captcha_settings", 1, "");
            RespondApi(response, result);
            return;
        }
        if (method == "POST" && path == "/api/v1/admin/captcha/rotate-secret")
        {
            const Captcha::ApiResult result = Captcha::RotateVerifySecret(db);
            if (result.status == 200)
                Audit(db, auth.id, "rotate_captcha_secret", "captcha_settings", 1, "");
            RespondApi(response, result);
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/captcha/verdicts")
        {
            const int limit = request.has_param("limit")
                ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 200) : 50;
            RespondApi(response, Captcha::ListVerdicts(db, limit));
            return;
        }
        Error(response, 404, "Not found");
        return;
    }

    if (path.rfind("/api/v1/admin/response-actions", 0) == 0 ||
        path.rfind("/api/v1/admin/enforcement", 0) == 0 ||
        path.rfind("/api/v1/admin/waf-blocks", 0) == 0 ||
        path == "/api/v1/admin/actors" ||
        path.rfind("/api/v1/admin/actors/", 0) == 0)
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const bool actorPath = path == "/api/v1/admin/actors" ||
                               path.rfind("/api/v1/admin/actors/", 0) == 0;
        const std::string required =
            actorPath ? (method == "GET" ? "actors.view" : "enforcement.manage")
                      : (method == "GET" ? "enforcement.view" : "enforcement.manage");
        if (!RequirePermission(db, auth, response, required))
            return;
        const auto send = [&](const ResponseActions::ApiResult& result)
        {
            Respond(response, result.status, result.body);
        };
        if (method == "GET" && path == "/api/v1/admin/enforcement")
        {
            send(ResponseActions::Overview(db));
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/enforcement/mode")
        {
            send(ResponseActions::GetMode(db));
            return;
        }
        if ((method == "PUT" || method == "POST" || method == "PATCH") &&
            path == "/api/v1/admin/enforcement/mode")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::SetMode(db, ReadBody(request), auth.id);
            if (result.status == 200)
                Audit(db, auth.id, "update_enforcement_mode", "enforcement_state", 1,
                      result.body.value("mode", std::string()));
            send(result);
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/enforcement/setup")
        {
            send(ResponseActions::Setup(db));
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/enforcement/policy")
        {
            send(ResponseActions::Policy(db));
            return;
        }
        if ((method == "PUT" || method == "POST") &&
            path == "/api/v1/admin/enforcement/policy/allowlist")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::SetAllowlist(db, ReadBody(request), auth.id);
            if (result.status == 200)
                Audit(db, auth.id, "update_enforcement_allowlist", "edge_config", 1, "");
            send(result);
            return;
        }
        if (method == "POST" && path == "/api/v1/admin/enforcement/routes")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::CreateRoute(db, ReadBody(request), auth.id);
            if (result.status == 201)
                Audit(db, auth.id, "create_enforcement_route", "enforcement_route",
                      result.body.value("id", 0LL),
                      result.body.value("pattern", std::string()));
            send(result);
            return;
        }
        if (const auto routeId = PathId(path, R"(/api/v1/admin/enforcement/routes/([0-9]+))");
            routeId && (method == "PUT" || method == "PATCH" || method == "DELETE"))
        {
            ResponseActions::ApiResult result;
            if (method == "DELETE")
                result = ResponseActions::DeleteRoute(db, *routeId, auth.id);
            else
                result = ResponseActions::UpdateRoute(db, *routeId, ReadBody(request), auth.id);
            if (result.status == 200 || result.status == 201)
                Audit(db, auth.id, method == "DELETE" ? "delete_enforcement_route"
                                                       : "update_enforcement_route",
                      "enforcement_route", *routeId, "");
            send(result);
            return;
        }
        if (method == "POST" && path == "/api/v1/admin/enforcement/machine-tokens")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::CreateMachineToken(db, ReadBody(request), auth.id);
            if (result.status == 201)
                Audit(db, auth.id, "create_machine_token", "machine_token",
                      result.body.value("id", 0LL),
                      result.body.value("prefix", std::string()));
            send(result);
            return;
        }
        if (const auto tokenId = PathId(path, R"(/api/v1/admin/enforcement/machine-tokens/([0-9]+))");
            tokenId && method == "DELETE")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::RevokeMachineToken(db, *tokenId, auth.id);
            if (result.status == 200)
                Audit(db, auth.id, "revoke_machine_token", "machine_token", *tokenId, "");
            send(result);
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/enforcement/history")
        {
            const std::string kind = request.has_param("kind")
                ? request.get_param_value("kind") : std::string();
            const std::string period = request.has_param("period")
                ? request.get_param_value("period") : std::string();
            const int limit = request.has_param("limit")
                ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 200)
                : 100;
            send(ResponseActions::History(db, kind, period, limit));
            return;
        }
        if (const auto auditId = PathId(path, R"(/api/v1/admin/enforcement/history/([0-9]+)/restore)");
            auditId && method == "POST")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::Restore(db, *auditId, auth.id);
            if (result.status == 200)
                Audit(db, auth.id, "restore_enforcement_policy", "enforcement_audit",
                      *auditId, "");
            send(result);
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/response-actions")
        {
            send(ResponseActions::ListActions(db));
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/response-actions/runs")
        {
            const std::string outcome = request.has_param("outcome")
                ? request.get_param_value("outcome") : std::string();
            const std::string trigger = request.has_param("trigger")
                ? request.get_param_value("trigger") : std::string();
            const int limit = request.has_param("limit")
                ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 200)
                : 50;
            send(ResponseActions::ListRuns(db, outcome, trigger, limit));
            return;
        }
        if (method == "POST" && path == "/api/v1/admin/response-actions")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::CreateAction(db, ReadBody(request), auth.id);
            if (result.status == 201)
                Audit(db, auth.id, "create_response_action", "response_action",
                      result.body.value("id", 0LL),
                      result.body.value("name", std::string()));
            send(result);
            return;
        }
        if (const auto actionId = PathId(path, R"(/api/v1/admin/response-actions/([0-9]+))");
            actionId)
        {
            ResponseActions::ApiResult result;
            if (method == "GET")
                result = ResponseActions::GetAction(db, *actionId);
            else if (method == "PUT" || method == "PATCH")
                result = ResponseActions::UpdateAction(db, *actionId, ReadBody(request), auth.id);
            else if (method == "DELETE")
                result = ResponseActions::DeleteAction(db, *actionId, auth.id);
            else
            {
                Error(response, 405, "Method not allowed");
                return;
            }
            if (result.status == 200 || result.status == 201)
                Audit(db, auth.id,
                      method == "DELETE" ? "delete_response_action"
                      : method == "GET" ? "read_response_action" : "update_response_action",
                      "response_action", *actionId, "");
            send(result);
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/waf-blocks")
        {
            send(ResponseActions::ListBlocks(db));
            return;
        }
        if (method == "POST" && path == "/api/v1/admin/waf-blocks")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::BlockAddress(db, ReadBody(request), auth.id);
            if (result.status == 201)
                Audit(db, auth.id, "block_waf_address", "waf_ip_block",
                      result.body.value("id", 0LL),
                      result.body.value("address", std::string()));
            send(result);
            return;
        }
        if (const auto blockId = PathId(path, R"(/api/v1/admin/waf-blocks/([0-9]+))");
            blockId && method == "DELETE")
        {
            const ResponseActions::ApiResult result =
                ResponseActions::DeleteBlock(db, *blockId, auth.id);
            if (result.status == 200)
                Audit(db, auth.id, "delete_waf_block", "waf_ip_block", *blockId, "");
            send(result);
            return;
        }
        if (method == "GET" && path == "/api/v1/admin/actors")
        {
            const std::string slice = request.has_param("slice")
                ? request.get_param_value("slice") : std::string();
            const int limit = request.has_param("limit")
                ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 200)
                : 100;
            send(ResponseActions::ListActors(db, slice, limit));
            return;
        }
        if (method == "GET" && path.rfind("/api/v1/admin/actors/", 0) == 0)
        {
            const std::string actorId =
                path.substr(std::string("/api/v1/admin/actors/").size());
            if (actorId.empty() || actorId.find('/') != std::string::npos)
            {
                Error(response, 404, "Actor not found");
                return;
            }
            send(ResponseActions::GetActor(db, actorId));
            return;
        }
        Error(response, 404, "Not found");
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/edge/config")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "edge.view"))
            return;
        Success(response, EdgeSensor::ConfigJson(EdgeSensor::LoadConfig(db)));
        return;
    }

    if (method == "PUT" && path == "/api/v1/admin/edge/config")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "edge.manage"))
            return;
        const Json body = ReadBody(request);
        EdgeSensor::Config updated;
        std::string error;
        if (!EdgeSensor::ApplyConfigUpdate(db, body, updated, error))
        {
            Error(response, 400, error.empty() ? "Invalid edge sensor config" : error);
            return;
        }
        Audit(db, auth.id, "update_edge_sensor_config", "edge_config", 1);
        Success(response, EdgeSensor::ConfigJson(updated));
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/edge/requests")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "edge.view"))
            return;
        const int limit = request.has_param("limit")
            ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 100) : 50;
        Json requests = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, ip_hash, method, page_path, user_agent, agent, flags, score, "
                 "verdict, proof_method, delegated, rdns_host, action, mode, handshake_class, "
                 "created_at, updated_at, ai_scraper_name, ai_scraper_operator, "
                 "ai_scraper_category, ai_scraper_score, ai_scraper_confidence, "
                 "referrer_origin, landing_path, llm_platform, llm_category, "
                 "llm_referral_signal FROM edge_requests ORDER BY id DESC LIMIT ?", limit))
        {
            Json flags = Json::parse(row.value("flags", std::string("[]")), nullptr, false);
            requests.push_back({
                {"id", row["id"]},
                {"ipHash", row["ip_hash"]},
                {"method", row["method"]},
                {"path", row["page_path"]},
                {"userAgent", row["user_agent"]},
                {"agent", row["agent"]},
                {"flags", flags.is_array() ? flags : Json::array()},
                {"score", row["score"]},
                {"verdict", row["verdict"]},
                {"proofMethod", row["proof_method"]},
                {"delegated", row.value("delegated", 0LL) != 0},
                {"rdnsHost", row["rdns_host"]},
                {"action", row["action"]},
                {"mode", row["mode"]},
                {"handshakeClass", row["handshake_class"]},
                {"aiScraperName", row["ai_scraper_name"]},
                {"aiScraperOperator", row["ai_scraper_operator"]},
                {"aiScraperCategory", row["ai_scraper_category"]},
                {"aiScraperScore", row["ai_scraper_score"]},
                {"aiScraperConfidence", row["ai_scraper_confidence"]},
                {"referrerOrigin", row["referrer_origin"]},
                {"landingPath", row["landing_path"]},
                {"llmPlatform", row["llm_platform"]},
                {"llmCategory", row["llm_category"]},
                {"llmReferralSignal", row["llm_referral_signal"]},
                {"createdAt", row["created_at"]},
                {"updatedAt", row["updated_at"]},
            });
        }
        Success(response, {{"requests", requests}});
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/edge/summary")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "edge.view"))
            return;
        const EdgeSensor::Config config = EdgeSensor::LoadConfig(db);
        const Json last = db.One("SELECT MAX(created_at) AS last_seen FROM edge_requests");
        const std::string lastSeen = last.is_object() && last.contains("last_seen") &&
                last["last_seen"].is_string()
            ? last["last_seen"].get<std::string>() : std::string();
        const auto countSince = [&](const std::string& sql, const std::string& since)
        {
            const Json row = db.One(sql, since);
            return row.is_object() ? row.value("count", 0LL) : 0LL;
        };
        const std::string dayAgo = AfterSeconds(-86400);
        const std::string weekAgo = AfterSeconds(-604800);
        const long long requests24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests WHERE created_at >= ?", dayAgo);
        const long long requests7d = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests WHERE created_at >= ?", weekAgo);
        const Json totalRow = db.One("SELECT COUNT(*) AS count FROM edge_requests");
        const long long requestsTotal = totalRow.is_object()
            ? totalRow.value("count", 0LL) : 0LL;
        const long long impersonations24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests "
            "WHERE verdict = 'agent_impersonation' AND created_at >= ?", dayAgo);
        const long long verifiedCrawlers24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests "
            "WHERE verdict = 'verified_crawler' AND created_at >= ?", dayAgo);
        const long long scriptedClients24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests "
            "WHERE flags LIKE '%\"scripted_http_client\"%' AND created_at >= ?", dayAgo);
        const long long blocked24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests "
            "WHERE action = 'blocked' AND created_at >= ?", dayAgo);
        const long long wouldBlock24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests "
            "WHERE action = 'would_block' AND created_at >= ?", dayAgo);
        const long long activeClearances = countSince(
            "SELECT COUNT(*) AS count FROM edge_clearances WHERE expires_at > ?", Now());
        const long long aiScrapers24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests "
            "WHERE ai_scraper_name != '' AND created_at >= ?", dayAgo);
        const long long aiCrawls24h = countSince(
            "SELECT COUNT(*) AS count FROM edge_requests WHERE created_at >= ? "
            "AND ai_scraper_category IN ('training_crawler', 'ai_search_crawler', "
            "'commercial_scraper')", dayAgo);
        Json agents = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT agent, COUNT(*) AS requests FROM edge_requests "
                 "WHERE agent != '' AND created_at >= ? GROUP BY agent "
                 "ORDER BY requests DESC, agent LIMIT 10", weekAgo))
            agents.push_back({{"agent", row["agent"]}, {"requests", row["requests"]}});
        Success(response, {{"enabled", config.enabled},
                           {"mode", config.mode},
                           {"sampleRate", config.sampleRate},
                           {"lastRequestAt", lastSeen},
                           {"requests24h", requests24h},
                           {"requests7d", requests7d},
                           {"requestsTotal", requestsTotal},
                           {"impersonations24h", impersonations24h},
                           {"verifiedCrawlers24h", verifiedCrawlers24h},
                           {"scriptedClients24h", scriptedClients24h},
                           {"blocked24h", blocked24h},
                           {"wouldBlock24h", wouldBlock24h},
                           {"activeClearances", activeClearances},
                           {"aiScrapers24h", aiScrapers24h},
                           {"aiCrawls24h", aiCrawls24h},
                           {"agents", agents}});
        return;
    }

    if (method == "GET" &&
        (path == "/api/v1/admin/verified-agents/overview" ||
         path == "/api/v1/admin/verified-agents/agents" ||
         path == "/api/v1/admin/verified-agents/handshakes" ||
         path == "/api/v1/admin/verified-agents/detections"))
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "verified_agents.view"))
            return;
        const std::string period = request.has_param("period")
            ? request.get_param_value("period") : std::string("24h");
        std::string error;
        Json report;
        if (path == "/api/v1/admin/verified-agents/overview")
            report = AgentIdentity::OverviewReport(db, period, error);
        else if (path == "/api/v1/admin/verified-agents/agents")
            report = AgentIdentity::AgentsReport(db, period, error);
        else if (path == "/api/v1/admin/verified-agents/handshakes")
            report = AgentIdentity::HandshakesReport(db, period, !telemetrySecret.empty(),
                                                     error);
        else
        {
            const std::string agent = request.has_param("agent")
                ? request.get_param_value("agent") : std::string();
            const std::string verdict = request.has_param("verdict")
                ? request.get_param_value("verdict") : std::string();
            const int limit = request.has_param("limit")
                ? std::clamp(std::atoi(request.get_param_value("limit").c_str()), 1, 200) : 50;
            report = AgentIdentity::DetectionsReport(db, period, agent, verdict, limit,
                                                     error);
        }
        if (!error.empty())
        {
            Error(response, 400, error);
            return;
        }
        Success(response, report);
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/verified-agents/keys")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "verified_agents.view"))
            return;
        Success(response, AgentIdentity::ListKeys(db));
        return;
    }

    if (method == "POST" && path == "/api/v1/admin/verified-agents/keys")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "verified_agents.manage"))
            return;
        const Json body = ReadBody(request);
        Json result;
        std::string error;
        if (!AgentIdentity::ImportKey(db, body, result, error))
        {
            Error(response, 400, error.empty() ? "Invalid trusted key" : error);
            return;
        }
        Audit(db, auth.id, "import_verified_agent_key", "agent_keys", 0,
              result.value("provider", std::string()) + ":" +
                  result.value("agent", std::string()));
        Success(response, result, 201);
        return;
    }

    if (method == "POST" && path == "/api/v1/decoy-deliveries")
    {
        const Decoys::ApiResult result = Decoys::IngestDeliveries(db, request);
        Respond(response, result.status, result.body);
        return;
    }
    if (method == "POST" && path == "/api/v1/detect")
    {
        const Decoys::ApiResult result = Decoys::KeySubmitDetection(db, request);
        Respond(response, result.status, result.body);
        return;
    }
    if (method == "GET" && path == "/api/v1/detections")
    {
        const Decoys::ApiResult result =
            Decoys::KeyListDetections(db, request, false, decoyRuntime);
        Respond(response, result.status, result.body);
        return;
    }
    if ((method == "GET" || method == "POST") && path == "/api/v1/auth/validate-key")
    {
        const Decoys::ApiResult result = Decoys::KeyValidate(db, request);
        Respond(response, result.status, result.body);
        return;
    }
    if ((method == "GET" || method == "POST") && path == "/api/automation/v1/connection")
    {
        const Decoys::ApiResult result = Decoys::KeyConnection(db, request, decoyRuntime);
        Respond(response, result.status, result.body);
        return;
    }
    if (method == "GET" && path == "/api/automation/v1/detections")
    {
        const Decoys::ApiResult result =
            Decoys::KeyListDetections(db, request, true, decoyRuntime);
        Respond(response, result.status, result.body);
        return;
    }
    if (path == "/api/v1/domains" || path.rfind("/api/v1/domains/", 0) == 0)
    {
        Decoys::ApiResult result;
        bool handled = true;
        if (path == "/api/v1/domains" && method == "GET")
            result = Decoys::KeyListDomains(db, request, decoyRuntime);
        else if (path == "/api/v1/domains" && method == "POST")
            result = Decoys::KeyCreateDomain(db, request, decoyRuntime);
        else if (path.rfind("/api/v1/domains/", 0) == 0)
        {
            const std::string rest = path.substr(std::string("/api/v1/domains/").size());
            const size_t slash = rest.find('/');
            std::int64_t domainId = 0;
            if (slash != std::string::npos && rest.substr(slash) == "/verify" &&
                method == "POST" && Decoys::ParseId(rest.substr(0, slash), domainId))
                result = Decoys::KeyVerifyDomain(db, request, domainId, decoyRuntime);
            else if (slash == std::string::npos && method == "DELETE" &&
                     Decoys::ParseId(rest, domainId))
                result = Decoys::KeyDeleteDomain(db, request, domainId);
            else
                handled = false;
        }
        else
            handled = false;
        if (handled)
        {
            Respond(response, result.status, result.body);
            return;
        }
        Error(response, 404, "Not found");
        return;
    }

    if (path.rfind("/api/v1/admin/decoy", 0) == 0 ||
        path == "/api/v1/admin/endpoint-metrics" ||
        path.rfind("/api/v1/admin/properties", 0) == 0 ||
        path.rfind("/api/v1/admin/api-keys", 0) == 0)
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        const bool settingsPath =
            path.rfind("/api/v1/admin/properties", 0) == 0 ||
            path.rfind("/api/v1/admin/api-keys", 0) == 0;
        const std::string required =
            settingsPath ? (method == "GET" ? "settings.view" : "settings.manage")
                         : (method == "GET" ? "decoys.view" : "decoys.manage");
        if (!RequirePermission(db, auth, response, required))
            return;
        const auto send = [&](const Decoys::ApiResult& result)
        {
            Respond(response, result.status, result.body);
        };
        if (path == "/api/v1/admin/decoys" && method == "GET")
        {
            send(Decoys::List(db, request, decoyRuntime));
            return;
        }
        if (path == "/api/v1/admin/decoys" && method == "POST")
        {
            const Decoys::ApiResult result = Decoys::Create(db, ReadBody(request), decoyRuntime);
            if (result.status == 201)
                Audit(db, auth.id, "create_decoy", "decoys", result.body.value("id", 0LL),
                      result.body.value("short_code", std::string()));
            send(result);
            return;
        }
        if (path.rfind("/api/v1/admin/decoys/", 0) == 0)
        {
            const std::string rest =
                path.substr(std::string("/api/v1/admin/decoys/").size());
            const size_t slash = rest.find('/');
            std::int64_t decoyId = 0;
            if (slash == std::string::npos && Decoys::ParseId(rest, decoyId))
            {
                if (method == "GET")
                {
                    send(Decoys::Get(db, decoyId, decoyRuntime));
                    return;
                }
                if (method == "PATCH")
                {
                    const Decoys::ApiResult result =
                        Decoys::Update(db, decoyId, ReadBody(request), decoyRuntime);
                    if (result.status == 200)
                        Audit(db, auth.id, "update_decoy", "decoys", decoyId, "");
                    send(result);
                    return;
                }
                if (method == "DELETE")
                {
                    const Decoys::ApiResult result = Decoys::Delete(db, decoyId);
                    if (result.status == 200)
                        Audit(db, auth.id, "delete_decoy", "decoys", decoyId, "");
                    send(result);
                    return;
                }
            }
            else if (slash != std::string::npos &&
                     rest.substr(slash) == "/detections" && method == "GET" &&
                     Decoys::ParseId(rest.substr(0, slash), decoyId))
            {
                send(Decoys::ListDetections(db, request, true, decoyId));
                return;
            }
        }
        if (path == "/api/v1/admin/endpoint-metrics" && method == "GET")
        {
            send(Decoys::EndpointMetrics(db, request));
            return;
        }
        if (path.rfind("/api/v1/admin/decoy-detections/", 0) == 0 && method == "GET")
        {
            const std::string rest =
                path.substr(std::string("/api/v1/admin/decoy-detections/").size());
            const size_t slash = rest.find('/');
            std::int64_t detectionId = 0;
            if (slash != std::string::npos && rest.substr(slash) == "/context" &&
                Decoys::ParseId(rest.substr(0, slash), detectionId))
            {
                send(Decoys::DetectionContext(db, detectionId));
                return;
            }
        }
        if (path == "/api/v1/admin/decoy-detections" && method == "GET")
        {
            send(Decoys::ListDetections(db, request, false, 0));
            return;
        }
        if (path == "/api/v1/admin/decoy-domains" && method == "GET")
        {
            send(Decoys::ListDomains(db, request, decoyRuntime));
            return;
        }
        if (path == "/api/v1/admin/decoy-domains" && method == "POST")
        {
            const Decoys::ApiResult result =
                Decoys::CreateDomain(db, ReadBody(request), decoyRuntime);
            if (result.status == 201)
                Audit(db, auth.id, "create_decoy_domain", "decoy_domains",
                      result.body.value("id", 0LL), result.body.value("domain", std::string()));
            send(result);
            return;
        }
        if (path.rfind("/api/v1/admin/decoy-domains/", 0) == 0)
        {
            const std::string rest =
                path.substr(std::string("/api/v1/admin/decoy-domains/").size());
            const size_t slash = rest.find('/');
            std::int64_t domainId = 0;
            if (slash != std::string::npos && rest.substr(slash) == "/verify" &&
                method == "POST" && Decoys::ParseId(rest.substr(0, slash), domainId))
            {
                const Decoys::ApiResult result =
                    Decoys::VerifyDomain(db, domainId, ReadBody(request), decoyRuntime);
                if (result.status == 200)
                    Audit(db, auth.id, "verify_decoy_domain", "decoy_domains", domainId, "");
                send(result);
                return;
            }
            if (slash == std::string::npos && method == "DELETE" &&
                Decoys::ParseId(rest, domainId))
            {
                const Decoys::ApiResult result = Decoys::DeleteDomain(db, domainId);
                if (result.status == 200)
                    Audit(db, auth.id, "delete_decoy_domain", "decoy_domains", domainId, "");
                send(result);
                return;
            }
        }
        if (path == "/api/v1/admin/properties" && method == "GET")
        {
            send(Decoys::ListProperties(db, request));
            return;
        }
        if (path == "/api/v1/admin/properties" && method == "POST")
        {
            const Decoys::ApiResult result = Decoys::CreateProperty(db, ReadBody(request));
            if (result.status == 201)
                Audit(db, auth.id, "create_property", "properties",
                      result.body.value("id", 0LL), "");
            send(result);
            return;
        }
        if (path == "/api/v1/admin/api-keys" && method == "GET")
        {
            send(Decoys::ListApiKeys(db, request));
            return;
        }
        if (path == "/api/v1/admin/api-keys" && method == "POST")
        {
            const Decoys::ApiResult result = Decoys::CreateApiKey(db, ReadBody(request));
            if (result.status == 201)
                Audit(db, auth.id, "create_api_key", "api_keys",
                      result.body.value("id", 0LL),
                      result.body.value("scopes", Json::array()).dump());
            send(result);
            return;
        }
        if (path.rfind("/api/v1/admin/api-keys/", 0) == 0 && method == "DELETE")
        {
            std::int64_t keyId = 0;
            if (Decoys::ParseId(path.substr(std::string("/api/v1/admin/api-keys/").size()),
                                keyId))
            {
                const Decoys::ApiResult result = Decoys::RevokeApiKey(db, keyId);
                if (result.status == 200)
                    Audit(db, auth.id, "revoke_api_key", "api_keys", keyId, "");
                send(result);
                return;
            }
        }
        Error(response, 404, "Not found");
        return;
    }

    if (method == "POST" && path == "/api/v1/reports")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RateLimit(db, "report:" + std::to_string(auth.id), 5, 3600))
        {
            Error(response, 429, "Too many reports");
            return;
        }
        const Json body = ReadBody(request);
        const std::set<std::string> targetTypes{"user", "game", "asset", "message"};
        if (!body.is_object() || !body.contains("targetType") ||
            !body["targetType"].is_string() ||
            !targetTypes.contains(body["targetType"].get<std::string>()) ||
            !body.contains("targetId") || !body["targetId"].is_number_integer() ||
            body["targetId"].get<long long>() <= 0 ||
            !ValidText(body.value("reason", Json()), 1000, false))
        {
            Error(response, 400, "Invalid report");
            return;
        }
        const std::string targetType = body["targetType"].get<std::string>();
        const auto targetId = body["targetId"].get<std::int64_t>();
        if (!db.One("SELECT id FROM reports WHERE reporter_id = ? AND target_type = ? AND target_id = ?",
                    auth.id, targetType, targetId).is_null())
        {
            Error(response, 409, "Report already submitted");
            return;
        }
        db.Execute("INSERT INTO reports(reporter_id, target_type, target_id, reason, status, created_at) "
                   "VALUES(?, ?, ?, ?, 'open', ?)", auth.id, targetType, targetId,
                   body["reason"].get<std::string>(), Now());
        Success(response, {{"id", db.LastInsertId()}, {"status", "open"}}, 201);
        return;
    }

    if (method == "GET" && path == "/api/v1/admin/reports")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "reports.view"))
            return;
        Json reports = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, reporter_id, target_type, target_id, reason, status, created_at "
                 "FROM reports ORDER BY id DESC"))
            reports.push_back({{"id", row["id"]}, {"reporterId", row["reporter_id"]},
                               {"targetType", row["target_type"]}, {"targetId", row["target_id"]},
                               {"reason", row["reason"]}, {"status", row["status"]},
                               {"createdAt", row["created_at"]}});
        Success(response, {{"reports", reports}});
        return;
    }

    if (method == "POST" && path == "/api/v1/admin/reports/resolve")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        if (!RequirePermission(db, auth, response, "reports.manage"))
            return;
        const Json body = ReadBody(request);
        if (!body.is_object() || !body.contains("id") || !body["id"].is_number_integer())
        {
            Error(response, 400, "id is required");
            return;
        }
        const auto id = body["id"].get<std::int64_t>();
        if (!db.Execute("UPDATE reports SET status = 'resolved' WHERE id = ?", id))
        {
            Error(response, 404, "Report not found");
            return;
        }
        Audit(db, auth.id, "resolve_report", "report", id);
        Success(response, {{"status", "resolved"}});
        return;
    }

    if (method == "GET" && path == "/api/v1/moderation/me")
    {
        AuthUser auth;
        if (!RequireAuth(db, request, response, auth))
            return;
        Json actions = Json::array();
        for (const Json& row : db.Rows(
                 "SELECT id, action, reason, expires_at, created_at FROM moderation_actions "
                 "WHERE target_user_id = ? AND revoked_at IS NULL "
                 "AND (expires_at IS NULL OR expires_at > ?) ORDER BY id DESC", auth.id, Now()))
            actions.push_back({{"id", row["id"]}, {"action", row["action"]},
                               {"reason", row["reason"]}, {"expiresAt", row["expires_at"]},
                               {"createdAt", row["created_at"]}});
        Success(response, {{"actions", actions}});
        return;
    }

    Error(response, 404, "Not found");
}
}

int RunApiServer(const std::string& host, int port,
                 const std::filesystem::path& databasePath,
                 const std::string& databaseUrl,
                 std::size_t databasePoolSize,
                 const std::filesystem::path& migrationDirectory,
                 const std::filesystem::path& assetDirectory,
                 const std::filesystem::path& webDirectory,
                 const std::string& publicBaseUrl,
                 const std::string& deviceIdHmacSecret,
                 const std::string& telemetrySecret)
{
    std::filesystem::create_directories(assetDirectory);
    const WebAssets webAssets(webDirectory);

    Database database = databaseUrl.empty()
        ? Database(databasePath)
        : Database(databaseUrl, databasePoolSize, true);
    database.Migrate(migrationDirectory);

    httplib::Server server;
    server.set_payload_max_length(20 * 1024 * 1024);
    server.set_default_headers({
        {"Access-Control-Allow-Origin", "*"},
        {"Access-Control-Allow-Headers", "Authorization, Content-Type"},
        {"Access-Control-Allow-Methods", "GET,POST,PATCH,PUT,DELETE,OPTIONS"},
    });

    std::mutex databaseMutex;
    std::atomic<bool> edgeWorkerStop{false};
    std::thread edgeWorker([&]
    {
        EdgeSensor::RunVerificationWorker(database, databaseMutex, edgeWorkerStop);
    });
    std::atomic<bool> trustWorkerStop{false};
    std::thread trustWorker([&]
    {
        AgentIdentity::RunTrustWorker(database, databaseMutex, trustWorkerStop);
    });
    std::atomic<bool> responseWorkerStop{false};
    std::thread responseWorker([&]
    {
        ResponseActions::RunWorker(database, databaseMutex, responseWorkerStop);
    });
    const Decoys::Runtime decoyRuntime = Decoys::MakeRuntime(publicBaseUrl);
    Captcha::Runtime captchaRuntime = Captcha::MakeRuntime();
    const char* redisUrlValue = std::getenv("KLYRO_REDIS_URL");
    SharedRealtime sharedRealtime(redisUrlValue && *redisUrlValue ? redisUrlValue : "");
    RealtimeHub realtimeHub(redisUrlValue && *redisUrlValue ? &sharedRealtime : nullptr);
    GameLogic gameLogic;
    std::atomic<bool> gameLogicStop{false};
    std::thread gameLogicWorker([&]
    {
        while (!gameLogicStop.load())
        {
            for (int wait = 0; wait < 2 && !gameLogicStop.load(); ++wait)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (gameLogicStop.load())
                break;
            try
            {
                std::map<std::int64_t, std::vector<klyro::RoomPlayerPosition>> players;
                std::vector<std::int64_t> changedGames;
                {
                    std::lock_guard<std::mutex> lock(databaseMutex);
                    const Json rows = database.Rows(
                        "SELECT game_id, user_id, x, y, z FROM game_players "
                        "WHERE last_seen_at >= ?", ActiveSince());
                    for (const Json& row : rows)
                    {
                        players[row.value("game_id", 0LL)].push_back({
                            row.value("user_id", 0LL), row.value("x", 0.0),
                            row.value("y", 0.0), row.value("z", 0.0)});
                    }
                    changedGames = gameLogic.Tick(players);
                }
                for (const std::int64_t gameId : changedGames)
                    realtimeHub.Notify(gameId);
            }
            catch (const std::exception& exception)
            {
                std::cerr << "Game logic worker: " << exception.what() << '\n';
            }
        }
    });
    const auto dispatch = [&](const httplib::Request& request, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(databaseMutex);
        try
        {
            const std::string clientIp = ClientAddress(request);
            const std::string ipHash = EdgeIpHash(deviceIdHmacSecret, clientIp);
            std::string wafReason;
            if (ResponseActions::WafBlockReason(database, clientIp, ipHash,
                                                request.get_header_value("User-Agent"),
                                                wafReason))
            {
                Respond(response, 403,
                        Json{{"error", "Blocked by Klyro WAF"},
                             {"code", "waf_blocked"}, {"reason", wafReason}});
                return;
            }
            if (Decoys::Serve(database, request, response, ipHash, decoyRuntime))
                return;
            if (EdgeSensor::Observe(database, request, response, ipHash,
                                    publicBaseUrl, telemetrySecret))
                return;
            HandleRequest(database, realtimeHub, gameLogic, databaseMutex,
                          assetDirectory, webAssets, publicBaseUrl, deviceIdHmacSecret,
                          telemetrySecret, decoyRuntime, captchaRuntime, request, response);
        }
        catch (const std::exception& exception)
        {
            std::cerr << request.method << ' ' << request.path << ": "
                      << exception.what() << '\n';
            Error(response, 500, "Internal server error");
        }
    };

    server.Get(R"(/.*)", dispatch);
    server.Post(R"(/.*)", dispatch);
    server.Patch(R"(/.*)", dispatch);
    server.Put(R"(/.*)", dispatch);
    server.Delete(R"(/.*)", dispatch);
    server.Options(R"(/.*)", dispatch);
    server.new_task_queue = [] { return new httplib::ThreadPool(64); };

    std::cout << "Klyro C++ API listening on " << host << ':' << port << std::endl;
    const bool listening = server.listen(host.c_str(), port);
    realtimeHub.Stop();
    gameLogicStop.store(true);
    edgeWorkerStop.store(true);
    trustWorkerStop.store(true);
    responseWorkerStop.store(true);
    if (edgeWorker.joinable())
        edgeWorker.join();
    if (trustWorker.joinable())
        trustWorker.join();
    if (responseWorker.joinable())
        responseWorker.join();
    if (gameLogicWorker.joinable())
        gameLogicWorker.join();
    if (!listening)
    {
        std::cerr << "Could not bind API server on " << host << ':' << port << '\n';
        return 1;
    }
    return 0;
}
