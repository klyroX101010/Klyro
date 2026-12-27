#include "KlyroDebugProtocol.h"

#include <nlohmann/json.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <dwmapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef KLYRO_DEBUGGER_VERSION
#define KLYRO_DEBUGGER_VERSION "0.0.0"
#endif

namespace
{
constexpr int kRefreshButton = 2001;
constexpr int kAttachButton = 2002;
constexpr int kSendButton = 2003;
constexpr int kCommandInput = 2004;
constexpr UINT kIncomingMessage = WM_APP + 1;
constexpr UINT kSendRequestMessage = WM_APP + 2;
constexpr UINT_PTR kProcessTimer = 1;

// Client-area layout.
constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 600;
constexpr int kSidebarWidth = 250;
constexpr int kListLeft = 12;
constexpr int kListRight = 238;
constexpr int kListTop = 108;
constexpr int kRowHeight = 42;
constexpr int kRowBoxHeight = 36;
constexpr int kMaxVisibleClients = 8;
constexpr int kLogLeft = 292;
constexpr int kLogRight = 918;
constexpr int kLogTop = 266;
constexpr int kLogLineHeight = 18;
constexpr int kLogVisibleLines = 12;
constexpr int kStateCardLeft = 274;
constexpr int kStateCardRight = 936;
constexpr int kStateCardTop = 50;
constexpr int kStateCardBottom = 222;
constexpr int kLogCardTop = 232;
constexpr int kLogCardBottom = 496;
constexpr int kCommandFieldLeft = 274;
constexpr int kCommandFieldRight = 804;
constexpr int kCommandFieldTop = 510;
constexpr int kCommandFieldBottom = 544;

// Matches the palette in client/src/UI/UiKit.h.
constexpr COLORREF kWindowColor = RGB(9, 11, 16);
constexpr COLORREF kSidebarColor = RGB(11, 14, 19);
constexpr COLORREF kSurfaceColor = RGB(19, 23, 31);
constexpr COLORREF kSurfaceRaisedColor = RGB(26, 31, 40);
constexpr COLORREF kSurfaceHoverColor = RGB(33, 39, 51);
constexpr COLORREF kFieldColor = RGB(12, 15, 21);
constexpr COLORREF kBorderColor = RGB(34, 41, 55);
constexpr COLORREF kBorderSoftColor = RGB(26, 31, 42);
constexpr COLORREF kAccentColor = RGB(82, 139, 255);
constexpr COLORREF kAccentHoverColor = RGB(107, 159, 255);
constexpr COLORREF kAccentSoftColor = RGB(37, 56, 97);
constexpr COLORREF kTextColor = RGB(237, 242, 250);
constexpr COLORREF kSoftTextColor = RGB(189, 199, 217);
constexpr COLORREF kMutedColor = RGB(133, 148, 173);
constexpr COLORREF kFaintColor = RGB(92, 105, 128);
constexpr COLORREF kSuccessColor = RGB(79, 209, 145);
constexpr COLORREF kSuccessSoftColor = RGB(26, 60, 45);
constexpr COLORREF kWarningColor = RGB(245, 186, 94);
constexpr COLORREF kDangerColor = RGB(240, 97, 102);
constexpr COLORREF kDangerHoverColor = RGB(107, 40, 47);
constexpr COLORREF kDangerSoftColor = RGB(61, 27, 33);
constexpr COLORREF kDangerEdgeColor = RGB(110, 48, 56);
constexpr COLORREF kDangerTextColor = RGB(255, 209, 209);

enum class ButtonTone
{
    Normal,
    Primary,
    Danger
};

struct ClientProcess
{
    unsigned long pid = 0;
};

struct LogEntry
{
    std::string time;
    std::string text;
    int tone = 0;
};

struct IncomingMessage
{
    unsigned long long generation = 0;
    nlohmann::json message = nlohmann::json::object();
};

HWND g_window = nullptr;
HWND g_commandInput = nullptr;
HWND g_refreshButton = nullptr;
HWND g_attachButton = nullptr;
HWND g_sendButton = nullptr;
WNDPROC g_commandEditProc = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_bodyFont = nullptr;
HFONT g_smallFont = nullptr;
HFONT g_monoFont = nullptr;
HBRUSH g_windowBrush = nullptr;
HBRUSH g_sidebarBrush = nullptr;
HBRUSH g_fieldBrush = nullptr;
HBRUSH g_borderBrush = nullptr;
bool g_commandFocused = false;
bool g_trackingMouse = false;
int g_hoveredRow = -1;
int g_dpi = 96;

std::vector<ClientProcess> g_processes;
int g_selectedIndex = -1;
unsigned long g_attachedPid = 0;
bool g_sessionReady = false;
unsigned long long g_sessionGeneration = 0;
HANDLE g_pipe = INVALID_HANDLE_VALUE;
std::mutex g_pipeMutex;
std::thread g_readerThread;
std::atomic<bool> g_readerStop{false};
long long g_nextCommandId = 0;
std::mutex g_incomingMutex;
std::vector<IncomingMessage> g_incoming;
nlohmann::json g_state = nlohmann::json::object();
std::vector<LogEntry> g_log;
int g_logScroll = 0;

int Px(int value)
{
    if (g_dpi == 96 || value == 0)
        return value;
    return MulDiv(value, g_dpi, 96);
}

int Unscale(int value)
{
    if (g_dpi == 96 || value == 0)
        return value;
    return MulDiv(value, 96, g_dpi);
}

RECT ScaleRect(const RECT& logical)
{
    const int left = Px(logical.left);
    const int top = Px(logical.top);
    return RECT{left, top, left + Px(logical.right - logical.left),
        top + Px(logical.bottom - logical.top)};
}

void SetControlFont(HWND control, HFONT font)
{
    if (control != nullptr && font != nullptr)
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void FillRoundedRectPixels(HDC deviceContext, const RECT& rectangle, int radius,
    COLORREF fill, COLORREF border)
{
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, std::max(1, Px(1)), border);
    HGDIOBJ oldBrush = SelectObject(deviceContext, brush);
    HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    RoundRect(deviceContext, rectangle.left, rectangle.top, rectangle.right,
        rectangle.bottom, radius * 2, radius * 2);
    SelectObject(deviceContext, oldPen);
    SelectObject(deviceContext, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void FillRoundedRect(HDC deviceContext, const RECT& rectangle, int radius,
    COLORREF fill, COLORREF border)
{
    FillRoundedRectPixels(deviceContext, ScaleRect(rectangle),
        std::max(1, Px(radius)), fill, border);
}

void EnableDpiAwareness()
{
    using SetProcessDpiAwarenessContextFn = BOOL (WINAPI*)(HANDLE);
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr)
    {
        const auto setContext = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
            GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setContext != nullptr
            && setContext(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4))) != FALSE)
        {
            return;
        }
    }
    SetProcessDPIAware();
}

