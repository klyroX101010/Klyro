#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace klyro
{
struct RoomPlayerPosition
{
    std::int64_t userId = 0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

// Runs KlyroScript game logic for shared rooms. Each game with a saved Studio
// project has one room scene. The server applies startup scripts, after timers,
// and onTouch callbacks, then clients receive the shared scene over SSE.
class GameLogic
{
public:
    GameLogic();
    ~GameLogic();

    GameLogic(const GameLogic&) = delete;
    GameLogic& operator=(const GameLogic&) = delete;

    // Checks the project fields and runs the startup script without keeping state.
    static bool ValidateProject(const nlohmann::json& project, std::string& error);

    // Replaces the room with fresh state from the saved project and runs its
    // startup script. Returns false and sets error if the project or script is bad.
    bool ResetRoom(std::int64_t gameId, const nlohmann::json& project, std::string& error);
    void RemoveRoom(std::int64_t gameId);
    bool HasRoom(std::int64_t gameId);

    void PlayerJoined(std::int64_t gameId, std::int64_t userId);
    void PlayerLeft(std::int64_t gameId, std::int64_t userId);

    // Runs touch events for one player after a position update.
    // Returns true when the scene or script logs changed.
    bool PlayerMoved(std::int64_t gameId, std::int64_t userId, double x, double y,
                     double z);

    // Advances timers and touch events for the players in each room.
    // Returns the game IDs whose scene or script logs changed.
    std::vector<std::int64_t> Tick(
        const std::map<std::int64_t, std::vector<RoomPlayerPosition>>& players);

    // Adds scene fields to an SSE state payload when the room scene changed since
    // knownSceneRevision, and adds script logs newer than afterLogId.
    void FillRealtimeState(std::int64_t gameId, std::uint64_t knownSceneRevision,
                           std::uint64_t afterLogId, nlohmann::json& payload);

    // Adds the full scene, revision, and spawn point to a join response.
    void FillJoinState(std::int64_t gameId, nlohmann::json& payload);

    // Copies the room's current spawn point. Returns false if the room has no scene.
    bool SpawnPoint(std::int64_t gameId, double& x, double& y, double& z);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::mutex m_mutex;
};
}
