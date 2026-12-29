#include "GameLogic.h"

#include "KlyroScript.h"
#include "StudioProject.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace klyro
{
namespace
{
constexpr std::size_t kMaxLogs = 100;
constexpr float kPlayerRadius = 0.4f;
constexpr float kPlayerHeight = 1.8f;
constexpr int kMaxCoins = 1000000;

struct LogEntry
{
    std::uint64_t id = 0;
    std::string text;
};

struct PlayerState
{
    int coins = 0;
    int health = 100;
    std::string team;
    bool hasTeleport = false;
    glm::vec3 teleport{0.0f};
    bool hasRelocation = false;
    glm::vec3 relocation{0.0f};
    std::chrono::steady_clock::time_point relocationSet{};
};

struct Room
{
    StudioProject baseProject;
    StudioProject project;
    KlyroScriptRuntime runtime;
    std::uint64_t sceneRevision = 0;
    std::uint64_t round = 0;
    std::vector<LogEntry> logs;
    std::uint64_t nextLogId = 1;
    std::chrono::steady_clock::time_point lastTick{};
    // One entry per touch event, for each player in the room.
    std::map<std::int64_t, std::vector<bool>> touching;
    std::map<std::int64_t, PlayerState> players;
};

struct RunOutcome
{
    bool changed = false;
    bool roundEnded = false;
};

glm::vec3 ComputeSpawn(const StudioProject& project)
{
    for (const StudioPart& part : project.parts)
    {
        if (part.kind == "Spawn" || part.name == "SpawnPlatform" ||
            part.name == "Spawn")
            return part.position + glm::vec3(0.0f, part.size.y * 0.5f, 0.0f);
    }
    return glm::vec3(0.0f, 0.0f, 9.0f);
}

const StudioPart* FindPart(const StudioProject& project, const std::string& name)
{
    for (const StudioPart& part : project.parts)
    {
        if (part.name == name)
            return &part;
    }
    return nullptr;
}

bool PlayerTouchesPart(const StudioPart& part, double x, double y, double z)
{
    const double centerY = static_cast<double>(part.position.y) -
                           static_cast<double>(part.size.y) * 0.5;
    const double halfX = static_cast<double>(part.size.x) * 0.5;
    const double halfZ = static_cast<double>(part.size.z) * 0.5;
    const double minX = static_cast<double>(part.position.x) - halfX;
    const double maxX = static_cast<double>(part.position.x) + halfX;
    const double minY = centerY;
    const double maxY = centerY + static_cast<double>(part.size.y);
    const double minZ = static_cast<double>(part.position.z) - halfZ;
    const double maxZ = static_cast<double>(part.position.z) + halfZ;
    return x - kPlayerRadius < maxX && x + kPlayerRadius > minX &&
           y <= maxY && y + kPlayerHeight > minY &&
           z - kPlayerRadius < maxZ && z + kPlayerRadius > minZ;
}

bool SegmentHitsPart(const StudioPart& part, double fromX, double fromY,
                     double fromZ, double toX, double toY, double toZ)
{
    const double halfX = static_cast<double>(part.size.x) * 0.5;
    const double halfY = static_cast<double>(part.size.y) * 0.5;
    const double halfZ = static_cast<double>(part.size.z) * 0.5;
    const double minX = static_cast<double>(part.position.x) - halfX;
    const double maxX = static_cast<double>(part.position.x) + halfX;
    const double minZ = static_cast<double>(part.position.z) - halfZ;
    const double maxZ = static_cast<double>(part.position.z) + halfZ;
    const double boxMinY = static_cast<double>(part.position.y) - halfY;
    const double boxMaxY = static_cast<double>(part.position.y) + halfY;
    constexpr double eps = 0.05;
    const bool startInsideX = fromX > minX + eps && fromX < maxX - eps;
    const bool startInsideZ = fromZ > minZ + eps && fromZ < maxZ - eps;
    const bool startInsideY =
        fromY < boxMaxY - eps && fromY + kPlayerHeight > boxMinY + eps;
    if (startInsideX && startInsideZ && startInsideY)
        return false;
    const double deltaX = toX - fromX;
    const double deltaZ = toZ - fromZ;
    if (std::abs(deltaX) < 1e-6 && std::abs(deltaZ) < 1e-6)
        return false;
    double tMin = 0.0;
    double tMax = 1.0;
    const auto clip = [&](double origin, double delta, double low,
                          double high) -> bool
    {
        if (std::abs(delta) < 1e-6)
            return origin > low + 1e-6 && origin < high - 1e-6;
        double t1 = (low - origin) / delta;
        double t2 = (high - origin) / delta;
        if (t1 > t2)
            std::swap(t1, t2);
        tMin = std::max(tMin, t1);
        tMax = std::min(tMax, t2);
        return tMin <= tMax;
    };
    if (!clip(fromX, deltaX, minX, maxX) ||
        !clip(fromZ, deltaZ, minZ, maxZ))
        return false;
    const double tEnter = std::clamp(tMin, 0.0, 1.0);
    const double tExit = std::clamp(tMax, 0.0, 1.0);
    if (tExit <= 1e-6 || tExit - tEnter <= 1e-6)
        return false;
    const double yEnter = fromY + (toY - fromY) * tEnter;
    const double yExit = fromY + (toY - fromY) * tExit;
    const double lowY = std::min(yEnter, yExit);
    const double highY = std::max(yEnter, yExit);
    return highY + kPlayerHeight > boxMinY + eps && lowY < boxMaxY - eps;
}

bool ValidLogText(const std::string& text)
{
    for (unsigned char character : text)
    {
        if (character < 0x20 && character != '\t')
            return false;
    }
    return true;
}

void AppendLog(Room& room, const std::string& text)
{
    std::size_t start = 0;
    while (start <= text.size())
    {
        const std::size_t end = text.find('\n', start);
        const std::size_t length =
            end == std::string::npos ? text.size() - start : end - start;
        std::string line = text.substr(start, length);
        if (line.size() > 400)
            line.resize(400);
        if (!line.empty() && ValidLogText(line))
        {
            room.logs.push_back({room.nextLogId++, std::move(line)});
            if (room.logs.size() > kMaxLogs)
                room.logs.erase(room.logs.begin(),
                                room.logs.begin() +
                                    static_cast<std::ptrdiff_t>(room.logs.size() - kMaxLogs));
        }
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
}

nlohmann::json PlayerStateJson(const PlayerState& state)
{
    return {
        {"coins", state.coins},
        {"health", state.health},
        {"team", state.team},
    };
}

void ApplyEffects(PlayerState& state, const KlyroScriptResult& result,
                  bool& playerChanged)
{
    if (result.coinsDelta != 0)
    {
        state.coins = std::clamp(state.coins + result.coinsDelta, 0, kMaxCoins);
        playerChanged = true;
    }
    if (result.hasHealth)
    {
        state.health = std::clamp(result.health, 0, 100);
        playerChanged = true;
    }
    if (result.hasTeam)
    {
        state.team = result.team;
        playerChanged = true;
    }
    if (result.hasTeleport)
    {
        state.hasTeleport = true;
        state.teleport = result.teleport;
        playerChanged = true;
    }
}
}

struct GameLogic::Impl
{
    std::map<std::int64_t, Room> rooms;

    static bool ParseProject(const nlohmann::json& source, StudioProject& project,
                             std::string& error)
    {
        error.clear();
        if (!source.is_object())
        {
            error = "Studio project must be an object";
            return false;
        }
        nlohmann::json normalized = source;
        if (!normalized.contains("description"))
            normalized["description"] = "";
        if (!normalized.contains("script"))
            normalized["script"] = "";
        return StudioProject::FromJson(normalized, project, error);
    }

    // Starts a new round from the original saved project. Keeps room log IDs
    // increasing and resets player gameplay state.
    static bool StartRound(Room& room, bool resetPlayers, bool announceRoundEnd,
                           std::string& error)
    {
        StudioProject project = room.baseProject;
        KlyroScriptRuntime runtime;
        const KlyroScriptResult result = RunKlyroScript(project, &runtime);
        if (!result.ok)
        {
            error = "KlyroScript error: " + result.error;
            return false;
        }
        room.project = std::move(project);
        room.runtime = std::move(runtime);
        ++room.round;
        room.touching.clear();
        if (resetPlayers)
        {
            const glm::vec3 spawn = ComputeSpawn(room.project);
            const auto now = std::chrono::steady_clock::now();
            for (auto& entry : room.players)
            {
                entry.second = PlayerState{};
                entry.second.hasRelocation = true;
                entry.second.relocation = spawn;
                entry.second.relocationSet = now;
            }
        }
        if (announceRoundEnd)
            AppendLog(room, "Round ended");
        if (!result.output.empty())
            AppendLog(room, result.output);
        return true;
    }

    // Runs one named script function, applies its gameplay effects, and records
    // its output or error. Runs a fresh round when the script calls endRound().
    static RunOutcome RunFunction(Room& room, const std::string& functionName,
                                  std::optional<std::int64_t> playerId)
    {
        RunOutcome outcome;
        const nlohmann::json beforeParts = room.project.ToJson()["parts"];
        const std::uint64_t beforeLogId = room.nextLogId;
        const KlyroScriptResult result =
            RunKlyroScriptFunction(room.project, room.runtime, functionName);
        if (!result.ok)
        {
            AppendLog(room, "KlyroScript error: " + result.error);
            outcome.changed = true;
            return outcome;
        }
        if (!result.output.empty())
            AppendLog(room, result.output);

        bool playerChanged = false;
        if (result.coinsDelta != 0 || result.hasHealth || result.hasTeam ||
            result.hasTeleport)
        {
            if (playerId)
            {
                auto found = room.players.find(*playerId);
                if (found == room.players.end())
                    found = room.players.emplace(*playerId, PlayerState{}).first;
                ApplyEffects(found->second, result, playerChanged);
            }
            else
            {
                for (auto& entry : room.players)
                    ApplyEffects(entry.second, result, playerChanged);
            }
        }

        const bool sceneChanged = room.project.ToJson()["parts"] != beforeParts;
        if (sceneChanged)
            ++room.sceneRevision;
        outcome.changed =
            sceneChanged || room.nextLogId != beforeLogId || playerChanged;
        if (result.roundEnded)
        {
            std::string error;
            if (StartRound(room, true, true, error))
                ++room.sceneRevision;
            else
                AppendLog(room, error);
            room.lastTick = std::chrono::steady_clock::now();
            outcome.changed = true;
            outcome.roundEnded = true;
        }
        return outcome;
    }

    static RunOutcome EvaluateTouches(Room& room, std::int64_t userId, double x,
                                      double y, double z)
    {
        RunOutcome outcome;
        if (room.runtime.touchEvents.empty())
        {
            room.touching.erase(userId);
            return outcome;
        }
        std::vector<bool>& touching = room.touching[userId];
        if (touching.size() != room.runtime.touchEvents.size())
            touching.assign(room.runtime.touchEvents.size(), false);
        for (std::size_t index = 0; index < room.runtime.touchEvents.size(); ++index)
        {
            const KlyroScriptTouchEvent& event = room.runtime.touchEvents[index];
            const StudioPart* part = FindPart(room.project, event.partName);
            const bool isTouching = part && PlayerTouchesPart(*part, x, y, z);
            const bool entered = isTouching && !touching[index];
            touching[index] = isTouching;
            if (entered)
            {
                const RunOutcome result = RunFunction(room, event.functionName, userId);
                outcome.changed = outcome.changed || result.changed;
                if (result.roundEnded)
                {
                    outcome.roundEnded = true;
                    break;
                }
            }
        }
        return outcome;
    }

    static void FillPlayerState(Room& room, std::int64_t userId,
                                nlohmann::json& payload, bool consumeTeleport)
    {
        payload["round"] = room.round;
        const glm::vec3 spawn = ComputeSpawn(room.project);
        payload["spawn"] = {spawn.x, spawn.y, spawn.z};
        const auto found = room.players.find(userId);
        if (found == room.players.end())
            return;
        payload["playerState"] = PlayerStateJson(found->second);
        if (found->second.hasTeleport)
        {
            payload["teleport"] = {found->second.teleport.x,
                                   found->second.teleport.y,
                                   found->second.teleport.z};
            if (consumeTeleport)
            {
                found->second.hasTeleport = false;
                found->second.hasRelocation = true;
                found->second.relocation = found->second.teleport;
                found->second.relocationSet = std::chrono::steady_clock::now();
            }
        }
    }
};

GameLogic::GameLogic() : m_impl(std::make_unique<Impl>()) {}

GameLogic::~GameLogic() = default;

bool GameLogic::ValidateProject(const nlohmann::json& project, std::string& error)
{
    StudioProject parsed;
    if (!Impl::ParseProject(project, parsed, error))
        return false;
    KlyroScriptRuntime runtime;
    const KlyroScriptResult result = RunKlyroScript(parsed, &runtime);
    if (!result.ok)
    {
        error = "KlyroScript error: " + result.error;
        return false;
    }
    return true;
}

bool GameLogic::ResetRoom(std::int64_t gameId, const nlohmann::json& project,
                          std::string& error)
{
    StudioProject parsed;
    if (!Impl::ParseProject(project, parsed, error))
        return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    Room room;
    room.baseProject = parsed;
    const auto previous = m_impl->rooms.find(gameId);
    if (previous != m_impl->rooms.end())
    {
        room.sceneRevision = previous->second.sceneRevision + 1;
        // Keep log IDs increasing across resets so live streams do not miss
        // new logs when they compare IDs with their last seen log.
        room.nextLogId = previous->second.nextLogId;
    }
    else
    {
        room.sceneRevision = 1;
    }
    std::string roundError;
    if (!Impl::StartRound(room, true, false, roundError))
    {
        error = roundError;
        return false;
    }
    room.lastTick = std::chrono::steady_clock::now();
    m_impl->rooms[gameId] = std::move(room);
    return true;
}

void GameLogic::RemoveRoom(std::int64_t gameId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_impl->rooms.erase(gameId);
}

bool GameLogic::HasRoom(std::int64_t gameId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_impl->rooms.find(gameId) != m_impl->rooms.end();
}

bool GameLogic::PlayerJoined(std::int64_t gameId, std::int64_t userId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return false;
    room->second.players[userId] = PlayerState{};
    room->second.touching.erase(userId);
    const std::vector<std::string> functions = room->second.runtime.joinFunctions;
    RunOutcome outcome;
    for (const std::string& functionName : functions)
    {
        const RunOutcome result = Impl::RunFunction(room->second, functionName, userId);
        outcome.changed = outcome.changed || result.changed;
        if (result.roundEnded)
            break;
    }
    return outcome.changed;
}

bool GameLogic::ConsumeRelocation(std::int64_t gameId, std::int64_t userId,
                                  double x, double y, double z)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return false;
    const auto player = room->second.players.find(userId);
    if (player == room->second.players.end() || !player->second.hasRelocation)
        return false;
    PlayerState& state = player->second;
    const double elapsed = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - state.relocationSet).count();
    if (elapsed < 0.0 || elapsed > 15.0)
    {
        state.hasRelocation = false;
        return false;
    }
    const double horizontal =
        std::hypot(x - state.relocation.x, z - state.relocation.z);
    const double upward = y - state.relocation.y;
    const double downward = state.relocation.y - y;
    if (horizontal > 1.0 + 15.0 * elapsed ||
        upward > 1.0 + 20.0 * elapsed ||
        downward > 2.0 + 40.0 * elapsed + 12.0 * elapsed * elapsed)
        return false;
    state.hasRelocation = false;
    return true;
}