UINT QueryDpi(HWND window)
{
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 != nullptr)
    {
        if (window != nullptr)
        {
            using GetDpiForWindowFn = UINT (WINAPI*)(HWND);
            const auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
                GetProcAddress(user32, "GetDpiForWindow"));
            if (getDpi != nullptr)
            {
                const UINT dpi = getDpi(window);
                if (dpi != 0)
                    return dpi;
            }
        }
        else
        {
            using GetDpiForSystemFn = UINT (WINAPI*)();
            const auto getDpi = reinterpret_cast<GetDpiForSystemFn>(
                GetProcAddress(user32, "GetDpiForSystem"));
            if (getDpi != nullptr)
            {
                const UINT dpi = getDpi();
                if (dpi != 0)
                    return dpi;
            }
        }
    }
    HDC deviceContext = GetDC(window);
    if (deviceContext != nullptr)
    {
        const int dpi = GetDeviceCaps(deviceContext, LOGPIXELSX);
        ReleaseDC(window, deviceContext);
        if (dpi > 0)
            return static_cast<UINT>(dpi);
    }
    return 96;
}

void DestroyFonts()
{
    if (g_titleFont != nullptr)
        DeleteObject(g_titleFont);
    if (g_bodyFont != nullptr)
        DeleteObject(g_bodyFont);
    if (g_smallFont != nullptr)
        DeleteObject(g_smallFont);
    if (g_monoFont != nullptr)
        DeleteObject(g_monoFont);
    g_titleFont = nullptr;
    g_bodyFont = nullptr;
    g_smallFont = nullptr;
    g_monoFont = nullptr;
}

void CreateFonts()
{
    g_titleFont = CreateFontW(Px(17), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_bodyFont = CreateFontW(Px(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_smallFont = CreateFontW(Px(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_monoFont = CreateFontW(Px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        FIXED_PITCH | FF_MODERN, L"Consolas");
}

void LayoutControls(HWND window)
{
    if (g_refreshButton != nullptr)
        MoveWindow(g_refreshButton, Px(20), Px(452), Px(96), Px(32), FALSE);
    if (g_attachButton != nullptr)
        MoveWindow(g_attachButton, Px(124), Px(452), Px(114), Px(32), FALSE);
    if (g_sendButton != nullptr)
        MoveWindow(g_sendButton, Px(814), Px(510), Px(84), Px(34), FALSE);
    if (g_commandInput != nullptr)
    {
        MoveWindow(g_commandInput, Px(275), Px(511), Px(528), Px(32), FALSE);
        SetWindowRgn(g_commandInput,
            CreateRoundRectRgn(0, 0, Px(529), Px(33), Px(16), Px(16)), TRUE);
        SendMessageW(g_commandInput, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELONG(Px(8), Px(8)));
    }
    if (window != nullptr)
        InvalidateRect(window, nullptr, FALSE);
}

void ApplyDarkTitleBar(HWND window)
{
    const BOOL dark = TRUE;
    constexpr DWORD kDarkModeAttribute = 20;
    constexpr DWORD kLegacyDarkModeAttribute = 19;
    if (FAILED(DwmSetWindowAttribute(window, kDarkModeAttribute, &dark, sizeof(dark))))
    {
        DwmSetWindowAttribute(window, kLegacyDarkModeAttribute, &dark, sizeof(dark));
    }
}

std::wstring Widen(const std::string& text)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
        wide.data(), length);
    return wide;
}

std::string Narrow(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(),
        static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
        return {};
    std::string narrow(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
        narrow.data(), length, nullptr, nullptr);
    return narrow;
}

void DrawWide(HDC deviceContext, int x, int y, int width, const std::wstring& text,
    HFONT font, COLORREF color)
{
    if (text.empty() || width <= 0)
        return;
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, color);
    HGDIOBJ oldFont = SelectObject(deviceContext, font);
    const int left = Px(x);
    const int top = Px(y);
    RECT rectangle{left, top, left + Px(width), top + Px(26)};
    DrawTextW(deviceContext, text.c_str(), static_cast<int>(text.size()), &rectangle,
        DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(deviceContext, oldFont);
}

void DrawTextCenteredPixels(HDC deviceContext, const RECT& rectangle,
    const std::wstring& text, HFONT font, COLORREF color)
{
    if (text.empty())
        return;
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, color);
    HGDIOBJ oldFont = SelectObject(deviceContext, font);
    RECT textRect = rectangle;
    DrawTextW(deviceContext, text.c_str(), static_cast<int>(text.size()), &textRect,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(deviceContext, oldFont);
}

void DrawWideCentered(HDC deviceContext, RECT rectangle, const std::wstring& text,
    HFONT font, COLORREF color)
{
    DrawTextCenteredPixels(deviceContext, ScaleRect(rectangle), text, font, color);
}

void DrawOwnerButton(const DRAWITEMSTRUCT& item, ButtonTone tone, HFONT font)
{
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    COLORREF fill = kSurfaceRaisedColor;
    COLORREF border = kBorderColor;
    COLORREF glyph = kSoftTextColor;
    if (tone == ButtonTone::Primary)
    {
        fill = pressed ? kAccentHoverColor : kAccentColor;
        border = kAccentColor;
        glyph = RGB(255, 255, 255);
    }
    else if (tone == ButtonTone::Danger)
    {
        fill = pressed ? kDangerHoverColor : kDangerSoftColor;
        border = kDangerEdgeColor;
        glyph = kDangerTextColor;
    }
    else if (pressed)
    {
        fill = kSurfaceHoverColor;
        glyph = kTextColor;
    }
    if (disabled)
    {
        fill = kSurfaceRaisedColor;
        border = kBorderSoftColor;
        glyph = kFaintColor;
    }
    const COLORREF backdrop = item.rcItem.left < Px(kSidebarWidth)
        ? kSidebarColor : kWindowColor;
    HBRUSH backdropBrush = CreateSolidBrush(backdrop);
    FillRect(item.hDC, &item.rcItem, backdropBrush);
    DeleteObject(backdropBrush);
    FillRoundedRectPixels(item.hDC, item.rcItem, std::max(1, Px(9)), fill, border);
    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, 128);
    DrawTextCenteredPixels(item.hDC, item.rcItem, text, font, glyph);
}

std::string JsonText(const nlohmann::json& object, const char* key,
    const std::string& fallback)
{
    if (!object.is_object() || !object.contains(key))
        return fallback;
    const nlohmann::json& value = object[key];
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_boolean())
        return value.get<bool>() ? "true" : "false";
    if (value.is_number_integer())
        return std::to_string(value.get<long long>());
    if (value.is_number_unsigned())
        return std::to_string(value.get<unsigned long long>());
    if (value.is_number_float())
        return value.dump();
    if (value.is_null())
        return fallback;
    return value.dump();
}

long long JsonInt(const nlohmann::json& object, const char* key)
{
    if (!object.is_object() || !object.contains(key))
        return 0;
    const nlohmann::json& value = object[key];
    if (value.is_number_integer())
        return value.get<long long>();
    if (value.is_number_unsigned())
        return static_cast<long long>(value.get<unsigned long long>());
    return 0;
}

std::string StateValue(const char* key)
{
    return JsonText(g_state, key, {});
}

std::string FormatUptime()
{
    long long seconds = JsonInt(g_state, "uptimeSeconds");
    if (seconds < 0)
        seconds = 0;
    char text[32]{};
    snprintf(text, sizeof(text), "%lld:%02lld:%02lld", seconds / 3600,
        (seconds / 60) % 60, seconds % 60);
    return text;
}

void AddLog(const std::string& text, int tone = 0)
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char stamp[16]{};
    snprintf(stamp, sizeof(stamp), "%02u:%02u:%02u", now.wHour, now.wMinute,
        now.wSecond);
    g_log.push_back({stamp, text, tone});
    if (g_log.size() > 1000)
    {
        g_log.erase(g_log.begin(),
            g_log.begin() + static_cast<std::ptrdiff_t>(g_log.size() - 1000));
    }
    g_logScroll = 0;
    if (g_window != nullptr)
        InvalidateRect(g_window, nullptr, FALSE);
}

