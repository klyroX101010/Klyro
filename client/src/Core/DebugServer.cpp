#include "DebugServer.h"
#include "../../../debugger/KlyroDebugProtocol.h"

#if defined(__has_include)
#if __has_include("KlyroDebuggerHash.h")
#include "KlyroDebuggerHash.h"
#endif
#endif
#ifndef KLYRO_DEBUGGER_SHA256
#define KLYRO_DEBUGGER_SHA256 ""
#endif

#include <algorithm>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>

#include <cwchar>
#endif

namespace klyro
{
#ifdef _WIN32
namespace
{
bool WriteLine(HANDLE pipe, const std::string& line, DWORD timeoutMs)
{
    std::string data = line;
    data.push_back('\n');
    OVERLAPPED overlapped{};
    overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (overlapped.hEvent == nullptr)
        return false;

    const char* cursor = data.data();
    std::size_t remaining = data.size();
    bool ok = true;
    while (remaining > 0)
    {
        ResetEvent(overlapped.hEvent);
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, 8192));
        const BOOL started = WriteFile(pipe, cursor, chunk, nullptr, &overlapped);
        const DWORD startError = started ? ERROR_SUCCESS : GetLastError();
        if (!started && startError != ERROR_IO_PENDING)
        {
            ok = false;
            break;
        }
        if (!started && WaitForSingleObject(overlapped.hEvent, timeoutMs) != WAIT_OBJECT_0)
        {
            CancelIoEx(pipe, &overlapped);
            DWORD ignored = 0;
            GetOverlappedResult(pipe, &overlapped, &ignored, TRUE);
            ok = false;
            break;
        }
        DWORD written = 0;
        if (!GetOverlappedResult(pipe, &overlapped, &written, FALSE) || written == 0)
        {
            ok = false;
            break;
        }
        cursor += written;
        remaining -= written;
    }
    CloseHandle(overlapped.hEvent);
    return ok;
}

class PipeLineReader
{
public:
    PipeLineReader(HANDLE pipe, HANDLE stopEvent)
        : m_pipe(pipe), m_stopEvent(stopEvent)
    {
    }

    bool ReadLine(std::string& line, DWORD timeoutMs)
    {
        for (;;)
        {
            const std::size_t newline = m_buffer.find('\n');
            if (newline != std::string::npos)
            {
                line = m_buffer.substr(0, newline);
                m_buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                return true;
            }
            if (m_buffer.size() > 65536)
                return false;
            char chunk[4096];
            DWORD read = 0;
            if (!ReadChunk(chunk, static_cast<DWORD>(sizeof(chunk)), read, timeoutMs))
                return false;
            if (read == 0)
                return false;
            m_buffer.append(chunk, read);
        }
    }

private:
    bool ReadChunk(char* data, DWORD maxLength, DWORD& read, DWORD timeoutMs)
    {
        OVERLAPPED overlapped{};
        overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (overlapped.hEvent == nullptr)
            return false;
        const BOOL started = ReadFile(m_pipe, data, maxLength, nullptr, &overlapped);
        const DWORD startError = started ? ERROR_SUCCESS : GetLastError();
        if (!started && startError != ERROR_IO_PENDING)
        {
            CloseHandle(overlapped.hEvent);
            return false;
        }
        if (!started)
        {
            const HANDLE waits[2] = {m_stopEvent, overlapped.hEvent};
            const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, timeoutMs);
            if (wait != WAIT_OBJECT_0 + 1)
            {
                CancelIoEx(m_pipe, &overlapped);
                DWORD ignored = 0;
                GetOverlappedResult(m_pipe, &overlapped, &ignored, TRUE);
                CloseHandle(overlapped.hEvent);
                return false;
            }
        }
        DWORD transferred = 0;
        const BOOL done = GetOverlappedResult(m_pipe, &overlapped, &transferred, FALSE);
        CloseHandle(overlapped.hEvent);
        if (!done)
            return false;
        read = transferred;
        return true;
    }

    HANDLE m_pipe = nullptr;
    HANDLE m_stopEvent = nullptr;
    std::string m_buffer;
};