std::string GameLogic::BlockingPart(std::int64_t gameId, double fromX,
                                    double fromY, double fromZ, double toX,
                                    double toY, double toZ)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return {};
    for (const StudioPart& part : room->second.project.parts)
    {
        if (std::abs(part.rotation.x) > 0.01f ||
            std::abs(part.rotation.y) > 0.01f ||
            std::abs(part.rotation.z) > 0.01f)
            continue;
        if (SegmentHitsPart(part, fromX, fromY, fromZ, toX, toY, toZ))
            return part.name;
    }
    return {};
}

bool GameLogic::PlayerLeft(std::int64_t gameId, std::int64_t userId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return false;
    const std::vector<std::string> functions = room->second.runtime.leaveFunctions;
    RunOutcome outcome;
    for (const std::string& functionName : functions)
    {
        const RunOutcome result = Impl::RunFunction(room->second, functionName, userId);
        outcome.changed = outcome.changed || result.changed;
        if (result.roundEnded)
            break;
    }
    room->second.players.erase(userId);
    room->second.touching.erase(userId);
    return outcome.changed;
}

bool GameLogic::PlayerMoved(std::int64_t gameId, std::int64_t userId, double x,
                            double y, double z)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return false;
    return Impl::EvaluateTouches(room->second, userId, x, y, z).changed;
}