void UpdateButtonStates()
{
    if (g_attachButton != nullptr)
    {
        EnableWindow(g_attachButton,
            (g_attachedPid != 0 || g_selectedIndex >= 0) ? TRUE : FALSE);
        SetWindowTextW(g_attachButton, g_attachedPid != 0 ? L"Detach" : L"Attach");
    }
    if (g_sendButton != nullptr)
        EnableWindow(g_sendButton, g_attachedPid != 0 ? TRUE : FALSE);
    if (g_window != nullptr)
        InvalidateRect(g_window, nullptr, FALSE);
}

void RefreshProcesses()
{
    std::vector<ClientProcess> found;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry) != FALSE)
        {
            do
            {
                if (_wcsicmp(entry.szExeFile, L"klyro-client.exe") == 0)
                    found.push_back({entry.th32ProcessID});
            } while (Process32NextW(snapshot, &entry) != FALSE);
        }
        CloseHandle(snapshot);
    }
    std::sort(found.begin(), found.end(),
        [](const ClientProcess& left, const ClientProcess& right)
        {
            return left.pid < right.pid;
        });

    unsigned long wantedPid = 0;
    if (g_selectedIndex >= 0 && g_selectedIndex < static_cast<int>(g_processes.size()))
        wantedPid = g_processes[static_cast<std::size_t>(g_selectedIndex)].pid;
    g_processes = std::move(found);
    g_selectedIndex = -1;
    if (wantedPid != 0)
    {
        for (std::size_t index = 0; index < g_processes.size(); ++index)
        {
            if (g_processes[index].pid == wantedPid)
            {
                g_selectedIndex = static_cast<int>(index);
                break;
            }
        }
    }
    if (g_selectedIndex < 0 && !g_processes.empty())
        g_selectedIndex = 0;
    g_hoveredRow = -1;
    UpdateButtonStates();
}

bool WritePipeLine(HANDLE pipe, const nlohmann::json& message)
{
    std::string data = message.dump();
    data.push_back('\n');
    std::size_t offset = 0;
    while (offset < data.size())
    {
        DWORD written = 0;
        if (!WriteFile(pipe, data.data() + offset,
                static_cast<DWORD>(data.size() - offset), &written, nullptr)
            || written == 0)
        {
            return false;
        }
        offset += written;
    }
    return true;
}

void QueueIncoming(unsigned long long generation, nlohmann::json message)
{
    {
        std::lock_guard<std::mutex> lock(g_incomingMutex);
        g_incoming.push_back({generation, std::move(message)});
    }
    if (g_window != nullptr)
        PostMessageW(g_window, kIncomingMessage, 0, 0);
}

void QueueLocalNote(unsigned long long generation, const std::string& text, int tone)
{
    QueueIncoming(generation,
        nlohmann::json{{"type", "local"}, {"tone", tone}, {"message", text}});
}