bool Sha256File(const wchar_t* path, std::string& hash)
{
    if (path == nullptr || path[0] == L'\0')
        return false;
    const HANDLE file = CreateFileW(path, GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    const bool valid = GetFileSizeEx(file, &size) != FALSE
        && size.QuadPart > 0 && size.QuadPart <= 128LL * 1024 * 1024;
    if (!valid)
    {
        CloseHandle(file);
        return false;
    }
    std::string data(static_cast<std::size_t>(size.QuadPart), '\0');
    std::size_t offset = 0;
    while (offset < data.size())
    {
        DWORD read = 0;
        const DWORD request = static_cast<DWORD>(
            std::min<std::size_t>(data.size() - offset, 1u << 20));
        if (ReadFile(file, data.data() + offset, request, &read, nullptr) == FALSE
            || read == 0)
        {
            CloseHandle(file);
            return false;
        }
        offset += read;
    }
    CloseHandle(file);
    hash = klyro::debug::Sha256Hex(data);
    return true;
}

bool IsAuthorizedDebuggerProcess(HANDLE pipe, std::string& reason)
{
    reason.clear();
    ULONG clientProcessId = 0;
    if (GetNamedPipeClientProcessId(pipe, &clientProcessId) == FALSE || clientProcessId == 0)
    {
        reason = "Could not identify the program that opened the debug link.";
        return false;
    }
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientProcessId);
    if (process == nullptr)
    {
        reason = "Could not open the debugger program to verify it.";
        return false;
    }
    wchar_t imagePath[1024]{};
    DWORD size = static_cast<DWORD>(sizeof(imagePath) / sizeof(imagePath[0]));
    const BOOL ok = QueryFullProcessImageNameW(process, 0, imagePath, &size);
    CloseHandle(process);
    if (ok == FALSE)
    {
        reason = "Could not read the debugger program path.";
        return false;
    }
    const wchar_t* fileName = wcsrchr(imagePath, L'\\');
    fileName = fileName != nullptr ? fileName + 1 : imagePath;
    if (_wcsicmp(fileName, klyro::debug::kDebuggerProcessName) != 0)
    {
        reason = "Only KlyroDebugger.exe can use the debug link.";
        return false;
    }
    // The client embeds the hash of the KlyroDebugger.exe built with it.
    // A copied or changed program with the same name is rejected.
    if (sizeof(KLYRO_DEBUGGER_SHA256) - 1 != 64)
    {
        reason = "This Klyro build cannot verify KlyroDebugger.exe. Install Klyro again.";
        return false;
    }
    std::string fileHash;
    if (!Sha256File(imagePath, fileHash))
    {
        reason = "Could not read KlyroDebugger.exe to verify it.";
        return false;
    }
    if (fileHash != KLYRO_DEBUGGER_SHA256)
    {
        reason = "This KlyroDebugger.exe belongs to a different Klyro version. "
                 "Use the KlyroDebugger.exe in your Klyro folder, or update Klyro again.";
        return false;
    }
    return true;
}
}
#endif

DebugServer::DebugServer()
    : m_startedAt(std::chrono::steady_clock::now())
{
}

DebugServer::~DebugServer()
{
    Stop();
}

bool DebugServer::Start()
{
#ifdef _WIN32
    if (m_thread.joinable())
        return true;
    m_stopRequested.store(false);
    m_pipeName = klyro::debug::PipeNameForProcess(GetCurrentProcessId());
    const HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvent == nullptr)
        return false;
    m_stopEvent = stopEvent;
    try
    {
        m_thread = std::thread(&DebugServer::Run, this);
    }
    catch (...)
    {
        CloseHandle(stopEvent);
        m_stopEvent = nullptr;
        return false;
    }
    return true;
#else
    return false;
#endif
}