bool GameLogic::UsePart(std::int64_t gameId, std::int64_t userId,
                        const std::string& partName, bool& handled)
{
    handled = false;
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return false;
    std::vector<std::string> functions;
    for (const KlyroScriptUseEvent& event : room->second.runtime.useEvents)
    {
        if (event.partName == partName)
            functions.push_back(event.functionName);
    }
    if (functions.empty())
        return false;
    handled = true;
    RunOutcome outcome;
    for (const std::string& functionName : functions)
    {
        const RunOutcome result = Impl::RunFunction(room->second, functionName, userId);
        outcome.changed = outcome.changed || result.changed;
        if (result.roundEnded)
            break;
    }
    return outcome.changed;
}

std::vector<std::int64_t> GameLogic::Tick(
    const std::map<std::int64_t, std::vector<RoomPlayerPosition>>& players)
{
    std::vector<std::int64_t> changedGames;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& [gameId, room] : m_impl->rooms)
    {
        const auto found = players.find(gameId);
        if (found == players.end() || found->second.empty())
        {
            room.lastTick = now;
            continue;
        }
        float elapsed =
            std::chrono::duration<float>(now - room.lastTick).count();
        room.lastTick = now;
        elapsed = std::clamp(elapsed, 0.0f, 5.0f);

        bool changed = false;
        bool stop = false;

        if (!room.runtime.timers.empty())
        {
            std::vector<std::string> due;
            for (auto timer = room.runtime.timers.begin();
                 timer != room.runtime.timers.end();)
            {
                timer->remainingSeconds -= elapsed;
                if (timer->remainingSeconds <= 0.0f)
                {
                    due.push_back(timer->functionName);
                    timer = room.runtime.timers.erase(timer);
                }
                else
                {
                    ++timer;
                }
            }
            for (const std::string& functionName : due)
            {
                const RunOutcome result = Impl::RunFunction(room, functionName, std::nullopt);
                changed = changed || result.changed;
                if (result.roundEnded)
                {
                    stop = true;
                    break;
                }
            }
        }

        if (!stop && !room.runtime.loops.empty())
        {
            std::vector<std::string> due;
            for (KlyroScriptLoop& loop : room.runtime.loops)
            {
                loop.remainingSeconds -= elapsed;
                if (loop.remainingSeconds <= 0.0f)
                {
                    due.push_back(loop.functionName);
                    loop.remainingSeconds = loop.intervalSeconds;
                }
            }
            for (const std::string& functionName : due)
            {
                const RunOutcome result = Impl::RunFunction(room, functionName, std::nullopt);
                changed = changed || result.changed;
                if (result.roundEnded)
                {
                    stop = true;
                    break;
                }
            }
        }

        if (!stop)
        {
            for (const RoomPlayerPosition& player : found->second)
            {
                const RunOutcome result = Impl::EvaluateTouches(
                    room, player.userId, player.x, player.y, player.z);
                changed = changed || result.changed;
                if (result.roundEnded)
                    break;
            }
        }

        if (changed)
            changedGames.push_back(gameId);
    }
    return changedGames;
}

