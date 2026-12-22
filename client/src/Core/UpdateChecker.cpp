#include "UpdateChecker.h"

#ifdef _WIN32

#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#define CPPHTTPLIB_OPENSSL_SUPPORT
#endif
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <windows.h>
#include <shellapi.h>
#include <urlmon.h>
#include <commctrl.h>

#include <array>
#include <atomic>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifndef KLYRO_CLIENT_VERSION
#define KLYRO_CLIENT_VERSION "0.0.0"
#endif

namespace
{
constexpr wchar_t kWindowClassName[] = L"KlyroUpdateWindow";
constexpr int kCancelButton = 101;
constexpr UINT kUpdateFoundMessage = WM_APP + 1;
constexpr UINT kDownloadProgressMessage = WM_APP + 2;
constexpr UINT kWorkerFinishedMessage = WM_APP + 3;
constexpr UINT_PTR kAutoCloseTimer = 1;
constexpr COLORREF kBackgroundColor = RGB(18, 25, 42);
constexpr COLORREF kPrimaryTextColor = RGB(238, 243, 250);
constexpr COLORREF kMutedTextColor = RGB(154, 170, 190);
constexpr COLORREF kAccentColor = RGB(102, 191, 255);

using Version = std::array<unsigned int, 3>;

enum class UpdateOutcome
{
    NoUpdate,
    Ready,
    Failed,
    Cancelled
};

struct UpdateState
{
    HWND window = nullptr;
    HWND logo = nullptr;
    HWND heading = nullptr;
    HWND detail = nullptr;
    HWND status = nullptr;
    HWND progress = nullptr;
    HWND cancelButton = nullptr;
    std::atomic_bool cancelRequested{false};
    std::atomic_bool workerFinished{false};
    std::mutex mutex;
    std::wstring latestVersion;
    std::filesystem::path installerPath;
    UpdateOutcome outcome = UpdateOutcome::NoUpdate;
};

HFONT g_headingFont = nullptr;
HFONT g_bodyFont = nullptr;
HFONT g_logoFont = nullptr;
HBRUSH g_backgroundBrush = nullptr;

bool ParseVersion(const std::string& text, Version& version)
{
    std::size_t start = 0;
    for (std::size_t index = 0; index < version.size(); ++index)
    {
        const std::size_t end = index + 1 == version.size()
            ? text.size()
            : text.find('.', start);
        if (end == std::string::npos || end == start)
        {
            return false;
        }
        const auto result = std::from_chars(text.data() + start, text.data() + end,
            version[index]);
        if (result.ec != std::errc{} || result.ptr != text.data() + end)
        {
            return false;
        }
        start = end + 1;
    }
    return start == text.size() + 1;
}

bool ToWide(const std::string& value, std::wstring& result)
{
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        value.c_str(), -1, nullptr, 0);
    if (length <= 0)
    {
        return false;
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length));
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.c_str(), -1,
            buffer.data(), length) != length)
    {
        return false;
    }
    result.assign(buffer.data());
    return true;
}

void LogUpdateFailure(const char* message)
{
    OutputDebugStringA(message);
    OutputDebugStringA("\n");
}

void FinishWorker(UpdateState& state, UpdateOutcome outcome)
{
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.outcome = outcome;
    }
    state.workerFinished.store(true);
    PostMessageW(state.window, kWorkerFinishedMessage, 0, 0);
}

