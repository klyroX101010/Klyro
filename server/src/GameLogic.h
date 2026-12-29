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
// repeating timers, join/leave/use/touch events, and script gameplay effects,
// then clients receive the shared scene and player state over SSE.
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

    // Runs onJoin/onLeave callbacks. Returns true when the scene, logs, or player
    // state changed.
    bool PlayerJoined(std::int64_t gameId, std::int64_t userId);
    bool PlayerLeft(std::int64_t gameId, std::int64_t userId);

    // Runs touch and other player-triggered callbacks after a position update.
    // Returns true when the scene, logs, or player state changed.
    bool PlayerMoved(std::int64_t gameId, std::int64_t userId, double x, double y,
                     double z);

    // Returns true when the player is allowed to move to a server-sent
    // relocation target (a script teleport or a new-round spawn), and consumes
    // that allowance.
    bool ConsumeRelocation(std::int64_t gameId, std::int64_t userId, double x,
                           double y, double z);

    // Returns the name of the solid part that the straight path crosses, or an
    // empty string when the path is clear.
    std::string BlockingPart(std::int64_t gameId, double fromX, double fromY,
                             double fromZ, double toX, double toY, double toZ);

    // Runs onUse callbacks for a part. handled is true when at least one onUse
    // event matched the part. Returns true when the scene, logs, or player state
    // changed.
    bool UsePart(std::int64_t gameId, std::int64_t userId, const std::string& partName,
                 bool& handled);

    // Advances timers and touch events for the players in each room.
    // Returns the game IDs whose scene, logs, or player state changed.
    std::vector<std::int64_t> Tick(
        const std::map<std::int64_t, std::vector<RoomPlayerPosition>>& players);

    // Adds scene fields to an SSE state payload when the room scene changed since
    // knownSceneRevision, adds script logs newer than afterLogId, and adds the
    // current player's script state and pending teleport for userId.
    void FillRealtimeState(std::int64_t gameId, std::int64_t userId,
                           std::uint64_t knownSceneRevision,
                           std::uint64_t afterLogId, nlohmann::json& payload);

    // Adds the full scene, revision, spawn point, and player state to a join response.
    void FillJoinState(std::int64_t gameId, std::int64_t userId, nlohmann::json& payload);

    // Adds the player's script state and pending teleport to a sync response.
    void FillPlayerState(std::int64_t gameId, std::int64_t userId,
                         nlohmann::json& payload);

    // Copies the room's current spawn point. Returns false if the room has no scene.
    bool SpawnPoint(std::int64_t gameId, double& x, double& y, double& z);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
    std::mutex m_mutex;
};
}