void GameLogic::FillRealtimeState(std::int64_t gameId, std::int64_t userId,
                                  std::uint64_t knownSceneRevision,
                                  std::uint64_t afterLogId,
                                  nlohmann::json& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_impl->rooms.find(gameId);
    if (found == m_impl->rooms.end())
        return;
    Room& room = found->second;
    payload["sceneRevision"] = room.sceneRevision;
    if (room.sceneRevision != knownSceneRevision)
    {
        payload["scene"] = room.project.ToJson();
        const glm::vec3 spawn = ComputeSpawn(room.project);
        payload["spawn"] = {spawn.x, spawn.y, spawn.z};
    }
    nlohmann::json logs = nlohmann::json::array();
    for (const LogEntry& entry : room.logs)
    {
        if (entry.id > afterLogId)
            logs.push_back({{"id", entry.id}, {"text", entry.text}});
    }
    if (!logs.empty())
        payload["logs"] = std::move(logs);
    Impl::FillPlayerState(room, userId, payload, true);
}

void GameLogic::FillJoinState(std::int64_t gameId, std::int64_t userId,
                              nlohmann::json& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_impl->rooms.find(gameId);
    if (found == m_impl->rooms.end())
        return;
    Room& room = found->second;
    payload["scene"] = room.project.ToJson();
    payload["sceneRevision"] = room.sceneRevision;
    const glm::vec3 spawn = ComputeSpawn(room.project);
    payload["spawn"] = {spawn.x, spawn.y, spawn.z};
    Impl::FillPlayerState(room, userId, payload, true);
}

void GameLogic::FillPlayerState(std::int64_t gameId, std::int64_t userId,
                                nlohmann::json& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_impl->rooms.find(gameId);
    if (found == m_impl->rooms.end())
        return;
    Impl::FillPlayerState(found->second, userId, payload, true);
}

bool GameLogic::SpawnPoint(std::int64_t gameId, double& x, double& y, double& z)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_impl->rooms.find(gameId);
    if (found == m_impl->rooms.end())
        return false;
    const glm::vec3 spawn = ComputeSpawn(found->second.project);
    x = spawn.x;
    y = spawn.y;
    z = spawn.z;
    return true;
}
}
