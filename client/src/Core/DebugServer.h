#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace klyro
{
struct DebugCommand
{
    long long id = 0;
    std::string name;
    nlohmann::json args = nlohmann::json::object();
};

// Local debug link for the Klyro Debugger app. Active on Windows only.
class DebugServer
{
public:
    DebugServer();
    ~DebugServer();

    DebugServer(const DebugServer&) = delete;
    DebugServer& operator=(const DebugServer&) = delete;

    bool Start();
    void Stop();
    bool IsAttached() const;

    void UpdateState(const nlohmann::json& state);
    nlohmann::json CurrentState() const;
    long long UptimeMs() const;

    std::vector<DebugCommand> TakeCommands();
    void Reply(long long id, bool ok,
               const nlohmann::json& result = nlohmann::json::object(),
               const std::string& error = {});

private:
    std::chrono::steady_clock::time_point m_startedAt;
    mutable std::mutex m_stateMutex;
    nlohmann::json m_state = nlohmann::json::object();
    std::atomic<bool> m_attached{false};
    std::atomic<bool> m_stopRequested{false};

#ifdef _WIN32
    std::wstring m_pipeName;
    void* m_stopEvent = nullptr;
    void* m_pipe = nullptr;
    std::thread m_thread;
    std::mutex m_pipeMutex;
    std::mutex m_commandMutex;
    std::vector<DebugCommand> m_commands;

    void Run();
    void Serve(void* pipeHandle);
    bool SendLine(const std::string& line);
#endif
};
}