class DownloadProgress final : public IBindStatusCallback
{
public:
    explicit DownloadProgress(UpdateState& state)
        : m_state(state)
    {
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID interfaceId, void** object) override
    {
        if (object == nullptr)
        {
            return E_POINTER;
        }
        *object = nullptr;
        if (interfaceId == IID_IUnknown || interfaceId == IID_IBindStatusCallback)
        {
            *object = static_cast<IBindStatusCallback*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++m_references;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG references = --m_references;
        if (references == 0)
        {
            delete this;
        }
        return references;
    }

    HRESULT STDMETHODCALLTYPE OnStartBinding(DWORD, IBinding*) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetPriority(LONG* priority) override
    {
        if (priority != nullptr)
        {
            *priority = THREAD_PRIORITY_NORMAL;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnLowResource(DWORD) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnProgress(ULONG progress, ULONG maximum, ULONG, LPCWSTR) override
    {
        if (m_state.cancelRequested.load())
        {
            return E_ABORT;
        }
        if (maximum > 0)
        {
            const auto percent = static_cast<WPARAM>(
                (static_cast<unsigned long long>(progress) * 100) / maximum);
            PostMessageW(m_state.window, kDownloadProgressMessage, percent, 0);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnStopBinding(HRESULT, LPCWSTR) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetBindInfo(DWORD* flags, BINDINFO* info) override
    {
        if (flags == nullptr || info == nullptr)
        {
            return E_POINTER;
        }
        *flags = 0;
        ZeroMemory(info, sizeof(*info));
        info->cbSize = sizeof(*info);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDataAvailable(DWORD, DWORD, FORMATETC*, STGMEDIUM*) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnObjectAvailable(REFIID, IUnknown*) override
    {
        return S_OK;
    }

private:
    std::atomic<ULONG> m_references{1};
    UpdateState& m_state;
};

bool DownloadInstaller(const std::string& url, std::filesystem::path& installerPath,
    UpdateState& state)
{
    std::wstring wideUrl;
    if (!ToWide(url, wideUrl))
    {
        return false;
    }

    wchar_t tempDirectory[MAX_PATH];
    const DWORD directoryLength = GetTempPathW(MAX_PATH, tempDirectory);
    if (directoryLength == 0 || directoryLength >= MAX_PATH)
    {
        return false;
    }
    wchar_t tempName[MAX_PATH];
    if (GetTempFileNameW(tempDirectory, L"Kly", 0, tempName) == 0)
    {
        return false;
    }

    installerPath = tempName;
    installerPath += L".exe";
    if (!DeleteFileW(tempName))
    {
        return false;
    }

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE)
    {
        DeleteFileW(installerPath.c_str());
        return false;
    }
    auto* callback = new DownloadProgress(state);
    const HRESULT result = URLDownloadToFileW(nullptr, wideUrl.c_str(),
        installerPath.c_str(), 0, callback);
    callback->Release();
    if (SUCCEEDED(comResult))
    {
        CoUninitialize();
    }
    if (FAILED(result))
    {
        DeleteFileW(installerPath.c_str());
        return false;
    }

    std::ifstream installer(installerPath, std::ios::binary);
    char signature[2]{};
    if (!installer.read(signature, sizeof(signature))
        || signature[0] != 'M' || signature[1] != 'Z')
    {
        DeleteFileW(installerPath.c_str());
        return false;
    }
    return true;
}

void CheckForUpdates(UpdateState& state)
{
    httplib::SSLClient http("api.github.com");
    http.set_connection_timeout(3, 0);
    http.set_read_timeout(5, 0);
    http.set_follow_location(true);
    const httplib::Headers headers{
        {"Accept", "application/vnd.github+json"},
        {"User-Agent", "Klyro-Updater"}
    };
    const auto response = http.Get(
        "/repos/klyroX101010/Klyro/releases/latest", headers);
    if (state.cancelRequested.load())
    {
        FinishWorker(state, UpdateOutcome::Cancelled);
        return;
    }
    if (!response || response->status == 404)
    {
        if (!response)
        {
            LogUpdateFailure("Klyro updater: could not check the latest GitHub release");
            FinishWorker(state, UpdateOutcome::Failed);
        }
        else
        {
            FinishWorker(state, UpdateOutcome::NoUpdate);
        }
        return;
    }
    if (response->status != 200)
    {
        LogUpdateFailure("Klyro updater: GitHub returned an unsuccessful release response");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }

    const nlohmann::json release = nlohmann::json::parse(response->body, nullptr, false);
    if (release.is_discarded() || !release.is_object()
        || !release.contains("tag_name") || !release["tag_name"].is_string()
        || !release.contains("assets") || !release["assets"].is_array())
    {
        LogUpdateFailure("Klyro updater: GitHub returned invalid release metadata");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }

    std::string latestTag = release["tag_name"].get<std::string>();
    if (!latestTag.empty() && latestTag.front() == 'v')
    {
        latestTag.erase(latestTag.begin());
    }
    Version currentVersion{};
    Version latestVersion{};
    if (!ParseVersion(KLYRO_CLIENT_VERSION, currentVersion)
        || !ParseVersion(latestTag, latestVersion))
    {
        LogUpdateFailure("Klyro updater: release version is not a three-part version");
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }
    if (latestVersion <= currentVersion)
    {
        FinishWorker(state, UpdateOutcome::NoUpdate);
        return;
    }

    std::string downloadUrl;
    for (const auto& asset : release["assets"])
    {
        if (asset.is_object() && asset.contains("name") && asset["name"].is_string()
            && asset["name"].get<std::string>() == "Klyro-Setup.exe"
            && asset.contains("browser_download_url")
            && asset["browser_download_url"].is_string())
        {
            downloadUrl = asset["browser_download_url"].get<std::string>();
            break;
        }
    }
    constexpr char expectedUrlPrefix[] =
        "https://github.com/klyroX101010/Klyro/releases/download/";
    if (downloadUrl.rfind(expectedUrlPrefix, 0) != 0 || state.cancelRequested.load())
    {
        FinishWorker(state, state.cancelRequested.load()
            ? UpdateOutcome::Cancelled : UpdateOutcome::Failed);
        return;
    }

    std::wstring wideVersion;
    if (!ToWide(latestTag, wideVersion))
    {
        FinishWorker(state, UpdateOutcome::Failed);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.latestVersion = std::move(wideVersion);
    }
    PostMessageW(state.window, kUpdateFoundMessage, 0, 0);

    std::filesystem::path installerPath;
    if (!DownloadInstaller(downloadUrl, installerPath, state))
    {
        FinishWorker(state, state.cancelRequested.load()
            ? UpdateOutcome::Cancelled : UpdateOutcome::Failed);
        return;
    }
    if (state.cancelRequested.load())
    {
        DeleteFileW(installerPath.c_str());
        FinishWorker(state, UpdateOutcome::Cancelled);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.installerPath = std::move(installerPath);
    }
    FinishWorker(state, UpdateOutcome::Ready);
}

void SetControlFont(HWND control, HFONT font)
{
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

HWND CreateText(HWND parent, const wchar_t* text, int x, int y, int width, int height,
    HFONT font)
{
    HWND control = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
        x, y, width, height, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    SetControlFont(control, font);
    return control;
}

void ShowFailure(UpdateState& state, const wchar_t* message)
{
    SetWindowTextW(state.heading, L"Couldn't complete the update");
    SetWindowTextW(state.status, message);
    SetWindowTextW(state.cancelButton, L"Start Klyro");
    EnableWindow(state.cancelButton, TRUE);
    SetTimer(state.window, kAutoCloseTimer, 2500, nullptr);
}

LRESULT CALLBACK UpdateWindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<UpdateState*>(
        GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        state = static_cast<UpdateState*>(create->lpCreateParams);
        state->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }

    switch (message)
    {
    case WM_CREATE:
        state->logo = CreateText(window, L"KLYRO", 34, 27, 180, 40, g_logoFont);
        state->heading = CreateText(window, L"Checking for updates", 34, 88, 440, 30,
            g_headingFont);
        state->detail = CreateText(window, L"Checking for the latest Klyro version...",
            34, 125, 440, 22, g_bodyFont);
        state->status = CreateText(window, L"Please wait while Klyro checks for updates.",
            34, 158, 440, 20, g_bodyFont);
        state->progress = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
            WS_CHILD | WS_VISIBLE | PBS_MARQUEE, 34, 190, 440, 14, window,
            nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(state->progress, PBM_SETMARQUEE, TRUE, 25);
        state->cancelButton = CreateWindowW(L"BUTTON", L"Cancel",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 376, 214, 98, 30,
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCancelButton)),
            GetModuleHandleW(nullptr), nullptr);
        SetControlFont(state->cancelButton, g_bodyFont);
        return 0;

    case kUpdateFoundMessage:
    {
        std::wstring version;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            version = state->latestVersion;
        }
        SetWindowTextW(state->heading, L"Update available");
        SetWindowTextW(state->detail, (L"Klyro version " + version + L" is ready to install.").c_str());
        SetWindowTextW(state->status, L"Downloading update...");
        SendMessageW(state->progress, PBM_SETMARQUEE, FALSE, 0);
        SendMessageW(state->progress, PBM_SETRANGE32, 0, 100);
        SendMessageW(state->progress, PBM_SETPOS, 0, 0);
        return 0;
    }

    case kDownloadProgressMessage:
        SendMessageW(state->progress, PBM_SETPOS, wParam, 0);
        SetWindowTextW(state->status, (std::to_wstring(wParam) + L"% downloaded").c_str());
        return 0;

    case WM_COMMAND:
        if (LOWORD(wParam) == kCancelButton)
        {
            if (state->workerFinished.load())
            {
                DestroyWindow(window);
            }
            else
            {
                state->cancelRequested.store(true);
                SetWindowTextW(state->status, L"Canceling update...");
                EnableWindow(state->cancelButton, FALSE);
            }
            return 0;
        }
        break;

    case WM_CLOSE:
        if (state->workerFinished.load())
        {
            DestroyWindow(window);
        }
        else
        {
            state->cancelRequested.store(true);
            SetWindowTextW(state->status, L"Canceling update...");
            EnableWindow(state->cancelButton, FALSE);
        }
        return 0;

    case WM_TIMER:
        if (wParam == kAutoCloseTimer)
        {
            KillTimer(window, kAutoCloseTimer);
            DestroyWindow(window);
            return 0;
        }
        break;

    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, control == state->logo
            ? kAccentColor : control == state->status
                ? kMutedTextColor : kPrimaryTextColor);
        return reinterpret_cast<LRESULT>(g_backgroundBrush);
    }

    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(window, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, g_backgroundBrush);
        return 1;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
}

bool CheckForUpdatesAndLaunch()
{
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS};
    if (!InitCommonControlsEx(&controls))
    {
        LogUpdateFailure("Klyro updater: could not initialize progress controls");
        return false;
    }
    g_headingFont = CreateFontW(20, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_bodyFont = CreateFontW(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_logoFont = CreateFontW(24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_backgroundBrush = CreateSolidBrush(kBackgroundColor);

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = UpdateWindowProcedure;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.hbrBackground = g_backgroundBrush;
    windowClass.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        LogUpdateFailure("Klyro updater: could not register its update window");
        DeleteObject(g_headingFont);
        DeleteObject(g_bodyFont);
        DeleteObject(g_logoFont);
        DeleteObject(g_backgroundBrush);
        return false;
    }

    UpdateState state;
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT bounds{0, 0, 520, 280};
    AdjustWindowRect(&bounds, style, FALSE);
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    state.window = CreateWindowExW(WS_EX_APPWINDOW, kWindowClassName,
        L"Klyro Update", style,
        (GetSystemMetrics(SM_CXSCREEN) - width) / 2,
        (GetSystemMetrics(SM_CYSCREEN) - height) / 2,
        width, height, nullptr, nullptr, GetModuleHandleW(nullptr), &state);
    if (state.window == nullptr)
    {
        LogUpdateFailure("Klyro updater: could not create its update window");
        DeleteObject(g_headingFont);
        DeleteObject(g_bodyFont);
        DeleteObject(g_logoFont);
        DeleteObject(g_backgroundBrush);
        return false;
    }

    ShowWindow(state.window, SW_SHOWNORMAL);
    UpdateWindow(state.window);
    std::thread worker(CheckForUpdates, std::ref(state));

    bool launchInstaller = false;
    bool finished = false;
    MSG message{};
    while (!finished && GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (message.message == kWorkerFinishedMessage
            && message.hwnd == state.window)
        {
            worker.join();
            UpdateOutcome outcome;
            std::filesystem::path installerPath;
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                outcome = state.outcome;
                installerPath = state.installerPath;
            }
            if (outcome == UpdateOutcome::Ready && !state.cancelRequested.load())
            {
                SetWindowTextW(state.heading, L"Installing update");
                SetWindowTextW(state.status, L"Preparing the installer...");
                wchar_t executablePath[MAX_PATH];
                const DWORD length = GetModuleFileNameW(
                    nullptr, executablePath, MAX_PATH);
                if (length == 0 || length >= MAX_PATH)
                {
                    DeleteFileW(installerPath.c_str());
                    ShowFailure(state, L"Could not locate Klyro. Starting the current version.");
                    continue;
                }
                const std::filesystem::path installDirectory =
                    std::filesystem::path(executablePath).parent_path();
                const std::wstring parameters = L"/update "
                    + std::to_wstring(GetCurrentProcessId()) + L" \""
                    + installDirectory.native() + L"\"";
                const HINSTANCE launchResult = ShellExecuteW(nullptr, L"open",
                    installerPath.c_str(), parameters.c_str(), nullptr, SW_HIDE);
                if (reinterpret_cast<INT_PTR>(launchResult) > 32)
                {
                    launchInstaller = true;
                    DestroyWindow(state.window);
                    finished = true;
                    continue;
                }
                DeleteFileW(installerPath.c_str());
                ShowFailure(state, L"Could not launch setup. Starting the current version.");
            }
            else if (outcome == UpdateOutcome::Failed)
            {
                ShowFailure(state, L"Klyro will start with the installed version.");
            }
            else
            {
                DestroyWindow(state.window);
                finished = true;
            }
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
        if (message.message == WM_QUIT)
        {
            finished = true;
        }
    }

    if (worker.joinable())
    {
        state.cancelRequested.store(true);
        worker.join();
    }
    if (!launchInstaller && !state.installerPath.empty())
    {
        DeleteFileW(state.installerPath.c_str());
    }
    if (state.window != nullptr && IsWindow(state.window))
    {
        DestroyWindow(state.window);
    }
    DeleteObject(g_headingFont);
    DeleteObject(g_bodyFont);
    DeleteObject(g_logoFont);
    DeleteObject(g_backgroundBrush);
    g_headingFont = nullptr;
    g_bodyFont = nullptr;
    g_logoFont = nullptr;
    g_backgroundBrush = nullptr;
    return launchInstaller;
}

#else

bool CheckForUpdatesAndLaunch()
{
    return false;
}

#endif