void DebugServer::Stop()
{
#ifdef _WIN32
    m_stopRequested.store(true);
    if (m_stopEvent != nullptr)
        SetEvent(static_cast<HANDLE>(m_stopEvent));
    if (m_thread.joinable())
        m_thread.join();
    if (m_stopEvent != nullptr)
    {
        CloseHandle(static_cast<HANDLE>(m_stopEvent));
        m_stopEvent = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(m_pipeMutex);
        m_pipe = nullptr;
        m_attached.store(false);
    }
    {
        std::lock_guard<std::mutex> lock(m_commandMutex);
        m_commands.clear();
    }
#endif
}

bool DebugServer::IsAttached() const
{
    return m_attached.load();
}

nlohmann::json DebugServer::CurrentState() const
{
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return m_state;
}

long long DebugServer::UptimeMs() const
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - m_startedAt).count();
}

std::vector<DebugCommand> DebugServer::TakeCommands()
{
    std::vector<DebugCommand> commands;
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(m_commandMutex);
    commands.swap(m_commands);
#endif
    return commands;
}

void DebugServer::Reply(long long id, bool ok, const nlohmann::json& result,
                        const std::string& error)
{
#ifdef _WIN32
    nlohmann::json message{{"type", "reply"}, {"id", id}, {"ok", ok}};
    if (ok)
        message["result"] = result;
    else
        message["error"] = error;
    SendLine(message.dump());
#else
    (void)id;
    (void)ok;
    (void)result;
    (void)error;
#endif
}

void DebugServer::UpdateState(const nlohmann::json& state)
{
    nlohmann::json previous;
    nlohmann::json current;
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        if (m_state == state)
            return;
        previous = m_state;
        m_state = state;
        current = state;
    }
#ifdef _WIN32
    if (!m_attached.load())
        return;
    auto field = [](const nlohmann::json& object, const char* key) -> nlohmann::json
    {
        if (object.is_object() && object.contains(key))
            return object[key];
        return nullptr;
    };
    auto changed = [&](const char* key)
    {
        return field(previous, key) != field(current, key);
    };
    auto emit = [&](const char* name, const nlohmann::json& data)
    {
        SendLine(nlohmann::json{{"type", "event"}, {"name", name}, {"data", data}}.dump());
    };
    if (previous.is_object() && !previous.empty())
    {
        if (changed("page"))
            emit("page", nlohmann::json{{"from", field(previous, "page")},
                                        {"to", field(current, "page")}});
        if (changed("status") || changed("statusError"))
            emit("status", nlohmann::json{{"message", field(current, "status")},
                                          {"error", field(current, "statusError")}});
        if (changed("gameId") || changed("genre"))
            emit("game", nlohmann::json{{"gameId", field(current, "gameId")},
                                        {"genre", field(current, "genre")}});
        if (changed("signedIn") || changed("user"))
            emit("session", nlohmann::json{{"signedIn", field(current, "signedIn")},
                                           {"user", field(current, "user")}});
        if (changed("antiCheat"))
            emit("anticheat", nlohmann::json{{"active", field(current, "antiCheat")}});
    }
    SendLine(nlohmann::json{{"type", "state"}, {"state", current}}.dump());
#else
    (void)previous;
    (void)current;
#endif
}

#ifdef _WIN32
bool DebugServer::SendLine(const std::string& line)
{
    std::lock_guard<std::mutex> lock(m_pipeMutex);
    if (m_pipe == nullptr || !m_attached.load())
        return false;
    return WriteLine(static_cast<HANDLE>(m_pipe), line, 1500);
}