void ReaderMain(HANDLE pipe, unsigned long long generation)
{
    std::string buffer;
    auto readLine = [&](std::string& line) -> bool
    {
        for (;;)
        {
            const std::size_t newline = buffer.find('\n');
            if (newline != std::string::npos)
            {
                line = buffer.substr(0, newline);
                buffer.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                return true;
            }
            if (buffer.size() > 65536)
                return false;
            char chunk[4096];
            DWORD got = 0;
            if (!ReadFile(pipe, chunk, sizeof(chunk), &got, nullptr) || got == 0)
                return false;
            buffer.append(chunk, got);
        }
    };

    std::string line;
    std::string nonce;
    std::string challengeError;
    if (readLine(line))
    {
        try
        {
            const nlohmann::json challenge = nlohmann::json::parse(line);
            const std::string type = challenge.value("type", std::string());
            if (type == "challenge")
                nonce = challenge.value("nonce", std::string());
            else if (type == "error")
                challengeError = challenge.value("message", std::string());
        }
        catch (...)
        {
        }
    }
    if (nonce.empty())
    {
        if (!g_readerStop.load())
            QueueLocalNote(generation,
                challengeError.empty()
                    ? "The client did not answer with a debug challenge."
                    : challengeError,
                1);
        QueueIncoming(generation, nlohmann::json{{"type", "disconnected"}});
        return;
    }

    const nlohmann::json auth{
        {"type", "auth"},
        {"response", klyro::debug::HandshakeResponse(nonce)}};
    {
        std::lock_guard<std::mutex> lock(g_pipeMutex);
        if (pipe != INVALID_HANDLE_VALUE)
            WritePipeLine(pipe, auth);
    }

    bool welcomed = false;
    if (readLine(line))
    {
        try
        {
            const nlohmann::json message = nlohmann::json::parse(line);
            if (message.value("type", std::string()) == "error")
            {
                QueueLocalNote(generation,
                    message.value("message", std::string("The client rejected the debug session.")),
                    1);
            }
            else if (message.value("type", std::string()) == "welcome")
            {
                welcomed = true;
                QueueIncoming(generation, message);
            }
        }
        catch (...)
        {
        }
    }
    if (!welcomed)
    {
        if (!g_readerStop.load())
            QueueLocalNote(generation, "The handshake with the client failed.", 1);
        QueueIncoming(generation, nlohmann::json{{"type", "disconnected"}});
        return;
    }

    while (!g_readerStop.load())
    {
        if (!readLine(line))
            break;
        try
        {
            QueueIncoming(generation, nlohmann::json::parse(line));
        }
        catch (...)
        {
        }
    }
    if (!g_readerStop.load())
    {
        QueueLocalNote(generation, "The client closed the debug link.", 2);
        QueueIncoming(generation, nlohmann::json{{"type", "disconnected"}});
    }
}

void DetachFromClient(const std::string& note, int tone = 2)
{
    g_readerStop.store(true);
    if (g_readerThread.joinable())
    {
        if (g_pipe != INVALID_HANDLE_VALUE)
        {
            CancelSynchronousIo(g_readerThread.native_handle());
            CancelIoEx(g_pipe, nullptr);
        }
        g_readerThread.join();
    }
    {
        std::lock_guard<std::mutex> lock(g_pipeMutex);
        if (g_pipe != INVALID_HANDLE_VALUE)
        {
            CloseHandle(g_pipe);
            g_pipe = INVALID_HANDLE_VALUE;
        }
    }
    ++g_sessionGeneration;
    {
        std::lock_guard<std::mutex> lock(g_incomingMutex);
        g_incoming.clear();
    }
    const bool wasAttached = g_attachedPid != 0;
    g_attachedPid = 0;
    g_sessionReady = false;
    g_state = nlohmann::json::object();
    if (wasAttached && !note.empty())
        AddLog(note, tone);
    UpdateButtonStates();
}

void AttachToProcess(unsigned long pid)
{
    if (g_attachedPid != 0)
        DetachFromClient("Detached.", 2);
    const std::wstring pipeName = klyro::debug::PipeNameForProcess(pid);
    HANDLE pipe = CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
        nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY)
    {
        WaitNamedPipeW(pipeName.c_str(), 500);
        pipe = CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, 0, nullptr);
    }
    if (pipe == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        char code[32]{};
        snprintf(code, sizeof(code), " (error %lu)", static_cast<unsigned long>(error));
        AddLog("Could not attach to PID " + std::to_string(pid)
            + ". Start klyro-client.exe on this computer first" + code + ".", 1);
        return;
    }
    ++g_sessionGeneration;
    const unsigned long long generation = g_sessionGeneration;
    g_sessionReady = false;
    g_state = nlohmann::json::object();
    g_attachedPid = pid;
    {
        std::lock_guard<std::mutex> lock(g_pipeMutex);
        g_pipe = pipe;
    }
    g_readerStop.store(false);
    try
    {
        g_readerThread = std::thread(ReaderMain, pipe, generation);
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(g_pipeMutex);
        CloseHandle(g_pipe);
        g_pipe = INVALID_HANDLE_VALUE;
        g_attachedPid = 0;
        AddLog("Could not start the debug link reader.", 1);
        UpdateButtonStates();
        return;
    }
    AddLog("Connecting to klyro-client (PID " + std::to_string(pid) + ")...", 2);
    UpdateButtonStates();
}

void SendCommand(const std::string& name, const nlohmann::json& args)
{
    std::lock_guard<std::mutex> lock(g_pipeMutex);
    if (g_pipe == INVALID_HANDLE_VALUE)
    {
        AddLog("Not attached to a client.", 1);
        return;
    }
    nlohmann::json message{
        {"type", "command"},
        {"id", ++g_nextCommandId},
        {"name", name}};
    if (args.is_object() && !args.empty())
        message["args"] = args;
    if (!WritePipeLine(g_pipe, message))
        AddLog("Could not send the command to the client.", 1);
}

