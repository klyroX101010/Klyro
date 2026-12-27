#include "GameLogic.h"

#include "KlyroScript.h"
#include "StudioProject.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <map>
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

struct LogEntry
{
    std::uint64_t id = 0;
    std::string text;
};

struct Room
{
    StudioProject project;
    KlyroScriptRuntime runtime;
    std::uint64_t sceneRevision = 0;
    std::vector<LogEntry> logs;
    std::uint64_t nextLogId = 1;
    std::chrono::steady_clock::time_point lastTick{};
    // One entry per touch event, for each player in the room.
    std::map<std::int64_t, std::vector<bool>> touching;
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

    // Runs one named script function and records its output or error.
    // Returns true when the scene or script logs changed.
    static bool RunFunction(Room& room, const std::string& functionName)
    {
        const nlohmann::json beforeParts = room.project.ToJson()["parts"];
        const std::uint64_t beforeLogId = room.nextLogId;
        const KlyroScriptResult result =
            RunKlyroScriptFunction(room.project, room.runtime, functionName);
        if (!result.ok)
        {
            AppendLog(room, "KlyroScript error: " + result.error);
            return true;
        }
        if (!result.output.empty())
            AppendLog(room, result.output);
        const bool sceneChanged = room.project.ToJson()["parts"] != beforeParts;
        if (sceneChanged)
            ++room.sceneRevision;
        return sceneChanged || room.nextLogId != beforeLogId;
    }

    static bool EvaluateTouches(Room& room, std::int64_t userId, double x, double y,
                                double z)
    {
        bool changed = false;
        if (room.runtime.touchEvents.empty())
        {
            room.touching.erase(userId);
            return false;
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
                changed = RunFunction(room, event.functionName) || changed;
        }
        return changed;
    }

    static void AddOutput(Room& room, const std::string& output)
    {
        if (!output.empty())
            AppendLog(room, output);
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
    KlyroScriptRuntime runtime;
    KlyroScriptResult result = RunKlyroScript(parsed, &runtime);
    if (!result.ok)
    {
        error = "KlyroScript error: " + result.error;
        return false;
    }

    Room room;
    room.project = std::move(parsed);
    room.runtime = std::move(runtime);
    room.lastTick = std::chrono::steady_clock::now();

    std::lock_guard<std::mutex> lock(m_mutex);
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
    Impl::AddOutput(room, result.output);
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

void GameLogic::PlayerJoined(std::int64_t gameId, std::int64_t userId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room != m_impl->rooms.end())
        room->second.touching.erase(userId);
}

void GameLogic::PlayerLeft(std::int64_t gameId, std::int64_t userId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room != m_impl->rooms.end())
        room->second.touching.erase(userId);
}

bool GameLogic::PlayerMoved(std::int64_t gameId, std::int64_t userId, double x,
                            double y, double z)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto room = m_impl->rooms.find(gameId);
    if (room == m_impl->rooms.end())
        return false;
    return Impl::EvaluateTouches(room->second, userId, x, y, z);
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
                changed = Impl::RunFunction(room, functionName) || changed;
        }
        for (const RoomPlayerPosition& player : found->second)
            changed = Impl::EvaluateTouches(room, player.userId, player.x,
                                            player.y, player.z) ||
                      changed;
        if (changed)
            changedGames.push_back(gameId);
    }
    return changedGames;
}

void GameLogic::FillRealtimeState(std::int64_t gameId,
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
}

void GameLogic::FillJoinState(std::int64_t gameId, nlohmann::json& payload)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto found = m_impl->rooms.find(gameId);
    if (found == m_impl->rooms.end())
        return;
    const Room& room = found->second;
    payload["scene"] = room.project.ToJson();
    payload["sceneRevision"] = room.sceneRevision;
    const glm::vec3 spawn = ComputeSpawn(room.project);
    payload["spawn"] = {spawn.x, spawn.y, spawn.z};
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