void DebugServer::Run()
{
    const HANDLE stopEvent = static_cast<HANDLE>(m_stopEvent);
    while (!m_stopRequested.load())
    {
        const HANDLE pipe = CreateNamedPipeW(m_pipeName.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            1, 16384, 16384, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE)
        {
            WaitForSingleObject(stopEvent, 200);
            continue;
        }
        OVERLAPPED overlapped{};
        overlapped.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (overlapped.hEvent == nullptr)
        {
            CloseHandle(pipe);
            WaitForSingleObject(stopEvent, 200);
            continue;
        }
        const BOOL connectedNow = ConnectNamedPipe(pipe, &overlapped);
        const DWORD connectError = connectedNow ? ERROR_SUCCESS : GetLastError();
        bool connected = connectedNow != FALSE;
        if (connectedNow == FALSE && connectError == ERROR_IO_PENDING)
        {
            const HANDLE waits[2] = {stopEvent, overlapped.hEvent};
            const DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 + 1)
            {
                DWORD transferred = 0;
                connected = GetOverlappedResult(pipe, &overlapped, &transferred, FALSE) != FALSE;
            }
            else
            {
                CancelIoEx(pipe, &overlapped);
                DWORD transferred = 0;
                GetOverlappedResult(pipe, &overlapped, &transferred, TRUE);
            }
        }
        else if (connectedNow == FALSE && connectError == ERROR_PIPE_CONNECTED)
        {
            connected = true;
        }
        CloseHandle(overlapped.hEvent);
        if (connected && !m_stopRequested.load())
            Serve(pipe);
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }
}

void DebugServer::Serve(void* pipeHandle)
{
    const HANDLE pipe = static_cast<HANDLE>(pipeHandle);
    {
        std::lock_guard<std::mutex> lock(m_pipeMutex);
        m_pipe = pipe;
    }
    auto releasePipe = [&]()
    {
        std::lock_guard<std::mutex> lock(m_pipeMutex);
        m_attached.store(false);
        m_pipe = nullptr;
    };

    std::string authorizationError;
    if (!IsAuthorizedDebuggerProcess(pipe, authorizationError))
    {
        if (authorizationError.empty())
            authorizationError = "This debug link accepts only the Klyro Debugger app built with this client.";
        WriteLine(pipe, nlohmann::json{{"type", "error"},
            {"message", authorizationError}}.dump(), 1500);
        releasePipe();
        return;
    }

    const std::string nonce = klyro::debug::MakeNonce();
    if (!WriteLine(pipe, nlohmann::json{{"type", "challenge"}, {"nonce", nonce}}.dump(), 1500))
    {
        releasePipe();
        return;
    }

    PipeLineReader reader(pipe, static_cast<HANDLE>(m_stopEvent));
    std::string line;
    bool handshakeOk = false;
    if (reader.ReadLine(line, 10000))
    {
        try
        {
            const nlohmann::json message = nlohmann::json::parse(line);
            handshakeOk = message.value("type", std::string()) == "auth"
                && message.value("response", std::string())
                    == klyro::debug::HandshakeResponse(nonce);
        }
        catch (...)
        {
            handshakeOk = false;
        }
    }
    if (!handshakeOk)
    {
        WriteLine(pipe, nlohmann::json{{"type", "error"},
            {"message", "The Klyro Debugger handshake failed."}}.dump(), 1500);
        releasePipe();
        return;
    }

    nlohmann::json welcome{
        {"type", "welcome"},
        {"protocol", klyro::debug::kProtocolVersion}};
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        welcome["state"] = m_state;
    }
    if (!WriteLine(pipe, welcome.dump(), 2000))
    {
        releasePipe();
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_pipeMutex);
        if (m_stopRequested.load())
        {
            m_pipe = nullptr;
            return;
        }
        m_attached.store(true);
    }

    while (!m_stopRequested.load())
    {
        if (!reader.ReadLine(line, INFINITE))
            break;
        try
        {
            const nlohmann::json message = nlohmann::json::parse(line);
            if (message.value("type", std::string()) != "command")
                continue;
            DebugCommand command;
            command.id = message.value("id", 0LL);
            command.name = message.value("name", std::string());
            if (message.contains("args") && message["args"].is_object())
                command.args = message["args"];
            std::lock_guard<std::mutex> lock(m_commandMutex);
            if (m_commands.size() < 64)
                m_commands.push_back(std::move(command));
        }
        catch (...)
        {
        }
    }
    releasePipe();
}
#endif
}