void SubmitCommand()
{
    if (g_commandInput == nullptr)
        return;
    const int length = GetWindowTextLengthW(g_commandInput);
    if (length <= 0)
        return;
    std::wstring wide(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(g_commandInput, wide.data(), length + 1);
    wide.resize(static_cast<std::size_t>(length));
    std::string input = Narrow(wide);
    while (!input.empty() && (input.front() == ' ' || input.front() == '\t'))
        input.erase(input.begin());
    while (!input.empty() && (input.back() == ' ' || input.back() == '\t'))
        input.pop_back();
    if (input.empty())
        return;
    SetWindowTextW(g_commandInput, L"");
    AddLog("> " + input, 2);
    if (g_attachedPid == 0)
    {
        AddLog("Attach to a Klyro client first.", 1);
        return;
    }
    std::string name = input;
    std::string arguments;
    const std::size_t space = input.find(' ');
    if (space != std::string::npos)
    {
        name = input.substr(0, space);
        arguments = input.substr(space + 1);
        while (!arguments.empty() && arguments.front() == ' ')
            arguments.erase(arguments.begin());
    }
    if (name == "state" || name == "ping" || name == "quit")
    {
        if (!arguments.empty())
        {
            AddLog(name + " takes no arguments.", 1);
            return;
        }
        SendCommand(name, nlohmann::json::object());
    }
    else if (name == "notify")
    {
        if (arguments.empty())
        {
            AddLog("Usage: notify <text>", 1);
            return;
        }
        SendCommand("notify", nlohmann::json{{"message", arguments}});
    }
    else if (name == "open_page")
    {
        if (arguments.empty())
        {
            AddLog("Usage: open_page <name>", 1);
            return;
        }
        SendCommand("open_page", nlohmann::json{{"page", arguments}});
    }
    else
    {
        AddLog("Unknown command. Use state, ping, notify <text>, open_page <name>, or quit.", 1);
    }
}

void ProcessIncoming()
{
    std::vector<IncomingMessage> messages;
    {
        std::lock_guard<std::mutex> lock(g_incomingMutex);
        messages.swap(g_incoming);
    }
    for (IncomingMessage& entry : messages)
    {
        if (entry.generation != g_sessionGeneration)
            continue;
        const nlohmann::json& message = entry.message;
        const std::string type = message.value("type", std::string());
        if (type == "welcome")
        {
            if (message.contains("state"))
                g_state = message["state"];
            g_sessionReady = true;
            const std::string version = StateValue("version");
            AddLog("Connected to klyro-client (PID " + std::to_string(g_attachedPid)
                + (version.empty() ? std::string() : ", version " + version) + ").", 3);
            UpdateButtonStates();
        }
        else if (type == "state")
        {
            if (message.contains("state"))
                g_state = message["state"];
            if (g_window != nullptr)
                InvalidateRect(g_window, nullptr, FALSE);
        }
        else if (type == "event")
        {
            const std::string name = message.value("name", std::string());
            const nlohmann::json data = message.contains("data")
                ? message["data"] : nlohmann::json::object();
            if (name == "page")
            {
                AddLog("Page: " + JsonText(data, "from", "None") + " -> "
                    + JsonText(data, "to", "None"));
            }
            else if (name == "status")
            {
                const std::string text = JsonText(data, "message", "");
                const bool isError = data.value("error", false);
                if (!text.empty())
                    AddLog("Status: " + text + (isError ? " [error]" : ""), isError ? 1 : 0);
            }
            else if (name == "game")
            {
                const long long gameId = JsonInt(data, "gameId");
                if (gameId > 0)
                {
                    AddLog("Game: joined #" + std::to_string(gameId) + " ("
                        + JsonText(data, "genre", "Custom") + ")");
                }
                else
                {
                    AddLog("Game: left the game");
                }
            }
            else if (name == "session")
            {
                if (data.value("signedIn", false))
                    AddLog("Signed in as " + JsonText(data, "user", "?"));
                else
                    AddLog("Signed out");
            }
            else if (name == "anticheat")
            {
                AddLog(std::string("Anti-cheat: ")
                    + (data.value("active", false) ? "active" : "off"));
            }
            else if (!name.empty())
            {
                AddLog("Event: " + name);
            }
        }
        else if (type == "reply")
        {
            const long long id = message.value("id", 0LL);
            if (message.value("ok", false))
            {
                const nlohmann::json result = message.contains("result")
                    ? message["result"] : nlohmann::json::object();
                std::string summary = result.dump();
                if (summary.size() > 240)
                    summary = summary.substr(0, 237) + "...";
                AddLog("Reply #" + std::to_string(id) + ": " + summary, 0);
                if (result.is_object() && result.value("closing", false))
                    AddLog("Client is closing.", 2);
            }
            else
            {
                AddLog("Command #" + std::to_string(id) + " failed: "
                    + message.value("error", std::string("unknown error")), 1);
            }
        }
        else if (type == "local")
        {
            const std::string text = message.value("message", std::string());
            const int tone = message.value("tone", 0);
            AddLog(text, tone);
            if (tone == 1 && !text.empty() && g_window != nullptr)
            {
                const std::wstring wide = Widen(text);
                MessageBoxW(g_window, wide.c_str(), L"Klyro Debugger",
                    MB_OK | MB_ICONWARNING);
            }
        }
        else if (type == "error")
        {
            AddLog(message.value("message", std::string("The client reported an error.")), 1);
        }
        else if (type == "disconnected")
        {
            DetachFromClient("Disconnected from the client.", 2);
            break;
        }
    }
}

void DrawStateCard(HDC deviceContext)
{
    RECT card{kStateCardLeft, kStateCardTop, kStateCardRight, kStateCardBottom};
    FillRoundedRect(deviceContext, card, 14, kSurfaceColor, kBorderColor);

    const int columns[4] = {292, 448, 604, 760};
    const int columnWidth = 148;
    const wchar_t* rowOneLabels[4] = {L"PID", L"Version", L"Page", L"User"};
    const wchar_t* rowTwoLabels[4] = {L"Signed in", L"In game", L"Anti-cheat", L"Uptime"};

    std::string signedIn = "No";
    if (g_state.is_object() && g_state.contains("signedIn") && g_state["signedIn"].is_boolean())
        signedIn = g_state["signedIn"].get<bool>() ? "Yes" : "No";
    std::string game = "Idle";
    const long long gameId = JsonInt(g_state, "gameId");
    if (gameId > 0)
        game = "#" + std::to_string(gameId) + " " + JsonText(g_state, "genre", "Custom");
    std::string antiCheat = "Off";
    if (g_state.is_object() && g_state.contains("antiCheat") && g_state["antiCheat"].is_boolean())
        antiCheat = g_state["antiCheat"].get<bool>() ? "Active" : "Off";

    std::string valuesOne[4] = {
        StateValue("pid"),
        StateValue("version"),
        StateValue("page"),
        StateValue("user")};
    std::string valuesTwo[4] = {
        signedIn,
        game,
        antiCheat,
        FormatUptime()};
    if (valuesOne[0].empty())
        valuesOne[0] = "-";
    if (valuesOne[1].empty())
        valuesOne[1] = "-";
    if (valuesOne[2].empty())
        valuesOne[2] = "-";
    if (valuesOne[3].empty())
        valuesOne[3] = "-";
    if (!g_state.is_object() || g_state.empty())
    {
        for (std::string& value : valuesTwo)
            value = "-";
    }

    for (int column = 0; column < 4; ++column)
    {
        DrawWide(deviceContext, columns[column], 60, columnWidth, rowOneLabels[column],
            g_smallFont, kMutedColor);
        DrawWide(deviceContext, columns[column], 75, columnWidth, Widen(valuesOne[column]),
            g_bodyFont, kTextColor);
        DrawWide(deviceContext, columns[column], 97, columnWidth, rowTwoLabels[column],
            g_smallFont, kMutedColor);
        DrawWide(deviceContext, columns[column], 112, columnWidth, Widen(valuesTwo[column]),
            g_bodyFont, kTextColor);
    }

    std::string position = "-";
    if (g_state.is_object() && g_state.contains("position") &&
        g_state["position"].is_object())
    {
        const nlohmann::json& point = g_state["position"];
        char buffer[96]{};
        snprintf(buffer, sizeof(buffer), "%.1f, %.1f, %.1f",
            point.value("x", 0.0), point.value("y", 0.0), point.value("z", 0.0));
        position = buffer;
    }
    const std::string gameIdText = gameId > 0 ? "#" + std::to_string(gameId) : "-";
    std::string blockCount = "-";
    if (g_state.is_object() && g_state.contains("blockCount") &&
        g_state["blockCount"].is_number_integer())
        blockCount = std::to_string(g_state["blockCount"].get<long long>());
    DrawWide(deviceContext, 292, 135, 300, L"Position", g_smallFont, kMutedColor);
    DrawWide(deviceContext, 292, 150, 300, Widen(position), g_bodyFont, kTextColor);
    DrawWide(deviceContext, 604, 135, columnWidth, L"Game ID", g_smallFont, kMutedColor);
    DrawWide(deviceContext, 604, 150, columnWidth, Widen(gameIdText), g_bodyFont,
        kTextColor);
    DrawWide(deviceContext, 760, 135, columnWidth, L"Blocks", g_smallFont, kMutedColor);
    DrawWide(deviceContext, 760, 150, columnWidth, Widen(blockCount), g_bodyFont,
        kTextColor);

    DrawWide(deviceContext, 292, 177, 626, L"Status", g_smallFont, kMutedColor);
    std::string status = StateValue("status");
    if (g_state.is_object() && !g_state.empty() && status.empty())
        status = "No message";
    if (!g_state.is_object() || g_state.empty())
        status = "-";
    const bool statusError = g_state.is_object() && g_state.value("statusError", false);
    DrawWide(deviceContext, 292, 192, 626, Widen(status), g_bodyFont,
        statusError ? kDangerColor : kSoftTextColor);
}

void PaintSidebar(HDC deviceContext)
{
    RECT tile{20, 18, 54, 52};
    FillRoundedRect(deviceContext, tile, 9, kAccentColor, kAccentColor);
    DrawWideCentered(deviceContext, tile, L"K", g_titleFont, RGB(255, 255, 255));
    DrawWide(deviceContext, 64, 17, 176, L"Klyro Debugger", g_titleFont, kTextColor);
    DrawWide(deviceContext, 64, 40, 176,
        Widen(std::string("Debug link - v") + KLYRO_DEBUGGER_VERSION),
        g_smallFont, kMutedColor);

    DrawWide(deviceContext, 20, 82, 214, L"Clients", g_smallFont, kMutedColor);
    if (g_processes.empty())
    {
        DrawWide(deviceContext, 18, kListTop + 8, 214, L"No Klyro client is running.",
            g_smallFont, kMutedColor);
    }
    for (std::size_t index = 0; index < g_processes.size()
        && index < static_cast<std::size_t>(kMaxVisibleClients); ++index)
    {
        const int rowTop = kListTop + static_cast<int>(index) * kRowHeight;
        RECT row{kListLeft, rowTop, kListRight, rowTop + kRowBoxHeight};
        const bool selected = static_cast<int>(index) == g_selectedIndex;
        const bool hovered = static_cast<int>(index) == g_hoveredRow;
        if (selected)
            FillRoundedRect(deviceContext, row, 8, kAccentSoftColor, kAccentColor);
        else if (hovered)
            FillRoundedRect(deviceContext, row, 8, kSurfaceRaisedColor, kBorderColor);
        const unsigned long pid = g_processes[index].pid;
        DrawWide(deviceContext, kListLeft + 12, rowTop + 3, 160, L"klyro-client.exe",
            g_bodyFont, kTextColor);
        DrawWide(deviceContext, kListLeft + 12, rowTop + 19, 160,
            L"PID " + std::to_wstring(pid), g_smallFont,
            selected ? kSoftTextColor : kMutedColor);
        if (pid == g_attachedPid)
        {
            RECT dot{kListRight - 18, rowTop + 14, kListRight - 10, rowTop + 22};
            FillRoundedRect(deviceContext, dot, 4,
                g_sessionReady ? kSuccessColor : kWarningColor,
                g_sessionReady ? kSuccessColor : kWarningColor);
        }
    }
    if (g_processes.size() > static_cast<std::size_t>(kMaxVisibleClients))
    {
        DrawWide(deviceContext, 20,
            kListTop + kMaxVisibleClients * kRowHeight + 2, 214,
            L"+" + std::to_wstring(g_processes.size() - kMaxVisibleClients) + L" more",
            g_smallFont, kMutedColor);
    }

    std::wstring statusText = L"Not attached";
    COLORREF statusColor = kMutedColor;
    if (g_attachedPid != 0)
    {
        statusText = g_sessionReady
            ? L"Attached to PID " + std::to_wstring(g_attachedPid)
            : L"Connecting to PID " + std::to_wstring(g_attachedPid) + L"...";
        statusColor = g_sessionReady ? kSuccessColor : kWarningColor;
    }
    DrawWide(deviceContext, 20, 496, 214, statusText, g_smallFont, statusColor);
    DrawWide(deviceContext, 20, 518, 214, L"Start klyro-client.exe and", g_smallFont, kFaintColor);
    DrawWide(deviceContext, 20, 534, 214, L"select it here to attach.", g_smallFont, kFaintColor);
}

void PaintWindow(HDC deviceContext)
{
    // Heading and connection pill.
    DrawWide(deviceContext, 274, 16, 320, L"Live session", g_titleFont, kTextColor);
    std::wstring pillText = L"Offline";
    COLORREF pillFill = kSurfaceRaisedColor;
    COLORREF pillBorder = kBorderColor;
    COLORREF pillGlyph = kMutedColor;
    if (g_sessionReady)
    {
        pillText = L"Attached";
        pillFill = kSuccessSoftColor;
        pillBorder = kSuccessColor;
        pillGlyph = kSuccessColor;
    }
    else if (g_attachedPid != 0)
    {
        pillText = L"Connecting...";
        pillFill = kSurfaceRaisedColor;
        pillBorder = kBorderColor;
        pillGlyph = kWarningColor;
    }
    SelectObject(deviceContext, g_smallFont);
    SIZE pillSize{};
    GetTextExtentPoint32W(deviceContext, pillText.c_str(),
        static_cast<int>(pillText.size()), &pillSize);
    const int pillWidth = Unscale(pillSize.cx) + 24;
    RECT pill{kStateCardRight - pillWidth, 18, kStateCardRight, 40};
    FillRoundedRect(deviceContext, pill, 11, pillFill, pillBorder);
    DrawWideCentered(deviceContext, pill, pillText, g_smallFont, pillGlyph);

    DrawStateCard(deviceContext);

    // Events card.
    RECT logCard{274, kLogCardTop, kStateCardRight, kLogCardBottom};
    FillRoundedRect(deviceContext, logCard, 14, kSurfaceColor, kBorderColor);
    DrawWide(deviceContext, kLogLeft, kLogCardTop + 12, 200,
        L"Events", g_smallFont, kMutedColor);
    if (g_log.empty())
    {
        DrawWide(deviceContext, kLogLeft, kLogTop, kLogRight - kLogLeft,
            g_attachedPid == 0
                ? L"Attach to a Klyro client to see live events and state."
                : L"Waiting for events...",
            g_smallFont, kMutedColor);
    }
    const int total = static_cast<int>(g_log.size());
    const int maxScroll = std::max(0, total - kLogVisibleLines);
    g_logScroll = std::clamp(g_logScroll, 0, maxScroll);
    const int firstLine = std::max(0, total - kLogVisibleLines - g_logScroll);
    for (int slot = 0; slot < kLogVisibleLines; ++slot)
    {
        const int index = firstLine + slot;
        if (index >= total)
            break;
        const LogEntry& entry = g_log[static_cast<std::size_t>(index)];
        const int y = kLogTop + slot * kLogLineHeight;
        COLORREF color = kSoftTextColor;
        if (entry.tone == 1)
            color = kDangerColor;
        else if (entry.tone == 2)
            color = kMutedColor;
        else if (entry.tone == 3)
            color = kSuccessColor;
        DrawWide(deviceContext, kLogLeft, y, 58, Widen(entry.time), g_monoFont, kFaintColor);
        DrawWide(deviceContext, kLogLeft + 64, y, kLogRight - kLogLeft - 64,
            Widen(entry.text), g_monoFont, color);
    }

    // Command field border and focus ring.
    if (g_commandFocused)
    {
        RECT ring{kCommandFieldLeft - 3, kCommandFieldTop - 3,
            kCommandFieldRight + 3, kCommandFieldBottom + 3};
        FillRoundedRect(deviceContext, ring, 12, kWindowColor, kAccentColor);
    }
    RECT fieldBox{kCommandFieldLeft, kCommandFieldTop, kCommandFieldRight,
        kCommandFieldBottom};
    FillRoundedRect(deviceContext, fieldBox, 9, kFieldColor,
        g_commandFocused ? kAccentColor : kBorderColor);
    DrawWide(deviceContext, 274, 554, 662,
        L"Commands: state, ping, notify <text>, open_page <name>, quit",
        g_smallFont, kFaintColor);
}

LRESULT CALLBACK CommandEditProc(HWND edit, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_KEYDOWN && wParam == VK_RETURN)
    {
        PostMessageW(GetParent(edit), kSendRequestMessage, 0, 0);
        return 0;
    }
    if (message == WM_CHAR && (wParam == L'\r' || wParam == L'\n'))
        return 0;
    return CallWindowProcW(g_commandEditProc, edit, message, wParam, lParam);
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        g_refreshButton = CreateWindowW(L"BUTTON", L"Refresh",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP, 0, 0, 0, 0,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRefreshButton)),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(g_refreshButton, g_bodyFont);
        g_attachButton = CreateWindowW(L"BUTTON", L"Attach",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP, 0, 0, 0, 0,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kAttachButton)),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(g_attachButton, g_bodyFont);
        EnableWindow(g_attachButton, FALSE);
        g_sendButton = CreateWindowW(L"BUTTON", L"Send",
            WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP, 0, 0, 0, 0,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSendButton)),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(g_sendButton, g_bodyFont);
        EnableWindow(g_sendButton, FALSE);
        g_commandInput = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCommandInput)),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(g_commandInput, g_bodyFont);
        g_commandEditProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(g_commandInput,
            GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(CommandEditProc)));
        LayoutControls(window);
        RefreshProcesses();
        SetTimer(window, kProcessTimer, 1500, nullptr);
        return 0;
    }

    case WM_DPICHANGED:
    {
        const UINT dpi = HIWORD(wParam);
        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        if (dpi != 0 && suggested != nullptr)
        {
            g_dpi = static_cast<int>(dpi);
            DestroyFonts();
            CreateFonts();
            SetControlFont(g_refreshButton, g_bodyFont);
            SetControlFont(g_attachButton, g_bodyFont);
            SetControlFont(g_sendButton, g_bodyFont);
            SetControlFont(g_commandInput, g_bodyFont);
            LayoutControls(window);
            SetWindowPos(window, nullptr, suggested->left, suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(window, nullptr, TRUE);
        }
        return 0;
    }

    case WM_ERASEBKGND:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(deviceContext, &client, g_windowBrush);
        RECT sidebar{0, 0, Px(kSidebarWidth), client.bottom};
        FillRect(deviceContext, &sidebar, g_sidebarBrush);
        RECT divider{Px(kSidebarWidth), 0, Px(kSidebarWidth) + std::max(1, Px(1)),
            client.bottom};
        FillRect(deviceContext, &divider, g_borderBrush);
        return 1;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        FillRect(deviceContext, &client, g_windowBrush);
        RECT sidebar{0, 0, Px(kSidebarWidth), client.bottom};
        FillRect(deviceContext, &sidebar, g_sidebarBrush);
        RECT divider{Px(kSidebarWidth), 0, Px(kSidebarWidth) + std::max(1, Px(1)),
            client.bottom};
        FillRect(deviceContext, &divider, g_borderBrush);
        PaintSidebar(deviceContext);
        PaintWindow(deviceContext);
        EndPaint(window, &paint);
        return 0;
    }

    case WM_DRAWITEM:
    {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item == nullptr)
            return TRUE;
        if (item->CtlID == kRefreshButton)
        {
            DrawOwnerButton(*item, ButtonTone::Normal, g_bodyFont);
            return TRUE;
        }
        if (item->CtlID == kAttachButton)
        {
            DrawOwnerButton(*item,
                g_attachedPid != 0 ? ButtonTone::Danger : ButtonTone::Primary, g_bodyFont);
            return TRUE;
        }
        if (item->CtlID == kSendButton)
        {
            DrawOwnerButton(*item, ButtonTone::Primary, g_bodyFont);
            return TRUE;
        }
        break;
    }

    case WM_CTLCOLOREDIT:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetTextColor(deviceContext, kTextColor);
        SetBkColor(deviceContext, kFieldColor);
        return reinterpret_cast<LRESULT>(g_fieldBrush);
    }

    case WM_COMMAND:
    {
        if (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)
        {
            if (LOWORD(wParam) == kCommandInput)
            {
                g_commandFocused = HIWORD(wParam) == EN_SETFOCUS;
                InvalidateRect(window, nullptr, FALSE);
            }
            return 0;
        }
        switch (LOWORD(wParam))
        {
        case kRefreshButton:
            RefreshProcesses();
            return 0;
        case kAttachButton:
            if (g_attachedPid != 0)
            {
                DetachFromClient("Detached.", 2);
            }
            else if (g_selectedIndex >= 0
                && g_selectedIndex < static_cast<int>(g_processes.size()))
            {
                AttachToProcess(g_processes[static_cast<std::size_t>(g_selectedIndex)].pid);
            }
            return 0;
        case kSendButton:
            SubmitCommand();
            return 0;
        default:
            break;
        }
        break;
    }

    case WM_MOUSEMOVE:
    {
        const int x = Unscale(static_cast<short>(LOWORD(lParam)));
        const int y = Unscale(static_cast<short>(HIWORD(lParam)));
        int row = -1;
        if (x >= kListLeft && x <= kListRight && y >= kListTop
            && y < kListTop + kMaxVisibleClients * kRowHeight)
        {
            const int index = (y - kListTop) / kRowHeight;
            if (index >= 0 && index < static_cast<int>(g_processes.size()))
                row = index;
        }
        if (row != g_hoveredRow)
        {
            g_hoveredRow = row;
            InvalidateRect(window, nullptr, FALSE);
        }
        if (!g_trackingMouse)
        {
            g_trackingMouse = true;
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        g_trackingMouse = false;
        if (g_hoveredRow != -1)
        {
            g_hoveredRow = -1;
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONDOWN:
    {
        const int x = Unscale(static_cast<short>(LOWORD(lParam)));
        const int y = Unscale(static_cast<short>(HIWORD(lParam)));
        if (x >= kListLeft && x <= kListRight && y >= kListTop
            && y < kListTop + kMaxVisibleClients * kRowHeight)
        {
            const int index = (y - kListTop) / kRowHeight;
            if (index >= 0 && index < static_cast<int>(g_processes.size()))
            {
                g_selectedIndex = index;
                UpdateButtonStates();
            }
        }
        return 0;
    }

    case WM_MOUSEWHEEL:
    {
        POINT point{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
        ScreenToClient(window, &point);
        point.x = Unscale(point.x);
        point.y = Unscale(point.y);
        if (point.x >= 274 && point.x <= kStateCardRight
            && point.y >= kLogCardTop && point.y <= kLogCardBottom)
        {
            const int total = static_cast<int>(g_log.size());
            const int maxScroll = std::max(0, total - kLogVisibleLines);
            const int delta = static_cast<short>(HIWORD(wParam)) > 0 ? 3 : -3;
            g_logScroll = std::clamp(g_logScroll + delta, 0, maxScroll);
            InvalidateRect(window, nullptr, FALSE);
        }
        return 0;
    }

    case WM_TIMER:
        if (wParam == kProcessTimer)
        {
            RefreshProcesses();
            return 0;
        }
        break;

    case kIncomingMessage:
        ProcessIncoming();
        return 0;

    case kSendRequestMessage:
        SubmitCommand();
        return 0;

    case WM_CLOSE:
        DetachFromClient("", 2);
        DestroyWindow(window);
        return 0;

    case WM_DESTROY:
        KillTimer(window, kProcessTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    EnableDpiAwareness();
    g_dpi = static_cast<int>(QueryDpi(nullptr));
    CreateFonts();
    g_windowBrush = CreateSolidBrush(kWindowColor);
    g_sidebarBrush = CreateSolidBrush(kSidebarColor);
    g_fieldBrush = CreateSolidBrush(kFieldColor);
    g_borderBrush = CreateSolidBrush(kBorderSoftColor);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = g_windowBrush;
    windowClass.lpszClassName = L"KlyroDebuggerWindow";
    if (!RegisterClassExW(&windowClass))
    {
        MessageBoxW(nullptr, L"Could not start Klyro Debugger.", L"Klyro Debugger",
            MB_OK | MB_ICONERROR);
        return 1;
    }

    RECT bounds{0, 0, Px(kWindowWidth), Px(kWindowHeight)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&bounds, style, FALSE, 0);
    g_window = CreateWindowExW(0, windowClass.lpszClassName, L"Klyro Debugger", style,
        CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
        bounds.bottom - bounds.top, nullptr, nullptr, instance, nullptr);
    if (g_window == nullptr)
    {
        MessageBoxW(nullptr, L"Could not open the Klyro Debugger window.", L"Klyro Debugger",
            MB_OK | MB_ICONERROR);
        return 1;
    }
    ApplyDarkTitleBar(g_window);
    ShowWindow(g_window, showCommand);
    UpdateWindow(g_window);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    DetachFromClient("", 2);
    DestroyFonts();
    DeleteObject(g_windowBrush);
    DeleteObject(g_sidebarBrush);
    DeleteObject(g_fieldBrush);
    DeleteObject(g_borderBrush);
    return static_cast<int>(message.wParam);
}
